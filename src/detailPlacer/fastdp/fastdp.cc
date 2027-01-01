#include "detailPlacer/fastdp/fastdp.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "detailPlacer/fastdp/fastdp_netBoxes.h"
#include "detailPlacer/fastdp/fastdp_options.h"
#include "geometry/kt_geometry.h"
#include "util/kt_log.h"
#include "util/kt_parallel.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <numeric>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::fastdp {

namespace {

constexpr double eps = 1e-6;
constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
constexpr std::size_t maxReorderWindow = 10;
constexpr std::size_t minBatches = 16;

struct Segment {
    Interval x;
    double y = 0.0;
    SiteGrid sites;
    std::size_t row = 0;
    int region = noRegion;
    double room = 0.0;
    std::vector<std::size_t> cells = {};
    std::vector<Interval> changed = {};
};

struct Place {
    std::size_t segment = none;
    std::size_t index = 0;
};

struct Candidate {
    double benefit = 0.0;
    Place place = {};
    std::size_t partner = none;
};

struct Window {
    std::size_t segment = none;
    std::size_t first = 0;
    std::size_t last = 0;
    double growth = 0.0;
    Interval x = {};
    std::size_t numCells = 0;
};

struct Proposal {
    double gain = 0.0;
    std::vector<Window> windows = {};
    std::vector<Move> moves = {};
    std::vector<NetChange> netChanges = {};
};

class CentralBounds {
public:
    CentralBounds() = default;
    explicit CentralBounds(std::vector<double> &bounds) {
        std::ranges::sort(bounds);
        keepCentral(bounds);
    }

    [[nodiscard]] bool empty() const {
        return count == 0;
    }
    [[nodiscard]] double getMedian() const {
        const std::size_t k = count / 2;
        return Interval(kept[k == 0 ? 0 : k - 1], kept[k]).getCenter();
    }
    void merge(const CentralBounds &other, double shift) {
        std::array<double, 2 * capacity> merged;
        const auto getShifted = [shift](double bound) {
            return bound - shift;
        };
        std::ranges::merge(
            std::span(kept).first(count),
            std::span(other.kept).first(other.count) | std::views::transform(getShifted),
            merged.begin());
        keepCentral(std::span(merged).first(count + other.count));
    }

private:
    static constexpr std::size_t capacity = 16;

    void keepCentral(std::span<const double> sorted) {
        count = std::min(sorted.size(), capacity);
        std::ranges::copy(sorted.subspan((sorted.size() - count) / 2, count), kept.begin());
    }

    std::array<double, capacity> kept{};
    std::size_t count = 0;
};

Interval getMedianInterval(std::vector<double> &values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, middle);
    return Interval(middle == values.begin() ? *middle : *std::max_element(values.begin(), middle),
                    *middle);
}

}  // namespace

class FastDetailedPlacer {
public:
    FastDetailedPlacer(const ktDM &database, const FastdpOptions &options, FrameHook frameHook);

    void place();

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

private:
    struct Technique {
        std::string_view name;
        bool FastdpOptions::*isEnabled;
        void (FastDetailedPlacer::*run)();
        std::size_t numChanges = 0;
        double hpwlChange = 0.0;
    };
    using GetCandidates = std::vector<Candidate> (FastDetailedPlacer::*)(std::size_t) const;

    void buildSegments();
    void assignCells(std::span<const BBox> obstacles);

    [[nodiscard]] double getWidth(std::size_t cell) const {
        return graph.getCell(cell).width;
    }
    [[nodiscard]] double getRight(std::size_t cell) const {
        return solution.x[cell] + getWidth(cell);
    }
    [[nodiscard]] std::size_t getIndexAt(const Segment &segment, double x) const;
    [[nodiscard]] Place getPlace(std::size_t cell) const;
    [[nodiscard]] Interval getGap(const Segment &segment, std::size_t index) const;
    [[nodiscard]] bool isOverlapping(const Segment &segment) const;

