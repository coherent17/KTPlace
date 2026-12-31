#include "globalPlacer/simpl/simpl_linearSystem.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <oneapi/tbb/parallel_invoke.h>
#include <span>
#include <utility>

namespace ktplace::simpl {

namespace {

class BoundToBoundNets {
public:
    BoundToBoundNets(const Netlist &placed, const std::vector<double> &vertexPositions,
                     double shortestLength, bool isHorizontal)
        : netlist(placed),
          position(vertexPositions),
          lengthFloor(shortestLength),
          horizontal(isHorizontal),
          extremes(placed.nets.size()) {
        parallelFor(netlist.nets.size(), [&](std::size_t n) {
            extremes[n] = getExtremes(netlist.nets[n]);
        });
    }

    [[nodiscard]] std::size_t getNumMovableNeighbours(std::size_t i) const {
        std::size_t count = 0;
        for (std::size_t e = netlist.pinStart[i]; e < netlist.pinStart[i + 1]; ++e) {
            const auto [n, q] = netlist.pinsOfCell[e];
            const auto [lo, hi, movable] = extremes[n];
            if (lo != hi) {
                const std::span<const NetPin> net = netlist.nets[n];
                count += q == lo || q == hi
                             ? movable - 1
                             : (isMovable(net[lo]) ? 1 : 0) + (isMovable(net[hi]) ? 1 : 0);
            }
        }
        return count;
    }

    void visitSprings(std::size_t i, auto &&visit) const {
        for (std::size_t e = netlist.pinStart[i]; e < netlist.pinStart[i + 1]; ++e) {
            const auto [n, q] = netlist.pinsOfCell[e];
            const std::span<const NetPin> net = netlist.nets[n];
            const auto [lo, hi, movable] = extremes[n];
            if (lo == hi) {
                continue;
            }
            const double base = netlist.netWeight[n] / static_cast<double>(net.size() - 1);
            const double own = getPin(net[q]);
            const auto connect = [&](std::uint32_t other) {
                const double there = getPin(net[other]);
                const double w = base / std::max(std::abs(own - there), lengthFloor);
                visit(net[other].cell, there, own - position[net[q].cell], w);
            };
            if (q == lo || q == hi) {
                for (std::uint32_t other = 0; other < net.size(); ++other) {
                    if (other != q) {
                        connect(other);
                    }
                }
            } else {
                connect(lo);
                connect(hi);
            }
        }
    }

private:
    struct Extremes {
        std::uint32_t lo = 0;
        std::uint32_t hi = 0;
        std::uint32_t movable = 0;
    };

    [[nodiscard]] double getPin(const NetPin &pin) const {
        return position[pin.cell] + (horizontal ? pin.offset.x : pin.offset.y);
    }

    [[nodiscard]] bool isMovable(const NetPin &pin) const {
        return netlist.variableOf[pin.cell] != noVariable;
    }

    [[nodiscard]] Extremes getExtremes(std::span<const NetPin> net) const {
        Extremes found;
        for (std::uint32_t q = 0; q < net.size(); ++q) {
            found.lo = getPin(net[q]) < getPin(net[found.lo]) ? q : found.lo;
            found.hi = getPin(net[q]) > getPin(net[found.hi]) ? q : found.hi;
            found.movable += isMovable(net[q]) ? 1 : 0;
        }
        return found;
    }

