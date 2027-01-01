#include "legalizer/multirow/multirow.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "solver/networkSimplex/kt_leastMovement.h"
#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace ktplace::multirow {

namespace {

constexpr double tolerance = 1e-9;

struct Order {
    std::size_t before = 0;
    std::size_t after = 0;
};

struct OverfullOrder {
    std::size_t index = 0;
    double chains = 1.0;
};

class Axis {
public:
    Axis(const SiteGrid &siteGrid, const Interval &extent)
        : grid(siteGrid),
          room(grid.getSiteAtOrAfter(extent.start), grid.getSiteAtOrBefore(extent.end)) {}

    void addMacro(const Interval &range);
    void addObstacle(const Interval &range);
    void addOrder(std::size_t i, std::size_t j);
    [[nodiscard]] Order takeOrder(std::size_t index);
    void updateReach();
    [[nodiscard]] bool solve(std::span<const double> weights);

    [[nodiscard]] std::size_t size() const {
        return places.size();
    }
    [[nodiscard]] bool isObstacle(std::size_t i) const {
        return i >= numMacros;
    }
    [[nodiscard]] const Interval &getPlace(std::size_t i) const {
        return places[i];
    }
    [[nodiscard]] const Order &getOrder(std::size_t index) const {
        return orders[index];
    }
    [[nodiscard]] bool isOverlapping(std::size_t i, std::size_t j) const;
    [[nodiscard]] bool hasRoomFor(std::size_t i, std::size_t j) const;
    [[nodiscard]] double getWantedGap(std::size_t i, std::size_t j) const;
    [[nodiscard]] std::vector<OverfullOrder> getOverfullOrders() const;

private:
    [[nodiscard]] bool isBefore(std::size_t i, std::size_t j) const;
    [[nodiscard]] Order getSorted(std::size_t i, std::size_t j) const;