    [[nodiscard]] BBox getOptimalRegion(std::size_t cell) const;
    [[nodiscard]] Candidate getSwap(std::size_t cell, const Place &place) const;
    [[nodiscard]] Candidate getInsertion(std::size_t cell, const Place &place,
                                         double wantedX) const;
    void addCandidates(std::vector<Candidate> &found, std::size_t cell, std::size_t segment,
                       const Interval &range, std::size_t reach) const;
    [[nodiscard]] std::vector<Candidate> getGlobalCandidates(std::size_t cell) const;
    [[nodiscard]] std::vector<Candidate> getVerticalCandidates(std::size_t cell) const;

    [[nodiscard]] Window getWindow(const Place &place, double growth) const;
    [[nodiscard]] Proposal getExchange(std::size_t cell, const Candidate &candidate) const;
    [[nodiscard]] std::vector<Move> getBestOrder(std::span<const std::size_t> cells,
                                                 Trial &trial) const;
    void cluster(const Window &window, std::size_t firstMove, Trial &trial) const;
    void evaluate(Proposal &proposal, Trial &trial) const;

    [[nodiscard]] Proposal getMoveProposal(std::size_t cell, std::vector<Candidate> candidates,
                                           Trial &trial) const;
    [[nodiscard]] Proposal getReorderProposal(const Place &first, Trial &trial) const;
    [[nodiscard]] Proposal getClusterProposal(std::size_t segment, Trial &trial) const;

    template <typename Item, typename GetProposal>
    std::vector<Item> commitProposals(const std::vector<Item> &items, GetProposal getProposal);
    [[nodiscard]] bool isStale(const Proposal &proposal) const;
    void commit(const Proposal &proposal);

    void sweep(GetCandidates getCandidates);
    void swapGlobally();
    void swapVertically();
    void reorderLocally();
    void clusterSegments();

    void run(Technique &technique, std::size_t pass);
    void report() const;
    void writeFrame(const std::string &note);

    const ktDM &db;
    const FastdpOptions &opts;
    FrameHook onFrame;
    const Graph &graph = db.getGraph();
    const std::vector<Row> rows = db.getFencedRows();
    std::vector<std::size_t> movable;
    Solution solution = db.getSolution();
    std::vector<Segment> segments;
    std::vector<std::size_t> firstSegmentOfRow;
    std::vector<std::size_t> segmentOf;
    NetBoxes boxes{graph, solution};
    tbb::enumerable_thread_specific<Trial> trials{graph.getNumCells(), graph.getNumNets()};
    std::vector<std::size_t> changedSegments;
    double hpwl = db.getHpwl();
    std::size_t numChanges = 0;
    std::size_t frameStep = 0;
    std::array<Technique, 4> techniques{{
        {"global swap", &FastdpOptions::globalSwap, &FastDetailedPlacer::swapGlobally},
        {"vertical swap", &FastdpOptions::verticalSwap, &FastDetailedPlacer::swapVertically},
        {"local reordering", &FastdpOptions::localReorder, &FastDetailedPlacer::reorderLocally},
        {"clustering", &FastdpOptions::clustering, &FastDetailedPlacer::clusterSegments},
    }};
};

FastDetailedPlacer::FastDetailedPlacer(const ktDM &database, const FastdpOptions &options,
                                       FrameHook frameHook)
    : db(database), opts(options), onFrame(std::move(frameHook)) {
    buildSegments();
}

void FastDetailedPlacer::buildSegments() {
    const double rowHeight = db.getRowHeight();
    std::vector<BBox> obstacles;
    for (std::size_t c = 0; c < graph.getNumCells(); ++c) {
        const Vertex &cell = graph.getCell(c);
        if (cell.getArea() == 0.0) {
            continue;
        }
        if (cell.isMovable() && getRowSpan(cell.height, rowHeight) == 1) {
            movable.push_back(c);
        } else {
            obstacles.push_back(cell.getBox());
        }
    }
    assignCells(obstacles);
    const auto offRow = std::ranges::stable_partition(movable, [this](std::size_t c) {
        return segmentOf[c] != none;
    });
    if (!offRow.empty()) {
        ktlog.warning("{} cell(s) are on no row and stay where they are", offRow.size());
        for (const std::size_t c : offRow) {
            obstacles.push_back(graph.getCell(c).getBox());
        }
        movable.erase(offRow.begin(), offRow.end());
        assignCells(obstacles);
        std::erase_if(movable, [this](std::size_t c) {
            return segmentOf[c] == none;
        });
    }
}

