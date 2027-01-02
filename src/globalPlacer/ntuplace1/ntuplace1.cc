#include "globalPlacer/ntuplace1/ntuplace1.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/ntuplace1/ntuplace1_options.h"
#include "solver/bipartition/kt_bipartition.h"
#include "util/kt_log.h"
#include "util/kt_parallel.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <span>
#include <utility>
#include <vector>

namespace ktplace::ntuplace1 {

using solver::Side;

namespace {

constexpr double eps = 1e-6;
constexpr double lookAheadStep = 0.05;
constexpr int bisectionSteps = 40;
constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
constexpr double infinity = std::numeric_limits<double>::infinity();

struct ChipPart {
    BBox box = BBox::getEmpty();
    double freeArea = 0.0;
    std::vector<std::uint32_t> cells;
    double cellArea = 0.0;
    bool holdsCells = true;

    void addCell(std::uint32_t cell, double area) {
        cells.push_back(cell);
        cellArea += area;
    }
};

using Halves = std::array<ChipPart, 2>;

struct Cut {
    Halves halves;
    std::vector<Side> sides = {};
    std::size_t numRetries = 0;
};

struct NetCost {
    double cost = 0.0;
    Side side = Side::Either;
};

Interval getSpan(const BBox &box, bool isVertical) {
    return isVertical ? box.getX() : box.getY();
}

std::array<BBox, 2> getBoxesBeside(const BBox &box, bool isVertical, double position) {
    std::array boxes{box, box};
    (isVertical ? boxes[0].upperRight.x : boxes[0].upperRight.y) = position;
    (isVertical ? boxes[1].lowerLeft.x : boxes[1].lowerLeft.y) = position;
    return boxes;
}

bool isFirstFuller(const Halves &halves) {
    return halves[0].cellArea * halves[1].freeArea > halves[1].cellArea * halves[0].freeArea;
}

NetCost getCostOfCutting(const Interval &outside, double center0, double center1) {
    const auto getLengthWith = [&outside](double start, double end) {
        return std::max(outside.end, end) - std::min(outside.start, start);
    };
    const double at0 = getLengthWith(center0, center0);
    const double at1 = getLengthWith(center1, center1);
    if (outside.start > outside.end || at0 == at1) {
        return {.cost = getLengthWith(center0, center1) - std::max(0.0, at0)};
    }
    return {.cost = std::abs(at1 - at0), .side = at0 < at1 ? Side::First : Side::Second};
}

class RoomOfRows {
public:
    explicit RoomOfRows(std::span<const double> lengths) {
        while (numLeaves < lengths.size()) {
            numLeaves *= 2;
        }
        longest.assign(2 * numLeaves, -1.0);
        std::ranges::copy(lengths, longest.begin() + static_cast<std::ptrdiff_t>(numLeaves));
        for (std::size_t i = numLeaves; --i > 0;) {
            longest[i] = std::max(longest[2 * i], longest[2 * i + 1]);
        }
    }

    bool takeFirstFit(double width) {
        if (longest[1] < width) {
            return false;
        }
        std::size_t i = 1;
        while (i < numLeaves) {
            i = longest[2 * i] >= width ? 2 * i : 2 * i + 1;
        }
        longest[i] -= width;
        while ((i /= 2) > 0) {
            longest[i] = std::max(longest[2 * i], longest[2 * i + 1]);
        }
        return true;
    }

private:
    std::size_t numLeaves = 1;
    std::vector<double> longest;
};

}  // namespace

class RatioPlacer {
public:
    RatioPlacer(const ktDM &database, const Ntuplace1Options &options,
                const ProgressHooks &callbacks);

    void place();

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

private:
    template <typename Visit>
    void visitFreeSpace(const BBox &box, Visit visit) const;
    [[nodiscard]] ChipPart getEmptyPart(const BBox &box) const;
    [[nodiscard]] double getCutPosition(const ChipPart &part, bool isVertical) const;
    [[nodiscard]] Cut getCut(const ChipPart &part);
    void divideCells(const ChipPart &part, bool isVertical, Cut &cut);
    [[nodiscard]] std::vector<Side> getSidesOfFences(const Halves &halves) const;
    [[nodiscard]] solver::Hypergraph getNetsOf(const ChipPart &part, bool isVertical,
                                               const Halves &halves);
    [[nodiscard]] bool canHoldCells(const ChipPart &part) const;
    void moveToCenter(const ChipPart &part);
    void moveIntoChip(const BBox &chip);

