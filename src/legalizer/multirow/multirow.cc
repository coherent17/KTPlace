#include "legalizer/multirow/multirow.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_hpwl.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "legalizer/multirow/multirow_options.h"
#include "util/kt_log.h"
#include "util/kt_packedLists.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ktplace::multirow {

namespace {

struct Cell {
    Point position;
    double width = 0.0;
    double height = 0.0;
    int region = noRegion;
    bool isMovable = false;
};

struct NetPin {
    std::size_t cellId = 0;
    Point offset;
};

struct Design {
    std::vector<Cell> cells;
    PackedLists<NetPin> nets;
    std::vector<BBox> blockages;
    std::vector<Row> rows;
    FrameHook onFrame;

    [[nodiscard]] std::vector<Point> getPositions() const {
        std::vector<Point> positions;
        for (const Cell &cell : cells) {
            positions.push_back(cell.position);
        }
        return positions;
    }
};

Design copyDesign(const ktDM &db) {
    Design design;
    const Graph &graph = db.getGraph();
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        const bool isMovable = !cell.isFixed && !cell.isTerminal;
        design.cells.push_back({.position = cell.position,
                                .width = cell.width,
                                .height = cell.height,
                                .region = db.getRegionOf(v),
                                .isMovable = isMovable});
        if (!isMovable && cell.width > 0.0 && cell.height > 0.0) {
            design.blockages.push_back(
                BBox::of(cell.position.x, cell.position.y, cell.width, cell.height));
        }
    }
    std::vector<NetPin> pins;
    for (std::size_t n = 0; n < graph.getNumNets(); ++n) {
        pins.clear();
        for (const std::size_t pinId : graph.getNetPins(n)) {
            const Pin &pin = graph.getPin(pinId);
            pins.push_back({.cellId = pin.cellId, .offset = pin.offset});
        }
        design.nets.add(pins);
    }
    design.rows = db.getFencedRows();
    return design;
}

constexpr double eps = 1e-9;
constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();

std::optional<double> getNearestSite(double target, double width, const Interval &gap, double pitch,
                                     double origin = 0.0) {
    if (gap.getLength() < width - eps) {
        return std::nullopt;
    }
    double x = std::clamp(target, gap.start, std::max(gap.start, gap.end - width));
    if (pitch > 0.0) {
        x = origin + std::round((x - origin) / pitch) * pitch;
        if (x + width > gap.end + eps) {
            x -= pitch;
        }
        if (x < gap.start - eps) {
            x += pitch;
        }
        if (x + width > gap.end + eps) {
            return std::nullopt;
        }
    }
    return x;
}

double getSquared(double value) {
    return value * value;
}

struct Lane {
    Interval x;
    double pitch = 0.0;
    int region = noRegion;
    std::vector<std::uint32_t> clusters;
};

struct Extent {
    std::uint32_t lane = 0;
    Interval x;
};

struct Cluster {
    double n = 0.0;
    double a = 0.0;
    double b = 0.0;
    double x = 0.0;
    std::uint32_t root = none;
    std::vector<Extent> extents;

    [[nodiscard]] double getIdeal() const {
        return n > 0.0 ? -a / n : 0.0;
    }
    [[nodiscard]] const Extent *getIn(std::uint32_t lane) const {
        for (const Extent &e : extents) {
            if (e.lane == lane) {
                return &e;
            }
        }
        return nullptr;
    }
    [[nodiscard]] Extent *getIn(std::uint32_t lane) {
        for (Extent &e : extents) {
            if (e.lane == lane) {
                return &e;
            }
        }
        return nullptr;
    }
};

struct Slot {
    std::vector<std::uint32_t> lanes;
    Interval x;
};

struct Site {
    double cost = std::numeric_limits<double>::max();
    std::size_t row = 0;
    double x = 0.0;

    [[nodiscard]] bool isFound() const {
        return cost < std::numeric_limits<double>::max();
    }
    void offer(double candidateCost, std::size_t candidateRow, double candidateX) {
        if (candidateCost < cost) {
            *this = Site{.cost = candidateCost, .row = candidateRow, .x = candidateX};
        }
    }
};

struct Choice {
    double cost = std::numeric_limits<double>::max();
    std::size_t row = 0;
    Slot slot;
};