void FastDetailedPlacer::assignCells(std::span<const BBox> obstacles) {
    segments.clear();
    firstSegmentOfRow.assign(1, 0);
    for (std::size_t r = 0; r < rows.size(); ++r) {
        for (const Subrow &open : getFreeSubrows(rows[r], obstacles, eps)) {
            segments.push_back({.x = open.x,
                                .y = rows[r].coordinate,
                                .sites = rows[r].sites,
                                .row = r,
                                .region = open.region,
                                .room = rows[r].sites.getRoom(open.x)});
        }
        firstSegmentOfRow.push_back(segments.size());
    }
    segmentOf.assign(graph.getNumCells(), none);
    for (const std::size_t c : movable) {
        const Point position = solution.getPosition(c);
        const auto row = std::ranges::lower_bound(rows, position.y - eps, {}, &Row::coordinate);
        if (row == rows.end() || row->coordinate > position.y + eps) {
            continue;
        }
        const auto r = static_cast<std::size_t>(row - rows.begin());
        for (std::size_t s = firstSegmentOfRow[r]; s < firstSegmentOfRow[r + 1]; ++s) {
            Segment &segment = segments[s];
            if (segment.region == db.getRegionOf(c) && segment.x.contains(position.x, eps) &&
                segment.x.contains(getRight(c), eps)) {
                segmentOf[c] = s;
                segment.cells.push_back(c);
                segment.room -= getWidth(c);
                break;
            }
        }
    }
    for (Segment &segment : segments) {
        std::ranges::stable_sort(segment.cells, {}, [this](std::size_t c) {
            return solution.x[c];
        });
    }
}

std::size_t FastDetailedPlacer::getIndexAt(const Segment &segment, double x) const {
    const auto at = std::ranges::lower_bound(segment.cells, x - eps, {}, [this](std::size_t c) {
        return solution.x[c];
    });
    return static_cast<std::size_t>(at - segment.cells.begin());
}

Place FastDetailedPlacer::getPlace(std::size_t cell) const {
    const std::vector<std::size_t> &cells = segments[segmentOf[cell]].cells;
    const auto at = std::ranges::find(cells, cell);
    return {.segment = segmentOf[cell], .index = static_cast<std::size_t>(at - cells.begin())};
}

Interval FastDetailedPlacer::getGap(const Segment &segment, std::size_t index) const {
    const double left = index == 0 ? segment.x.start : getRight(segment.cells[index - 1]);
    const double right =
        index == segment.cells.size() ? segment.x.end : solution.x[segment.cells[index]];
    return Interval(left, std::max(left, right));
}

bool FastDetailedPlacer::isOverlapping(const Segment &segment) const {
    const auto isTooClose = [this](std::size_t left, std::size_t right) {
        return getRight(left) > solution.x[right] + eps;
    };
    return std::ranges::adjacent_find(segment.cells, isTooClose) != segment.cells.end();
}

BBox FastDetailedPlacer::getOptimalRegion(std::size_t cell) const {
    std::vector<double> xs;
    std::vector<double> ys;
    for (const auto &[net, offsets] : boxes.getNetsOf(cell)) {
        if (const BBox others = boxes.getBoxWithout(net, cell); !others.isEmpty()) {
            xs.push_back(others.lowerLeft.x - offsets.lowerLeft.x);
            xs.push_back(others.upperRight.x - offsets.upperRight.x);
            ys.push_back(others.lowerLeft.y - offsets.lowerLeft.y);
            ys.push_back(others.upperRight.y - offsets.upperRight.y);
        }
    }
    if (xs.empty()) {
        return BBox(solution.getPosition(cell), solution.getPosition(cell));
    }
    const Interval x = getMedianInterval(xs);
    const Interval y = getMedianInterval(ys);
    return BBox(Point(x.start, y.start), Point(x.end, y.end));
}