    const ktDM &db;
    const Ntuplace1Options &opts;
    const ProgressHooks &hooks;
    const Graph &graph = db.getGraph();
    const PinsByCell pinsByCell{graph};
    SiteGrid rowGrid;
    std::vector<BBox> freePieces;
    Solution solution = db.getSolution();
    std::vector<std::uint32_t> partOf;
    std::vector<std::uint32_t> indexInPart;
    tbb::enumerable_thread_specific<std::vector<bool>> visitedNets{graph.getNumNets()};
};

RatioPlacer::RatioPlacer(const ktDM &database, const Ntuplace1Options &options,
                         const ProgressHooks &callbacks)
    : db(database),
      opts(options),
      hooks(callbacks),
      partOf(graph.getNumCells(), none),
      indexInPart(graph.getNumCells(), none) {
    const ScopedTimer timer("setup");
    const std::vector<BBox> obstacles = db.getFixedCellAndIoPinBoxes();
    const std::vector<Row> rows = db.getFencedRows();
    if (!rows.empty()) {
        rowGrid = {.origin = rows.front().y, .pitch = db.getRowHeight()};
    }
    for (const Row &row : rows) {
        for (const Subrow &piece : getFreeSubrows(row, obstacles, eps)) {
            freePieces.push_back(row.getBox(piece.x));
        }
    }
}

template <typename Visit>
void RatioPlacer::visitFreeSpace(const BBox &box, Visit visit) const {
    auto piece = std::ranges::lower_bound(freePieces, box.lowerLeft.y - rowGrid.pitch - eps, {},
                                          [](const BBox &free) {
                                              return free.lowerLeft.y;
                                          });
    for (; piece != freePieces.end() && piece->lowerLeft.y < box.upperRight.y; ++piece) {
        const BBox overlap = piece->getIntersection(box);
        if (overlap.getWidth() > 0.0 && overlap.getHeight() > 0.0) {
            visit(*piece, overlap);
        }
    }
}

ChipPart RatioPlacer::getEmptyPart(const BBox &box) const {
    ChipPart part;
    visitFreeSpace(box, [&part](const BBox &, const BBox &overlap) {
        part.freeArea += overlap.getArea();
        part.box.extend(overlap);
    });
    return part;
}

double RatioPlacer::getCutPosition(const ChipPart &part, bool isVertical) const {
    const double leastArea = 0.5 * std::min(part.cellArea, part.freeArea);
    const auto isLargeEnough = [&](std::size_t half, double position) {
        return getEmptyPart(getBoxesBeside(part.box, isVertical, position)[half]).freeArea >=
               leastArea;
    };
    const Interval span = getSpan(part.box, isVertical);
    const double center = span.getCenter();
    const std::size_t smaller = isLargeEnough(0, center) ? 1 : 0;
    if (isLargeEnough(smaller, center)) {
        return center;
    }
    Interval search(center, smaller == 0 ? span.end : span.start);
    for (int step = 0; step < bisectionSteps; ++step) {
        const double middle = search.getCenter();
        (isLargeEnough(smaller, middle) ? search.end : search.start) = middle;
    }
    return isLargeEnough(1 - smaller, search.end) ? search.end : center;
}

Cut RatioPlacer::getCut(const ChipPart &part) {
    const double rowHeight = rowGrid.pitch;
    const bool isVertical =
        part.box.getWidth() >= part.box.getHeight() || part.box.getHeight() < 1.5 * rowHeight;
    const Interval span = getSpan(part.box, isVertical);
    const auto getHalvesAt = [&](double position) {
        if (!isVertical) {
            position = std::clamp(rowGrid.getNearestSite(position), span.start + rowHeight,
                                  span.end - rowHeight);
        }
        const auto [first, second] = getBoxesBeside(part.box, isVertical, position);
        return Halves{getEmptyPart(first), getEmptyPart(second)};
    };
    double position = getCutPosition(part, isVertical);
    Cut cut{.halves = getHalvesAt(position)};
    divideCells(part, isVertical, cut);

    const double step = std::max(lookAheadStep * span.getLength(), isVertical ? 0.0 : rowHeight);
    const Interval reach(span.start + 0.5 * step, span.end - 0.5 * step);
    const bool isFirstTooSmall = isFirstFuller(cut.halves);
    const auto isWorthMoving = [&] {
        return part.holdsCells && !(cut.halves[0].holdsCells && cut.halves[1].holdsCells) &&
               isFirstFuller(cut.halves) == isFirstTooSmall && cut.numRetries < opts.maxRetries;
    };
    while (isWorthMoving() && reach.contains(position += isFirstTooSmall ? step : -step)) {
        Halves halves = getHalvesAt(position);
        if (halves[0].box != cut.halves[0].box || halves[1].box != cut.halves[1].box) {
            cut.halves = std::move(halves);
            ++cut.numRetries;
            divideCells(part, isVertical, cut);
        }
    }
    return cut;
}

void RatioPlacer::divideCells(const ChipPart &part, bool isVertical, Cut &cut) {
    auto &[first, second] = cut.halves;
    if (first.freeArea == 0.0 || second.freeArea == 0.0) {
        cut.sides.assign(part.cells.size(), first.freeArea > 0.0 ? Side::First : Side::Second);
    } else {
        const double fullness = std::max(1.0, part.cellArea / part.freeArea);
        cut.sides = solver::getCheapestBipartition(
            getNetsOf(part, isVertical, cut.halves),
            Interval(std::max(0.0, part.cellArea - fullness * second.freeArea),
                     std::min(part.cellArea, fullness * first.freeArea)),
            cut.sides);
    }
    for (std::size_t i = 0; i < part.cells.size(); ++i) {
        (cut.sides[i] == Side::First ? first : second)
            .addCell(part.cells[i], graph.getCell(part.cells[i]).getArea());
    }
    for (ChipPart &half : cut.halves) {
        half.holdsCells = part.holdsCells && canHoldCells(half);
    }
}

std::vector<Side> RatioPlacer::getSidesOfFences(const Halves &halves) const {
    std::vector<Side> sides;
    for (const Region &region : db.getConstraints().getRegions()) {
        const auto reaches = [&region](const BBox &box) {
            return std::ranges::any_of(region.rects, [&box](const BBox &rect) {
                return rect.isOverlapping(box);
            });
        };
        const bool reachesFirst = reaches(halves[0].box);
        sides.push_back(reachesFirst == reaches(halves[1].box) ? Side::Either
                        : reachesFirst                         ? Side::First
                                                               : Side::Second);
    }
    return sides;
}

solver::Hypergraph RatioPlacer::getNetsOf(const ChipPart &part, bool isVertical,
                                          const Halves &halves) {
    solver::Hypergraph nets;
    const std::vector<Side> sidesOfFences = getSidesOfFences(halves);
    for (const std::uint32_t cell : part.cells) {
        const Vertex &vertex = graph.getCell(cell);
        nets.addNode(vertex.getArea(),
                     vertex.regionId == noRegion ? Side::Either : sidesOfFences[vertex.regionId]);
    }
    const double center0 = getSpan(halves[0].box, isVertical).getCenter();
    const double center1 = getSpan(halves[1].box, isVertical).getCenter();
    const std::uint32_t id = partOf[part.cells.front()];
    std::vector<bool> &isVisited = visitedNets.local();
    std::vector<std::size_t> visited;
    std::vector<std::uint32_t> ends;
    std::vector<std::size_t> lastNet(part.cells.size(), graph.getNumNets());
    for (const std::uint32_t cell : part.cells) {
        for (const std::uint32_t pinOfCell : pinsByCell.getPinIds(cell)) {
            const std::size_t net = graph.getPin(pinOfCell).netId;
            if (isVisited[net]) {
                continue;
            }
            isVisited[net] = true;
            visited.push_back(net);
            ends.clear();
            BBox outside = BBox::getEmpty();
            for (const Pin &pin : graph.getNetPins(net)) {
                if (partOf[pin.cellId] != id) {
                    outside.extend(solution.x[pin.cellId] + pin.offset.x,
                                   solution.y[pin.cellId] + pin.offset.y);
                } else if (const std::uint32_t node = indexInPart[pin.cellId];
                           std::exchange(lastNet[node], net) != net) {
                    ends.push_back(node);
                }
            }
            const auto [cost, side] =
                getCostOfCutting(getSpan(outside, isVertical), center0, center1);
            nets.addEdge(ends, cost, side);
        }
    }
    for (const std::size_t net : visited) {
        isVisited[net] = false;
    }
    return nets;
}

bool RatioPlacer::canHoldCells(const ChipPart &part) const {
    std::vector<double> lengths;
    visitFreeSpace(part.box, [&](const BBox &piece, const BBox &overlap) {
        const double middle = piece.getCenter().y;
        if (middle >= part.box.lowerLeft.y && middle < part.box.upperRight.y) {
            lengths.push_back(overlap.getWidth());
        }
    });
    std::vector<double> widths;
    for (const std::uint32_t cell : part.cells) {
        const Vertex &vertex = graph.getCell(cell);
        widths.insert(widths.end(), getRowSpan(vertex.height, rowGrid.pitch), vertex.width);
    }
    std::ranges::sort(widths, std::greater{});
    RoomOfRows room(lengths);
    return std::ranges::all_of(widths, [&room](double width) {
        return room.takeFirstFit(width);
    });
}

void RatioPlacer::moveToCenter(const ChipPart &part) {
    const Point center = part.box.getCenter();
    for (const std::uint32_t cell : part.cells) {
        solution.x[cell] = center.x - 0.5 * graph.getCell(cell).width;
        solution.y[cell] = center.y - 0.5 * graph.getCell(cell).height;
        partOf[cell] = none;
    }
}

void RatioPlacer::moveIntoChip(const BBox &chip) {
    const ConstraintMgr &fences = db.getConstraints();
    for (const std::size_t cell : db.getMovableCells()) {
        const Vertex &vertex = graph.getCell(cell);
        Point position(std::max(chip.lowerLeft.x,
                                std::min(solution.x[cell], chip.upperRight.x - vertex.width)),
                       std::max(chip.lowerLeft.y,
                                std::min(solution.y[cell], chip.upperRight.y - vertex.height)));
        if (vertex.regionId != noRegion) {
            fences.clampToRegion(vertex.regionId, position);
        } else {
            fences.pushOutOfRegions(position, chip);
        }
        solution.x[cell] = position.x;
        solution.y[cell] = position.y;
    }
}

void RatioPlacer::place() {
    ChipPart chip = getEmptyPart(BBox(Point(-infinity, -infinity), Point(infinity, infinity)));
    for (const std::size_t cell : db.getMovableCells()) {
        chip.addCell(static_cast<std::uint32_t>(cell), graph.getCell(cell).getArea());
    }
    if (chip.cells.empty() || freePieces.empty()) {
        return;
    }
    const BBox chipBox = chip.box;
    moveToCenter(chip);
    std::vector<ChipPart> parts{std::move(chip)};
    std::size_t level = 0;
    std::size_t numCuts = 0;
    std::size_t numRetries = 0;
    for (; !parts.empty() && level < opts.maxLevels; ++level) {
        const ScopedTimer timer("level of cuts");
        for (std::uint32_t p = 0; p < parts.size(); ++p) {
            for (std::uint32_t i = 0; i < parts[p].cells.size(); ++i) {
                partOf[parts[p].cells[i]] = p;
                indexInPart[parts[p].cells[i]] = i;
            }
        }
        std::vector<Cut> cuts(parts.size());
        parallelFor(
            parts.size(),
            [&](std::size_t p) {
                cuts[p] = getCut(parts[p]);
            },
            1);
        numCuts += cuts.size();
        parts.clear();
        for (Cut &cut : cuts) {
            numRetries += cut.numRetries;
            for (ChipPart &half : cut.halves) {
                moveToCenter(half);
                if (half.cells.size() > opts.leafCells) {
                    parts.push_back(std::move(half));
                }
            }
        }
        hooks.showFrame(solution, {.note = std::format("Cuts of level {}", level + 1)});
    }
    moveIntoChip(chipBox);
    ktlog.echo("NTUplace1: {} cuts in {} levels, {} look-ahead retries, HPWL {:.6e}", numCuts,
               level, numRetries, db.getHpwl(solution));
}

Solution runNtuplace1(const ktDM &db, const Ntuplace1Options &options, const ProgressHooks &hooks) {
    RatioPlacer placer(db, options, hooks);
    placer.place();
    return placer.getSolution();
}

}  // namespace ktplace::ntuplace1