struct Stats {
    std::size_t movable = 0;
    std::size_t placed = 0;
    std::size_t unplaced = 0;
    std::size_t multiRow = 0;
    std::size_t multiRowPlaced = 0;
    std::size_t macros = 0;
    std::size_t macrosPlaced = 0;
    double displacement = 0.0;
    double maxDisplacement = 0.0;
    double hpwlBefore = 0.0;
    double hpwlAfter = 0.0;
    double seconds = 0.0;
};

void report(const Stats &res) {
    ktReportTable table("Legalization (multi-row)");
    table.setHeaders({"metric", "value"});
    table.addRow({"movable cells", std::format("{}", res.movable)});
    table.addRow({"cells placed", std::format("{}", res.placed)});
    table.addRow({"cells unplaced", std::format("{}", res.unplaced)});
    table.addRow({"cells taller than a row", std::format("{}", res.multiRow)});
    table.addRow({"of those, placed", std::format("{}", res.multiRowPlaced)});
    table.addRow({"macros legalized first", std::format("{}", res.macros)});
    table.addRow({"macros placed", std::format("{}", res.macrosPlaced)});
    table.addRow({"total displacement", std::format("{:.6e}", res.displacement)});
    table.addRow({"max displacement", std::format("{:.1f}", res.maxDisplacement)});
    table.addRow({"HPWL before", std::format("{:.6e}", res.hpwlBefore)});
    table.addRow({"HPWL after", std::format("{:.6e}", res.hpwlAfter)});
    table.addRow({"seconds", std::format("{:.3f}", res.seconds)});
    table.emit();
    if (res.unplaced > 0) {
        ktlog.warning("{} cell(s) found no legal position and kept their global placement",
                      res.unplaced);
    }
}

}  // namespace

class MultiRowLegalizer {
public:
    explicit MultiRowLegalizer(Design &d) : design(d) {}

    Stats run(const MultiRowOptions &params);

private:
    void readCells(const MultiRowOptions &params);
    [[nodiscard]] bool isTall(std::uint32_t cell) const;
    [[nodiscard]] std::vector<std::uint32_t> getLargestFirst(
        std::vector<std::uint32_t> group) const;
    template <typename IsWorthTrying, typename Visit>
    void visitRowsNear(double y, TieBreak tieBreak, IsWorthTrying isWorthTrying, Visit visit) const;

    void legalizeMacros();
    [[nodiscard]] Site findMacroSite(const Cell &cell) const;
    [[nodiscard]] std::vector<Interval> getFreeBlockX(std::size_t bottom, const Cell &cell) const;

    void buildLanes();
    void legalizeCells(std::size_t frameCount);
    [[nodiscard]] Choice findChoice(std::uint32_t v);
    void tryRow(std::uint32_t v, std::size_t row, Choice &best);
    [[nodiscard]] std::vector<Slot> getSlots(std::size_t bottom, std::size_t span, int region,
                                             double width) const;
    [[nodiscard]] std::size_t getSpanOf(double height) const;

    void fillGaps();
    void occupy(std::uint32_t v, std::vector<std::vector<Interval>> &used) const;
    [[nodiscard]] Site findGap(const Cell &cell,
                               const std::vector<std::vector<Interval>> &used) const;

    [[nodiscard]] double getOffset(std::uint32_t cell) const;
    [[nodiscard]] double place(const Cluster &c, bool &feasible) const;
    [[nodiscard]] std::size_t getIndexIn(std::uint32_t lane, std::uint32_t cluster) const;
    std::uint32_t insert(std::uint32_t cell, const Slot &slot, double target, bool &feasible);
    void merge(std::uint32_t left, std::uint32_t right);

    void touchCluster(std::uint32_t id);
    void touchLane(std::uint32_t id);
    void setParent(std::uint32_t cell, std::uint32_t parent, double delta);
    void rollback();
    void forget();
    void resolvePlaced(std::vector<double> &px, std::vector<double> &py) const;
    void measureResult();
    void writeFrame(const std::vector<double> &px, const std::vector<double> &py,
                    const std::string &note, std::size_t step) const;
    [[nodiscard]] double getHpwlOf(const std::vector<double> &px,
                                   const std::vector<double> &py) const;