    const Netlist &netlist;
    const std::vector<double> &position;
    double lengthFloor;
    bool horizontal;
    std::vector<Extremes> extremes;
};

}  // namespace

Netlist::Netlist(const Graph &graph, std::vector<std::size_t> movableCells)
    : movable(std::move(movableCells)), variableOf(graph.getNumCells(), noVariable) {
    for (std::size_t i = 0; i < movable.size(); ++i) {
        variableOf[movable[i]] = static_cast<std::uint32_t>(i);
    }
    std::vector<NetPin> net;
    for (std::size_t n = 0; n < graph.getNumNets(); ++n) {
        net.clear();
        for (const Pin &pin : graph.getNetPins(n)) {
            net.push_back({.cell = static_cast<std::uint32_t>(pin.cellId), .offset = pin.offset});
        }
        std::ranges::stable_sort(net, {}, &NetPin::cell);
        const auto repeated = std::ranges::unique(net, {}, &NetPin::cell);
        net.erase(repeated.begin(), repeated.end());
        nets.add(net);
        netWeight.push_back(graph.getNet(n).weight);
    }

    pinStart.assign(movable.size() + 1, 0);
    for (std::size_t n = 0; n < nets.size(); ++n) {
        for (const NetPin &pin : nets[n]) {
            if (variableOf[pin.cell] != noVariable) {
                ++pinStart[variableOf[pin.cell] + 1];
            }
        }
    }
    std::partial_sum(pinStart.begin(), pinStart.end(), pinStart.begin());
    pinsOfCell.resize(pinStart.back());
    std::vector<std::size_t> cursor(pinStart.begin(), pinStart.end() - 1);
    for (std::uint32_t n = 0; n < nets.size(); ++n) {
        for (std::uint32_t q = 0; q < nets[n].size(); ++q) {
            const std::uint32_t v = variableOf[nets[n][q].cell];
            if (v != noVariable) {
                pinsOfCell[cursor[v]++] = {.net = n, .pin = q};
            }
        }
    }
}

void LinearSystems::buildB2B(const Solution &placement, double alpha,
                             const Solution &anchors) const {
    tbb::parallel_invoke(
        [&] {
            buildB2BAxis(sysX, placement.x, floorX, alpha, anchors.x, true);
        },
        [&] {
            buildB2BAxis(sysY, placement.y, floorY, alpha, anchors.y, false);
        });
}

void LinearSystems::buildB2BAxis(SparseSystem &sys, const std::vector<double> &pos,
                                 double lengthFloor, double alpha,
                                 const std::vector<double> &anchor, bool horizontal) const {
    const BoundToBoundNets nets(netlist, pos, lengthFloor, horizontal);
    sys.rowPtr.assign(netlist.movable.size() + 1, 0);
    parallelFor(netlist.movable.size(), [&](std::size_t i) {
        sys.rowPtr[i + 1] = nets.getNumMovableNeighbours(i);
    });
    std::partial_sum(sys.rowPtr.begin(), sys.rowPtr.end(), sys.rowPtr.begin());
    sys.col.resize(sys.rowPtr.back());
    sys.val.resize(sys.rowPtr.back());
    sys.diag.assign(netlist.movable.size(), 0.0);
    sys.rhs.assign(netlist.movable.size(), 0.0);

    parallelFor(netlist.movable.size(), [&](std::size_t i) {
        std::size_t slot = sys.rowPtr[i];
        double diag = 0.0;
        double rhs = 0.0;
        nets.visitSprings(i, [&](std::uint32_t cell, double pin, double ownOffset, double w) {
            const std::uint32_t var = netlist.variableOf[cell];
            diag += w;
            if (var != noVariable) {
                sys.col[slot] = var;
                sys.val[slot] = -w;
                ++slot;
                rhs += w * ((pin - pos[cell]) - ownOffset);
            } else {
                rhs += w * (pin - ownOffset);
            }
        });
        if (alpha > 0.0) {
            const std::size_t c = netlist.movable[i];
            const double w = alpha / std::max(std::abs(pos[c] - anchor[c]), lengthFloor);
            diag += w;
            rhs += w * anchor[c];
        }
        sys.diag[i] = std::max(diag, 1e-12);
        sys.rhs[i] = rhs;
    });
}

std::size_t LinearSystems::buildStar(const Solution &placement) const {
    std::vector<std::uint32_t> starOf(netlist.nets.size(), noVariable);
    std::size_t size = netlist.movable.size();
    for (std::size_t n = 0; n < netlist.nets.size(); ++n) {
        const std::span<const NetPin> net = netlist.nets[n];
        const bool movable = std::ranges::any_of(net, [&](const NetPin &pin) {
            return netlist.variableOf[pin.cell] != noVariable;
        });
        if (net.size() >= 3 && movable) {
            starOf[n] = static_cast<std::uint32_t>(size++);
        }
    }
    tbb::parallel_invoke(
        [&] {
            buildStarAxis(sysX, placement.x, starOf, size, true);
        },
        [&] {
            buildStarAxis(sysY, placement.y, starOf, size, false);
        });
    return size;
}

void LinearSystems::buildStarAxis(SparseSystem &sys, const std::vector<double> &pos,
                                  const std::vector<std::uint32_t> &starOf, std::size_t size,
                                  bool horizontal) const {
    struct End {
        std::uint32_t var;
        double offset;
        double fixed;
    };
    std::vector<std::vector<std::pair<std::uint32_t, double>>> rows(size);
    sys.diag.assign(size, 0.0);
    sys.rhs.assign(size, 0.0);
    const auto spring = [&](const End &a, const End &b, double w) {
        const auto pull = [&](const End &self, const End &other) {
            if (self.var == noVariable) {
                return;
            }
            sys.diag[self.var] += w;
            if (other.var != noVariable) {
                rows[self.var].emplace_back(other.var, -w);
                sys.rhs[self.var] += w * (other.offset - self.offset);
            } else {
                sys.rhs[self.var] += w * (other.fixed + other.offset - self.offset);
            }
        };
        pull(a, b);
        pull(b, a);
    };
    for (std::size_t n = 0; n < netlist.nets.size(); ++n) {
        const std::span<const NetPin> net = netlist.nets[n];
        const std::size_t p = net.size();
        if (p < 2) {
            continue;
        }
        const auto end = [&](std::size_t q) {
            const std::uint32_t c = net[q].cell;
            return End{.var = netlist.variableOf[c],
                       .offset = horizontal ? net[q].offset.x : net[q].offset.y,
                       .fixed = pos[c]};
        };
        if (p == 2) {
            spring(end(0), end(1), netlist.netWeight[n]);
        } else if (starOf[n] != noVariable) {
            const End star{.var = starOf[n], .offset = 0.0, .fixed = 0.0};
            const double w =
                netlist.netWeight[n] * static_cast<double>(p) / static_cast<double>(p - 1);
            for (std::size_t q = 0; q < p; ++q) {
                spring(end(q), star, w);
            }
        }
    }
    sys.rowPtr.assign(size + 1, 0);
    for (std::size_t i = 0; i < size; ++i) {
        sys.rowPtr[i + 1] = sys.rowPtr[i] + rows[i].size();
        sys.diag[i] = std::max(sys.diag[i], 1e-12);
    }
    sys.col.resize(sys.rowPtr.back());
    sys.val.resize(sys.rowPtr.back());
    for (std::size_t i = 0; i < size; ++i) {
        std::size_t slot = sys.rowPtr[i];
        for (const auto &[c, v] : rows[i]) {
            sys.col[slot] = c;
            sys.val[slot] = v;
            ++slot;
        }
    }
}

}  // namespace ktplace::simpl
