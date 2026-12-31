#include "datamodel/kt_dm.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_hpwl.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_reduce.h>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

class OverlapGrid {
public:
    OverlapGrid(const Graph &cellGraph, const BBox &die)
        : graph(cellGraph),
          origin(die.lowerLeft),
          binsPerAxis(std::clamp<std::size_t>(
              static_cast<std::size_t>(std::sqrt(static_cast<double>(cellGraph.getNumCells()))), 1,
              1024)),
          binWidth(std::max(die.getWidth(), 1.0) / static_cast<double>(binsPerAxis)),
          binHeight(std::max(die.getHeight(), 1.0) / static_cast<double>(binsPerAxis)) {
        firstOfBin.assign(binsPerAxis * binsPerAxis + 1, 0);
        forEachEntry([this](std::size_t bin, std::size_t) {
            ++firstOfBin[bin + 1];
        });
        std::partial_sum(firstOfBin.begin(), firstOfBin.end(), firstOfBin.begin());
        cellsOfBin.resize(firstOfBin.back());
        std::vector<std::size_t> cursor(firstOfBin.begin(), firstOfBin.end() - 1);
        forEachEntry([&](std::size_t bin, std::size_t cell) {
            cellsOfBin[cursor[bin]++] = cell;
        });
    }

    [[nodiscard]] std::size_t getPairs() const {
        return tbb::parallel_reduce(
            tbb::blocked_range<std::size_t>(0, binsPerAxis * binsPerAxis, 256), std::size_t{0},
            [this](const tbb::blocked_range<std::size_t> &bins, std::size_t pairs) {
                for (std::size_t bin = bins.begin(); bin < bins.end(); ++bin) {
                    pairs += getPairsIn(bin);
                }
                return pairs;
            },
            std::plus<>{});
    }

private:
    static constexpr double tolerance = 1e-9;

    const Graph &graph;
    Point origin;
    std::size_t binsPerAxis;
    double binWidth;
    double binHeight;
    std::vector<std::size_t> firstOfBin;
    std::vector<std::size_t> cellsOfBin;

    [[nodiscard]] std::size_t getClamped(double bin) const {
        return static_cast<std::size_t>(std::clamp(bin, 0.0, static_cast<double>(binsPerAxis - 1)));
    }
    [[nodiscard]] std::size_t getColumn(double x) const {
        return getClamped(std::floor((x - origin.x) / binWidth));
    }
    [[nodiscard]] std::size_t getRow(double y) const {
        return getClamped(std::floor((y - origin.y) / binHeight));
    }

    template <typename Visit>
    void forEachEntry(Visit visit) const {
        for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
            const BBox box = graph.getCell(v).getBox();
            if (graph.getCell(v).isIoPin || box.getArea() == 0.0) {
                continue;
            }
            for (std::size_t row = getRow(box.lowerLeft.y); row <= getRow(box.upperRight.y);
                 ++row) {
                for (std::size_t column = getColumn(box.lowerLeft.x);
                     column <= getColumn(box.upperRight.x); ++column) {
                    visit(row * binsPerAxis + column, v);
                }
            }
        }
    }

    [[nodiscard]] bool isOverlapOwnedBy(std::size_t bin, const Vertex &a, const Vertex &b) const {
        if (a.isFixed && b.isFixed) {
            return false;
        }
        const BBox boxA = a.getBox();
        const BBox boxB = b.getBox();
        const bool overlaps = boxA.lowerLeft.x < boxB.upperRight.x - tolerance &&
                              boxB.lowerLeft.x < boxA.upperRight.x - tolerance &&
                              boxA.lowerLeft.y < boxB.upperRight.y - tolerance &&
                              boxB.lowerLeft.y < boxA.upperRight.y - tolerance;
        return overlaps &&
               bin == getRow(std::max(boxA.lowerLeft.y, boxB.lowerLeft.y)) * binsPerAxis +
                          getColumn(std::max(boxA.lowerLeft.x, boxB.lowerLeft.x));
    }

    [[nodiscard]] std::size_t getPairsIn(std::size_t bin) const {
        std::size_t pairs = 0;
        for (std::size_t i = firstOfBin[bin]; i < firstOfBin[bin + 1]; ++i) {
            const Vertex &cell = graph.getCell(cellsOfBin[i]);
            for (std::size_t j = i + 1; j < firstOfBin[bin + 1]; ++j) {
                pairs += isOverlapOwnedBy(bin, cell, graph.getCell(cellsOfBin[j])) ? 1 : 0;
            }
        }
        return pairs;
    }
};