    Design &design;
    Stats stats;
    std::vector<double> xs;
    std::vector<double> ys;
    std::vector<std::uint32_t> macros;
    std::vector<std::uint32_t> cells;
    std::vector<std::uint32_t> placed;
    std::vector<std::uint32_t> pending;
    std::vector<std::size_t> bottomRow;
    double rowHeight = 0.0;
    const std::vector<Row> &rows = design.rows;
    std::vector<BBox> blocked = design.blockages;
    std::vector<Lane> lanes;
    std::vector<std::vector<std::uint32_t>> lanesOfRow;
    std::vector<Cluster> clusters;
    std::vector<std::uint32_t> parent;
    std::vector<double> delta;

    std::vector<std::pair<std::uint32_t, Cluster>> savedClusters;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> savedLanes;
    std::vector<std::tuple<std::uint32_t, std::uint32_t, double>> savedParents;
    std::size_t savedClusterCount = 0;
    std::vector<char> clusterTouched;
    std::vector<char> laneTouched;
};

bool MultiRowLegalizer::isTall(std::uint32_t cell) const {
    return design.cells[cell].height > 1.5 * rowHeight;
}

std::vector<std::uint32_t> MultiRowLegalizer::getLargestFirst(
    std::vector<std::uint32_t> group) const {
    std::ranges::stable_sort(group, std::ranges::greater{}, [this](std::uint32_t v) {
        return design.cells[v].width * design.cells[v].height;
    });
    return group;
}

template <typename IsWorthTrying, typename Visit>
void MultiRowLegalizer::visitRowsNear(double y, TieBreak tieBreak, IsWorthTrying isWorthTrying,
                                      Visit visit) const {
    const auto above = std::ranges::lower_bound(rows, y, {}, &Row::coordinate);
    visitNearestRows(
        rows.size(), static_cast<std::size_t>(above - rows.begin()), tieBreak,
        [&](std::size_t r) {
            return std::abs(rows[r].coordinate - y);
        },
        isWorthTrying, visit);
}

void MultiRowLegalizer::occupy(std::uint32_t v, std::vector<std::vector<Interval>> &used) const {
    const Interval taken(xs[v], xs[v] + design.cells[v].width);
    const std::size_t top = std::min(rows.size(), bottomRow[v] + getSpanOf(design.cells[v].height));
    for (std::size_t row = bottomRow[v]; row < top; ++row) {
        const auto lane = std::ranges::find_if(lanesOfRow[row], [&](std::uint32_t l) {
            return lanes[l].x.start <= taken.start + eps && taken.end <= lanes[l].x.end + eps;
        });
        if (lane != lanesOfRow[row].end()) {
            std::vector<Interval> &list = used[*lane];
            list.insert(std::ranges::lower_bound(list, taken), taken);
        }
    }
}

Site MultiRowLegalizer::findGap(const Cell &cell,
                                const std::vector<std::vector<Interval>> &used) const {
    Site best;
    const std::size_t span = getSpanOf(cell.height);
    visitRowsNear(
        cell.position.y, TieBreak::Below,
        [&](double dy) {
            return getSquared(dy) < best.cost;
        },
        [&](std::size_t r) {
            const double dy = rows[r].coordinate - cell.position.y;
            for (const Slot &slot : getSlots(r, span, cell.region, cell.width)) {
                std::vector<Interval> free{slot.x};
                for (const std::uint32_t l : slot.lanes) {
                    free = getIntersections(free, getUncovered(slot.x, used[l]));
                }
                const double pitch = lanes[slot.lanes.front()].pitch;
                for (const Interval &gap : free) {
                    if (const auto x = getNearestSite(cell.position.x, cell.width, gap, pitch)) {
                        best.offer(getSquared(*x - cell.position.x) + getSquared(dy), r, *x);
                    }
                }
            }
        });
    return best;
}

void MultiRowLegalizer::fillGaps() {
    if (pending.empty()) {
        return;
    }
    std::vector<std::vector<Interval>> used(lanes.size());
    for (const std::uint32_t v : placed) {
        occupy(v, used);
    }
    for (const std::uint32_t v : getLargestFirst(pending)) {
        const Site site = findGap(design.cells[v], used);
        if (!site.isFound()) {
            continue;
        }
        xs[v] = site.x;
        ys[v] = rows[site.row].coordinate;
        bottomRow[v] = site.row;
        occupy(v, used);
        placed.push_back(v);
    }
}

std::size_t MultiRowLegalizer::getSpanOf(double height) const {
    return static_cast<std::size_t>(std::max(1.0, std::ceil(height / rowHeight - 1e-6)));
}

