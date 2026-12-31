// @file kt_dm.cc// Implementation of ktDM using PIMPL pattern with kt_graph


#include "datamodel/kt_dm.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_hpwl.h"
#include "datamodel/kt_placementCheck.h"
#include "datamodel/kt_solution.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <iterator>
#include <limits>
#include <utility>

// oneTBB - parallel stats
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_reduce.h>

namespace ktplace {

// ktDM implementation

std::size_t ktDM::addCell(const std::string &name, double width, double height, bool isTerminal) {
    const std::size_t id = graph.addCell(name);
    Vertex &v = graph.getCell(id);
    v.width = width;
    v.height = height;
    v.isTerminal = isTerminal;
    return id;
}

void ktDM::markIoPin(const std::string &name) {
    graph.getCell(graph.getCellId(name)).isIoPin = true;
}

bool ktDM::hasCell(const std::string &name) const {
    return graph.hasCell(name);
}

std::size_t ktDM::getCellId(const std::string &name) const {
    return graph.getCellId(name);
}

std::size_t ktDM::getNumCells() const {
    return graph.getNumCells();
}

std::size_t ktDM::getNumTerminals() const {
    const Graph &g = graph;
    return tbb::parallel_reduce(
        tbb::blocked_range<std::size_t>(0, g.getNumCells()), std::size_t(0),
        [&](const tbb::blocked_range<std::size_t> &r, std::size_t acc) {
            for (std::size_t i = r.begin(); i < r.end(); ++i) {
                if (g.getCell(i).isTerminal) {
                    ++acc;
                }
            }
            return acc;
        },
        [](std::size_t a, std::size_t b) {
            return a + b;
        });
}

std::size_t ktDM::addNet(const std::string &name, double weight) {
    return graph.addNet(name, weight);
}

bool ktDM::hasNet(const std::string &name) const {
    return graph.hasNet(name);
}

std::size_t ktDM::getNetId(const std::string &name) const {
    return graph.getNetId(name);
}

std::size_t ktDM::getNumNets() const {
    return graph.getNumNets();
}

std::size_t ktDM::addPin(const std::string &cellName, const std::string &netName,
                         const Point &offset, bool isInput) {
    const std::size_t cellId = getCellId(cellName);
    const std::size_t netId = getNetId(netName);
    return graph.addPin(cellId, netId, isInput ? PinRole::Receiver : PinRole::Driver, offset);
}

std::size_t ktDM::getNumPins() const {
    return graph.getNumPins();
}

void ktDM::setCellPosition(std::size_t cellId, const Point &position) {
    graph.getCell(cellId).position = position;
}

void ktDM::setCellPosition(const std::string &cellName, const Point &position) {
    setCellPosition(getCellId(cellName), position);
}

Point ktDM::getCellPosition(std::size_t cellId) const {
    return graph.getCell(cellId).position;
}

Point ktDM::getCellPosition(const std::string &cellName) const {
    return getCellPosition(getCellId(cellName));
}

void ktDM::setCellFixed(std::size_t cellId, bool fixed) {
    graph.getCell(cellId).isFixed = fixed;
}

void ktDM::setCellFixed(const std::string &cellName, bool fixed) {
    setCellFixed(getCellId(cellName), fixed);
}

std::size_t ktDM::addRow(double coordinate, double height, double sitewidth, double sitespacing) {
    return dieInfo.addRow(coordinate, height, sitewidth, sitespacing);
}

std::size_t ktDM::addSubrow(std::size_t rowId, double originX, double numSites) {
    return dieInfo.addSubrow(rowId, originX, numSites);
}

void ktDM::clear() {
    graph.clear();
    dieInfo.clear();
}

std::pair<std::size_t, std::size_t> ktDM::getStats() const {
    return {getNumCells(), getNumNets()};
}

std::size_t ktDM::getNumRows() const {
    return dieInfo.getNumRows();
}

const std::vector<RowInfo> &ktDM::getRows() const {
    return dieInfo.getRows();
}

void ktDM::setDieArea(const BBox &box) {
    dieInfo.setDieArea(box);
}

const constraintMgr &ktDM::getConstraints() const {
    return fences;
}

BBox ktDM::getPlacementDieBox() const {
    return ktplace::getPlacementDieBox(dieInfo, graph);
}

void ktDM::setConstraints(constraintMgr regions) {
    fences = std::move(regions);
}

bool ktDM::hasFences() const {
    return !fences.getRegions().empty();
}

ktDM::Utilisation ktDM::measureUtilisation() const {
    Utilisation u;
    const Graph &g = getGraph();
    const std::size_t nv = g.getNumCells();
    for (std::size_t v = 0; v < nv; ++v) {
        const Vertex &vert = g.getCell(v);
        const double a = vert.width * vert.height;
        // A terminal is fixed area, not absent area. In the ISPD 2005 Bookshelf
        // suites the macros *are* the terminals, so skipping them reports adaptec1
        // as having no macros at all and understates the demand on the rows.
        if (vert.isFixed || vert.isTerminal) {
            u.fixedArea += a;
        } else {
            u.cellArea += a;
            ++u.cells;
        }
    }
    for (const RowInfo &r : getRows()) {
        if (!(r.getPitch() > 0.0) || !(r.height > 0.0)) {
            continue;
        }
        u.rowHeight = std::max(u.rowHeight, r.height);
        for (const SubrowInfo &si : r.subrows) {
            if (si.getXhi(r.getPitch()) > si.getXlo()) {
                u.rowArea += (si.getXhi(r.getPitch()) - si.getXlo()) * r.height;
            }
        }
    }
    // Cells that cannot fit a single row: the other way a design can be
    // unplaceable at any density.
    if (u.rowHeight > 0.0) {
        for (std::size_t v = 0; v < nv; ++v) {
            const Vertex &vert = g.getCell(v);
            if (!vert.isFixed && !vert.isTerminal && vert.height > u.rowHeight * 1.5) {
                ++u.multiRow;
            }
        }
    }
    return u;
}

void ktDM::reportUtilisation() const {
    const Utilisation u = measureUtilisation();
    // Movable demand against the rows, which decides whether the design fits. The
    // fixed cells already occupy the rows rather than compete for them, so
    // charging their area here double-counts it (on adaptec1, 58% reads as 89%).
    const double util = u.rowArea > 0.0 ? 100.0 * u.cellArea / u.rowArea : 0.0;
    const double withFixed = u.rowArea > 0.0 ? 100.0 * (u.cellArea + u.fixedArea) / u.rowArea : 0.0;
    ktReportTable t("Design utilisation (before placement)");
    t.setHeaders({"measure", "value"});
    t.addRow({"movable cell area", std::format("{:.6e}", u.cellArea)});
    t.addRow({"fixed cell area", std::format("{:.6e}", u.fixedArea)});
    t.addRow({"row (placeable) area", std::format("{:.6e}", u.rowArea)});
    t.addRow({"utilisation (movable / rows)", std::format("{:.2}%", util)});
    t.addRow({"utilisation (incl. fixed cells)", std::format("{:.2}%", withFixed)});
    t.addRow({"movable cells", std::format("{}", u.cells)});
    if (u.rowHeight > 0.0) {
        t.addRow({"row height", std::format("{:.3}", u.rowHeight)});
        t.addRow({"cells taller than one row", std::format("{}", u.multiRow)});
    }
    t.emit();
    if (u.rowArea > 0.0 && util > 100.0) {
        ktlog.warning(
            "the design needs {:.6e} of movable cell area but only {:.6e} of row is placeable, "
            "so it is {:.1f}% full. No legal placement exists for this input: the cells do not "
            "fit, however the placer is retried.",
            u.cellArea, u.rowArea, util);
    }
    // Multi-row cells are not flagged here. This used to warn that no
    // multi-height legalizer existed and that the result would not be legal --
    // printed moments before the multi-row legalizer ran and legalized the design
    // perfectly well, so it described a limitation that had already been removed.
    // The row of the report carries the count, and legalization announces itself
    // when it picks the path.
}


void ktDM::report() const {
    const auto [numCells, numNets] = getStats();
    // What placement did the design ship with? Worth logging: if it is missing or
    // degenerate every placer silently falls back to its own seed, which looks
    // like a placer bug and is not one.
    std::size_t moved = 0;
    BBox box = BBox::getEmpty();
    const Graph &g = getGraph();
    for (std::size_t v = 0; v < g.getNumCells(); ++v) {
        const Vertex &vert = g.getCell(v);
        box.extend(vert.position);
        moved += (vert.position.x != 0.0 || vert.position.y != 0.0) ? 1 : 0;
    }
    ktlog.echo(
        "Loaded placement: {}/{} cells carry a position, bbox x[{:.1f},{:.1f}] y[{:.1f},{:.1f}]",
        moved, g.getNumCells(), box.lowerLeft.x, box.upperRight.x, box.lowerLeft.y,
        box.upperRight.y);
    ktlog.echo("Loaded: {} cells ({} terminals), {} nets, {} pins, {} rows", numCells,
               getNumTerminals(), numNets, getNumPins(), getNumRows());
}

std::vector<ktDM::Defect> ktDM::getDefects() const {
    const BBox die = getPlacementDieBox();
    const FenceDefects fence = getFenceDefects(graph, fences);
    std::vector<Defect> defects{
        {.what = "cells outside the die", .count = getCellsOutside(graph, die)},
        {.what = "overlapping cell pairs", .count = getOverlappingPairs(graph, die)},
        {.what = "cells outside their fence", .count = fence.outsideOwn},
        {.what = "non-member cells inside a fence", .count = fence.insideForeign},
    };
    std::erase_if(defects, [](const Defect &defect) {
        return defect.count == 0;
    });
    return defects;
}

void ktDM::setSolution(const Solution &solution) {
    const std::size_t n = std::min(solution.positions.size(), graph.getNumCells());
    for (std::size_t v = 0; v < n; ++v) {
        graph.getCell(v).position = solution.positions[v];
    }
}

double ktDM::getHpwl() const {
    // The one HPWL, in kt_solution.cc. This used to be a second implementation of
    // the same arithmetic, alongside the ones in SimplePlacer and FastDP; it is
    // now the same call they all make, over the positions as committed.
    return getNetHpwl(
        graph.getNumNets(),
        [this](std::size_t n) -> const std::vector<std::size_t> & {
            return graph.getNetPins(n);
        },
        [this](std::size_t pinId) {
            const Pin &pin = graph.getPin(pinId);
            const Vertex &cell = graph.getCell(pin.cellId);
            return Point(cell.position.x + pin.offset.x, cell.position.y + pin.offset.y);
        });
}

double ktDM::getMacroHeight() const {
    double minHeight = std::numeric_limits<double>::max();
    for (const RowInfo &ri : getRows()) {
        if (ri.height > 0.0 && !ri.subrows.empty()) {
            minHeight = std::min(minHeight, ri.height);
        }
    }
    return minHeight == std::numeric_limits<double>::max() ? minHeight : 1.5 * minHeight;
}

std::vector<std::vector<RowPiece>> ktDM::getFencedSubrows() const {
    std::vector<FenceRect> rects;
    const constraintMgr &mgr = getConstraints();
    for (int id = 0; id < static_cast<int>(mgr.getNumRegions()); ++id) {
        for (const BBox &rc : mgr.getRegion(id)->rects) {
            rects.push_back(FenceRect{.box = rc, .region = id});
        }
    }
    std::vector<std::vector<RowPiece>> out;
    out.reserve(getRows().size());
    for (const RowInfo &row : getRows()) {
        const double grid = row.getPitch() > 0.0 ? row.getPitch() : 1.0;
        std::vector<RowPiece> &pieces = out.emplace_back();
        for (const SubrowInfo &s : row.subrows) {
            const Interval x(s.getXlo(), s.getXhi(row.getPitch()));
            if (!(x.end > x.start)) {
                continue;
            }
            const Interval band(row.coordinate, row.coordinate + row.height);
            std::ranges::copy(splitRowByFences(x, band, grid, rects), std::back_inserter(pieces));
        }
    }
    return out;
}

std::size_t ktDM::getMultiRowCells() const {
    const double tall = getMacroHeight();
    const Graph &g = getGraph();
    std::size_t n = 0;
    for (std::size_t v = 0; v < g.getNumCells(); ++v) {
        const Vertex &vert = g.getCell(v);
        if (!vert.isFixed && !vert.isTerminal && vert.height > tall) {
            ++n;
        }
    }
    return n;
}

void ktDM::checkPlacement() const {
    // Timed on its own: it reads the whole placement, changes nothing, and is
    // the phase that goes quadratic if the spatial index degrades.
    const ScopedTimer checkTimer("place-check");
    const std::vector<Defect> defects = getDefects();
    ktReportTable check("Placement check (independent)");
    check.setHeaders({"check", "result"});
    if (defects.empty()) {
        check.addRow({"overlapping cell pairs", "0"});
        check.addRow({"cells outside the die", "0"});
        check.addRow({"cells outside their fence", hasFences() ? "0" : "n/a"});
        check.addRow({"non-member cells inside a fence", hasFences() ? "0" : "n/a"});
        check.addRow({"verdict", "PASS"});
    } else {
        for (const Defect &d : defects) {
            check.addRow({d.what, std::format("{}", d.count)});
        }
        check.addRow({"verdict", "FAIL"});
    }
    check.emit();
    if (!defects.empty()) {
        ktlog.warning("the placement that will be written is not legal; see the check above");
    }
}

std::uint32_t ktDM::getChecksum() const {
    std::uint32_t h = 2166136261U;
    const auto mix = [&h](const auto &value) {
        unsigned char bytes[sizeof(value)];
        std::memcpy(bytes, &value, sizeof(value));
        for (const unsigned char b : bytes) {
            h = (h ^ b) * 16777619U;
        }
    };
    const Graph &g = getGraph();
    mix(g.getNumCells());
    for (std::size_t v = 0; v < g.getNumCells(); ++v) {
        const Vertex &cell = g.getCell(v);
        mix(cell.position.x);
        mix(cell.position.y);
        mix(cell.width);
        mix(cell.height);
        mix(static_cast<std::uint8_t>(cell.isFixed));
    }
    mix(g.getNumNets());
    for (const Pin &pin : g.getPins()) {
        mix(pin.cellId);
        mix(pin.netId);
        mix(pin.offset.x);
        mix(pin.offset.y);
    }
    return h;
}

void ktDM::reportStatistics() const {
    const Graph &g = getGraph();
    const double rowHeight = getRows().empty() ? 0.0 : getRows().front().height;
    std::size_t movable = 0, fixed = 0, macros = 0;
    double movableWidth = 0.0, macroArea = 0.0;
    for (std::size_t v = 0; v < g.getNumCells(); ++v) {
        const Vertex &cell = g.getCell(v);
        if (cell.isFixed || cell.isTerminal) {
            if (cell.height > rowHeight) {
                ++macros;
                macroArea += cell.width * cell.height;
            }
            ++fixed;
            continue;
        }
        ++movable;
        movableWidth += cell.width;
    }

    constexpr std::array<std::size_t, 5> degreeTop{1, 2, 3, 10, 100};
    std::array<std::size_t, degreeTop.size() + 1> byDegree{};
    std::size_t maxDegree = 0;
    for (std::size_t n = 0; n < g.getNumNets(); ++n) {
        const std::size_t d = g.getNetPins(n).size();
        maxDegree = std::max(maxDegree, d);
        std::size_t bucket = 0;
        while (bucket < degreeTop.size() && d > degreeTop[bucket]) {
            ++bucket;
        }
        ++byDegree[bucket];
    }

    std::size_t sites = 0;
    double siteWidth = 0.0;
    for (const RowInfo &row : getRows()) {
        siteWidth = std::max(siteWidth, row.getPitch());
        for (const SubrowInfo &sub : row.subrows) {
            sites += static_cast<std::size_t>(sub.numSites);
        }
    }
    const BBox box = getPlacementDieBox();
    const double nets = static_cast<double>(std::max<std::size_t>(g.getNumNets(), 1));

    ktReportTable t("Design statistics");
    t.setHeaders({"measure", "value"});
    t.addRow({"placement area", std::format("({:.0f}, {:.0f}) - ({:.0f}, {:.0f})", box.lowerLeft.x,
                                            box.lowerLeft.y, box.upperRight.x, box.upperRight.y)});
    t.addRow({"rows / sites", std::format("{} / {}", getNumRows(), sites)});
    t.addRow({"site width", std::format("{:.3}", siteWidth)});
    t.addRow(
        {"cells (movable / fixed)", std::format("{} ({} / {})", g.getNumCells(), movable, fixed)});
    t.addRow({"fixed cells taller than a row (macros)", std::format("{}", macros)});
    t.addRow({"macro area", std::format("{:.6e}", macroArea)});
    t.addRow(
        {"mean movable width",
         std::format("{:.2f}", movable > 0 ? movableWidth / static_cast<double>(movable) : 0.0)});
    t.addRow({"movable cells taller than a row", std::format("{}", getMultiRowCells())});
    t.addRow({"nets / pins", std::format("{} / {}", g.getNumNets(), g.getNumPins())});
    t.addRow({"pins per net (mean / max)",
              std::format("{:.2f} / {}", static_cast<double>(g.getNumPins()) / nets, maxDegree)});
    t.addRow({"nets with 1 / 2 / 3 pins",
              std::format("{} / {} / {}", byDegree[0], byDegree[1], byDegree[2])});
    t.addRow({"nets with 4-10 / 11-100 / >100 pins",
              std::format("{} / {} / {}", byDegree[3], byDegree[4], byDegree[5])});
    t.addRow({"fence regions", std::format("{}", getConstraints().getNumRegions())});
    t.emit();
}

}  // namespace ktplace
