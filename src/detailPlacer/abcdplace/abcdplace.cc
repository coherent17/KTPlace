#include "detailPlacer/abcdplace/abcdplace.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "detailPlacer/abcdplace/abcdplace_options.h"
#include "geometry/kt_geometry.h"
#include "solver/assignment/kt_assignment.h"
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
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::abcdplace {

namespace {

constexpr double eps = 1e-6;
constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
constexpr std::size_t largestWindow = 6;

struct NetWithoutCell {
    NetOfCell net;
    BBox others;
};

struct NetInWindow {
    std::uint32_t netId = none;
    Interval others;
    std::array<Interval, largestWindow> pins = {};
};

struct Arrival {
    std::uint32_t cell = none;
    std::uint32_t segment = none;
    std::size_t index = 0;
    Point position;
};

struct Exchange {
    double gain = eps;
    std::uint32_t segment = none;
    double x = 0.0;
    std::uint32_t partner = none;
    double partnerX = 0.0;
};

struct Search {
    std::uint32_t cell = none;
    std::vector<NetWithoutCell> nets;
    Interval space;
    Point target = {};
    Exchange best = {};
};

struct Step {
    std::string technique;
    std::size_t numChanges = 0;
    double hpwl = 0.0;
};

constexpr Interval emptyInterval = BBox::getEmpty().getX();

Interval getUnion(const Interval &a, const Interval &b) {
    return Interval(std::min(a.start, b.start), std::max(a.end, b.end));
}

bool isStrictlyInside(const BBox &inner, const BBox &outer) {
    return inner.lowerLeft.x > outer.lowerLeft.x && inner.lowerLeft.y > outer.lowerLeft.y &&
           inner.upperRight.x < outer.upperRight.x && inner.upperRight.y < outer.upperRight.y;
}

double getLengthWith(BBox box, const NetOfCell &net, const Point &position) {
    box.extend(net.pins.getShifted(position));
    return box.getHalfPerimeter();
}

double getMedian(std::vector<double> &bounds) {
    const auto middle = bounds.begin() + std::ssize(bounds) / 2;
    std::ranges::nth_element(bounds, middle);
    return Interval(*std::max_element(bounds.begin(), middle), *middle).getCenter();
}

template <typename Visit>
void walkSpiral(std::int64_t reach, Visit visit) {
    visit(0, 0);
    for (std::int64_t ring = 1; ring <= reach; ++ring) {
        for (std::int64_t step = -ring; step < ring; ++step) {
            visit(step, -ring);
            visit(ring, step);
            visit(-step, ring);
            visit(-ring, -step);
        }
    }
}

}  // namespace

class AbcdPlacer {
public:
    AbcdPlacer(const ktDM &database, const AbcdplaceOptions &options,
               const ProgressHooks &callbacks);

    [[nodiscard]] Solution place();

private:
    void finishStep(const std::string &technique, std::size_t numChanges);
    void report() const;

    std::size_t reorderCells();
    [[nodiscard]] std::vector<std::vector<std::uint32_t>> getIndependentSegments() const;
    std::size_t reorderSegment(RowSegment &segment);
    bool reorderWindow(std::span<std::uint32_t> window);
    [[nodiscard]] std::vector<NetInWindow> getNetsIn(std::span<const std::uint32_t> window) const;

    std::size_t matchCells();
    [[nodiscard]] std::vector<std::uint32_t> getIndependentCells();
    [[nodiscard]] std::vector<std::vector<std::uint32_t>> getSets(
        std::span<const std::uint32_t> cells) const;
    void addSets(std::span<const std::uint32_t> cells,
                 std::vector<std::vector<std::uint32_t>> &sets) const;
    [[nodiscard]] std::vector<Arrival> getArrivals(std::span<const std::uint32_t> set) const;

    std::size_t swapCells();
    [[nodiscard]] Exchange getBestExchange(std::uint32_t cell) const;
    void searchSegment(Search &search, std::uint32_t segment, const Interval &range) const;
    void tryExchange(Search &search, std::uint32_t segment, const Interval &space,
                     std::uint32_t partner) const;
    [[nodiscard]] double getPartnerGain(const Search &search, const Point &searchedTo,
                                        std::uint32_t partner, const Point &partnerTo) const;
    [[nodiscard]] bool isStillPossible(std::uint32_t cell, const Exchange &exchange) const;
    void leaveRow(std::uint32_t cell);
    void enterRow(std::uint32_t cell, std::uint32_t segment, double x);

    void measureNets();
    [[nodiscard]] BBox getBoxWithout(std::uint32_t cell, const NetOfCell &net, const BBox &box,
                                     std::uint32_t alsoWithout = none) const;
    [[nodiscard]] std::vector<NetWithoutCell> getNetsWithout(std::uint32_t cell) const;
    [[nodiscard]] std::vector<std::uint32_t> getCellsInRandomOrder();
    [[nodiscard]] std::size_t getIndexAt(const RowSegment &segment, double x) const;
    [[nodiscard]] std::size_t getIndexOf(std::uint32_t cell) const {
        return getIndexAt(segments[segmentOf[cell]], solution.x[cell]);
    }
    [[nodiscard]] Interval getSpace(const RowSegment &segment, std::size_t first,
                                    std::size_t last) const;
    [[nodiscard]] Interval getSpaceOf(std::uint32_t cell) const {
        const std::size_t index = getIndexOf(cell);
        return getSpace(segments[segmentOf[cell]], index, index + 1);
    }
    [[nodiscard]] double getRight(std::uint32_t cell) const {
        return solution.x[cell] + widths[cell];
    }
    [[nodiscard]] Point getPosition(const Pin &pin) const {
        return Point(solution.x[pin.cellId] + pin.offset.x, solution.y[pin.cellId] + pin.offset.y);
    }
    [[nodiscard]] bool isLarge(std::uint32_t net) const {
        return graph.getNetPins(net).size() > opts.largestNet;
    }

    const ktDM &db;
    const AbcdplaceOptions &opts;
    const ProgressHooks &hooks;
    const Graph &graph = db.getGraph();
    const NetsByCell netsByCell{graph};
    const double rowHeight = db.getRowHeight();
    std::vector<double> widths;
    std::vector<RowSegment> segments = db.getRowSegments();
    std::vector<std::uint32_t> segmentOf;
    std::vector<std::uint32_t> cellsInRows;
    Solution solution = db.getSolution();
    std::vector<BBox> netBoxes;
    std::mt19937_64 random;
    std::vector<Step> steps;
};

AbcdPlacer::AbcdPlacer(const ktDM &database, const AbcdplaceOptions &options,
                       const ProgressHooks &callbacks)
    : db(database),
      opts(options),
      hooks(callbacks),
      segmentOf(graph.getNumCells(), none),
      netBoxes(graph.getNumNets()) {
    for (const Vertex &cell : graph.getCells()) {
        widths.push_back(cell.width);
    }
    for (std::uint32_t s = 0; s < segments.size(); ++s) {
        for (const std::uint32_t cell : segments[s].cells) {
            segmentOf[cell] = s;
            cellsInRows.push_back(cell);
        }
    }
}

Solution AbcdPlacer::place() {
    finishStep("input", 0);
    finishStep("local reordering", reorderCells());
    for (std::size_t round = 0; round < opts.maxMatchings; ++round) {
        const double before = steps.back().hpwl;
        finishStep("independent set matching", matchCells());
        if (before - steps.back().hpwl < opts.minImprovement * before) {
            break;
        }
    }
    finishStep("global swap", swapCells());
    finishStep("local reordering", reorderCells());
    report();
    return std::move(solution);
}

void AbcdPlacer::finishStep(const std::string &technique, std::size_t numChanges) {
    measureNets();
    steps.push_back(
        {.technique = technique, .numChanges = numChanges, .hpwl = db.getHpwl(solution)});
    hooks.showFrame(solution, {.note = "ABCDPlace - " + technique});
}

void AbcdPlacer::report() const {
    const auto getChange = [](double before, double after) {
        return std::format("{:+.3f}%", before > 0.0 ? 100.0 * (after / before - 1.0) : 0.0);
    };
    ReportTable table("Detailed placement (ABCDPlace)");
    table.setHeaders({"technique", "changes", "HPWL", "change"});
    std::size_t numChanges = 0;
    for (std::size_t s = 0; s < steps.size(); ++s) {
        const auto &[technique, changes, hpwl] = steps[s];
        table.addRow({technique, std::to_string(changes), std::format("{:.6e}", hpwl),
                      getChange(steps[s > 0 ? s - 1 : 0].hpwl, hpwl)});
        numChanges += changes;
    }
    table.addRow({"total", std::to_string(numChanges), std::format("{:.6e}", steps.back().hpwl),
                  getChange(steps.front().hpwl, steps.back().hpwl)});
    table.emit();
}

std::size_t AbcdPlacer::reorderCells() {
    const ScopedTimer timer("abcdplace-reorder");
    std::vector<std::size_t> numChanges(segments.size());
    for (const std::vector<std::uint32_t> &group : getIndependentSegments()) {
        parallelFor(
            group.size(),
            [&](std::size_t k) {
                numChanges[group[k]] = reorderSegment(segments[group[k]]);
            },
            1);
    }
    return std::accumulate(numChanges.begin(), numChanges.end(), std::size_t{0});
}

std::vector<std::vector<std::uint32_t>> AbcdPlacer::getIndependentSegments() const {
    std::vector<std::uint32_t> lastGroupOfNet(graph.getNumNets(), none);
    std::vector<std::vector<std::uint32_t>> groups;
    std::vector<std::uint32_t> waiting(segments.size());
    std::ranges::iota(waiting, 0U);
    while (!waiting.empty()) {
        const auto group = static_cast<std::uint32_t>(groups.size());
        const auto isConnected = [&](std::uint32_t cell) {
            return std::ranges::any_of(netsByCell.getNets(cell), [&](const NetOfCell &net) {
                return lastGroupOfNet[net.netId] == group;
            });
        };
        std::vector<std::uint32_t> connected;
        std::vector<std::uint32_t> &independent = groups.emplace_back();
        for (const std::uint32_t s : waiting) {
            if (std::ranges::any_of(segments[s].cells, isConnected)) {
                connected.push_back(s);
                continue;
            }
            independent.push_back(s);
            for (const std::uint32_t cell : segments[s].cells) {
                for (const NetOfCell &net : netsByCell.getNets(cell)) {
                    lastGroupOfNet[net.netId] = isLarge(net.netId) ? none : group;
                }
            }
        }
        waiting = std::move(connected);
    }
    return groups;
}

std::size_t AbcdPlacer::reorderSegment(RowSegment &segment) {
    const std::size_t size = std::min({opts.window, largestWindow, segment.cells.size()});
    std::size_t numChanges = 0;
    for (std::size_t first = 0; size > 1 && first + size <= segment.cells.size(); ++first) {
        numChanges += reorderWindow(std::span(segment.cells).subspan(first, size)) ? 1 : 0;
    }
    return numChanges;
}

bool AbcdPlacer::reorderWindow(std::span<std::uint32_t> window) {
    const std::vector<NetInWindow> nets = getNetsIn(window);
    const auto getLength = [&](const std::array<double, largestWindow> &x) {
        double length = 0.0;
        for (const NetInWindow &net : nets) {
            Interval span = net.others;
            for (std::size_t k = 0; k < window.size(); ++k) {
                const Interval &pins = net.pins[k];
                span = getUnion(span, Interval(x[k] + pins.start, x[k] + pins.end));
            }
            length += span.getLength();
        }
        return length;
    };
    std::array<double, largestWindow> x{};
    for (std::size_t k = 0; k < window.size(); ++k) {
        x[k] = solution.x[window[k]];
    }
    const double left = x[0];
    double shortest = getLength(x) - eps;
    std::array<std::uint8_t, largestWindow> order{};
    std::ranges::iota(order, std::uint8_t{0});
    auto bestX = x;
    auto bestOrder = order;
    bool isBetter = false;
    do {
        double next = left;
        for (std::size_t k = 0; k < window.size(); ++k) {
            x[order[k]] = next;
            next += widths[window[order[k]]];
        }
        if (const double length = getLength(x); length < shortest) {
            shortest = length;
            bestX = x;
            bestOrder = order;
            isBetter = true;
        }
    } while (std::next_permutation(order.begin(), order.begin() + std::ssize(window)));
    if (isBetter) {
        const std::vector<std::uint32_t> cells(window.begin(), window.end());
        for (std::size_t k = 0; k < cells.size(); ++k) {
            window[k] = cells[bestOrder[k]];
            solution.x[cells[k]] = bestX[k];
        }
    }
    return isBetter;
}

std::vector<NetInWindow> AbcdPlacer::getNetsIn(std::span<const std::uint32_t> window) const {
    std::vector<NetInWindow> nets;
    for (std::size_t k = 0; k < window.size(); ++k) {
        for (const NetOfCell &own : netsByCell.getNets(window[k])) {
            if (isLarge(own.netId)) {
                continue;
            }
            auto net = std::ranges::find(nets, own.netId, &NetInWindow::netId);
            if (net == nets.end()) {
                net = nets.insert(nets.end(), {.netId = own.netId, .others = emptyInterval});
                net->pins.fill(emptyInterval);
                for (const Pin &pin : graph.getNetPins(own.netId)) {
                    if (!std::ranges::contains(window, pin.cellId)) {
                        const double x = getPosition(pin).x;
                        net->others = getUnion(net->others, Interval(x, x));
                    }
                }
            }
            net->pins[k] = own.pins.getX();
        }
    }
    return nets;
}

std::size_t AbcdPlacer::matchCells() {
    const ScopedTimer timer("abcdplace-match");
    const std::vector<std::vector<std::uint32_t>> sets = getSets(getIndependentCells());
    std::vector<std::vector<Arrival>> arrivals(sets.size());
    parallelFor(
        sets.size(),
        [&](std::size_t s) {
            arrivals[s] = getArrivals(sets[s]);
        },
        1);
    std::size_t numChanges = 0;
    for (const std::vector<Arrival> &set : arrivals) {
        for (const auto &[cell, segment, index, position] : set) {
            segments[segment].cells[index] = cell;
            segmentOf[cell] = segment;
            solution.x[cell] = position.x;
            solution.y[cell] = position.y;
        }
        numChanges += set.size();
    }
    return numChanges;
}

std::vector<std::uint32_t> AbcdPlacer::getIndependentCells() {
    std::vector<bool> isTaken(graph.getNumNets());
    std::vector<std::uint32_t> independent;
    for (const std::uint32_t cell : getCellsInRandomOrder()) {
        const std::span<const NetOfCell> nets = netsByCell.getNets(cell);
        const bool isConnected = std::ranges::any_of(nets, [&](const NetOfCell &net) {
            return isTaken[net.netId];
        });
        if (isConnected || nets.empty()) {
            continue;
        }
        independent.push_back(cell);
        for (const NetOfCell &net : nets) {
            isTaken[net.netId] = !isLarge(net.netId);
        }
    }
    return independent;
}

std::vector<std::vector<std::uint32_t>> AbcdPlacer::getSets(
    std::span<const std::uint32_t> cells) const {
    std::map<std::pair<int, double>, std::vector<std::uint32_t>> cellsByRegionAndWidth;
    for (const std::uint32_t cell : cells) {
        cellsByRegionAndWidth[{segments[segmentOf[cell]].region, widths[cell]}].push_back(cell);
    }
    std::vector<std::vector<std::uint32_t>> sets;
    for (const auto &[kind, exchangeable] : cellsByRegionAndWidth) {
        addSets(exchangeable, sets);
    }
    return sets;
}

void AbcdPlacer::addSets(std::span<const std::uint32_t> cells,
                         std::vector<std::vector<std::uint32_t>> &sets) const {
    constexpr double cellsPerBin = 4.0;
    constexpr std::int64_t reach = 8;
    const BBox die = db.getPlacementDieBox();
    const auto numBins = static_cast<std::int64_t>(
        std::ceil(std::sqrt(static_cast<double>(cells.size()) / cellsPerBin)));
    const auto getBin = [numBins](double position, const Interval &range) {
        const double share = (position - range.start) / range.getLength();
        return std::clamp<std::int64_t>(
            static_cast<std::int64_t>(share * static_cast<double>(numBins)), 0, numBins - 1);
    };
    std::vector<std::vector<std::uint32_t>> bins(static_cast<std::size_t>(numBins * numBins));
    const auto getCellsIn = [&](std::int64_t column, std::int64_t row) {
        return &bins[static_cast<std::size_t>(row * numBins + column)];
    };
    const auto getColumn = [&](std::uint32_t cell) {
        return getBin(solution.x[cell], die.getX());
    };
    const auto getRow = [&](std::uint32_t cell) {
        return getBin(solution.y[cell], die.getY());
    };
    for (const std::uint32_t cell : cells) {
        getCellsIn(getColumn(cell), getRow(cell))->push_back(cell);
    }
    for (const std::uint32_t seed : cells) {
        const std::int64_t column = getColumn(seed);
        const std::int64_t row = getRow(seed);
        if (getCellsIn(column, row)->empty()) {
            continue;
        }
        std::vector<std::uint32_t> set;
        walkSpiral(reach, [&](std::int64_t right, std::int64_t up) {
            const std::int64_t x = column + right;
            const std::int64_t y = row + up;
            if (x < 0 || y < 0 || x >= numBins || y >= numBins) {
                return;
            }
            std::vector<std::uint32_t> &bin = *getCellsIn(x, y);
            while (!bin.empty() && set.size() < opts.setSize) {
                set.push_back(bin.back());
                bin.pop_back();
            }
        });
        if (set.size() > 1) {
            sets.push_back(std::move(set));
        }
    }
}

std::vector<Arrival> AbcdPlacer::getArrivals(std::span<const std::uint32_t> set) const {
    std::vector<double> lengths;
    lengths.reserve(set.size() * set.size());
    for (const std::uint32_t cell : set) {
        const std::vector<NetWithoutCell> nets = getNetsWithout(cell);
        for (const std::uint32_t owner : set) {
            const Point position = solution.getPosition(owner);
            double length = 0.0;
            for (const auto &[net, others] : nets) {
                length += getLengthWith(others, net, position);
            }
            lengths.push_back(length);
        }
    }
    const std::vector<std::size_t> newPlaces = solver::solveAssignment(lengths, set.size());
    std::vector<Arrival> arrivals;
    double gain = 0.0;
    for (std::size_t i = 0; i < set.size(); ++i) {
        const std::uint32_t owner = set[newPlaces[i]];
        if (owner != set[i]) {
            gain += lengths[i * set.size() + i] - lengths[i * set.size() + newPlaces[i]];
            arrivals.push_back({.cell = set[i],
                                .segment = segmentOf[owner],
                                .index = getIndexOf(owner),
                                .position = solution.getPosition(owner)});
        }
    }
    return gain > eps ? arrivals : std::vector<Arrival>();
}

std::size_t AbcdPlacer::swapCells() {
    const ScopedTimer timer("abcdplace-swap");
    const std::vector<std::uint32_t> cells = getCellsInRandomOrder();
    std::vector<Exchange> exchanges(opts.batchSize);
    std::vector<std::uint32_t> lastBatchOfNet(graph.getNumNets(), none);
    std::size_t numChanges = 0;
    std::uint32_t batch = 0;
    const auto isOutdated = [&](const NetOfCell &net) {
        return lastBatchOfNet[net.netId] == batch;
    };
    for (const auto searched : cells | std::views::chunk(std::ssize(exchanges))) {
        parallelFor(
            searched.size(),
            [&](std::size_t k) {
                exchanges[k] = getBestExchange(searched[k]);
            },
            4);
        for (std::size_t k = 0; k < searched.size(); ++k) {
            const auto &[gain, segment, x, partner, partnerX] = exchanges[k];
            const std::uint32_t cell = searched[k];
            const std::span<const NetOfCell> nets = netsByCell.getNets(cell);
            const std::span<const NetOfCell> partnerNets =
                partner == none ? std::span<const NetOfCell>() : netsByCell.getNets(partner);
            if (segment == none || std::ranges::any_of(nets, isOutdated) ||
                std::ranges::any_of(partnerNets, isOutdated) ||
                !isStillPossible(cell, exchanges[k])) {
                continue;
            }
            const std::uint32_t home = segmentOf[cell];
            leaveRow(cell);
            if (partner != none) {
                leaveRow(partner);
                enterRow(partner, home, partnerX);
            }
            enterRow(cell, segment, x);
            for (const std::span<const NetOfCell> changed : {nets, partnerNets}) {
                for (const NetOfCell &net : changed) {
                    lastBatchOfNet[net.netId] = batch;
                }
            }
            ++numChanges;
        }
        ++batch;
    }
    return numChanges;
}

Exchange AbcdPlacer::getBestExchange(std::uint32_t cell) const {
    Search search{.cell = cell, .nets = getNetsWithout(cell), .space = getSpaceOf(cell)};
    if (search.nets.empty()) {
        return search.best;
    }
    std::vector<double> boundsOfX;
    std::vector<double> boundsOfY;
    for (const auto &[net, others] : search.nets) {
        boundsOfX.push_back(others.lowerLeft.x - net.pins.lowerLeft.x);
        boundsOfX.push_back(others.upperRight.x - net.pins.upperRight.x);
        boundsOfY.push_back(others.lowerLeft.y - net.pins.lowerLeft.y);
        boundsOfY.push_back(others.upperRight.y - net.pins.upperRight.y);
    }
    search.target = Point(getMedian(boundsOfX), getMedian(boundsOfY));
    const int region = segments[segmentOf[cell]].region;
    db.getConstraints().clampToRegion(region, search.target);
    const double reach = 0.5 * opts.searchRows * rowHeight;
    const Interval x(search.target.x - reach, search.target.x + reach);
    auto segment = std::ranges::lower_bound(segments, search.target.y - reach, {}, &RowSegment::y);
    for (; segment != segments.end() && segment->y < search.target.y + reach; ++segment) {
        if (segment->region == region && segment->x.start < x.end && segment->x.end > x.start) {
            searchSegment(search, static_cast<std::uint32_t>(segment - segments.begin()), x);
        }
    }
    return search.best;
}

void AbcdPlacer::searchSegment(Search &search, std::uint32_t segment, const Interval &range) const {
    const RowSegment &row = segments[segment];
    for (std::size_t k = getIndexAt(row, range.start);; ++k) {
        tryExchange(search, segment, getSpace(row, k, k), none);
        if (k == row.cells.size() || solution.x[row.cells[k]] > range.end) {
            break;
        }
        tryExchange(search, segment, getSpace(row, k, k + 1), row.cells[k]);
    }
}

void AbcdPlacer::tryExchange(Search &search, std::uint32_t segment, const Interval &space,
                             std::uint32_t partner) const {
    const auto &[cell, nets, home, target, best] = search;
    const bool isBesideHome = segment == segmentOf[cell] &&
                              (space.start == getRight(cell) || space.end == solution.x[cell]);
    if (partner == cell || isBesideHome || widths[cell] > space.getLength() + eps) {
        return;
    }
    Exchange exchange{.gain = 0.0, .segment = segment, .partner = partner};
    const RowSegment &to = segments[segment];
    const std::optional<double> x = to.sites.getFittingSite(target.x, widths[cell], space);
    if (!x) {
        return;
    }
    exchange.x = *x;
    const Point position(*x, to.y);
    for (const auto &[net, others] : nets) {
        exchange.gain +=
            netBoxes[net.netId].getHalfPerimeter() - getLengthWith(others, net, position);
    }
    if (partner != none) {
        const RowSegment &from = segments[segmentOf[cell]];
        const std::optional<double> partnerX =
            from.sites.getFittingSite(solution.x[cell], widths[partner], home);
        if (!partnerX) {
            return;
        }
        exchange.partnerX = *partnerX;
        exchange.gain += getPartnerGain(search, position, partner, Point(*partnerX, from.y));
    }
    if (exchange.gain > best.gain) {
        search.best = exchange;
    }
}

double AbcdPlacer::getPartnerGain(const Search &search, const Point &searchedTo,
                                  std::uint32_t partner, const Point &partnerTo) const {
    double gain = 0.0;
    for (const NetOfCell &net : netsByCell.getNets(partner)) {
        const auto shared =
            std::ranges::find(search.nets, net.netId, [](const NetWithoutCell &searched) {
                return searched.net.netId;
            });
        BBox before = netBoxes[net.netId];
        BBox others;
        if (shared == search.nets.end()) {
            others = getBoxWithout(partner, net, before);
        } else {
            const BBox arrived = shared->net.pins.getShifted(searchedTo);
            others = getBoxWithout(partner, net, shared->others, search.cell);
            others.extend(arrived);
            before = shared->others;
            before.extend(arrived);
        }
        gain += before.getHalfPerimeter() - getLengthWith(others, net, partnerTo);
    }
    return gain;
}

bool AbcdPlacer::isStillPossible(std::uint32_t cell, const Exchange &exchange) const {
    const auto isFree = [](const Interval &space, double x, double width) {
        return space.contains(x, eps) && space.contains(x + width, eps);
    };
    const RowSegment &row = segments[exchange.segment];
    if (exchange.partner == none) {
        const std::size_t index = getIndexAt(row, exchange.x);
        return isFree(getSpace(row, index, index), exchange.x, widths[cell]);
    }
    return segmentOf[exchange.partner] == exchange.segment &&
           isFree(getSpaceOf(exchange.partner), exchange.x, widths[cell]) &&
           isFree(getSpaceOf(cell), exchange.partnerX, widths[exchange.partner]);
}

void AbcdPlacer::leaveRow(std::uint32_t cell) {
    std::vector<std::uint32_t> &row = segments[segmentOf[cell]].cells;
    row.erase(row.begin() + static_cast<std::ptrdiff_t>(getIndexOf(cell)));
}

void AbcdPlacer::enterRow(std::uint32_t cell, std::uint32_t segment, double x) {
    RowSegment &row = segments[segment];
    const Point position(x, row.y);
    for (const NetOfCell &net : netsByCell.getNets(cell)) {
        BBox &box = netBoxes[net.netId];
        box = getBoxWithout(cell, net, box);
        box.extend(net.pins.getShifted(position));
    }
    row.cells.insert(row.cells.begin() + static_cast<std::ptrdiff_t>(getIndexAt(row, x)), cell);
    segmentOf[cell] = segment;
    solution.x[cell] = position.x;
    solution.y[cell] = position.y;
}

void AbcdPlacer::measureNets() {
    parallelFor(netBoxes.size(), [this](std::size_t net) {
        BBox box = BBox::getEmpty();
        for (const Pin &pin : graph.getNetPins(net)) {
            box.extend(getPosition(pin));
        }
        netBoxes[net] = box;
    });
}

BBox AbcdPlacer::getBoxWithout(std::uint32_t cell, const NetOfCell &net, const BBox &box,
                               std::uint32_t alsoWithout) const {
    if (isStrictlyInside(net.pins.getShifted(solution.getPosition(cell)), box)) {
        return box;
    }
    BBox others = BBox::getEmpty();
    for (const Pin &pin : graph.getNetPins(net.netId)) {
        if (pin.cellId != cell && pin.cellId != alsoWithout) {
            others.extend(getPosition(pin));
        }
    }
    return others;
}

std::vector<NetWithoutCell> AbcdPlacer::getNetsWithout(std::uint32_t cell) const {
    std::vector<NetWithoutCell> nets;
    for (const NetOfCell &net : netsByCell.getNets(cell)) {
        const BBox others = getBoxWithout(cell, net, netBoxes[net.netId]);
        if (!others.isEmpty()) {
            nets.push_back({.net = net, .others = others});
        }
    }
    return nets;
}

std::vector<std::uint32_t> AbcdPlacer::getCellsInRandomOrder() {
    std::vector<std::uint32_t> cells = cellsInRows;
    for (std::size_t left = cells.size(); left > 1; --left) {
        std::swap(cells[left - 1], cells[random() % left]);
    }
    return cells;
}

std::size_t AbcdPlacer::getIndexAt(const RowSegment &segment, double x) const {
    const auto at = std::ranges::lower_bound(segment.cells, x - eps, {}, [this](std::uint32_t c) {
        return solution.x[c];
    });
    return static_cast<std::size_t>(at - segment.cells.begin());
}

Interval AbcdPlacer::getSpace(const RowSegment &segment, std::size_t first,
                              std::size_t last) const {
    return Interval(first == 0 ? segment.x.start : getRight(segment.cells[first - 1]),
                    last == segment.cells.size() ? segment.x.end : solution.x[segment.cells[last]]);
}

Solution runAbcdplace(const ktDM &db, const AbcdplaceOptions &options, const ProgressHooks &hooks) {
    const ScopedTimer timer("abcdplace");
    return AbcdPlacer(db, options, hooks).place();
}

}  // namespace ktplace::abcdplace
