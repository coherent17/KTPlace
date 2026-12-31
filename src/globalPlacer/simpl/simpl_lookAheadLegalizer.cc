#include "globalPlacer/simpl/simpl_lookAheadLegalizer.h"

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <iterator>
#include <limits>
#include <numeric>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_invoke.h>
#include <oneapi/tbb/parallel_sort.h>

namespace ktplace::simpl {

struct Block {
    BBox box;
    std::size_t level = 1;
    bool vertical = true;
    std::vector<std::uint32_t> cells;
    std::vector<BBox> obstacles;
    double regionRoom = 0.0;
};

struct KeyedCell {
    double centre = 0.0;
    std::uint32_t id = 0;

    [[nodiscard]] auto operator<=>(const KeyedCell &) const = default;
};

struct Stripe {
    Interval span;
    double capacity = 0.0;
};

namespace {

double getSize(const Vertex &cell, bool vertical) {
    return vertical ? cell.width : cell.height;
}

Interval getSpan(const BBox &box, bool vertical) {
    return vertical ? box.getX() : box.getY();
}

std::vector<BBox> getOverlapping(const std::vector<BBox> &boxes, const BBox &area) {
    std::vector<BBox> out;
    std::ranges::copy_if(boxes, std::back_inserter(out), [&](const BBox &box) {
        return box.upperRight.x > area.lowerLeft.x && box.lowerLeft.x < area.upperRight.x &&
               box.upperRight.y > area.lowerLeft.y && box.lowerLeft.y < area.upperRight.y;
    });
    return out;
}

void reverseKeepingTies(std::vector<KeyedCell> &cells) {
    std::ranges::reverse(cells);
    for (auto first = cells.begin(); first != cells.end();) {
        const auto last = std::find_if(first, cells.end(), [first](const KeyedCell &cell) {
            return cell.centre != first->centre;
        });
        std::reverse(first, last);
        first = last;
    }
}

}  // namespace

std::size_t LookAheadLegalizer::getBin(const Solution &placement, std::size_t c) const {
    const Vertex &cell = graph.getCell(c);
    return grid.getBinOf(
        Point(placement.x[c] + 0.5 * cell.width, placement.y[c] + 0.5 * cell.height));
}

double LookAheadLegalizer::getDensity(const std::vector<double> &occ, const BinRect &r) const {
    const double cells = grid.sum(occ, r);
    const double room = grid.sum(grid.avail, r);
    if (room > 0.0) {
        return cells / room;
    }
    return cells > 0.0 ? std::numeric_limits<double>::infinity() : 0.0;
}

void LookAheadLegalizer::legalize(Solution &placement) const {
    std::vector<std::vector<std::uint32_t>> members(grid.size());
    std::vector<std::uint32_t> binOf(graph.getNumCells());
    std::vector<double> occ(grid.size(), 0.0);
    for (const std::size_t c : movable) {
        const std::size_t k = getBin(placement, c);
        binOf[c] = static_cast<std::uint32_t>(k);
        members[k].push_back(static_cast<std::uint32_t>(c));
        occ[k] += graph.getCell(c).getArea();
    }

    struct Turn {
        BinRect bins;
        BinRect reach;
        std::uint32_t id = 0;
    };
    const auto reachOf = [&](const BinRect &r) {
        double width = 0.0;
        double height = 0.0;
        for (std::size_t iy = r.y0; iy <= r.y1; ++iy) {
            for (std::size_t ix = r.x0; ix <= r.x1; ++ix) {
                for (const std::uint32_t i : members[grid.at(ix, iy)]) {
                    width = std::max(width, graph.getCell(i).width);
                    height = std::max(height, graph.getCell(i).height);
                }
            }
        }
        const std::size_t marginX = 1 + static_cast<std::size_t>(0.5 * width / grid.dx);
        const std::size_t marginY = 1 + static_cast<std::size_t>(0.5 * height / grid.dy);
        return BinRect{.x0 = r.x0 - std::min(r.x0, marginX),
                       .x1 = std::min(r.x1 + marginX, grid.nx - 1),
                       .y0 = r.y0 - std::min(r.y0, marginY),
                       .y1 = std::min(r.y1 + marginY, grid.ny - 1)};
    };
    const auto touches = [](const BinRect &a, const BinRect &b) {
        return a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1;
    };

    std::vector<std::uint32_t> taken(graph.getNumCells(), 0);
    const auto legalizeRegion = [&](const Turn &t) {
        Block top{.box = grid.getBox(t.bins),
                  .level = 1,
                  .vertical = true,
                  .cells = {},
                  .obstacles = getOverlapping(obstacles, grid.getBox(t.bins)),
                  .regionRoom = grid.sum(grid.avail, t.bins)};
        for (std::size_t iy = t.bins.y0; iy <= t.bins.y1; ++iy) {
            for (std::size_t ix = t.bins.x0; ix <= t.bins.x1; ++ix) {
                const std::size_t k = grid.at(ix, iy);
                for (const std::uint32_t i : members[k]) {
                    if (binOf[i] == k && taken[i] != t.id) {
                        taken[i] = t.id;
                        top.cells.push_back(i);
                    }
                }
            }
        }
        const std::vector<std::uint32_t> cells = top.cells;
        legalizeBlock(top, placement);
        for (const std::uint32_t i : cells) {
            const std::size_t k = getBin(placement, i);
            if (k != binOf[i]) {
                occ[binOf[i]] -= graph.getCell(i).getArea();
                occ[k] += graph.getCell(i).getArea();
                binOf[i] = static_cast<std::uint32_t>(k);
                members[k].push_back(i);
            }
        }
    };

    std::vector<Turn> batch;
    const auto runBatch = [&] {
        tbb::parallel_for(std::size_t{0}, batch.size(), [&](std::size_t b) {
            legalizeRegion(batch[b]);
        });
        batch.clear();
    };
    std::uint32_t turn = 0;
    for (const BinRect &cluster : getOverfilledClusters(occ)) {
        BinRect bins = getGrown(cluster, occ);
        BinRect reach = reachOf(bins);
        const bool clashes = std::ranges::any_of(batch, [&](const Turn &t) {
            return touches(t.reach, reach);
        });
        if (clashes) {
            runBatch();
            bins = getGrown(cluster, occ);
            reach = reachOf(bins);
        }
        batch.push_back({.bins = bins, .reach = reach, .id = ++turn});
    }
    runBatch();
    clampToDie(placement);
}

void LookAheadLegalizer::legalizeBlock(Block &block, Solution &placement) const {
    constexpr std::size_t smallestParallelBlock = 512;
    auto halves = split(block, placement);
    if (!halves) {
        return;
    }
    if (block.cells.size() < smallestParallelBlock) {
        legalizeBlock(halves->first, placement);
        legalizeBlock(halves->second, placement);
        return;
    }
    tbb::parallel_invoke(
        [&] {
            legalizeBlock(halves->first, placement);
        },
        [&] {
            legalizeBlock(halves->second, placement);
        });
}

std::vector<BinRect> LookAheadLegalizer::getOverfilledClusters(
    const std::vector<double> &occ) const {
    std::vector<char> over(grid.size(), 0);
    for (std::size_t k = 0; k < grid.size(); ++k) {
        over[k] = occ[k] > densityLimit * grid.avail[k] ? 1 : 0;
    }

    std::vector<BinRect> regions;
    std::vector<std::size_t> frontier;
    for (std::size_t seed = 0; seed < grid.size(); ++seed) {
        if (!over[seed]) {
            continue;
        }
        over[seed] = 0;
        frontier.assign(1, seed);
        BinRect r{
            .x0 = seed % grid.nx, .x1 = seed % grid.nx, .y0 = seed / grid.nx, .y1 = seed / grid.nx};
        while (!frontier.empty()) {
            const std::size_t k = frontier.back();
            frontier.pop_back();
            const std::size_t ix = k % grid.nx;
            const std::size_t iy = k / grid.nx;
            r = r.getMerged({.x0 = ix, .x1 = ix, .y0 = iy, .y1 = iy});
            const std::array<std::pair<long, long>, 4> steps{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
            for (const auto &[sx, sy] : steps) {
                const long nx = static_cast<long>(ix) + sx;
                const long ny = static_cast<long>(iy) + sy;
                if (nx < 0 || ny < 0 || nx >= static_cast<long>(grid.nx) ||
                    ny >= static_cast<long>(grid.ny)) {
                    continue;
                }
                const std::size_t kk =
                    grid.at(static_cast<std::size_t>(nx), static_cast<std::size_t>(ny));
                if (over[kk]) {
                    over[kk] = 0;
                    frontier.push_back(kk);
                }
            }
        }
        regions.push_back(r);
    }
    return regions;
}

BinRect LookAheadLegalizer::getGrown(BinRect r, const std::vector<double> &occ) const {
    while (getDensity(occ, r) > densityLimit) {
        const std::array<BinRect, 4> wider{
            BinRect{.x0 = r.x0 > 0 ? r.x0 - 1 : r.x0, .x1 = r.x1, .y0 = r.y0, .y1 = r.y1},
            BinRect{.x0 = r.x0, .x1 = r.x1 + 1 < grid.nx ? r.x1 + 1 : r.x1, .y0 = r.y0, .y1 = r.y1},
            BinRect{.x0 = r.x0, .x1 = r.x1, .y0 = r.y0 > 0 ? r.y0 - 1 : r.y0, .y1 = r.y1},
            BinRect{
                .x0 = r.x0, .x1 = r.x1, .y0 = r.y0, .y1 = r.y1 + 1 < grid.ny ? r.y1 + 1 : r.y1}};
        const BinRect *best = nullptr;
        double bestDensity = std::numeric_limits<double>::infinity();
        for (const BinRect &w : wider) {
            if (w.getBins() == r.getBins()) {
                continue;
            }
            const double d = getDensity(occ, w);
            if (best == nullptr || d < bestDensity) {
                best = &w;
                bestDensity = d;
            }
        }
        if (best == nullptr) {
            break;
        }
        r = *best;
    }
    return r;
}

std::vector<KeyedCell> LookAheadLegalizer::getSorted(const std::vector<std::uint32_t> &cells,
                                                     const std::vector<double> &pos,
                                                     bool vertical) const {
    std::vector<KeyedCell> sorted;
    sorted.reserve(cells.size());
    for (const std::uint32_t i : cells) {
        sorted.push_back({.centre = pos[i] + 0.5 * getSize(graph.getCell(i), vertical), .id = i});
    }
    tbb::parallel_sort(sorted.begin(), sorted.end(), std::ranges::less{});
    return sorted;
}

std::optional<std::pair<Block, Block>> LookAheadLegalizer::split(const Block &block,
                                                                 Solution &placement) const {
    if (block.level >= opts.maxLevel || block.cells.size() <= opts.minCellsToSplit) {
        return std::nullopt;
    }
    const std::vector<KeyedCell> sorted =
        getSorted(block.cells, block.vertical ? placement.x : placement.y, block.vertical);
    const auto getArea = [this](double sum, const KeyedCell &cell) {
        return sum + graph.getCell(cell.id).getArea();
    };
    const double cellArea = std::accumulate(sorted.begin(), sorted.end(), 0.0, getArea);
    auto middle = sorted.begin();
    double lowArea = 0.0;
    while (middle + 1 != sorted.end() && (middle == sorted.begin() || lowArea < 0.5 * cellArea)) {
        lowArea += graph.getCell((middle++)->id).getArea();
    }

    const Interval span = getSpan(block.box, block.vertical);
    const AxisProfile room = freeSpace.getProfile(block.box, block.vertical);
    const double share = cellArea > 0.0 ? lowArea / cellArea : 0.5;
    const double cutline = room.getTotal() > 0.0 ? room.getCoordinateAt(share * room.getTotal())
                                                 : span.start + share * span.getLength();
    const auto getHalf = [&](auto first, auto last, bool isLow) {
        std::vector<KeyedCell> cells(first, last);
        Block half{.box = block.box,
                   .level = block.level + 1,
                   .vertical = block.vertical,
                   .cells = {},
                   .obstacles = {},
                   .regionRoom = block.regionRoom};
        Point &corner = isLow ? half.box.upperRight : half.box.lowerLeft;
        (block.vertical ? corner.x : corner.y) = cutline;
        half.obstacles = getOverlapping(block.obstacles, half.box);
        for (const KeyedCell &cell : cells) {
            half.cells.push_back(cell.id);
        }
        const double halfArea = std::accumulate(first, last, 0.0, getArea);
        if (!isLow) {
            reverseKeepingTies(cells);
        }
        scaleIntoStripes(cells, halfArea, half, !isLow, block.vertical ? placement.x : placement.y);
        half.vertical = !block.vertical;
        return half;
    };
    Block low = getHalf(sorted.begin(), middle, true);
    Block high = getHalf(middle, sorted.end(), false);
    return std::pair(std::move(low), std::move(high));
}

std::vector<Stripe> LookAheadLegalizer::getStripes(const Block &block, double cellArea) const {
    const Interval span = getSpan(block.box, block.vertical);
    const AxisProfile room = freeSpace.getProfile(block.box, block.vertical);

    std::vector<double> cuts{span.start, span.end};
    for (const BBox &obstacle : block.obstacles) {
        const Interval edges = getSpan(obstacle, block.vertical);
        for (const double edge : {edges.start, edges.end}) {
            if (edge > span.start && edge < span.end) {
                cuts.push_back(edge);
            }
        }
    }
    std::ranges::stable_sort(cuts);
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

    const double limit =
        opts.stripeAreaFraction * (block.regionRoom > 0.0 ? block.regionRoom : room.getTotal());
    const double fill =
        room.getTotal() > 0.0 ? std::min(densityLimit, cellArea / room.getTotal()) : densityLimit;
    for (std::size_t s = 0; s + 1 < cuts.size();) {
        const double here = room.getBetween(cuts[s], cuts[s + 1]);
        const double middle = room.getCoordinateAt(room.getBefore(cuts[s]) + 0.5 * here);
        if (here > limit && middle > cuts[s] && middle < cuts[s + 1]) {
            cuts.insert(cuts.begin() + static_cast<long>(s) + 1, middle);
        } else {
            ++s;
        }
    }

    std::vector<Stripe> stripes;
    for (std::size_t s = 0; s + 1 < cuts.size(); ++s) {
        stripes.push_back({.span = Interval(cuts[s], cuts[s + 1]),
                           .capacity = fill * room.getBetween(cuts[s], cuts[s + 1])});
    }
    return stripes;
}

void LookAheadLegalizer::scaleIntoStripes(std::span<const KeyedCell> cells, double cellArea,
                                          const Block &block, bool fromTheEnd,
                                          std::vector<double> &pos) const {
    std::vector<Stripe> stripes = getStripes(block, cellArea);
    if (fromTheEnd) {
        std::ranges::reverse(stripes);
    }
    for (std::size_t s = 0; s < stripes.size() && !cells.empty(); ++s) {
        const Stripe &stripe = stripes[s];
        const bool isLast = s + 1 == stripes.size();
        std::size_t count = isLast ? cells.size() : 0;
        for (double used = 0.0; count < cells.size() && used < stripe.capacity; ++count) {
            used += graph.getCell(cells[count].id).getArea();
        }
        const std::span<const KeyedCell> members = cells.first(count);
        cells = cells.subspan(count);
        if (members.empty()) {
            continue;
        }
        const auto [lo, hi] = std::minmax(members.front().centre, members.back().centre);
        for (const KeyedCell &cell : members) {
            const double t = hi > lo ? (cell.centre - lo) / (hi - lo) : 0.5;
            const double size = getSize(graph.getCell(cell.id), block.vertical);
            const double centre = stripe.span.start + t * stripe.span.getLength();
            pos[cell.id] = std::clamp(centre - 0.5 * size, stripe.span.start,
                                      std::max(stripe.span.start, stripe.span.end - size));
        }
    }
}

void LookAheadLegalizer::clampToDie(Solution &placement) const {
    for (const std::size_t c : movable) {
        const Vertex &cell = graph.getCell(c);
        double &x = placement.x[c];
        double &y = placement.y[c];
        x = std::clamp(x, die.lowerLeft.x,
                       std::max(die.lowerLeft.x, die.upperRight.x - cell.width));
        y = std::clamp(y, die.lowerLeft.y,
                       std::max(die.lowerLeft.y, die.upperRight.y - cell.height));
    }
}

}  // namespace ktplace::simpl