Candidate FastDetailedPlacer::getSwap(std::size_t cell, const Place &place) const {
    const Segment &from = segments[segmentOf[cell]];
    const Segment &to = segments[place.segment];
    const std::size_t partner = to.cells[place.index];
    const double growth = getWidth(cell) - getWidth(partner);
    const bool isPossible =
        &from == &to ? partner != cell : growth <= to.room + eps && -growth <= from.room + eps;
    if (!isPossible) {
        return {};
    }
    const Move arriving{.cell = cell, .position = Point(solution.x[partner] - 0.5 * growth, to.y)};
    const Move leaving{.cell = partner, .position = Point(solution.x[cell] + 0.5 * growth, from.y)};
    return {.benefit = -boxes.getDelta(arriving, boxes.getNetsOf(partner)) -
                       boxes.getDelta(leaving, boxes.getNetsOf(cell)),
            .place = place,
            .partner = partner};
}

Candidate FastDetailedPlacer::getInsertion(std::size_t cell, const Place &place,
                                           double wantedX) const {
    const Segment &to = segments[place.segment];
    const double width = getWidth(cell);
    const Interval gap = getGap(to, place.index);
    const bool isBesideItself = place.segment == segmentOf[cell] &&
                                (gap.start == getRight(cell) || gap.end == solution.x[cell]);
    if (isBesideItself || (place.segment != segmentOf[cell] && width > to.room + eps)) {
        return {};
    }
    const double x = width <= gap.getLength() ? std::clamp(wantedX, gap.start, gap.end - width)
                                              : gap.getCenter() - 0.5 * width;
    return {.benefit = -boxes.getDelta({.cell = cell, .position = Point(x, to.y)}), .place = place};
}

void FastDetailedPlacer::addCandidates(std::vector<Candidate> &found, std::size_t cell,
                                       std::size_t segment, const Interval &range,
                                       std::size_t reach) const {
    const Segment &to = segments[segment];
    if (to.region != segments[segmentOf[cell]].region || to.x.end < range.start ||
        to.x.start > range.end) {
        return;
    }
    const auto keep = [&found](const Candidate &candidate) {
        if (candidate.benefit > eps) {
            found.push_back(candidate);
        }
    };
    const std::size_t middle = getIndexAt(to, range.getCenter());
    const std::size_t last = std::min(to.cells.size(), middle + reach);
    for (std::size_t k = middle - std::min(middle, reach); k <= last; ++k) {
        const Place place{.segment = segment, .index = k};
        const Interval gap = getGap(to, k);
        if (gap.getLength() > eps && gap.end >= range.start && gap.start <= range.end) {
            keep(getInsertion(cell, place, range.getCenter()));
        }
        if (k < last && range.contains(solution.x[to.cells[k]], eps)) {
            keep(getSwap(cell, place));
        }
    }
}

std::vector<Candidate> FastDetailedPlacer::getGlobalCandidates(std::size_t cell) const {
    const BBox region = getOptimalRegion(cell);
    std::vector<Candidate> found;
    if (region.contains(solution.getPosition(cell))) {
        return found;
    }
    const double centre = region.getCenter().y;
    const auto above = std::ranges::lower_bound(rows, centre, {}, &Row::coordinate);
    std::size_t visited = 0;
    visitNearestRows(
        rows.size(), static_cast<std::size_t>(above - rows.begin()), TieBreak::Below,
        [&](std::size_t r) {
            return std::abs(rows[r].coordinate - centre);
        },
        [&](double distance) {
            return visited == 0 ||
                   (visited < opts.globalRows && distance <= 0.5 * region.getHeight() + eps);
        },
        [&](std::size_t r) {
            ++visited;
            for (std::size_t s = firstSegmentOfRow[r]; s < firstSegmentOfRow[r + 1]; ++s) {
                addCandidates(found, cell, s, region.getX(), opts.globalReach);
            }
        });
    return found;
}

