#include "globalPlacer/kraftwerk2/kraftwerk2.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_hpwl.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_grid.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"
#include "solver/kt_conjugateGradient.h"
#include "solver/kt_poissonSolver.h"
#include "solver/kt_sparseSystem.h"
#include "util/kt_log.h"
#include "util/kt_packedLists.h"
#include "util/kt_parallel.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <numeric>
#include <oneapi/tbb/parallel_invoke.h>
#include <string>
#include <vector>

namespace ktplace::kraftwerk2 {

namespace {

constexpr std::size_t noSlot = std::numeric_limits<std::size_t>::max();

struct Cells {
    std::vector<std::size_t> id;
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> width;
    std::vector<double> height;

    [[nodiscard]] std::size_t size() const noexcept {
        return id.size();
    }
};

struct NetPin {
    std::size_t slot = noSlot;
    Point offset;
    Point fixedPosition;
};

struct Design {
    Cells cells;
    PackedLists<NetPin> nets;
    std::vector<Point> positions;
    std::vector<BBox> fixedBoxes;
    std::vector<double> netWeight;
    BBox die;
    FrameHook onFrame;

    [[nodiscard]] std::vector<Point> getPositions() const {
        std::vector<Point> placed = positions;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            placed[cells.id[i]] = Point(cells.x[i], cells.y[i]);
        }
        return placed;
    }
};

Design copyDesign(const ktDM &db) {
    Design design;
    const Graph &graph = db.getGraph();
    std::vector<std::size_t> slotOf(graph.getNumCells(), noSlot);
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        design.positions.push_back(cell.position);
        if (cell.isFixed) {
            design.fixedBoxes.push_back(
                BBox::of(cell.position.x, cell.position.y, cell.width, cell.height));
        } else if (!cell.isTerminal) {
            slotOf[v] = design.cells.size();
            design.cells.id.push_back(v);
            design.cells.x.push_back(cell.position.x);
            design.cells.y.push_back(cell.position.y);
            design.cells.width.push_back(cell.width);
            design.cells.height.push_back(cell.height);
        }
    }
    design.die = db.getPlacementDieBox();
    std::vector<NetPin> pins;
    for (std::size_t n = 0; n < graph.getNumNets(); ++n) {
        pins.clear();
        for (const std::size_t pinId : graph.getNetPins(n)) {
            const Pin &pin = graph.getPin(pinId);
            const Point &origin = graph.getCell(pin.cellId).position;
            pins.push_back(
                {.slot = slotOf[pin.cellId],
                 .offset = pin.offset,
                 .fixedPosition = Point(origin.x + pin.offset.x, origin.y + pin.offset.y)});
        }
        design.nets.add(pins);
        design.netWeight.push_back(graph.getNet(n).weight);
    }
    return design;
}

using solver::PoissonSolver;
using solver::SparseSystem;

struct PinRef {
    std::uint32_t net = 0;
    std::uint32_t pin = 0;
};

struct Density {
    std::vector<double> charge;
    double overlap = 0.0;
};

struct Progress {
    std::size_t iteration = 0;
    double hpwl = 0.0;
    double overlap = 0.0;
    double movement = 0.0;
    double weightScale = 0.0;
};

struct Spreading {
    std::vector<Progress> progress;
    std::size_t iterations = 0;
    double overlap = 1.0;
    bool converged = false;
};

}  // namespace

class Kraftwerk2Placer {
public:
    explicit Kraftwerk2Placer(Design &design) : d(design) {}

    void place(const Kraftwerk2Options &options);

private:
    [[nodiscard]] double getPinCoordinate(const NetPin &pin, bool horizontal) const;
    void indexPins();
    void buildSystem(bool horizontal, bool withRhs, SparseSystem &sys) const;
    void placeInitially();
    void clampToDie();
    void solveSystems(std::vector<double> &x, std::vector<double> &y) const;
    void measureCells();
    void buildGrids();
    [[nodiscard]] double getModuleDensity(double area) const;
    [[nodiscard]] double getTotalDemand() const;
    void setModuleDensities();
    [[nodiscard]] Spreading spread();
    void solveMove(const Density &density, std::vector<double> &dx, std::vector<double> &dy);
    [[nodiscard]] double moveCells(const std::vector<double> &dx, const std::vector<double> &dy);
    void report(const Spreading &spreading, double seconds) const;
    [[nodiscard]] double getHpwl() const;
    [[nodiscard]] double getOverlap() const;
    [[nodiscard]] std::vector<double> getSupply(const std::vector<double> &demand) const;
    [[nodiscard]] Density getDensity() const;
    void writeFrame(const std::string &note, std::size_t step, double overlap) const;