std::size_t getCellsOutside(const Graph &graph, const BBox &die) {
    constexpr double tolerance = 1e-6;
    std::size_t outside = 0;
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const BBox box = graph.getCell(v).getBox();
        const bool inside = box.lowerLeft.x >= die.lowerLeft.x - tolerance &&
                            box.lowerLeft.y >= die.lowerLeft.y - tolerance &&
                            box.upperRight.x <= die.upperRight.x + tolerance &&
                            box.upperRight.y <= die.upperRight.y + tolerance;
        outside += inside ? 0 : 1;
    }
    return outside;
}

struct FenceDefects {
    std::size_t outsideOwn = 0;
    std::size_t insideForeign = 0;
};

FenceDefects getFenceDefects(const Graph &graph, const ConstraintMgr &fences) {
    FenceDefects defects;
    if (fences.getNumRegions() == 0) {
        return defects;
    }
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        const BBox box = cell.getBox();
        if (cell.regionId != noRegion) {
            defects.outsideOwn += fences.containsBox(cell.regionId, box) ? 0 : 1;
        } else if (cell.isMovable()) {
            defects.insideForeign += fences.overlapsAnyRegion(box) ? 1 : 0;
        }
    }
    return defects;
}

std::vector<Row> getMergedRows(std::vector<Row> sortedRows) {
    std::vector<Row> merged;
    for (Row &row : sortedRows) {
        if (merged.empty() || merged.back().coordinate != row.coordinate) {
            merged.push_back(std::move(row));
            continue;
        }
        std::vector<Subrow> &subrows = merged.back().subrows;
        std::ranges::move(row.subrows, std::back_inserter(subrows));
        std::ranges::stable_sort(subrows, {}, [](const Subrow &subrow) {
            return subrow.x.start;
        });
    }
    return merged;
}

struct RowDefects {
    std::size_t offRow = 0;
    std::size_t offSite = 0;
};

bool isInsideRows(std::span<const Row> rows, const Interval &x) {
    constexpr double tolerance = 1e-6;
    return std::ranges::all_of(rows, [&](const Row &row) {
        return std::ranges::any_of(row.subrows, [&](const Subrow &subrow) {
            return x.start >= subrow.x.start - tolerance && x.end <= subrow.x.end + tolerance;
        });
    });
}

RowDefects getRowDefects(const ktDM &db) {
    constexpr double tolerance = 1e-6;
    const std::vector<Row> rows = db.getFencedRows();
    const double rowHeight = db.getRowHeight();
    RowDefects defects;
    for (const std::size_t c : db.getMovableCells()) {
        const BBox box = db.getGraph().getCell(c).getBox();
        const std::size_t span = getRowSpan(box.getHeight(), rowHeight);
        const auto bottom =
            std::ranges::lower_bound(rows, box.lowerLeft.y - tolerance, {}, &Row::coordinate);
        const auto first = static_cast<std::size_t>(bottom - rows.begin());
        if (first == rows.size() || bottom->coordinate > box.lowerLeft.y + tolerance ||
            !isStacked(rows, first, span) ||
            !isInsideRows(std::span(rows).subspan(first, span), box.getX())) {
            ++defects.offRow;
            continue;
        }
        const double x = box.lowerLeft.x;
        defects.offSite +=
            std::abs(bottom->sites.getNearestSite(x) - x) > tolerance * std::max(1.0, std::abs(x))
                ? 1
                : 0;
    }
    return defects;
}

constexpr double degenerateFraction = 1e-3;
constexpr double hotFactor = 2.0;

RoutingDemand getEmptyGrid(const BBox &die, std::size_t binsAcross) {
    RoutingDemand map;
    const double spanX = std::max(die.getWidth(), 1e-9);
    const double spanY = std::max(die.getHeight(), 1e-9);
    const double bin =
        std::max(spanX, spanY) / static_cast<double>(std::max<std::size_t>(binsAcross, 1));
    map.nx = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(spanX / bin)));
    map.ny = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(spanY / bin)));
    map.origin = die.lowerLeft;
    map.binW = bin;
    map.binH = bin;
    map.demand.assign(map.nx * map.ny, 0.0F);
    return map;
}

Interval getWidened(const Interval &span, double minLength) {
    if (span.getLength() >= minLength) {
        return span;
    }
    const double center = (span.start + span.end) / 2.0;
    return Interval(center - minLength / 2.0, center + minLength / 2.0);
}

std::size_t getBinAt(double v, double origin, double size, std::size_t count) {
    const auto i = static_cast<long>(std::floor((v - origin) / size));
    return static_cast<std::size_t>(std::clamp<long>(i, 0, static_cast<long>(count) - 1));
}