std::vector<Candidate> FastDetailedPlacer::getVerticalCandidates(std::size_t cell) const {
    const Interval region = getOptimalRegion(cell).getY();
    const Point position = solution.getPosition(cell);
    const std::size_t row = segments[segmentOf[cell]].row;
    std::vector<Candidate> found;
    const bool goesUp = position.y < region.start - eps && row + 1 < rows.size();
    const bool goesDown = position.y > region.end + eps && row > 0;
    if (goesUp || goesDown) {
        const double reach = opts.verticalRange * db.getRowHeight();
        const std::size_t next = goesUp ? row + 1 : row - 1;
        for (std::size_t s = firstSegmentOfRow[next]; s < firstSegmentOfRow[next + 1]; ++s) {
            addCandidates(found, cell, s, Interval(position.x - reach, position.x + reach),
                          opts.verticalReach);
        }
    }
    return found;
}

Window FastDetailedPlacer::getWindow(const Place &place, double growth) const {
    const Segment &segment = segments[place.segment];
    const std::size_t numCells = segment.cells.size();
    std::size_t first = place.index - std::min(place.index, opts.windowReach);
    std::size_t last = std::min(numCells, place.index + 1 + opts.windowReach);
    double free = 0.0;
    for (std::size_t gap = first; gap <= last; ++gap) {
        free += getGap(segment, gap).getLength();
    }
    while (free < growth - eps && (first > 0 || last < numCells)) {
        if (first > 0) {
            free += getGap(segment, --first).getLength();
        }
        if (last < numCells) {
            free += getGap(segment, ++last).getLength();
        }
    }
    return {.segment = place.segment, .first = first, .last = last, .growth = growth};
}

Proposal FastDetailedPlacer::getExchange(std::size_t cell, const Candidate &candidate) const {
    const auto &[benefit, target, partner] = candidate;
    const Place home = getPlace(cell);
    const double growth = getWidth(cell) - (partner == none ? 0.0 : getWidth(partner));
    const Window filled = getWindow(target, growth);
    const Window vacated = getWindow(home, -growth);
    Proposal proposal{.windows = {filled, vacated}};
    if (target.segment == home.segment) {
        proposal.windows = {{.segment = home.segment,
                             .first = std::min(filled.first, vacated.first),
                             .last = std::max(filled.last, vacated.last)}};
    }
    for (Window &window : proposal.windows) {
        const Segment &row = segments[window.segment];
        double width = 0.0;
        const auto add = [&](std::size_t c, double x) {
            if (c != none) {
                proposal.moves.push_back({.cell = c, .position = Point(x, row.y)});
                width += getWidth(c);
                ++window.numCells;
            }
        };
        for (std::size_t k = window.first; k <= window.last; ++k) {
            if (window.segment == target.segment && k == target.index) {
                add(cell, getGap(row, k).end);
            }
            if (k < window.last && row.cells[k] != partner) {
                add(row.cells[k] == cell ? partner : row.cells[k], solution.x[row.cells[k]]);
            }
        }
        window.x = Interval(getGap(row, window.first).start, getGap(row, window.last).end);
        if (width > row.sites.getRoom(window.x) + eps) {
            return {};
        }
    }
    return proposal;
}

void FastDetailedPlacer::cluster(const Window &window, std::size_t firstMove, Trial &trial) const {
    struct Cluster {
        CentralBounds bounds;
        double width = 0.0;
        double x = 0.0;
        std::size_t first = 0;
    };
    const WindowNets nets = boxes.getWindowNets(trial, firstMove, window.numCells);
    const std::span<const Move> cells =
        std::span(trial.getMoves()).subspan(firstMove, window.numCells);
    const SiteGrid &sites = segments[window.segment].sites;
    std::vector<Cluster> clusters;
    const auto add = [&](Cluster cluster) {
        const double wanted =
            cluster.bounds.empty() ? cells[cluster.first].position.x : cluster.bounds.getMedian();
        cluster.x = sites.getClampedSite(wanted, cluster.width, window.x);
        clusters.push_back(cluster);
    };
    const auto isTooClose = [&clusters] {
        const std::size_t last = clusters.size() - 1;
        return last > 0 && clusters[last - 1].x + clusters[last - 1].width > clusters[last].x + eps;
    };
    for (std::size_t k = 0; k < cells.size(); ++k) {
        std::vector<double> bounds = nets.getBounds(k, window.x);
        add({.bounds = CentralBounds(bounds), .width = getWidth(cells[k].cell), .first = k});
        while (isTooClose()) {
            const Cluster right = clusters.back();
            clusters.pop_back();
            Cluster merged = clusters.back();
            clusters.pop_back();
            merged.bounds.merge(right.bounds, merged.width);
            merged.width += right.width;
            add(merged);
        }
    }
    for (std::size_t m = 0; m < clusters.size(); ++m) {
        const std::size_t end = m + 1 < clusters.size() ? clusters[m + 1].first : cells.size();
        double x = clusters[m].x;
        for (std::size_t k = clusters[m].first; k < end; ++k) {
            trial.setX(firstMove + k, x);
            x += getWidth(cells[k].cell);
        }
    }
}