    Design &d;
    Kraftwerk2Options opts;
    std::unique_ptr<PoissonSolver> potential;
    std::unique_ptr<BinGrid> densityGrid;
    std::unique_ptr<BinGrid> overlapGrid;
    std::vector<double> moduleDensity;
    std::vector<double> fixedDemand;
    std::vector<double> fixedCover;
    std::vector<double> fixedInside;
    std::vector<double> moveWeight;
    SparseSystem sysX;
    SparseSystem sysY;
    double averageArea = 1.0;
    double averageSize = 1.0;
    double targetMovement = 1.0;
    double supplyDensity = 1.0;
    std::vector<std::size_t> netPinStart;
    std::vector<std::size_t> cellPinStart;
    std::vector<PinRef> cellPins;
    double floorX = 1.0;
    double floorY = 1.0;
    double hpwlInitial = 0.0;
};

double Kraftwerk2Placer::getPinCoordinate(const NetPin &pin, bool horizontal) const {
    if (pin.slot == noSlot) {
        return horizontal ? pin.fixedPosition.x : pin.fixedPosition.y;
    }
    return horizontal ? d.cells.x[pin.slot] + pin.offset.x : d.cells.y[pin.slot] + pin.offset.y;
}

void Kraftwerk2Placer::indexPins() {
    const std::size_t m = d.cells.size();
    netPinStart.assign(d.nets.size() + 1, 0);
    cellPinStart.assign(m + 1, 0);
    for (std::size_t k = 0; k < d.nets.size(); ++k) {
        netPinStart[k + 1] = netPinStart[k] + d.nets[k].size();
        for (const NetPin &pin : d.nets[k]) {
            if (pin.slot != noSlot) {
                ++cellPinStart[pin.slot + 1];
            }
        }
    }
    std::partial_sum(cellPinStart.begin(), cellPinStart.end(), cellPinStart.begin());
    cellPins.resize(cellPinStart.back());
    std::vector<std::size_t> cursor(cellPinStart.begin(), cellPinStart.end() - 1);
    for (std::size_t k = 0; k < d.nets.size(); ++k) {
        const auto pins = d.nets[k];
        for (std::size_t q = 0; q < pins.size(); ++q) {
            if (pins[q].slot != noSlot) {
                cellPins[cursor[pins[q].slot]++] = PinRef{.net = static_cast<std::uint32_t>(k),
                                                          .pin = static_cast<std::uint32_t>(q)};
            }
        }
    }
}