    SiteGrid grid;
    Interval room;
    double slack = SiteGrid::tolerance * grid.pitch;
    std::size_t numMacros = 0;
    std::vector<Interval> wanted;
    std::vector<Interval> places;
    std::vector<Interval> reach;
    std::vector<Order> orders;
};

void Axis::addMacro(const Interval &range) {
    const double length = grid.getSiteAtOrAfter(grid.origin + range.getLength()) - grid.origin;
    const double start = grid.getClampedSite(range.start, length, room);
    wanted.emplace_back(start, start + length);
    places.push_back(wanted.back());
    ++numMacros;
}

void Axis::addObstacle(const Interval &range) {
    wanted.emplace_back(grid.getSiteAtOrBefore(range.start), grid.getSiteAtOrAfter(range.end));
    places.push_back(wanted.back());
}

bool Axis::isBefore(std::size_t i, std::size_t j) const {
    return std::pair(wanted[i].getCenter(), i) < std::pair(wanted[j].getCenter(), j);
}

Order Axis::getSorted(std::size_t i, std::size_t j) const {
    return isBefore(i, j) ? Order{.before = i, .after = j} : Order{.before = j, .after = i};
}

bool Axis::isOverlapping(std::size_t i, std::size_t j) const {
    return places[i].start < places[j].end - slack && places[j].start < places[i].end - slack;
}

double Axis::getWantedGap(std::size_t i, std::size_t j) const {
    return std::max(wanted[i].start - wanted[j].end, wanted[j].start - wanted[i].end);
}

void Axis::addOrder(std::size_t i, std::size_t j) {
    const Order order = getSorted(i, j);
    const auto next = std::ranges::upper_bound(
        orders, order.after, std::bind_front(&Axis::isBefore, this), &Order::after);
    orders.insert(next, order);
}

Order Axis::takeOrder(std::size_t index) {
    const Order taken = orders[index];
    orders.erase(orders.begin() + static_cast<std::ptrdiff_t>(index));
    return taken;
}

void Axis::updateReach() {
    reach.clear();
    for (std::size_t i = 0; i < size(); ++i) {
        const double start = places[i].start;
        reach.push_back(isObstacle(i) ? Interval(start, start)
                                      : Interval(room.start, room.end - places[i].getLength()));
    }
    for (const auto &[before, after] : orders) {
        if (!isObstacle(after)) {
            reach[after].start =
                std::max(reach[after].start, reach[before].start + places[before].getLength());
        }
    }
    for (const auto &[before, after] : std::views::reverse(orders)) {
        if (!isObstacle(before)) {
            reach[before].end =
                std::min(reach[before].end, reach[after].end - places[before].getLength());
        }
    }
}

bool Axis::hasRoomFor(std::size_t i, std::size_t j) const {
    const auto [before, after] = getSorted(i, j);
    return reach[before].start + places[before].getLength() <= reach[after].end + slack;
}

std::vector<OverfullOrder> Axis::getOverfullOrders() const {
    std::vector<OverfullOrder> overfull;
    for (std::size_t o = 0; o < orders.size(); ++o) {
        if (!hasRoomFor(orders[o].before, orders[o].after)) {
            overfull.push_back(OverfullOrder{.index = o});
        }
    }
    std::vector<double> into(size(), 0.0);
    for (OverfullOrder &order : overfull) {
        const auto &[before, after] = orders[order.index];
        order.chains = isObstacle(before) ? 1.0 : std::max(1.0, into[before]);
        into[after] += order.chains;
    }
    std::vector<double> outOf(size(), 0.0);
    for (OverfullOrder &order : std::views::reverse(overfull)) {
        const auto &[before, after] = orders[order.index];
        const double onward = isObstacle(after) ? 1.0 : std::max(1.0, outOf[after]);
        outOf[before] += onward;
        order.chains *= onward;
    }
    return overfull;
}

bool Axis::solve(std::span<const double> weights) {
    solver::LeastMovement movement(numMacros);
    for (std::size_t i = 0; i < numMacros; ++i) {
        movement.addWanted(i, wanted[i].start, weights[i]);
        movement.addLowerLimit(i, room.start);
        movement.addUpperLimit(i, std::max(room.start, room.end - places[i].getLength()));
    }
    for (const auto &[before, after] : orders) {
        if (isObstacle(before)) {
            movement.addLowerLimit(after, places[before].end);
        } else if (isObstacle(after)) {
            movement.addUpperLimit(before, places[after].start - places[before].getLength());
        } else {
            movement.addDistance(before, after, places[before].getLength());
        }
    }
    const std::optional<std::vector<double>> starts = movement.solve();
    if (!starts) {
        return false;
    }
    for (std::size_t i = 0; i < numMacros; ++i) {
        const double start = grid.getNearestSite((*starts)[i]);
        places[i] = Interval(start, start + places[i].getLength());
    }
    return true;
}

class MacroSeparator {
public:
    MacroSeparator(const SiteGrid &sites, const SiteGrid &rows, const BBox &room)
        : x(sites, room.getX()), y(rows, room.getY()) {}

    void addMacro(const BBox &box);
    void addObstacle(const BBox &box);
    [[nodiscard]] bool separate();

    [[nodiscard]] Point getPosition(std::size_t macro) const {
        return Point(x.getPlace(macro).start, y.getPlace(macro).start);
    }

private:
    static constexpr std::size_t maxRounds = 200;