std::vector<Interval> MultiRowLegalizer::getFreeBlockX(std::size_t bottom, const Cell &cell) const {
    const std::size_t span = getSpanOf(cell.height);
    if (!isStacked(rows, bottom, span)) {
        return {};
    }
    const double y = rows[bottom].coordinate;
    const std::vector<Interval> covers = getBlockedX(Interval(y, y + cell.height), blocked, eps);
    std::vector<Interval> free{
        Interval(-std::numeric_limits<double>::max(), std::numeric_limits<double>::max())};
    for (std::size_t k = bottom; k < bottom + span; ++k) {
        std::vector<Interval> open;
        for (const Subrow &subrow : rows[k].subrows) {
            if (subrow.region == cell.region) {
                std::ranges::copy(getUncovered(subrow.x, covers), std::back_inserter(open));
            }
        }
        std::ranges::stable_sort(open);
        free = getIntersections(free, open);
    }
    return free;
}

Site MultiRowLegalizer::findMacroSite(const Cell &cell) const {
    Site best;
    visitRowsNear(
        cell.position.y, TieBreak::Below,
        [&](double dy) {
            return getSquared(dy) < best.cost;
        },
        [&](std::size_t r) {
            const double dy = rows[r].coordinate - cell.position.y;
            for (const Interval &gap : getFreeBlockX(r, cell)) {
                if (const auto x =
                        getNearestSite(cell.position.x, cell.width, gap, rows[r].getPitch(),
                                       rows[r].subrows.front().x.start)) {
                    best.offer(getSquared(*x - cell.position.x) + getSquared(dy), r, *x);
                }
            }
        });
    return best;
}

void MultiRowLegalizer::legalizeMacros() {
    for (const std::uint32_t v : getLargestFirst(macros)) {
        const Cell &cell = design.cells[v];
        const Site site = findMacroSite(cell);
        if (!site.isFound()) {
            continue;
        }
        xs[v] = site.x;
        ys[v] = rows[site.row].coordinate;
        blocked.push_back(BBox::of(xs[v], ys[v], cell.width, cell.height));
        ++stats.macrosPlaced;
    }
}

void MultiRowLegalizer::buildLanes() {
    lanesOfRow.assign(rows.size(), {});
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const Row &row = rows[r];
        for (const Subrow &open : getFreeSubrows(row, blocked, eps)) {
            if (open.x.getLength() < row.getPitch()) {
                continue;
            }
            lanesOfRow[r].push_back(static_cast<std::uint32_t>(lanes.size()));
            lanes.push_back(
                {.x = open.x, .pitch = row.getPitch(), .region = open.region, .clusters = {}});
        }
    }
}

std::vector<Slot> MultiRowLegalizer::getSlots(std::size_t bottom, std::size_t span, int region,
                                              double width) const {
    std::vector<Slot> out;
    if (!isStacked(rows, bottom, span)) {
        return out;
    }
    for (const std::uint32_t l : lanesOfRow[bottom]) {
        if (lanes[l].region == region) {
            out.push_back({.lanes = {l}, .x = lanes[l].x});
        }
    }
    for (std::size_t k = bottom + 1; k < bottom + span && !out.empty(); ++k) {
        std::vector<Slot> next;
        for (const Slot &s : out) {
            for (const std::uint32_t l : lanesOfRow[k]) {
                const Lane &lane = lanes[l];
                const double lo = std::max(s.x.start, lane.x.start);
                const double hi = std::min(s.x.end, lane.x.end);
                if (lane.region == region && hi - lo >= width - eps) {
                    Slot grown = s;
                    grown.lanes.push_back(l);
                    grown.x.start = lo;
                    grown.x.end = hi;
                    next.push_back(std::move(grown));
                }
            }
        }
        out = std::move(next);
    }
    std::erase_if(out, [&](const Slot &slot) {
        return slot.x.getLength() < width - eps;
    });
    return out;
}

double MultiRowLegalizer::getOffset(std::uint32_t cell) const {
    double sum = 0.0;
    for (std::uint32_t c = cell; c != none; c = parent[c]) {
        sum += delta[c];
    }
    return sum;
}