std::vector<Move> FastDetailedPlacer::getBestOrder(std::span<const std::size_t> cells,
                                                   Trial &trial) const {
    struct Prefix {
        double cost = infinity;
        double end = 0.0;
        std::uint32_t lastCell = 0;
    };
    trial.clear();
    for (const std::size_t c : cells) {
        trial.add({.cell = c, .position = solution.getPosition(c)});
    }
    const WindowNets nets = boxes.getWindowNets(trial, 0, cells.size());
    std::vector<std::uint32_t> cellsOfNet(nets.nets.size(), 0);
    std::vector<double> widths;
    for (std::uint32_t k = 0; k < cells.size(); ++k) {
        for (const PinInWindow &pin : nets.getPinsOf(k)) {
            cellsOfNet[pin.net] |= 1U << k;
        }
        widths.push_back(k + 1 < cells.size() ? solution.x[cells[k + 1]] - solution.x[cells[k]]
                                              : getWidth(cells[k]));
    }
    std::vector<Prefix> prefixes(std::size_t{1} << cells.size());
    prefixes.front() = {.cost = 0.0, .end = solution.x[cells.front()]};
    for (std::uint32_t placed = 0; placed + 1 < prefixes.size(); ++placed) {
        for (std::uint32_t k = 0; k < cells.size(); ++k) {
            const std::uint32_t longer = placed | (1U << k);
            if (longer == placed) {
                continue;
            }
            auto [cost, x, lastCell] = prefixes[placed];
            for (const auto &[net, offset] : nets.getPinsOf(k)) {
                const Interval &outside = nets.nets[net].outside;
                if ((cellsOfNet[net] & placed) == 0) {
                    cost -= std::min(outside.start, x + offset.start);
                }
                if ((cellsOfNet[net] & ~longer) == 0) {
                    cost += std::max(outside.end, x + offset.end);
                }
            }
            if (cost < prefixes[longer].cost) {
                prefixes[longer] = {.cost = cost, .end = x + widths[k], .lastCell = k};
            }
        }
    }
    std::vector<Move> ordered;
    for (std::uint32_t placed = static_cast<std::uint32_t>(prefixes.size()) - 1; placed != 0;) {
        const std::size_t cell = cells[prefixes[placed].lastCell];
        placed &= ~(1U << prefixes[placed].lastCell);
        ordered.push_back(
            {.cell = cell, .position = Point(prefixes[placed].end, solution.y[cell])});
    }
    std::ranges::reverse(ordered);
    return ordered;
}

void FastDetailedPlacer::evaluate(Proposal &proposal, Trial &trial) const {
    trial.clear();
    for (const Move &move : proposal.moves) {
        trial.add(move);
    }
    std::size_t firstMove = 0;
    for (const Window &window : proposal.windows) {
        cluster(window, firstMove, trial);
        firstMove += window.numCells;
    }
    proposal.gain = -boxes.getDelta(trial);
    proposal.moves = trial.getMoves();
    proposal.netChanges = trial.getNetChanges();
}