void addNetDemand(RoutingDemand &map, const BBox &pinBox) {
    const Interval x = getWidened(pinBox.getX(), degenerateFraction * map.binW);
    const Interval y = getWidened(pinBox.getY(), degenerateFraction * map.binH);
    const double density = 1.0 / (x.getLength() * y.getLength());
    const std::size_t lastX = getBinAt(x.end, map.origin.x, map.binW, map.nx);
    const std::size_t lastY = getBinAt(y.end, map.origin.y, map.binH, map.ny);
    for (std::size_t iy = getBinAt(y.start, map.origin.y, map.binH, map.ny); iy <= lastY; ++iy) {
        const double binY = map.origin.y + static_cast<double>(iy) * map.binH;
        const double overlapY = std::min(y.end, binY + map.binH) - std::max(y.start, binY);
        if (overlapY <= 0.0) {
            continue;
        }
        for (std::size_t ix = getBinAt(x.start, map.origin.x, map.binW, map.nx); ix <= lastX;
             ++ix) {
            const double binX = map.origin.x + static_cast<double>(ix) * map.binW;
            const double overlapX = std::min(x.end, binX + map.binW) - std::max(x.start, binX);
            if (overlapX > 0.0) {
                map.demand[iy * map.nx + ix] += static_cast<float>(density * overlapX * overlapY);
            }
        }
    }
    ++map.nets;
}

void measureStatistics(RoutingDemand &map) {
    double sum = 0.0;
    for (std::size_t i = 0; i < map.demand.size(); ++i) {
        sum += map.demand[i];
        if (map.demand[i] > map.peak) {
            map.peak = map.demand[i];
            map.peakBin = i;
        }
    }
    map.mean = static_cast<float>(sum / static_cast<double>(map.demand.size()));
    std::vector<float> sorted = map.demand;
    const auto rank = sorted.begin() + static_cast<std::ptrdiff_t>((sorted.size() - 1) * 99 / 100);
    std::ranges::nth_element(sorted, rank);
    map.p99 = *rank;
    const auto hot = std::ranges::count_if(map.demand, [&map](float v) {
        return v > hotFactor * map.mean;
    });
    map.hotShare = static_cast<double>(hot) / static_cast<double>(map.demand.size());
}

}  // namespace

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

std::size_t ktDM::getNumRows() const {
    return dieInfo.getNumRows();
}

const std::vector<RowInfo> &ktDM::getRows() const {
    return dieInfo.getRows();
}

void ktDM::setDieArea(const BBox &box) {
    dieInfo.setDieArea(box);
}

const ConstraintMgr &ktDM::getConstraints() const {
    return fences;
}

BBox ktDM::getPlacementDieBox() const {
    return ktplace::getPlacementDieBox(dieInfo, graph);
}

void ktDM::setConstraints(ConstraintMgr regions) {
    fences = std::move(regions);
}

bool ktDM::hasFences() const {
    return !fences.getRegions().empty();
}

void ktDM::reportUtilisation() const {
    double movableArea = 0.0;
    double fixedArea = 0.0;
    for (std::size_t c = 0; c < getNumCells(); ++c) {
        const Vertex &cell = graph.getCell(c);
        (cell.isMovable() ? movableArea : fixedArea) += cell.getArea();
    }
    double rowArea = 0.0;
    for (const RowInfo &row : getRows()) {
        for (const SubrowInfo &subrow : row.subrows) {
            const double length = subrow.getXhi(row.getPitch()) - subrow.getXlo();
            rowArea += std::max(length, 0.0) * std::max(row.height, 0.0);
        }
    }
    const auto getShare = [rowArea](double area) {
        return rowArea > 0.0 ? 100.0 * area / rowArea : 0.0;
    };
    ReportTable table("Design utilisation (before placement)");
    table.setHeaders({"measure", "value"});
    table.addRow({"movable cell area", std::format("{:.6e}", movableArea)});
    table.addRow({"fixed cell area", std::format("{:.6e}", fixedArea)});
    table.addRow({"row (placeable) area", std::format("{:.6e}", rowArea)});
    table.addRow({"utilisation (movable / rows)", std::format("{:.2f}%", getShare(movableArea))});
    table.addRow({"utilisation (incl. fixed cells)",
                  std::format("{:.2f}%", getShare(movableArea + fixedArea))});
    table.emit();
    if (getShare(movableArea) > 100.0) {
        ktlog.warning(
            "the design needs {:.6e} of movable cell area but only {:.6e} of row is placeable, "
            "so it is {:.1f}% full. No legal placement exists for this input: the cells do not "
            "fit, however the placer is retried.",
            movableArea, rowArea, getShare(movableArea));
    }
}