double MultiRowLegalizer::place(const Cluster &c, bool &feasible) const {
    double lo = -std::numeric_limits<double>::max();
    double hi = std::numeric_limits<double>::max();
    double pitch = 0.0;
    for (const Extent &e : c.extents) {
        const Lane &lane = lanes[e.lane];
        lo = std::max(lo, lane.x.start - e.x.start);
        hi = std::min(hi, lane.x.end - e.x.end);
        pitch = std::max(pitch, lane.pitch);
    }
    feasible = lo <= hi + eps;
    double x = std::clamp(c.getIdeal(), lo, std::max(lo, hi));
    if (pitch > 0.0) {
        x = std::round(x / pitch) * pitch;
        if (x > hi + eps) {
            x -= pitch;
        }
        if (x < lo - eps) {
            x += pitch;
        }
        feasible = feasible && x >= lo - eps && x <= hi + eps;
    }
    return x;
}

std::size_t MultiRowLegalizer::getIndexIn(std::uint32_t lane, std::uint32_t cluster) const {
    const std::vector<std::uint32_t> &list = lanes[lane].clusters;
    for (std::size_t k = list.size(); k-- > 0;) {
        if (list[k] == cluster) {
            return k;
        }
    }
    return list.size();
}

void MultiRowLegalizer::touchCluster(std::uint32_t id) {
    if (id < savedClusterCount && !clusterTouched[id]) {
        clusterTouched[id] = 1;
        savedClusters.emplace_back(id, clusters[id]);
    }
}

void MultiRowLegalizer::touchLane(std::uint32_t id) {
    if (!laneTouched[id]) {
        laneTouched[id] = 1;
        savedLanes.emplace_back(id, lanes[id].clusters);
    }
}

void MultiRowLegalizer::setParent(std::uint32_t cell, std::uint32_t newParent, double newDelta) {
    savedParents.emplace_back(cell, parent[cell], delta[cell]);
    parent[cell] = newParent;
    delta[cell] = newDelta;
}

void MultiRowLegalizer::rollback() {
    for (auto &savedParent : std::ranges::reverse_view(savedParents)) {
        parent[std::get<0>(savedParent)] = std::get<1>(savedParent);
        delta[std::get<0>(savedParent)] = std::get<2>(savedParent);
    }
    for (auto &[id, saved] : savedLanes) {
        lanes[id].clusters = std::move(saved);
    }
    for (auto &[id, saved] : savedClusters) {
        clusters[id] = std::move(saved);
    }
    clusters.resize(savedClusterCount);
    forget();
}

void MultiRowLegalizer::forget() {
    for (const auto &[id, saved] : savedClusters) {
        clusterTouched[id] = 0;
    }
    for (const auto &[id, saved] : savedLanes) {
        laneTouched[id] = 0;
    }
    savedClusters.clear();
    savedLanes.clear();
    savedParents.clear();
    savedClusterCount = clusters.size();
    clusterTouched.resize(savedClusterCount, 0);
}

void MultiRowLegalizer::merge(std::uint32_t left, std::uint32_t right) {
    touchCluster(left);
    touchCluster(right);
    Cluster &l = clusters[left];
    Cluster &r = clusters[right];
    double shift = -std::numeric_limits<double>::max();
    for (const Extent &e : r.extents) {
        if (const Extent *mine = l.getIn(e.lane)) {
            shift = std::max(shift, mine->x.end - e.x.start);
        }
    }
    if (shift == -std::numeric_limits<double>::max()) {
        shift = r.x - l.x;
    }
    l.a += r.a + r.n * shift;
    l.b += r.b + 2.0 * shift * r.a + r.n * shift * shift;
    l.n += r.n;
    for (const Extent &e : r.extents) {
        touchLane(e.lane);
        std::vector<std::uint32_t> &list = lanes[e.lane].clusters;
        const std::size_t at = getIndexIn(e.lane, right);
        if (Extent *mine = l.getIn(e.lane)) {
            mine->x.start = std::min(mine->x.start, e.x.start + shift);
            mine->x.end = std::max(mine->x.end, e.x.end + shift);
            if (at < list.size()) {
                list.erase(list.begin() + static_cast<long>(at));
            }
        } else {
            l.extents.push_back(
                {.lane = e.lane, .x = Interval(e.x.start + shift, e.x.end + shift)});
            if (at < list.size()) {
                list[at] = left;
            }
        }
    }
    setParent(r.root, l.root, delta[r.root] + shift - delta[l.root]);
    r.extents.clear();
    r.n = 0.0;
}

