#include "globalPlacer/simpl/simpl_dm.h"

#include "datamodel/kt_dm.h"
#include "globalPlacer/simpl/simpl_placer.h"
#include "util/kt_log.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>

namespace ktplace::simpl {
namespace {

void collectCells(const Graph &graph, Design &design) {
    Netlist &netlist = design.netlist;
    const std::size_t numCells = graph.getNumCells();
    netlist.varOfVertex.assign(numCells, noVar);
    netlist.fixedX.assign(numCells, 0.0);
    netlist.fixedY.assign(numCells, 0.0);
    for (std::size_t v = 0; v < numCells; ++v) {
        const Vertex &cell = graph.getCell(v);
        netlist.fixedX[v] = cell.position.x;
        netlist.fixedY[v] = cell.position.y;
        if (cell.isFixed || cell.isTerminal) {
            if (cell.width > 0.0 && cell.height > 0.0) {
                design.obstacles.push_back(
                    BBox::of(cell.position.x, cell.position.y, cell.width, cell.height));
            }
            ++design.numFixed;
            continue;
        }
        netlist.varOfVertex[v] = static_cast<std::uint32_t>(netlist.numMovable++);
        netlist.movVertex.push_back(static_cast<std::uint32_t>(v));
        design.width.push_back(cell.width);
        design.height.push_back(cell.height);
        design.area.push_back(cell.width * cell.height);
        design.region.push_back(cell.regionId);
        design.x.push_back(cell.position.x);
        design.y.push_back(cell.position.y);
    }
}

void collectNets(const Graph &graph, Netlist &netlist) {
    std::vector<NetPin> net;
    for (std::size_t n = 0; n < graph.getNumNets(); ++n) {
        net.clear();
        for (const std::size_t id : graph.getNetPins(n)) {
            const Pin &pin = graph.getPin(id);
            net.push_back({.cell = static_cast<std::uint32_t>(pin.cellId), .offset = pin.offset});
        }
        std::ranges::stable_sort(net, {}, &NetPin::cell);
        const auto repeated = std::ranges::unique(net, {}, &NetPin::cell);
        net.erase(repeated.begin(), repeated.end());
        netlist.nets.add(net);
        netlist.netWeight.push_back(graph.getNet(n).weight);
    }

    netlist.pinStart.assign(netlist.numMovable + 1, 0);
    for (std::size_t n = 0; n < netlist.nets.size(); ++n) {
        for (const NetPin &pin : netlist.nets[n]) {
            if (netlist.varOfVertex[pin.cell] != noVar) {
                ++netlist.pinStart[netlist.varOfVertex[pin.cell] + 1];
            }
        }
    }
    std::partial_sum(netlist.pinStart.begin(), netlist.pinStart.end(), netlist.pinStart.begin());
    netlist.pinsOfCell.resize(netlist.pinStart.back());
    std::vector<std::size_t> cursor(netlist.pinStart.begin(), netlist.pinStart.end() - 1);
    for (std::uint32_t n = 0; n < netlist.nets.size(); ++n) {
        for (std::uint32_t q = 0; q < netlist.nets[n].size(); ++q) {
            const std::uint32_t v = netlist.varOfVertex[netlist.nets[n][q].cell];
            if (v != noVar) {
                netlist.pinsOfCell[cursor[v]++] = {.net = n, .pin = q};
            }
        }
    }
}

std::vector<workingcopy::Row> copyRows(const std::vector<RowInfo> &rows) {
    std::vector<workingcopy::Row> out;
    out.reserve(rows.size());
    for (const RowInfo &source : rows) {
        workingcopy::Row &row = out.emplace_back(workingcopy::Row{.coordinate = source.coordinate,
                                                                  .height = source.height,
                                                                  .sitePitch = source.getPitch(),
                                                                  .subrows = {}});
        for (const SubrowInfo &subrow : source.subrows) {
            row.subrows.push_back(
                {.x = Interval(subrow.getXlo(), subrow.getXhi(source.getPitch()))});
        }
    }
    return out;
}

Fences copyFences(const constraintMgr &constraints) {
    Fences out;
    for (int id = 0; id < static_cast<int>(constraints.getNumRegions()); ++id) {
        const ktplace::Region *source = constraints.getRegion(id);
        if (source == nullptr) {
            continue;
        }
        out.addRegion(
            Region{.name = source->name, .rects = source->rects, .bounds = source->bounds});
    }
    return out;
}

}  // namespace

bool Fences::clampToRegion(int id, Point &p) const {
    if (id < 0 || static_cast<std::size_t>(id) >= regions.size()) {
        return false;
    }
    const Region &r = regions[static_cast<std::size_t>(id)];
    if (r.contains(p)) {
        return false;
    }
    const BBox *best = nullptr;
    double bestDist = std::numeric_limits<double>::max();
    for (const BBox &cand : r.rects) {
        const double dx = cand.getX().getClamped(p.x) - p.x;
        const double dy = cand.getY().getClamped(p.y) - p.y;
        const double dist = dx * dx + dy * dy;
        if (dist < bestDist) {
            bestDist = dist;
            best = &cand;
        }
    }
    if (best == nullptr) {
        return false;
    }
    p = Point(best->getX().getClamped(p.x), best->getY().getClamped(p.y));
    return true;
}

namespace {

bool isInsideAnyRegion(const std::vector<Region> &regions, const Point &p) {
    for (const Region &r : regions) {
        if (r.contains(p)) {
            return true;
        }
    }
    return false;
}

double getEscapeEpsilon(const std::vector<Region> &regions) {
    double scale = 0.0;
    for (const Region &r : regions) {
        scale = std::max(scale, std::max(r.bounds.getWidth(), r.bounds.getHeight()));
    }
    return std::max(scale, 1.0) * 1e-6;
}

}  // namespace

bool Fences::pushOutOfRegions(Point &p, const BBox &die) const {
    const std::size_t maxPasses = 4 * (regions.size() + 1) + 8;
    for (std::size_t pass = 0; pass < maxPasses; ++pass) {
        const BBox *host = nullptr;
        double hostArea = std::numeric_limits<double>::max();
        for (const Region &r : regions) {
            for (const BBox &cand : r.rects) {
                const double area = cand.getArea();
                if (cand.contains(p) && area < hostArea) {
                    hostArea = area;
                    host = &cand;
                }
            }
        }
        if (host == nullptr) {
            return pass > 0;
        }

        const double eps = getEscapeEpsilon(regions);
        const Point exits[4] = {
            Point(host->lowerLeft.x - eps, p.y), Point(host->upperRight.x + eps, p.y),
            Point(p.x, host->lowerLeft.y - eps), Point(p.x, host->upperRight.y + eps)};
        const double dists[4] = {p.x - host->lowerLeft.x, host->upperRight.x - p.x,
                                 p.y - host->lowerLeft.y, host->upperRight.y - p.y};

        int best = -1;
        double bestDist = std::numeric_limits<double>::max();
        bool bestLegal = false;
        for (int k = 0; k < 4; ++k) {
            const bool legal = die.contains(exits[k]) && !isInsideAnyRegion(regions, exits[k]);
            if (legal && (!bestLegal || dists[k] < bestDist)) {
                best = k;
                bestDist = dists[k];
                bestLegal = true;
            }
        }
        if (best < 0) {
            best = static_cast<int>(std::min_element(dists, dists + 4) - dists);
        }
        p = exits[best];
    }
    return true;
}

std::size_t Fences::countViolations(const std::vector<Point> &positions,
                                    const std::vector<int> &regionIds) const {
    std::size_t bad = 0;
    const std::size_t n = std::min(regionIds.size(), positions.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int id = regionIds[i];
        if (id < 0 || static_cast<std::size_t>(id) >= regions.size()) {
            continue;
        }
        if (!regions[static_cast<std::size_t>(id)].contains(positions[i])) {
            ++bad;
        }
    }
    return bad;
}

std::vector<Point> Design::getPositions() const {
    std::vector<Point> positions;
    positions.reserve(netlist.fixedX.size());
    for (std::size_t v = 0; v < netlist.fixedX.size(); ++v) {
        positions.emplace_back(netlist.fixedX[v], netlist.fixedY[v]);
    }
    for (std::size_t i = 0; i < netlist.numMovable; ++i) {
        positions[netlist.movVertex[i]] = Point(x[i], y[i]);
    }
    return positions;
}

Solution runSimpl(const ktDM &db, const SimplOptions &options, const ProgressHooks &hooks) {
    Design design;
    collectCells(db.getGraph(), design);
    collectNets(db.getGraph(), design.netlist);
    design.rows = copyRows(db.getRows());
    design.fences = copyFences(db.getConstraints());
    design.die = db.getPlacementDieBox();
    workingcopy::reportStart(db, design.netlist.numMovable, options);
    if (!options.fences) {
        ktlog.echo("SimPL: fence enforcement disabled by 'add_option simpl fences 0'");
    }
    design.onBounds = hooks.onBounds;
    design.onFrame = hooks.onFrame;
    simplPlacer placer(design);
    placer.place(options);
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::simpl