void ktDM::report() const {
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
    ktlog.echo("Loaded: {} cells ({} terminals), {} nets, {} pins, {} rows", getNumCells(),
               getNumTerminals(), getNumNets(), getNumPins(), getNumRows());
}

std::vector<ktDM::Defect> ktDM::getLegalityCounts() const {
    const BBox die = getPlacementDieBox();
    const RowDefects row = getRowDefects(*this);
    std::vector<Defect> counts{
        {.what = "cells outside the die", .count = getCellsOutside(graph, die)},
        {.what = "overlapping cell pairs", .count = OverlapGrid(graph, die).getPairs()},
        {.what = "cells off their row", .count = row.offRow},
        {.what = "cells off their site", .count = row.offSite},
    };
    if (hasFences()) {
        const FenceDefects fence = getFenceDefects(graph, fences);
        counts.push_back({.what = "cells outside their fence", .count = fence.outsideOwn});
        counts.push_back({.what = "non-member cells inside a fence", .count = fence.insideForeign});
    }
    return counts;
}

std::vector<ktDM::Defect> ktDM::getDefects() const {
    std::vector<Defect> defects = getLegalityCounts();
    std::erase_if(defects, [](const Defect &defect) {
        return defect.count == 0;
    });
    return defects;
}

Solution ktDM::getSolution() const {
    Solution solution;
    solution.x.reserve(getNumCells());
    solution.y.reserve(getNumCells());
    for (std::size_t v = 0; v < getNumCells(); ++v) {
        solution.x.push_back(graph.getCell(v).position.x);
        solution.y.push_back(graph.getCell(v).position.y);
    }
    return solution;
}

void ktDM::setSolution(const Solution &solution) {
    for (std::size_t v = 0; v < getNumCells(); ++v) {
        graph.getCell(v).position = solution.getPosition(v);
    }
}

double ktDM::getHpwl() const {
    return getHpwl(getSolution());
}

double ktDM::getHpwl(const Solution &solution) const {
    return getNetHpwl(
        getNumNets(),
        [this](std::size_t n) {
            return graph.getNetPins(n);
        },
        [&solution](const Pin &pin) {
            return Point(solution.x[pin.cellId] + pin.offset.x,
                         solution.y[pin.cellId] + pin.offset.y);
        });
}

double ktDM::getRowHeight() const {
    double smallest = std::numeric_limits<double>::infinity();
    for (const RowInfo &row : getRows()) {
        if (row.height > 0.0 && !row.subrows.empty()) {
            smallest = std::min(smallest, row.height);
        }
    }
    return smallest;
}

std::vector<std::size_t> ktDM::getCellsTallerThan(std::size_t rows) const {
    const double rowHeight = getRowHeight();
    std::vector<std::size_t> cells = getMovableCells();
    std::erase_if(cells, [&](std::size_t c) {
        return getRowSpan(graph.getCell(c).height, rowHeight) <= rows;
    });
    return cells;
}

std::vector<Row> ktDM::getFencedRows() const {
    std::vector<FenceRect> rects;
    const ConstraintMgr &mgr = getConstraints();
    for (int id = 0; id < static_cast<int>(mgr.getNumRegions()); ++id) {
        for (const BBox &rc : mgr.getRegion(id)->rects) {
            rects.push_back(FenceRect{.box = rc, .region = id});
        }
    }
    std::vector<Row> out;
    out.reserve(getRows().size());
    for (const RowInfo &source : getRows()) {
        const SiteGrid sites{.origin = source.getXlo(),
                             .pitch = source.getPitch() > 0.0 ? source.getPitch() : 1.0};
        const Interval band(source.coordinate, source.coordinate + source.height);
        Row &row = out.emplace_back(Row{.coordinate = source.coordinate,
                                        .height = source.height,
                                        .sites = sites,
                                        .subrows = {}});
        for (const SubrowInfo &s : source.subrows) {
            const Interval x(s.getXlo(), s.getXhi(source.getPitch()));
            if (x.end > x.start) {
                std::ranges::copy(splitRowByFences(x, band, sites, rects),
                                  std::back_inserter(row.subrows));
            }
        }
    }
    std::ranges::stable_sort(out, {}, &Row::coordinate);
    return getMergedRows(std::move(out));
}

int ktDM::getRegionOf(std::size_t cellId) const {
    const int region = graph.getCell(cellId).regionId;
    return region >= 0 && static_cast<std::size_t>(region) < fences.getNumRegions() ? region
                                                                                    : noRegion;
}

std::size_t ktDM::getNumMovableCells() const {
    return getMovableCells().size();
}