std::uint32_t MultiRowLegalizer::insert(std::uint32_t cell, const Slot &slot, double target,
                                        bool &feasible) {
    const Cell &c = design.cells[cell];
    Cluster fresh;
    fresh.n = 1.0;
    fresh.a = -target;
    fresh.b = target * target;
    fresh.root = cell;
    for (const std::uint32_t l : slot.lanes) {
        fresh.extents.push_back({.lane = l, .x = Interval(0.0, c.width)});
    }
    auto id = static_cast<std::uint32_t>(clusters.size());
    clusters.push_back(std::move(fresh));
    clusterTouched.push_back(0);
    setParent(cell, none, 0.0);
    for (const std::uint32_t l : slot.lanes) {
        touchLane(l);
        lanes[l].clusters.push_back(id);
    }

    for (;;) {
        touchCluster(id);
        const double x = place(clusters[id], feasible);
        if (!feasible) {
            return id;
        }
        clusters[id].x = x;
        std::uint32_t neighbour = none;
        bool neighbourIsLeft = false;
        for (const Extent &e : clusters[id].extents) {
            const std::vector<std::uint32_t> &list = lanes[e.lane].clusters;
            const std::size_t at = getIndexIn(e.lane, id);
            if (at > 0) {
                const Cluster &p = clusters[list[at - 1]];
                const Extent *pe = p.getIn(e.lane);
                if (p.x + pe->x.end > x + e.x.start + eps) {
                    neighbour = list[at - 1];
                    neighbourIsLeft = true;
                    break;
                }
            }
            if (at + 1 < list.size()) {
                const Cluster &s = clusters[list[at + 1]];
                const Extent *se = s.getIn(e.lane);
                if (x + e.x.end > s.x + se->x.start + eps) {
                    neighbour = list[at + 1];
                    neighbourIsLeft = false;
                    break;
                }
            }
        }
        if (neighbour == none) {
            return id;
        }
        if (neighbourIsLeft) {
            merge(neighbour, id);
            id = neighbour;
        } else {
            merge(id, neighbour);
        }
    }
}

void MultiRowLegalizer::readCells(const MultiRowOptions &params) {
    rowHeight = std::numeric_limits<double>::max();
    for (const Row &row : rows) {
        if (row.height > 0.0 && !row.subrows.empty()) {
            rowHeight = std::min(rowHeight, row.height);
        }
    }
    for (std::uint32_t v = 0; v < design.cells.size(); ++v) {
        const Cell &cell = design.cells[v];
        xs.push_back(cell.position.x);
        ys.push_back(cell.position.y);
        if (!cell.isMovable) {
            continue;
        }
        ++stats.movable;
        stats.multiRow += isTall(v) ? 1 : 0;
        (getSpanOf(cell.height) > params.macroRows ? macros : cells).push_back(v);
    }
    stats.macros = macros.size();
    std::ranges::stable_sort(cells, {}, [this](std::uint32_t v) {
        return design.cells[v].position.x;
    });
}

void MultiRowLegalizer::tryRow(std::uint32_t v, std::size_t row, Choice &best) {
    const Cell &cell = design.cells[v];
    const double x = cell.position.x;
    const double dy = rows[row].coordinate - cell.position.y;
    for (const Slot &slot : getSlots(row, getSpanOf(cell.height), cell.region, cell.width)) {
        const double reachable =
            std::clamp(x, slot.x.start, std::max(slot.x.start, slot.x.end - cell.width));
        if (getSquared(reachable - x) + getSquared(dy) >= best.cost) {
            continue;
        }
        bool feasible = false;
        const std::uint32_t id = insert(v, slot, x, feasible);
        if (feasible) {
            const double moved = clusters[id].x + getOffset(v) - x;
            const double cost = getSquared(moved) + getSquared(dy);
            if (cost < best.cost) {
                best = {.cost = cost, .row = row, .slot = slot};
            }
        }
        rollback();
    }
}

Choice MultiRowLegalizer::findChoice(std::uint32_t v) {
    Choice best;
    visitRowsNear(
        design.cells[v].position.y, TieBreak::Above,
        [&](double dy) {
            return getSquared(dy) < best.cost;
        },
        [&](std::size_t r) {
            tryRow(v, r, best);
        });
    return best;
}