void Kraftwerk2Placer::buildSystem(bool horizontal, bool withRhs, SparseSystem &sys) const {
    const std::size_t m = d.cells.size();
    const std::size_t numNets = d.nets.size();
    std::vector<double> coord(netPinStart.back());
    std::vector<std::uint32_t> lowest(numNets, 0);
    std::vector<std::uint32_t> highest(numNets, 0);
    parallelFor(numNets, [&](std::size_t k) {
        const auto pins = d.nets[k];
        double *at = coord.data() + netPinStart[k];
        std::uint32_t lo = 0;
        std::uint32_t hi = 0;
        for (std::uint32_t q = 0; q < pins.size(); ++q) {
            at[q] = getPinCoordinate(pins[q], horizontal);
            lo = at[q] < at[lo] ? q : lo;
            hi = at[q] >= at[hi] ? q : hi;
        }
        lowest[k] = lo;
        highest[k] = hi;
    });
    const double lengthFloor = horizontal ? floorX : floorY;
    const auto forEachEdge = [&](std::size_t cell, auto &&visit) {
        for (std::size_t e = cellPinStart[cell]; e < cellPinStart[cell + 1]; ++e) {
            const auto [k, q] = cellPins[e];
            const auto pins = d.nets[k];
            const std::size_t p = pins.size();
            if (p < 2) {
                continue;
            }
            const double *at = coord.data() + netPinStart[k];
            const double base = d.netWeight[k] * 2.0 / static_cast<double>(p - 1);
            const double ownOffset = horizontal ? pins[q].offset.x : pins[q].offset.y;
            const auto edge = [&](std::size_t other) {
                const NetPin &pin = pins[other];
                if (pin.slot == cell) {
                    return;
                }
                const double w = base / std::max(std::abs(at[q] - at[other]), lengthFloor);
                const double otherOffset = horizontal ? pin.offset.x : pin.offset.y;
                visit(pin.slot, w,
                      pin.slot == noSlot ? at[other] - ownOffset : otherOffset - ownOffset);
            };
            if (q == lowest[k] || q == highest[k]) {
                for (std::size_t other = 0; other < p; ++other) {
                    if (other != q) {
                        edge(other);
                    }
                }
            } else {
                edge(lowest[k]);
                edge(highest[k]);
            }
        }
    };
    sys.rowPtr.assign(m + 1, 0);
    parallelFor(m, [&](std::size_t i) {
        std::size_t count = 0;
        forEachEdge(i, [&](std::size_t slot, double, double) {
            count += slot != noSlot ? 1 : 0;
        });
        sys.rowPtr[i + 1] = count;
    });
    std::partial_sum(sys.rowPtr.begin(), sys.rowPtr.end(), sys.rowPtr.begin());
    sys.col.resize(sys.rowPtr.back());
    sys.val.resize(sys.rowPtr.back());
    sys.diag.assign(m, 0.0);
    sys.rhs.assign(m, 0.0);
    parallelFor(m, [&](std::size_t i) {
        std::size_t entry = sys.rowPtr[i];
        double diag = 0.0;
        double rhs = 0.0;
        forEachEdge(i, [&](std::size_t slot, double w, double pull) {
            diag += w;
            rhs += w * pull;
            if (slot != noSlot) {
                sys.col[entry] = static_cast<std::uint32_t>(slot);
                sys.val[entry] = -w;
                ++entry;
            }
        });
        sys.diag[i] = diag;
        sys.rhs[i] = withRhs ? rhs : 0.0;
    });
}

void Kraftwerk2Placer::clampToDie() {
    Cells &cells = d.cells;
    parallelFor(cells.size(), [&](std::size_t i) {
        cells.x[i] = std::clamp(cells.x[i], d.die.lowerLeft.x,
                                std::max(d.die.lowerLeft.x, d.die.upperRight.x - cells.width[i]));
        cells.y[i] = std::clamp(cells.y[i], d.die.lowerLeft.y,
                                std::max(d.die.lowerLeft.y, d.die.upperRight.y - cells.height[i]));
    });
}

void Kraftwerk2Placer::solveSystems(std::vector<double> &x, std::vector<double> &y) const {
    solver::solveBothAxes(sysX, x, sysY, y, opts.cgTol, opts.cgMaxIter);
}

void Kraftwerk2Placer::placeInitially() {
    Cells &cells = d.cells;
    const Point center = d.die.getCenter();
    for (std::size_t i = 0; i < cells.size(); ++i) {
        cells.x[i] = center.x - cells.width[i] / 2.0;
        cells.y[i] = center.y - cells.height[i] / 2.0;
    }
    for (std::size_t it = 0; it < opts.initIters; ++it) {
        tbb::parallel_invoke(
            [&] {
                buildSystem(true, true, sysX);
            },
            [&] {
                buildSystem(false, true, sysY);
            });
        for (SparseSystem *sys : {&sysX, &sysY}) {
            for (double &value : sys->diag) {
                value = std::max(value, 1e-12);
            }
        }
        solveSystems(cells.x, cells.y);
        clampToDie();
    }
}

double Kraftwerk2Placer::getHpwl() const {
    return getNetHpwl(
        d.nets.size(),
        [this](std::size_t n) {
            return d.nets[n];
        },
        [this](const NetPin &pin) {
            return Point(getPinCoordinate(pin, true), getPinCoordinate(pin, false));
        });
}