Proposal FastDetailedPlacer::getMoveProposal(std::size_t cell, std::vector<Candidate> candidates,
                                             Trial &trial) const {
    std::ranges::stable_sort(candidates, std::ranges::greater{}, &Candidate::benefit);
    Proposal best;
    for (const Candidate &candidate : candidates | std::views::take(opts.verifiedCandidates)) {
        Proposal proposal = getExchange(cell, candidate);
        evaluate(proposal, trial);
        if (proposal.gain > best.gain) {
            best = std::move(proposal);
        }
    }
    return best;
}

Proposal FastDetailedPlacer::getReorderProposal(const Place &first, Trial &trial) const {
    const std::span cells = std::span(segments[first.segment].cells).subspan(first.index);
    const std::span group =
        cells.first(std::min({opts.reorderWindow, maxReorderWindow, cells.size()}));
    Proposal proposal{.windows = {{.segment = first.segment,
                                   .x = Interval(solution.x[group.front()], getRight(group.back())),
                                   .numCells = group.size()}},
                      .moves = getBestOrder(group, trial)};
    if (std::ranges::equal(proposal.moves, group, {}, &Move::cell)) {
        return {};
    }
    evaluate(proposal, trial);
    return proposal;
}

Proposal FastDetailedPlacer::getClusterProposal(std::size_t segment, Trial &trial) const {
    const Segment &row = segments[segment];
    if (row.cells.empty() || row.room < -eps) {
        return {};
    }
    Proposal proposal{.windows = {{.segment = segment, .x = row.x, .numCells = row.cells.size()}}};
    for (const std::size_t c : row.cells) {
        proposal.moves.push_back({.cell = c, .position = solution.getPosition(c)});
    }
    evaluate(proposal, trial);
    if (isOverlapping(row)) {
        proposal.gain = infinity;
    }
    return proposal;
}

bool FastDetailedPlacer::isStale(const Proposal &proposal) const {
    return std::ranges::any_of(proposal.windows, [this](const Window &window) {
        return std::ranges::any_of(segments[window.segment].changed, [&window](const Interval &x) {
            return x.start < window.x.end && x.end > window.x.start;
        });
    });
}

void FastDetailedPlacer::commit(const Proposal &proposal) {
    auto move = proposal.moves.begin();
    for (const Window &window : proposal.windows) {
        Segment &segment = segments[window.segment];
        const auto first = segment.cells.begin() +
                           static_cast<std::ptrdiff_t>(getIndexAt(segment, window.x.start));
        const auto last =
            segment.cells.begin() + static_cast<std::ptrdiff_t>(getIndexAt(segment, window.x.end));
        std::vector<std::size_t> arranged;
        for (std::size_t k = 0; k < window.numCells; ++k, ++move) {
            arranged.push_back(move->cell);
            segmentOf[move->cell] = window.segment;
        }
        segment.cells.insert(segment.cells.erase(first, last), arranged.begin(), arranged.end());
        segment.room -= window.growth;
        segment.changed.push_back(window.x);
        changedSegments.push_back(window.segment);
    }
    boxes.commit(proposal.netChanges, proposal.moves);
    ++numChanges;
}

template <typename Item, typename GetProposal>
std::vector<Item> FastDetailedPlacer::commitProposals(const std::vector<Item> &items,
                                                      GetProposal getProposal) {
    std::vector<Proposal> proposals(items.size());
    boxes.refresh();
    parallelFor(
        items.size(),
        [&](std::size_t k) {
            proposals[k] = getProposal(items[k], trials.local());
        },
        1);
    std::vector<Item> stale;
    Trial &trial = trials.local();
    for (std::size_t k = 0; k < items.size(); ++k) {
        const Proposal &proposal = proposals[k];
        if (proposal.gain <= eps) {
            continue;
        }
        if (isStale(proposal)) {
            stale.push_back(items[k]);
            continue;
        }
        trial.clear();
        for (const Move &move : proposal.moves) {
            trial.add(move);
        }
        if (proposal.gain == infinity || boxes.getDeltaNow(proposal.netChanges, trial) < -eps) {
            commit(proposal);
        }
    }
    for (const std::size_t s : changedSegments) {
        segments[s].changed.clear();
    }
    changedSegments.clear();
    return stale;
}