    [[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> getOverlaps() const;
    [[nodiscard]] bool makeOrdersFit();
    [[nodiscard]] static bool moveOrder(Axis &from, Axis &to);

    Axis x;
    Axis y;
    std::vector<double> weights;
};

void MacroSeparator::addMacro(const BBox &box) {
    x.addMacro(box.getX());
    y.addMacro(box.getY());
    weights.push_back(std::max(1.0, std::round(box.getArea())));
}

void MacroSeparator::addObstacle(const BBox &box) {
    x.addObstacle(box.getX());
    y.addObstacle(box.getY());
}

std::vector<std::pair<std::size_t, std::size_t>> MacroSeparator::getOverlaps() const {
    std::vector<std::size_t> fromLeft;
    for (std::size_t i = 0; i < x.size(); ++i) {
        fromLeft.push_back(i);
    }
    std::ranges::stable_sort(fromLeft, {}, [this](std::size_t i) {
        return x.getPlace(i).start;
    });
    std::vector<std::pair<std::size_t, std::size_t>> overlaps;
    for (std::size_t k = 0; k < fromLeft.size(); ++k) {
        const std::size_t i = fromLeft[k];
        for (const std::size_t j : std::span(fromLeft).subspan(k + 1)) {
            if (x.getPlace(j).start >= x.getPlace(i).end) {
                break;
            }
            if (!(x.isObstacle(i) && x.isObstacle(j)) && x.isOverlapping(i, j) &&
                y.isOverlapping(i, j)) {
                overlaps.emplace_back(i, j);
            }
        }
    }
    return overlaps;
}

bool MacroSeparator::moveOrder(Axis &from, Axis &to) {
    std::optional<std::size_t> cheapest;
    double lowestPrice = std::numeric_limits<double>::infinity();
    for (const auto &[index, chains] : from.getOverfullOrders()) {
        const auto [before, after] = from.getOrder(index);
        const double overlap = std::max(1.0, -to.getWantedGap(before, after));
        if (overlap / chains < lowestPrice && to.hasRoomFor(before, after)) {
            lowestPrice = overlap / chains;
            cheapest = index;
        }
    }
    if (!cheapest) {
        return false;
    }
    const auto [before, after] = from.takeOrder(*cheapest);
    to.addOrder(before, after);
    return true;
}

bool MacroSeparator::makeOrdersFit() {
    do {
        x.updateReach();
        y.updateReach();
    } while (moveOrder(x, y) || moveOrder(y, x));
    return x.getOverfullOrders().empty() && y.getOverfullOrders().empty();
}

bool MacroSeparator::separate() {
    for (std::size_t round = 0; round < maxRounds; ++round) {
        const auto overlaps = getOverlaps();
        if (overlaps.empty()) {
            return true;
        }
        for (const auto &[i, j] : overlaps) {
            (x.getWantedGap(i, j) >= y.getWantedGap(i, j) ? x : y).addOrder(i, j);
        }
        if (!makeOrdersFit() || !x.solve(weights) || !y.solve(weights)) {
            return false;
        }
    }
    return false;
}

struct Place {
    double cost = std::numeric_limits<double>::infinity();
    std::size_t bottomRow = 0;
    double x = 0.0;
};

class TallCellPlacer {
public:
    TallCellPlacer(const ktDM &database, Solution wantedPositions);

    [[nodiscard]] std::size_t place(const std::vector<std::size_t> &cells);

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

private:
    [[nodiscard]] std::size_t getSpan(std::size_t cell) const {
        return getRowSpan(graph.getCell(cell).height, rowHeight);
    }
    [[nodiscard]] std::vector<Interval> getFreeX(std::size_t cell, std::size_t bottomRow) const;
    [[nodiscard]] Place getNearestPlace(std::size_t cell) const;
    void put(std::size_t cell, const Place &place);

    const ktDM &db;
    const Graph &graph = db.getGraph();
    const double rowHeight = db.getRowHeight();
    const Solution wanted;
    std::vector<Row> rows = db.getFencedRows();
    Solution solution = db.getSolution();
};

TallCellPlacer::TallCellPlacer(const ktDM &database, Solution wantedPositions)
    : db(database), wanted(std::move(wantedPositions)) {
    const std::vector<BBox> obstacles = db.getFixedCellAndIoPinBoxes();
    for (Row &row : rows) {
        row.subrows = getFreeSubrows(row, obstacles, tolerance);
    }
}

std::vector<Interval> TallCellPlacer::getFreeX(std::size_t cell, std::size_t bottomRow) const {
    const std::size_t span = getSpan(cell);
    if (!isStacked(rows, bottomRow, span)) {
        return {};
    }
    const int region = db.getRegionOf(cell);
    const auto getOpen = [&](const Row &row) {
        std::vector<Interval> open;
        for (const Subrow &subrow : row.subrows) {
            if (subrow.region == region) {
                open.push_back(subrow.x);
            }
        }
        return open;
    };
    std::vector<Interval> free = getOpen(rows[bottomRow]);
    for (std::size_t r = bottomRow + 1; r < bottomRow + span && !free.empty(); ++r) {
        free = getIntersections(free, getOpen(rows[r]));
    }
    return free;
}

Place TallCellPlacer::getNearestPlace(std::size_t cell) const {
    const Point target = wanted.getPosition(cell);
    Place best;
    const auto above = std::ranges::lower_bound(rows, target.y, {}, &Row::coordinate);
    visitNearestRows(
        rows.size(), static_cast<std::size_t>(above - rows.begin()), TieBreak::Below,
        [&](std::size_t r) {
            return std::abs(rows[r].coordinate - target.y);
        },
        [&](double dy) {
            return dy * dy < best.cost;
        },
        [&](std::size_t r) {
            const double dy = rows[r].coordinate - target.y;
            for (const Interval &gap : getFreeX(cell, r)) {
                if (const std::optional<double> x =
                        rows[r].sites.getFittingSite(target.x, graph.getCell(cell).width, gap)) {
                    const double dx = *x - target.x;
                    if (const double cost = dx * dx + dy * dy; cost < best.cost) {
                        best = {.cost = cost, .bottomRow = r, .x = *x};
                    }
                }
            }
        });
    return best;
}

void TallCellPlacer::put(std::size_t cell, const Place &place) {
    solution.x[cell] = place.x;
    solution.y[cell] = rows[place.bottomRow].coordinate;
    const std::vector<BBox> taken{BBox::of(solution.x[cell], solution.y[cell],
                                           graph.getCell(cell).width, graph.getCell(cell).height)};
    for (std::size_t r = place.bottomRow; r < place.bottomRow + getSpan(cell); ++r) {
        rows[r].subrows = getFreeSubrows(rows[r], taken, tolerance);
    }
}

std::size_t TallCellPlacer::place(const std::vector<std::size_t> &cells) {
    std::size_t placed = 0;
    for (const std::size_t cell : cells) {
        const Place nearest = getNearestPlace(cell);
        if (std::isfinite(nearest.cost)) {
            put(cell, nearest);
            ++placed;
        }
    }
    return placed;
}

Solution placeLargestFirst(const ktDM &db, std::vector<std::size_t> cells, Solution wanted) {
    std::ranges::stable_sort(cells, std::ranges::greater{}, [&](std::size_t c) {
        return db.getGraph().getCell(c).getArea();
    });
    TallCellPlacer placer(db, std::move(wanted));
    const std::size_t placed = placer.place(cells);
    if (!cells.empty()) {
        ktlog.echo("{} of {} cell(s) taller than a row placed", placed, cells.size());
    }
    if (placed < cells.size()) {
        ktlog.warning("{} tall cell(s) found no free place and kept their position",
                      cells.size() - placed);
    }
    return placer.getSolution();
}

BBox getRowsBox(std::span<const Row> rows) {
    BBox box = BBox::getEmpty();
    for (const Row &row : rows) {
        for (const Subrow &subrow : row.subrows) {
            box.extend(BBox::of(subrow.x.start, row.coordinate, subrow.x.getLength(), row.height));
        }
    }
    return box;
}

}  // namespace

Solution placeMacros(const ktDM &db, const std::vector<std::size_t> &macros) {
    const ScopedTimer timer("macros");
    const std::vector<Row> rows = db.getFencedRows();
    const BBox room = getRowsBox(rows);
    MacroSeparator separator(
        rows.front().sites, SiteGrid{.origin = room.lowerLeft.y, .pitch = db.getRowHeight()}, room);
    for (const std::size_t macro : macros) {
        separator.addMacro(db.getGraph().getCell(macro).getBox());
    }
    for (const BBox &box : db.getFixedCellAndIoPinBoxes()) {
        separator.addObstacle(box);
    }
    Solution wanted = db.getSolution();
    if (separator.separate()) {
        for (std::size_t i = 0; i < macros.size(); ++i) {
            const Point position = separator.getPosition(i);
            wanted.x[macros[i]] = position.x;
            wanted.y[macros[i]] = position.y;
        }
    } else {
        ktlog.warning(
            "the macros do not fit side by side in their order; "
            "each goes to the nearest free place instead");
    }
    return placeLargestFirst(db, macros, std::move(wanted));
}

Solution placeTallCells(const ktDM &db, const std::vector<std::size_t> &cells) {
    const ScopedTimer timer("multirow");
    return placeLargestFirst(db, cells, db.getSolution());
}

}  // namespace ktplace::multirow