std::vector<double> Kraftwerk2Placer::getSupply(const std::vector<double> &demand) const {
    const std::size_t n = potential->getBins();
    const double binArea = potential->getBinWidth() * potential->getBinHeight();
    const double total = std::accumulate(demand.begin(), demand.end(), 0.0);
    const double chipArea = static_cast<double>(n * n) * binArea;
    const double density = opts.targetDensity;
    if (!(density > 0.0) || density * chipArea <= total) {
        return std::vector<double>(n * n, total / static_cast<double>(n * n));
    }

    constexpr std::size_t unreached = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> ring(n * n, unreached);
    std::vector<std::size_t> queue;
    for (std::size_t b = 0; b < demand.size(); ++b) {
        if (demand[b] > 0.0) {
            ring[b] = 0;
            queue.push_back(b);
        }
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::size_t b = queue[head];
        const std::size_t i = b % n;
        const std::size_t j = b / n;
        for (std::size_t nj = j == 0 ? 0 : j - 1; nj <= std::min(n - 1, j + 1); ++nj) {
            for (std::size_t ni = i == 0 ? 0 : i - 1; ni <= std::min(n - 1, i + 1); ++ni) {
                const std::size_t next = nj * n + ni;
                if (ring[next] == unreached) {
                    ring[next] = ring[b] + 1;
                    queue.push_back(next);
                }
            }
        }
    }
    std::vector<double> capacity;
    for (const std::size_t r : ring) {
        if (r >= capacity.size()) {
            capacity.resize(r + 1, 0.0);
        }
        capacity[r] += density * binArea;
    }
    double filled = 0.0;
    std::size_t last = 0;
    while (filled + capacity[last] < total) {
        filled += capacity[last];
        ++last;
    }
    const double fraction = (total - filled) / capacity[last];
    std::vector<double> supply(n * n, 0.0);
    for (std::size_t b = 0; b < supply.size(); ++b) {
        if (ring[b] < last) {
            supply[b] = density * binArea;
        } else if (ring[b] == last) {
            supply[b] = fraction * density * binArea;
        }
    }
    return supply;
}

Density Kraftwerk2Placer::getDensity() const {
    const std::size_t n = potential->getBins();
    const double binArea = potential->getBinWidth() * potential->getBinHeight();
    std::vector<double> demand = fixedDemand;
    const Cells &cells = d.cells;
    densityGrid->accumulate(
        cells.size(),
        [&](std::size_t i) {
            return BBox::of(cells.x[i], cells.y[i], cells.width[i], cells.height[i]);
        },
        [&](std::size_t i) {
            return moduleDensity[i];
        },
        demand);
    const std::vector<double> supply = getSupply(demand);
    Density out;
    out.charge.resize(n * n);
    for (std::size_t b = 0; b < out.charge.size(); ++b) {
        out.charge[b] = (demand[b] - supply[b]) / binArea;
    }
    out.overlap = getOverlap();
    return out;
}

double Kraftwerk2Placer::getOverlap() const {
    std::vector<double> covered = fixedCover;
    const Cells &cells = d.cells;
    overlapGrid->accumulate(
        cells.size(),
        [&](std::size_t i) {
            return BBox::of(cells.x[i], cells.y[i], cells.width[i], cells.height[i]);
        },
        [](std::size_t) {
            return 1.0;
        },
        covered);
    const double binArea = overlapGrid->getBinArea();
    double modules = 0.0;
    double unionArea = 0.0;
    for (const double area : covered) {
        modules += area;
        unionArea += std::min(binArea, area);
    }
    return modules > 0.0 ? 1.0 - unionArea / modules : 0.0;
}

void Kraftwerk2Placer::writeFrame(const std::string &note, std::size_t step, double overlap) const {
    if (!d.onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.numSteps = opts.maxIters;
    info.hpwl = getHpwl();
    info.hpwlInitial = hpwlInitial;
    info.overflow = overlap;
    info.mandatory = step == 0;
    std::vector<float> frameX;
    std::vector<float> frameY;
    for (const Point &position : d.positions) {
        frameX.push_back(static_cast<float>(position.x));
        frameY.push_back(static_cast<float>(position.y));
    }
    for (std::size_t i = 0; i < d.cells.size(); ++i) {
        frameX[d.cells.id[i]] = static_cast<float>(d.cells.x[i]);
        frameY[d.cells.id[i]] = static_cast<float>(d.cells.y[i]);
    }
    d.onFrame(frameX, frameY, info);
}

void Kraftwerk2Placer::measureCells() {
    const Cells &cells = d.cells;
    double areaSum = 0.0;
    double widthSum = 0.0;
    double heightSum = 0.0;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        areaSum += cells.width[i] * cells.height[i];
        widthSum += cells.width[i];
        heightSum += cells.height[i];
    }
    const auto count = static_cast<double>(cells.size());
    averageArea = areaSum / count;
    floorX = std::max(1e-9, widthSum / count);
    floorY = std::max(1e-9, heightSum / count);
    averageSize = (floorX + floorY) / 2.0;
    targetMovement = opts.targetMovement > 0.0 ? opts.targetMovement : averageSize;
}