void FastDetailedPlacer::sweep(GetCandidates getCandidates) {
    const std::size_t numBatches =
        std::max(movable.size() / std::max<std::size_t>(1, opts.parallelBatch), minBatches);
    std::vector<std::size_t> batch;
    for (std::size_t b = 0; b < numBatches || !batch.empty(); ++b) {
        for (std::size_t k = b; b < numBatches && k < movable.size(); k += numBatches) {
            batch.push_back(movable[k]);
        }
        batch = commitProposals(batch, [&](std::size_t cell, Trial &trial) {
            return getMoveProposal(cell, (this->*getCandidates)(cell), trial);
        });
    }
}

void FastDetailedPlacer::swapGlobally() {
    sweep(&FastDetailedPlacer::getGlobalCandidates);
}

void FastDetailedPlacer::swapVertically() {
    sweep(&FastDetailedPlacer::getVerticalCandidates);
}

void FastDetailedPlacer::reorderLocally() {
    const std::size_t size = std::min(opts.reorderWindow, maxReorderWindow);
    for (std::size_t offset = 0; offset < size; offset += std::max<std::size_t>(1, size / 2)) {
        std::vector<Place> groups;
        for (std::size_t s = 0; s < segments.size(); ++s) {
            for (std::size_t k = offset; k + 1 < segments[s].cells.size(); k += size) {
                groups.push_back({.segment = s, .index = k});
            }
        }
        commitProposals(groups, [this](const Place &first, Trial &trial) {
            return getReorderProposal(first, trial);
        });
    }
}

void FastDetailedPlacer::clusterSegments() {
    std::vector<std::size_t> all(segments.size());
    std::iota(all.begin(), all.end(), std::size_t{0});
    commitProposals(all, [this](std::size_t segment, Trial &trial) {
        return getClusterProposal(segment, trial);
    });
}

void FastDetailedPlacer::run(Technique &technique, std::size_t pass) {
    if (!(opts.*technique.isEnabled)) {
        return;
    }
    const ScopedTimer timer(std::format("fastdp {}", technique.name));
    const std::size_t changesBefore = numChanges;
    const double hpwlBefore = hpwl;
    (this->*technique.run)();
    hpwl = db.getHpwl(solution);
    technique.numChanges += numChanges - changesBefore;
    technique.hpwlChange += hpwl - hpwlBefore;
    writeFrame(std::format("{} - pass {}", technique.name, pass));
}

void FastDetailedPlacer::place() {
    writeFrame("Input - legal placement");
    run(techniques.back(), 0);
    bool isImproving = true;
    for (std::size_t pass = 1; pass <= opts.maxIterations && isImproving; ++pass) {
        const double before = hpwl;
        for (Technique &technique : techniques) {
            run(technique, pass);
        }
        isImproving = before - hpwl >= opts.minImprovement * before;
    }
    report();
}

void FastDetailedPlacer::report() const {
    const double hpwlBefore = db.getHpwl();
    const auto getShare = [hpwlBefore](double change) {
        return std::format("{:+.2f}%", hpwlBefore > 0.0 ? 100.0 * change / hpwlBefore : 0.0);
    };
    ReportTable table("Detailed placement (FastDP)");
    table.setHeaders({"technique", "changes", "HPWL change"});
    for (const Technique &technique : techniques) {
        table.addRow({std::string(technique.name), std::to_string(technique.numChanges),
                      getShare(technique.hpwlChange)});
    }
    table.addRow({"total", std::to_string(numChanges), getShare(hpwl - hpwlBefore)});
    table.emit();
}

void FastDetailedPlacer::writeFrame(const std::string &note) {
    if (!onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = frameStep++;
    info.hpwl = hpwl;
    info.hpwlInitial = db.getHpwl();
    info.mandatory = true;
    onFrame(solution, info);
}

Solution runFastdp(const ktDM &db, const FastdpOptions &options, const ProgressHooks &hooks) {
    const ScopedTimer timer("fastdp");
    FastDetailedPlacer placer(db, options, hooks.onFrame);
    placer.place();
    return placer.getSolution();
}

}  // namespace ktplace::fastdp
