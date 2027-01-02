#include "datamodel/kt_dm.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_hpwl.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "util/kt_log.h"
#include "util/kt_parallel.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_reduce.h>
#include <span>
#include <string>
#include <string_view>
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
    for (const Vertex &cell : graph.getCells()) {
        const BBox box = cell.getBox();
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
    for (const Vertex &cell : graph.getCells()) {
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

std::vector<RowSegment> getOpenSegments(std::span<const Row> rows,
                                        std::span<const BBox> obstacles) {
    constexpr double tolerance = 1e-6;
    std::vector<RowSegment> segments;
    for (const Row &row : rows) {
        for (const Subrow &open : getFreeSubrows(row, obstacles, tolerance)) {
            segments.push_back({.x = open.x,
                                .y = row.coordinate,
                                .sites = row.sites,
                                .region = open.region,
                                .cells = {}});
        }
    }
    return segments;
}

std::vector<std::uint32_t> addToSegments(std::span<RowSegment> segments,
                                         std::span<const std::uint32_t> cells, const ktDM &db) {
    constexpr double tolerance = 1e-6;
    std::vector<std::uint32_t> offRow;
    for (const std::uint32_t c : cells) {
        const BBox box = db.getGraph().getCell(c).getBox();
        const auto next = std::ranges::partition_point(segments, [&box](const RowSegment &segment) {
            const double above = segment.y - box.lowerLeft.y;
            return above < -tolerance ||
                   (above <= tolerance && segment.x.start <= box.lowerLeft.x + tolerance);
        });
        RowSegment *segment = next == segments.begin() ? nullptr : &*std::prev(next);
        if (segment != nullptr && std::abs(segment->y - box.lowerLeft.y) <= tolerance &&
            segment->x.contains(box.upperRight.x, tolerance) &&
            segment->region == db.getRegionOf(c)) {
            segment->cells.push_back(c);
        } else {
            offRow.push_back(c);
        }
    }
    return offRow;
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

class DemandSteps {
public:
    DemandSteps(std::size_t binsX, std::size_t binsY)
        : nx(binsX), ny(binsY), stride(nx + 2), steps(stride * (ny + 2)) {}

    void addNet(const BBox &bins) {
        const Interval x = getWidened(bins.getX());
        const Interval y = getWidened(bins.getY());
        const double density = 1.0 / (x.getLength() * y.getLength());
        addStep(x.start, y.start, density);
        addStep(x.end, y.start, -density);
        addStep(x.start, y.end, -density);
        addStep(x.end, y.end, density);
    }

    void add(const DemandSteps &other) {
        std::ranges::transform(steps, other.steps, steps.begin(), std::plus{});
    }

    [[nodiscard]] std::vector<float> getDemand() const {
        std::vector<float> demand;
        std::vector<double> column(nx, 0.0);
        for (std::size_t iy = 0; iy < ny; ++iy) {
            double row = 0.0;
            for (std::size_t ix = 0; ix < nx; ++ix) {
                row += steps[iy * stride + ix];
                column[ix] += row;
                demand.push_back(static_cast<float>(std::max(column[ix], 0.0)));
            }
        }
        return demand;
    }

private:
    std::size_t nx;
    std::size_t ny;
    std::size_t stride;
    std::vector<double> steps;

    static Interval getWidened(const Interval &span) {
        constexpr double smallest = 1e-3;
        const double center = span.getCenter();
        return span.getLength() >= smallest
                   ? span
                   : Interval(center - smallest / 2.0, center + smallest / 2.0);
    }

    void addStep(double x, double y, double step) {
        x = std::clamp(x, 0.0, static_cast<double>(nx));
        y = std::clamp(y, 0.0, static_cast<double>(ny));
        const auto ix = static_cast<std::size_t>(x);
        const auto iy = static_cast<std::size_t>(y);
        const double right = x - static_cast<double>(ix);
        const double upper = y - static_cast<double>(iy);
        double *bin = &steps[iy * stride + ix];
        bin[0] += step * (1.0 - right) * (1.0 - upper);
        bin[1] += step * right * (1.0 - upper);
        bin[stride] += step * (1.0 - right) * upper;
        bin[stride + 1] += step * right * upper;
    }
};

}  // namespace

std::size_t ktDM::addCell(std::string_view name, double width, double height, bool isTerminal) {
    const std::size_t id = graph.addCell(name);
    Vertex &v = graph.getCell(id);
    v.width = width;
    v.height = height;
    v.isTerminal = isTerminal;
    return id;
}

std::size_t ktDM::getCellId(std::string_view name) const {
    return graph.getCellId(name);
}

std::size_t ktDM::getNumCells() const {
    return graph.getNumCells();
}

std::size_t ktDM::getNumTerminals() const {
    return static_cast<std::size_t>(
        std::ranges::count(graph.getCells(), true, &Vertex::isTerminal));
}

std::size_t ktDM::addNet(std::string_view name, double weight) {
    return graph.addNet(name, weight);
}

std::size_t ktDM::getNetId(std::string_view name) const {
    return graph.getNetId(name);
}

std::size_t ktDM::getNumNets() const {
    return graph.getNumNets();
}

std::size_t ktDM::addPin(std::string_view cellName, std::string_view netName, const Point &offset) {
    return graph.addPin(getCellId(cellName), getNetId(netName), offset);
}

std::size_t ktDM::getNumPins() const {
    return graph.getNumPins();
}

void ktDM::setCellPosition(std::size_t cellId, const Point &position) {
    graph.getCell(cellId).position = position;
}

void ktDM::setCellPosition(std::string_view cellName, const Point &position) {
    setCellPosition(getCellId(cellName), position);
}

Point ktDM::getCellPosition(std::size_t cellId) const {
    return graph.getCell(cellId).position;
}

Point ktDM::getCellPosition(std::string_view cellName) const {
    return getCellPosition(getCellId(cellName));
}

void ktDM::setCellFixed(std::size_t cellId, bool fixed) {
    graph.getCell(cellId).isFixed = fixed;
}

void ktDM::setCellFixed(std::string_view cellName, bool fixed) {
    setCellFixed(getCellId(cellName), fixed);
}

std::size_t ktDM::addRow(double coordinate, double height, double sitewidth, double sitespacing) {
    return dieInfo.addRow(coordinate, height, sitewidth, sitespacing);
}

std::size_t ktDM::addSubrow(std::size_t rowId, double originX, double numSites) {
    return dieInfo.addSubrow(rowId, originX, numSites);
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

int ktDM::addFence(std::string name, std::vector<BBox> boxes) {
    return fences.addRegion(std::move(name), std::move(boxes));
}

std::size_t ktDM::addCellsToFence(int fence, std::span<const std::uint32_t> cells) {
    std::size_t numAdded = 0;
    for (const std::uint32_t c : cells) {
        if (Vertex &cell = graph.getCell(c); cell.isMovable()) {
            cell.regionId = fence;
            ++numAdded;
        }
    }
    return numAdded;
}

bool ktDM::hasFences() const {
    return !fences.getRegions().empty();
}

void ktDM::reportUtilisation() const {
    const double movableArea = getMovableArea();
    const double freeArea = getFreeRowArea();
    const double share = freeArea > 0.0 ? 100.0 * movableArea / freeArea : 0.0;
    ReportTable table("Design utilisation (before placement)");
    table.setHeaders({"measure", "value"});
    table.addRow({"movable cell area", std::format("{:.6e}", movableArea)});
    table.addRow({"free row area", std::format("{:.6e}", freeArea)});
    table.addRow({"utilisation", std::format("{:.2f}%", share)});
    table.emit();
    if (movableArea > freeArea) {
        ktlog.warning(
            "the design needs {:.6e} of movable cell area but only {:.6e} of row is free, so no "
            "legal placement exists for this input, however the placer is retried.",
            movableArea, freeArea);
    }
}

void ktDM::reportFences() const {
    const std::vector<double> freeAreas = getFreeRowAreaByRegion();
    std::vector<std::size_t> numCells(freeAreas.size());
    std::vector<double> cellAreas(freeAreas.size());
    for (const Vertex &cell : graph.getCells()) {
        if (cell.isMovable()) {
            const auto region = static_cast<std::size_t>(cell.regionId - noRegion);
            ++numCells[region];
            cellAreas[region] += cell.getArea();
        }
    }
    ReportTable table("Fences");
    table.setHeaders({"fence", "boxes", "cells", "cell area", "free row area", "filled"});
    for (std::size_t id = 0; id < fences.getNumRegions(); ++id) {
        const Region &fence = fences.getRegions()[id];
        const double cellArea = cellAreas[id + 1];
        const double freeArea = freeAreas[id + 1];
        table.addRow({fence.name, std::to_string(fence.rects.size()),
                      std::to_string(numCells[id + 1]), std::format("{:.6e}", cellArea),
                      std::format("{:.6e}", freeArea),
                      std::format("{:.2f}%", freeArea > 0.0 ? 100.0 * cellArea / freeArea : 0.0)});
        if (cellArea > freeArea) {
            ktlog.warning("the cells of fence {} need an area of {:.6e}, but its rows have {:.6e}",
                          fence.name, cellArea, freeArea);
        }
    }
    table.emit();
}

void ktDM::report() const {
    std::size_t moved = 0;
    BBox box = BBox::getEmpty();
    for (const Vertex &cell : graph.getCells()) {
        box.extend(cell.position);
        moved += cell.position == Point() ? 0 : 1;
    }
    ktlog.echo(
        "Loaded placement: {}/{} cells carry a position, bbox x[{:.1f},{:.1f}] y[{:.1f},{:.1f}]",
        moved, getNumCells(), box.lowerLeft.x, box.upperRight.x, box.lowerLeft.y, box.upperRight.y);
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
    for (const Vertex &cell : graph.getCells()) {
        solution.x.push_back(cell.position.x);
        solution.y.push_back(cell.position.y);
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
    int id = 0;
    for (const Region &region : fences.getRegions()) {
        for (const BBox &box : region.rects) {
            rects.push_back(FenceRect{.box = box, .region = id});
        }
        ++id;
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

std::vector<RowSegment> ktDM::getRowSegments() const {
    const double rowHeight = getRowHeight();
    std::vector<std::uint32_t> cells;
    std::vector<BBox> obstacles;
    for (std::uint32_t c = 0; c < getNumCells(); ++c) {
        const Vertex &cell = graph.getCell(c);
        if (cell.isMovable() && getRowSpan(cell.height, rowHeight) == 1) {
            cells.push_back(c);
        } else if (!cell.isIoPin) {
            obstacles.push_back(cell.getBox());
        }
    }
    std::erase_if(cells, [this](std::uint32_t c) {
        return graph.getCell(c).getArea() == 0.0;
    });
    const std::vector<Row> rows = getFencedRows();
    std::vector<RowSegment> segments = getOpenSegments(rows, obstacles);
    for (std::vector<std::uint32_t> offRow = addToSegments(segments, cells, *this); !offRow.empty();
         offRow = addToSegments(segments, cells, *this)) {
        ktlog.warning("{} cell(s) are on no row and stay where they are", offRow.size());
        for (const std::uint32_t c : offRow) {
            obstacles.push_back(graph.getCell(c).getBox());
        }
        std::erase_if(cells, [&offRow](std::uint32_t c) {
            return std::ranges::binary_search(offRow, c);
        });
        segments = getOpenSegments(rows, obstacles);
    }
    for (RowSegment &segment : segments) {
        std::ranges::stable_sort(segment.cells, {}, [this](std::uint32_t c) {
            return graph.getCell(c).position.x;
        });
    }
    return segments;
}

int ktDM::getRegionOf(std::size_t cellId) const {
    const int region = graph.getCell(cellId).regionId;
    return fences.getRegion(region) != nullptr ? region : noRegion;
}

std::size_t ktDM::getNumMovableCells() const {
    return static_cast<std::size_t>(std::ranges::count_if(graph.getCells(), &Vertex::isMovable));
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

double ktDM::getMovableArea() const {
    double area = 0.0;
    for (const Vertex &cell : graph.getCells()) {
        area += cell.isMovable() ? cell.getArea() : 0.0;
    }
    return area;
}

double ktDM::getFreeRowArea() const {
    const std::vector<double> areas = getFreeRowAreaByRegion();
    return std::accumulate(areas.begin(), areas.end(), 0.0);
}

std::vector<double> ktDM::getFreeRowAreaByRegion() const {
    const std::vector<BBox> blockages = getFixedCellBoxes();
    std::vector<double> areas(fences.getNumRegions() + 1);
    for (const Row &row : getFencedRows()) {
        for (const Subrow &open : getFreeSubrows(row, blockages, 0.0)) {
            areas[static_cast<std::size_t>(open.region - noRegion)] +=
                row.height * open.x.getLength();
        }
    }
    return areas;
}

std::vector<BBox> ktDM::getFixedCellBoxes() const {
    std::vector<BBox> boxes;
    for (const Vertex &cell : graph.getCells()) {
        if (cell.isFixed) {
            boxes.push_back(cell.getBox());
        }
    }
    return boxes;
}

std::vector<BBox> ktDM::getFixedCellAndIoPinBoxes() const {
    std::vector<BBox> boxes;
    for (const Vertex &cell : graph.getCells()) {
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
    std::uint64_t hash = 0;
    const auto mix = [&hash](std::uint64_t word) {
        hash = (hash ^ word) * 0x9E3779B97F4A7C15U;
        hash ^= hash >> 32;
    };
    const auto mixPair = [&mix](double a, double b) {
        mix(std::bit_cast<std::uint64_t>(a));
        mix(std::bit_cast<std::uint64_t>(b));
    };
    mix(graph.getNumCells());
    for (const Vertex &cell : graph.getCells()) {
        mixPair(cell.position.x, cell.position.y);
        mixPair(cell.width, cell.height);
        mix(cell.isFixed ? 1 : 0);
    }
    mix(graph.getNumNets());
    for (const Pin &pin : graph.getPins()) {
        mix(pin.cellId);
        mix(pin.netId);
        mixPair(pin.offset.x, pin.offset.y);
    }
    return static_cast<std::uint32_t>(hash);
}

void ktDM::reportStatistics() const {
    const double rowHeight = getRows().empty() ? 0.0 : getRows().front().height;
    std::size_t movable = 0;
    std::size_t fixed = 0;
    std::size_t macros = 0;
    double movableWidth = 0.0;
    double macroArea = 0.0;
    for (const Vertex &cell : graph.getCells()) {
        if (!cell.isMovable()) {
            if (cell.height > rowHeight) {
                ++macros;
                macroArea += cell.getArea();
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
    for (std::size_t n = 0; n < getNumNets(); ++n) {
        const std::size_t d = graph.getNetPins(n).size();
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
    const double nets = static_cast<double>(std::max<std::size_t>(getNumNets(), 1));

    ReportTable t("Design statistics");
    t.setHeaders({"measure", "value"});
    t.addRow({"placement area", std::format("({:.0f}, {:.0f}) - ({:.0f}, {:.0f})", box.lowerLeft.x,
                                            box.lowerLeft.y, box.upperRight.x, box.upperRight.y)});
    t.addRow({"rows / sites", std::format("{} / {}", getNumRows(), sites)});
    t.addRow({"row height / site width", std::format("{:g} / {:g}", rowHeight, siteWidth)});
    t.addRow(
        {"cells (movable / fixed)", std::format("{} ({} / {})", getNumCells(), movable, fixed)});
    t.addRow({"fixed cells taller than a row (macros)", std::format("{}", macros)});
    t.addRow({"macro area", std::format("{:.6e}", macroArea)});
    t.addRow(
        {"mean movable width",
         std::format("{:.2f}", movable > 0 ? movableWidth / static_cast<double>(movable) : 0.0)});
    t.addRow({"movable cells taller than a row", std::format("{}", getCellsTallerThan(1).size())});
    t.addRow({"nets / pins", std::format("{} / {}", getNumNets(), getNumPins())});
    t.addRow({"pins per net (mean / max)",
              std::format("{:.2f} / {}", static_cast<double>(getNumPins()) / nets, maxDegree)});
    t.addRow({"nets with 1 / 2 / 3 pins",
              std::format("{} / {} / {}", byDegree[0], byDegree[1], byDegree[2])});
    t.addRow({"nets with 4-10 / 11-100 / >100 pins",
              std::format("{} / {} / {}", byDegree[3], byDegree[4], byDegree[5])});
    t.addRow({"fence regions", std::format("{}", getConstraints().getNumRegions())});
    t.emit();
}

NetlistPins NetlistPins::of(const Graph &graph) {
    NetlistPins pins;
    for (std::size_t net = 0; net <= graph.getNumNets(); ++net) {
        pins.netPinStart.push_back(static_cast<std::uint32_t>(graph.getFirstPin(net)));
    }
    for (const Pin &pin : graph.getPins()) {
        pins.pinCell.push_back(pin.cellId);
        pins.pinDx.push_back(static_cast<float>(pin.offset.x));
        pins.pinDy.push_back(static_cast<float>(pin.offset.y));
    }
    return pins;
}

BBox NetlistPins::getNetBox(std::size_t net, std::span<const float> x,
                            std::span<const float> y) const {
    BBox box = BBox::getEmpty();
    for (const std::uint32_t pin : getPinsOf(net)) {
        const std::uint32_t cell = pinCell[pin];
        box.extend(x[cell] + pinDx[pin], y[cell] + pinDy[pin]);
    }
    return box;
}

HeatMap HeatMap::of(const BBox &die, std::size_t binsAcross) {
    HeatMap map;
    map.origin = die.lowerLeft;
    map.binSize = std::max({die.getWidth(), die.getHeight(), 1e-9}) /
                  static_cast<double>(std::max<std::size_t>(binsAcross, 1));
    const auto getNumBins = [&map](double length) {
        return std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(length / map.binSize)));
    };
    map.nx = getNumBins(die.getWidth());
    map.ny = getNumBins(die.getHeight());
    map.values.resize(map.nx * map.ny);
    return map;
}

void HeatMap::measure() {
    std::vector<float> sorted = values;
    const auto rank = sorted.begin() + static_cast<std::ptrdiff_t>((sorted.size() - 1) * 99 / 100);
    std::ranges::nth_element(sorted, rank);
    p99 = *rank;
    peak = std::ranges::max(values);
    mean = static_cast<float>(std::accumulate(values.begin(), values.end(), 0.0) /
                              static_cast<double>(values.size()));
}

HeatMap getRoutingDemand(const NetlistPins &pins, std::span<const float> x,
                         std::span<const float> y, const BBox &die, std::size_t binsAcross) {
    constexpr std::size_t numParts = 16;
    HeatMap map = HeatMap::of(die, binsAcross);
    std::vector<DemandSteps> parts(numParts, DemandSteps(map.nx, map.ny));
    parallelFor(
        numParts,
        [&](std::size_t part) {
            const std::size_t end = (part + 1) * pins.getNumNets() / numParts;
            for (std::size_t net = part * pins.getNumNets() / numParts; net < end; ++net) {
                if (pins.getPinsOf(net).size() > 1) {
                    const BBox box = pins.getNetBox(net, x, y);
                    parts[part].addNet(BBox(map.getBin(box.lowerLeft), map.getBin(box.upperRight)));
                }
            }
        },
        1);
    for (const DemandSteps &part : std::span(parts).subspan(1)) {
        parts.front().add(part);
    }
    map.values = parts.front().getDemand();
    map.measure();
    return map;
}

}  // namespace ktplace