void Kraftwerk2Placer::buildGrids() {
    const auto autoBins =
        static_cast<std::size_t>(std::sqrt(static_cast<double>(d.cells.size())) / 2.0);
    potential = std::make_unique<PoissonSolver>(
        d.die,
        opts.binsPerAxis > 0 ? opts.binsPerAxis : std::clamp<std::size_t>(autoBins, 16, 512));
    densityGrid = std::make_unique<BinGrid>(d.die, potential->getBins(), potential->getBins());
    const auto getOverlapBins = [this](double length) {
        return std::clamp<std::size_t>(static_cast<std::size_t>(length / averageSize), 1, 2048);
    };
    overlapGrid = std::make_unique<BinGrid>(d.die, getOverlapBins(d.die.getWidth()),
                                            getOverlapBins(d.die.getHeight()));
    fixedInside.assign(d.fixedBoxes.size(), 0.0);
    fixedCover.assign(overlapGrid->size(), 0.0);
    for (std::size_t f = 0; f < d.fixedBoxes.size(); ++f) {
        overlapGrid->rasterize(d.fixedBoxes[f], [&](std::size_t b, double area) {
            fixedCover[b] += area;
            fixedInside[f] += area;
        });
    }
}

double Kraftwerk2Placer::getModuleDensity(double area) const {
    const double largeArea = opts.largeModuleArea * averageArea;
    if (area < largeArea || !(area > 0.0)) {
        return 1.0;
    }
    return std::sqrt(largeArea / area) * (1.0 - supplyDensity) + supplyDensity;
}

double Kraftwerk2Placer::getTotalDemand() const {
    const Cells &cells = d.cells;
    double total = 0.0;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        total +=
            getModuleDensity(cells.width[i] * cells.height[i]) * cells.width[i] * cells.height[i];
    }
    for (std::size_t f = 0; f < d.fixedBoxes.size(); ++f) {
        total += getModuleDensity(d.fixedBoxes[f].getArea()) * fixedInside[f];
    }
    return total;
}

void Kraftwerk2Placer::setModuleDensities() {
    if (opts.targetDensity > 0.0) {
        supplyDensity = std::min(1.0, opts.targetDensity);
    } else {
        supplyDensity = 1.0;
        for (int pass = 0; pass < 2; ++pass) {
            supplyDensity = std::min(1.0, getTotalDemand() / d.die.getArea());
        }
    }
    const Cells &cells = d.cells;
    moduleDensity.resize(cells.size());
    moveWeight.resize(cells.size());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const double area = cells.width[i] * cells.height[i];
        moduleDensity[i] = getModuleDensity(area);
        moveWeight[i] = (area / averageArea) / static_cast<double>(cells.size());
    }
    fixedDemand.assign(densityGrid->size(), 0.0);
    for (const BBox &box : d.fixedBoxes) {
        const double density = getModuleDensity(box.getArea());
        densityGrid->rasterize(box, [&](std::size_t b, double area) {
            fixedDemand[b] += density * area;
        });
    }
}

void Kraftwerk2Placer::solveMove(const Density &density, std::vector<double> &dx,
                                 std::vector<double> &dy) {
    potential->solve(density.charge);
    tbb::parallel_invoke(
        [&] {
            buildSystem(true, false, sysX);
        },
        [&] {
            buildSystem(false, false, sysY);
        });
    const Cells &cells = d.cells;
    parallelFor(cells.size(), [&](std::size_t i) {
        const Point gradient = potential->getGradient(
            Point(cells.x[i] + cells.width[i] / 2.0, cells.y[i] + cells.height[i] / 2.0));
        sysX.diag[i] += moveWeight[i];
        sysY.diag[i] += moveWeight[i];
        sysX.rhs[i] = -moveWeight[i] * gradient.x;
        sysY.rhs[i] = -moveWeight[i] * gradient.y;
    });
    dx.assign(cells.size(), 0.0);
    dy.assign(cells.size(), 0.0);
    solveSystems(dx, dy);
}