void MultiRowLegalizer::legalizeCells(std::size_t frameCount) {
    parent.assign(design.cells.size(), none);
    delta.assign(design.cells.size(), 0.0);
    bottomRow.assign(design.cells.size(), 0);
    laneTouched.assign(lanes.size(), 0);
    forget();

    const std::size_t frameInterval =
        design.onFrame && frameCount > 0 ? (cells.size() + frameCount - 1) / frameCount : 0;
    for (const std::uint32_t v : cells) {
        const Choice best = findChoice(v);
        if (best.slot.lanes.empty()) {
            pending.push_back(v);
            continue;
        }
        bool feasible = false;
        insert(v, best.slot, design.cells[v].position.x, feasible);
        forget();
        bottomRow[v] = best.row;
        placed.push_back(v);
        if (frameInterval > 0 && placed.size() % frameInterval == 0) {
            std::vector<double> px = xs;
            std::vector<double> py = ys;
            resolvePlaced(px, py);
            writeFrame(px, py, "Placing cells into rows", macros.size() + placed.size());
        }
    }
    resolvePlaced(xs, ys);
}

void MultiRowLegalizer::measureResult() {
    stats.placed = placed.size() + stats.macrosPlaced;
    stats.unplaced = stats.movable - stats.placed;
    stats.multiRowPlaced = stats.macrosPlaced + static_cast<std::size_t>(std::ranges::count_if(
                                                    placed, [this](std::uint32_t v) {
                                                        return isTall(v);
                                                    }));
    for (std::size_t v = 0; v < design.cells.size(); ++v) {
        const Cell &cell = design.cells[v];
        if (cell.isMovable) {
            const double moved = std::sqrt(getSquared(xs[v] - cell.position.x) +
                                           getSquared(ys[v] - cell.position.y));
            stats.displacement += moved;
            stats.maxDisplacement = std::max(stats.maxDisplacement, moved);
        }
    }
    stats.hpwlAfter = getHpwlOf(xs, ys);
}

Stats MultiRowLegalizer::run(const MultiRowOptions &params) {
    const ScopedTimer timer("multirow");
    readCells(params);
    stats.hpwlBefore = getHpwlOf(xs, ys);
    writeFrame(xs, ys, "Input - global placement", 0);
    if (rows.empty()) {
        stats.unplaced = stats.movable;
        stats.hpwlAfter = stats.hpwlBefore;
        return stats;
    }

    legalizeMacros();
    if (!macros.empty()) {
        writeFrame(xs, ys, "Macros placed", macros.size());
    }
    buildLanes();
    legalizeCells(params.frames);
    fillGaps();

    measureResult();
    writeFrame(xs, ys, "Legal placement", stats.placed);
    for (std::size_t v = 0; v < design.cells.size(); ++v) {
        design.cells[v].position = Point(xs[v], ys[v]);
    }
    stats.seconds = timer.getElapsedSeconds();
    return stats;
}

void MultiRowLegalizer::resolvePlaced(std::vector<double> &px, std::vector<double> &py) const {
    std::vector<double> clusterX(px.size(), 0.0);
    for (const Cluster &c : clusters) {
        if (c.n > 0.0) {
            clusterX[c.root] = c.x;
        }
    }
    for (const std::uint32_t v : placed) {
        std::uint32_t root = v;
        while (parent[root] != none) {
            root = parent[root];
        }
        px[v] = clusterX[root] + getOffset(v);
        py[v] = rows[bottomRow[v]].coordinate;
    }
}

void MultiRowLegalizer::writeFrame(const std::vector<double> &px, const std::vector<double> &py,
                                   const std::string &note, std::size_t step) const {
    if (!design.onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.numSteps = cells.size() + macros.size();
    info.hpwl = getHpwlOf(px, py);
    info.hpwlInitial = stats.hpwlBefore;
    info.mandatory = true;
    design.onFrame({px.begin(), px.end()}, {py.begin(), py.end()}, info);
}

double MultiRowLegalizer::getHpwlOf(const std::vector<double> &px,
                                    const std::vector<double> &py) const {
    return getNetHpwl(
        design.nets.size(),
        [this](std::size_t n) {
            return design.nets[n];
        },
        [&](const NetPin &pin) {
            return Point(px[pin.cellId] + pin.offset.x, py[pin.cellId] + pin.offset.y);
        });
}

Solution runMultiRow(const ktDM &db, const MultiRowOptions &options, const ProgressHooks &hooks) {
    Design design = copyDesign(db);
    ktlog.echo("multi-row legalization ({} cell(s) taller than a row)", db.getMultiRowCells());
    design.onFrame = hooks.onFrame;
    MultiRowLegalizer legalizer(design);
    report(legalizer.run(options));
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::multirow