std::vector<std::size_t> ktDM::getMovableCells() const {
    std::vector<std::size_t> movable;
    for (std::size_t v = 0; v < getNumCells(); ++v) {
        if (graph.getCell(v).isMovable()) {
            movable.push_back(v);
        }
    }
    return movable;
}

std::vector<BBox> ktDM::getFixedCellBoxes() const {
    std::vector<BBox> boxes;
    for (std::size_t v = 0; v < getNumCells(); ++v) {
        if (graph.getCell(v).isFixed) {
            boxes.push_back(graph.getCell(v).getBox());
        }
    }
    return boxes;
}

std::vector<BBox> ktDM::getFixedCellAndIoPinBoxes() const {
    std::vector<BBox> boxes;
    for (std::size_t v = 0; v < getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        if (!cell.isMovable() && cell.width > 0.0 && cell.height > 0.0) {
            boxes.push_back(cell.getBox());
        }
    }
    return boxes;
}

void ktDM::checkPlacement() const {
    const ScopedTimer checkTimer("place-check");
    const std::vector<Defect> counts = getLegalityCounts();
    const bool isLegal = std::ranges::all_of(counts, [](const Defect &defect) {
        return defect.count == 0;
    });
    ReportTable check("Placement check (independent)");
    check.setHeaders({"check", "result"});
    for (const Defect &defect : counts) {
        check.addRow({defect.what, std::format("{}", defect.count)});
    }
    check.addRow({"verdict", isLegal ? "PASS" : "FAIL"});
    check.emit();
    if (!isLegal) {
        ktlog.warning("the placement is not legal; see the check above");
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
        mix(static_cast<std::uint64_t>(pin.cellId));
        mix(static_cast<std::uint64_t>(pin.netId));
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
        if (!cell.isMovable()) {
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

    ReportTable t("Design statistics");
    t.setHeaders({"measure", "value"});
    t.addRow({"placement area", std::format("({:.0f}, {:.0f}) - ({:.0f}, {:.0f})", box.lowerLeft.x,
                                            box.lowerLeft.y, box.upperRight.x, box.upperRight.y)});
    t.addRow({"rows / sites", std::format("{} / {}", getNumRows(), sites)});
    t.addRow({"row height / site width", std::format("{:g} / {:g}", rowHeight, siteWidth)});
    t.addRow(
        {"cells (movable / fixed)", std::format("{} ({} / {})", g.getNumCells(), movable, fixed)});
    t.addRow({"fixed cells taller than a row (macros)", std::format("{}", macros)});
    t.addRow({"macro area", std::format("{:.6e}", macroArea)});
    t.addRow(
        {"mean movable width",
         std::format("{:.2f}", movable > 0 ? movableWidth / static_cast<double>(movable) : 0.0)});
    t.addRow({"movable cells taller than a row", std::format("{}", getCellsTallerThan(1).size())});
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

NetlistPins NetlistPins::of(const Graph &graph) {
    NetlistPins pins;
    pins.netPinStart.reserve(graph.getNumNets() + 1);
    pins.netPinStart.push_back(0);
    for (std::size_t net = 0; net < graph.getNumNets(); ++net) {
        for (const Pin &pin : graph.getNetPins(net)) {
            pins.pinCell.push_back(static_cast<std::uint32_t>(pin.cellId));
            pins.pinDx.push_back(static_cast<float>(pin.offset.x));
            pins.pinDy.push_back(static_cast<float>(pin.offset.y));
        }
        pins.netPinStart.push_back(static_cast<std::uint32_t>(pins.pinCell.size()));
    }
    return pins;
}

RoutingDemand getRoutingDemand(std::span<const std::uint32_t> netPinStart,
                               std::span<const std::uint32_t> pinCell, std::span<const float> pinDx,
                               std::span<const float> pinDy, std::span<const float> x,
                               std::span<const float> y, const BBox &die, std::size_t binsAcross) {
    RoutingDemand map = getEmptyGrid(die, binsAcross);
    for (std::size_t net = 0; net + 1 < netPinStart.size(); ++net) {
        const std::uint32_t first = netPinStart[net];
        const std::uint32_t last = netPinStart[net + 1];
        if (last - first < 2) {
            continue;
        }
        BBox pinBox = BBox::getEmpty();
        for (std::uint32_t p = first; p < last; ++p) {
            const std::uint32_t cell = pinCell[p];
            pinBox.extend(x[cell] + pinDx[p], y[cell] + pinDy[p]);
        }
        addNetDemand(map, pinBox);
    }
    measureStatistics(map);
    return map;
}

}  // namespace ktplace