double Kraftwerk2Placer::moveCells(const std::vector<double> &dx, const std::vector<double> &dy) {
    Cells &cells = d.cells;
    const std::vector<double> oldX = cells.x;
    const std::vector<double> oldY = cells.y;
    parallelFor(cells.size(), [&](std::size_t i) {
        cells.x[i] += dx[i];
        cells.y[i] += dy[i];
    });
    clampToDie();
    const double total = getDeterministicSum(cells.size(), [&](std::size_t i) {
        const double ex = cells.x[i] - oldX[i];
        const double ey = cells.y[i] - oldY[i];
        return std::sqrt(ex * ex + ey * ey);
    });
    return total / static_cast<double>(cells.size());
}

Spreading Kraftwerk2Placer::spread() {
    Spreading result;
    double weightScale = 1.0;
    std::vector<double> dx;
    std::vector<double> dy;
    while (result.iterations < opts.maxIters) {
        const Density density = getDensity();
        result.overlap = density.overlap;
        if (density.overlap <= opts.targetOverlap) {
            result.converged = true;
            break;
        }
        const std::size_t iteration = ++result.iterations;
        solveMove(density, dx, dy);
        const double movement = moveCells(dx, dy);
        const double ratio = targetMovement / std::max(movement, 1e-12);
        const double kappa = 2.0 * ratio * ratio / (ratio * ratio + 1.0);
        for (double &w : moveWeight) {
            w *= kappa;
        }
        weightScale *= kappa;
        if (opts.reportEvery > 0 && iteration % opts.reportEvery == 0) {
            result.progress.push_back(Progress{.iteration = iteration,
                                               .hpwl = getHpwl(),
                                               .overlap = density.overlap,
                                               .movement = movement,
                                               .weightScale = weightScale});
        }
        if (opts.traceEvery > 0 && iteration % opts.traceEvery == 0) {
            writeFrame(std::format("Kraftwerk2 iteration {}", iteration), iteration,
                       density.overlap);
        }
    }
    return result;
}

void Kraftwerk2Placer::report(const Spreading &spreading, double seconds) const {
    ktReportTable table("Kraftwerk2 convergence");
    table.setHeaders({"iteration", "HPWL", "overlap", "movement", "move weight x"});
    for (const Progress &row : spreading.progress) {
        table.addRow({std::format("{}", row.iteration), std::format("{:.6e}", row.hpwl),
                      std::format("{:.3f}", row.overlap), std::format("{:.3g}", row.movement),
                      std::format("{:.3g}", row.weightScale)});
    }
    table.emit();

    ktReportTable summary("Global placement (Kraftwerk2)");
    summary.setHeaders({"metric", "value"});
    summary.addRow({"iterations", std::format("{}", spreading.iterations)});
    summary.addRow({"stopped because", spreading.converged
                                           ? std::format("overlap below {}", opts.targetOverlap)
                                           : "iteration limit"});
    summary.addRow({"final overlap", std::format("{:.3f}", spreading.overlap)});
    summary.addRow({"potential grid", std::format("{0}x{0}", potential->getBins())});
    summary.addRow({"target movement", std::format("{:.3g}", targetMovement)});
    summary.addRow({"HPWL after initial placement", std::format("{:.6e}", hpwlInitial)});
    summary.addRow({"HPWL final", std::format("{:.6e}", getHpwl())});
    summary.addRow({"seconds", std::format("{:.3f}", seconds)});
    summary.emit();
    if (!spreading.converged) {
        ktlog.warning("Kraftwerk2 stopped at the iteration limit with overlap {:.3f}",
                      spreading.overlap);
    }
}

void Kraftwerk2Placer::place(const Kraftwerk2Options &options) {
    const ScopedTimer timer("kraftwerk2");
    opts = options;
    if (d.cells.size() == 0 || !(d.die.getWidth() > 0.0) || !(d.die.getHeight() > 0.0)) {
        return;
    }
    measureCells();
    indexPins();
    placeInitially();
    hpwlInitial = getHpwl();
    writeFrame("Initial placement", 0, 1.0);

    buildGrids();
    setModuleDensities();
    const Spreading spreading = spread();
    writeFrame("Global placement - Kraftwerk2", spreading.iterations, spreading.overlap);
    report(spreading, timer.getElapsedSeconds());
}

Solution runKraftwerk2(const ktDM &db, const Kraftwerk2Options &options,
                       const ProgressHooks &hooks) {
    Design design = copyDesign(db);
    if (db.hasFences()) {
        ktlog.warning("Kraftwerk2 does not model fence regions; legalization enforces them");
    }
    design.onFrame = hooks.onFrame;
    Kraftwerk2Placer placer(design);
    placer.place(options);
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::kraftwerk2
