#include "detailPlacer/fastdp/fastdp.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_hpwl.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "detailPlacer/fastdp/fastdp_options.h"
#include "geometry/kt_geometry.h"
#include "util/kt_log.h"
#include "util/kt_packedLists.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <numeric>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <oneapi/tbb/parallel_for.h>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::fastdp {

inline constexpr double eps = 1e-6;

namespace {

constexpr std::size_t noSlot = std::numeric_limits<std::size_t>::max();

struct Cells {
    std::vector<std::size_t> id;
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> width;
    std::vector<double> height;
    std::vector<int> region;

    [[nodiscard]] std::size_t size() const noexcept {
        return id.size();
    }
};

struct NetPin {
    std::size_t slot = noSlot;
    Point offset;
    Point fixedPosition;
};

struct Design {
    Cells cells;
    PackedLists<NetPin> nets;
    std::vector<Point> positions;
    std::vector<BBox> fixedBoxes;
    std::vector<Row> rows;
    std::vector<BBox> blockages;
    std::size_t tallCells = 0;
    BBox die;
    FrameHook onFrame;

    [[nodiscard]] std::vector<Point> getPositions() const {
        std::vector<Point> placed = positions;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            placed[cells.id[i]] = Point(cells.x[i], cells.y[i]);
        }
        return placed;
    }
};

double getSmallestRowHeight(const std::vector<Row> &rows) {
    double height = std::numeric_limits<double>::infinity();
    for (const Row &row : rows) {
        if (row.height > 0.0) {
            height = std::min(height, row.height);
        }
    }
    return std::isfinite(height) ? height : 1.0;
}

Design copyDesign(const ktDM &db) {
    Design design;
    design.rows = db.getFencedRows();
    design.die = db.getPlacementDieBox();
    const Graph &graph = db.getGraph();
    const double macroHeight = db.getMacroHeight();
    const double rowHeight = getSmallestRowHeight(design.rows);
    std::vector<std::size_t> slotOf(graph.getNumCells(), noSlot);
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        const bool fixed = cell.isFixed || cell.height > macroHeight;
        const bool tall = cell.height > rowHeight + eps;
        const bool movable = !fixed && !cell.isTerminal;
        const BBox box = BBox::of(cell.position.x, cell.position.y, cell.width, cell.height);
        design.positions.push_back(cell.position);
        if (fixed || tall) {
            design.fixedBoxes.push_back(box);
        }
        if (movable && !tall) {
            slotOf[v] = design.cells.size();
            design.cells.id.push_back(v);
            design.cells.x.push_back(cell.position.x);
            design.cells.y.push_back(cell.position.y);
            design.cells.width.push_back(cell.width);
            design.cells.height.push_back(cell.height);
            design.cells.region.push_back(cell.regionId);
            continue;
        }
        design.tallCells += movable ? 1 : 0;
        if (cell.width > 0.0 && cell.height > 0.0) {
            design.blockages.push_back(box);
        }
    }
    std::vector<NetPin> pins;
    for (std::size_t n = 0; n < graph.getNumNets(); ++n) {
        pins.clear();
        for (const std::size_t pinId : graph.getNetPins(n)) {
            const Pin &pin = graph.getPin(pinId);
            const Point &origin = graph.getCell(pin.cellId).position;
            pins.push_back(
                {.slot = slotOf[pin.cellId],
                 .offset = pin.offset,
                 .fixedPosition = Point(origin.x + pin.offset.x, origin.y + pin.offset.y)});
        }
        design.nets.add(pins);
    }
    return design;
}

constexpr double inf = std::numeric_limits<double>::infinity();

struct Span {
    BBox box;
    double site = 1.0;
    std::size_t row = 0;
    int region = noRegion;
    std::vector<std::size_t> cells;

    [[nodiscard]] double getWidth() const noexcept {
        return std::floor(box.upperRight.x / site + eps) * site -
               std::ceil(box.lowerLeft.x / site - eps) * site;
    }
    [[nodiscard]] bool contains(double px, double pw) const noexcept {
        return px >= box.lowerLeft.x - eps && px + pw <= box.upperRight.x + eps;
    }
};

struct CellPin {
    std::size_t net = 0;
    Point offset;
};

struct OptimalRegion {
    Interval x;
    Interval y;
};

struct Move {
    std::size_t cell = noSlot;
    Point position;
};

struct NetBox {
    BBox box = BBox::getEmpty();
    std::uint32_t atXlo = 0;
    std::uint32_t atXhi = 0;
    std::uint32_t atYlo = 0;
    std::uint32_t atYhi = 0;
    bool stale = true;
};

struct NetChange {
    std::size_t net = 0;
    BBox moved = BBox::getEmpty();
    std::uint32_t fromXlo = 0;
    std::uint32_t fromXhi = 0;
    std::uint32_t fromYlo = 0;
    std::uint32_t fromYhi = 0;
    bool stale = false;

    void countEdges(const BBox &box, const Point &pin) {
        fromXlo += pin.x == box.lowerLeft.x ? 1 : 0;
        fromXhi += pin.x == box.upperRight.x ? 1 : 0;
        fromYlo += pin.y == box.lowerLeft.y ? 1 : 0;
        fromYhi += pin.y == box.upperRight.y ? 1 : 0;
    }
};

class NetsOfCell {
public:
    explicit NetsOfCell(std::span<const CellPin> pinsOfCell) : pins(pinsOfCell) {}

    struct Iterator {
        std::span<const CellPin> rest;

        [[nodiscard]] std::span<const CellPin> operator*() const {
            const auto end = std::ranges::find_if(rest, [this](const CellPin &pin) {
                return pin.net != rest.front().net;
            });
            return {rest.begin(), end};
        }
        Iterator &operator++() {
            rest = rest.subspan((**this).size());
            return *this;
        }
        [[nodiscard]] bool operator==(std::default_sentinel_t) const {
            return rest.empty();
        }
    };

    [[nodiscard]] Iterator begin() const {
        return {pins};
    }
    [[nodiscard]] static std::default_sentinel_t end() {
        return {};
    }

private:
    std::span<const CellPin> pins;
};

struct WindowPin {
    std::size_t net = 0;
    std::size_t order = 0;
    double x = 0.0;
};

Interval getMedianInterval(std::vector<double> &values) {
    const std::size_t k = values.size() / 2;
    std::ranges::nth_element(values, values.begin() + static_cast<std::ptrdiff_t>(k));
    const double hi = values[k];
    const double lo =
        k == 0 ? hi
               : *std::max_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(k));
    return Interval(lo, hi);
}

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
        std::array<double, capacity> shifted;
        std::transform(other.kept.begin(), other.kept.begin() + other.count, shifted.begin(),
                       [shift](double bound) {
                           return bound - shift;
                       });
        std::merge(kept.begin(), kept.begin() + count, shifted.begin(),
                   shifted.begin() + other.count, merged.begin());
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

double snapWithin(double x, double site, double w, double lo, double hi) {
    const double first = std::ceil(lo / site - eps) * site;
    const double last = std::floor((hi - w) / site + eps) * site;
    return std::clamp(std::round(x / site) * site, first, std::max(first, last));
}

double getSecondsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

struct Stats {
    std::size_t globalSwaps = 0;
    std::size_t verticalSwaps = 0;
    std::size_t reorderMoves = 0;
    std::size_t clusterMoves = 0;
    std::size_t rolledBack = 0;
    double hpwlBefore = 0.0;
    double hpwlAfter = 0.0;
    std::size_t overlappingPairs = 0;
    std::size_t offRow = 0;
    std::size_t leftInPlace = 0;
    std::size_t offSite = 0;
    std::size_t overFixed = 0;
    double seconds = 0.0;
    double globalSeconds = 0.0;
    double verticalSeconds = 0.0;
    double reorderSeconds = 0.0;
    double clusterSeconds = 0.0;
};

void report(const Stats &r) {
    ktReportTable t("Detailed placement (FastDP)");
    t.setHeaders({"metric", "value"});
    t.addRow({"global swaps", std::format("{} ({:.3f}s)", r.globalSwaps, r.globalSeconds)});
    t.addRow({"vertical swaps", std::format("{} ({:.3f}s)", r.verticalSwaps, r.verticalSeconds)});
    t.addRow({"reorder moves", std::format("{} ({:.3f}s)", r.reorderMoves, r.reorderSeconds)});
    t.addRow({"cluster moves", std::format("{} ({:.3f}s)", r.clusterMoves, r.clusterSeconds)});
    t.addRow({"passes rolled back", std::format("{}", r.rolledBack)});
    t.addRow({"HPWL before", std::format("{:.6e}", r.hpwlBefore)});
    t.addRow({"HPWL after", std::format("{:.6e}", r.hpwlAfter)});
    t.addRow(
        {"HPWL change", std::format("{:+.2f}%", 100.0 * (r.hpwlAfter - r.hpwlBefore) /
                                                    (r.hpwlBefore > 0.0 ? r.hpwlBefore : 1.0))});
    t.addRow({"seconds", std::format("{:.3f}", r.seconds)});
    t.addRow({"overlapping pairs", std::format("{}", r.overlappingPairs)});
    t.addRow({"cells off row", std::format("{}", r.offRow)});
    t.addRow({"cells left in place", std::format("{}", r.leftInPlace)});
    t.addRow({"cells off site", std::format("{}", r.offSite)});
    t.addRow({"cells over macro", std::format("{}", r.overFixed)});
    t.emit();
    if (r.overlappingPairs != 0 || r.offRow != 0 || r.overFixed != 0) {
        ktlog.warning("detailed placement broke legality; see the counts above");
    }
}

}  // namespace

class FastDetailedPlacer {
public:
    explicit FastDetailedPlacer(Design &d) : design(d) {}

    Stats place(const FastdpOptions &params);

    Design &design;
    const std::vector<std::size_t> &mov = design.cells.id;
    std::vector<double> &cellX = design.cells.x;
    std::vector<double> &cellY = design.cells.y;

private:
    struct Window {
        std::size_t span = noSlot;
        std::size_t first = 0;
        std::size_t last = 0;
        double lo = 0.0;
        double hi = 0.0;
    };

    struct Candidate {
        double benefit = 0.0;
        std::size_t partner = noSlot;
        std::size_t span = noSlot;
        double x = 0.0;
        double partnerX = 0.0;
    };

    struct ChangeSlot {
        std::uint32_t stamp = 0;
        std::uint32_t change = 0;
    };

    struct DeltaScratch {
        std::vector<std::size_t> moveOf;
        std::vector<ChangeSlot> slotOfNet;
        std::vector<NetChange> changes;
        std::uint32_t stamp = 0;
    };

    struct Plan {
        bool active = false;
        double targetX = 0.0;
        std::vector<Candidate> found;
    };

    void buildSpans();
    void assignCells();
    void indexFixed();
    void buildNetlist();

    [[nodiscard]] double getHpwl() const;
    [[nodiscard]] double getWirelengthDelta(std::span<const Move> moves) const;
    [[nodiscard]] double getWirelengthDelta(std::span<const Move> moves, DeltaScratch &sc) const;
    [[nodiscard]] DeltaScratch getFreshScratch() const;
    [[nodiscard]] double getNetDelta(std::size_t n, std::span<const Move> moves,
                                     const std::vector<std::size_t> &moveOf) const;
    [[nodiscard]] NetBox measure(std::size_t n) const;
    void refreshBoxes() const;
    void moveCell(std::size_t c, const Point &to);
    [[nodiscard]] BBox getBoxWithout(std::size_t c, std::span<const CellPin> pins) const;
    [[nodiscard]] OptimalRegion getOptimalRegion(std::size_t c) const;

    [[nodiscard]] std::size_t getIndexIn(std::size_t s, std::size_t c) const;
    [[nodiscard]] double getGap(std::size_t s, std::ptrdiff_t g) const;
    [[nodiscard]] double snap(double x, std::size_t s, double w) const;
    [[nodiscard]] double getPenalty(double excess, double nearRoom, double wideRoom) const;
    [[nodiscard]] double getCellPenalty(std::size_t s, std::size_t k, double excess) const;
    [[nodiscard]] std::size_t getNearestRow(double y) const;

    [[nodiscard]] Candidate swapWith(std::size_t i, std::size_t j, DeltaScratch &sc) const;
    [[nodiscard]] Candidate moveInto(std::size_t i, std::size_t s, std::size_t g, double target,
                                     DeltaScratch &sc) const;
    [[nodiscard]] std::size_t getGapAt(std::size_t s, double x) const;
    [[nodiscard]] Plan getGlobalPlan(std::size_t i, DeltaScratch &sc) const;
    [[nodiscard]] Plan getVerticalPlan(std::size_t i, DeltaScratch &sc) const;
    [[nodiscard]] bool commit(std::size_t i, const Plan &plan);
    std::size_t sweepCells(Plan (FastDetailedPlacer::*plan)(std::size_t, DeltaScratch &) const);
    void apply(std::size_t i, const Candidate &c);
    [[nodiscard]] bool overlapsOthers(std::size_t s, double x, double w, const Candidate &c,
                                      std::size_t i) const;
    [[nodiscard]] bool overlapsAfter(std::size_t i, const Candidate &c) const;
    [[nodiscard]] bool applyIfShorter(std::size_t i, const Candidate &c);
    [[nodiscard]] bool applyFirstShorter(std::size_t i, std::vector<Candidate> &found);
    void relocate(std::size_t c, double nx, std::size_t s);
    void detach(std::size_t c);
    void attach(std::size_t c, std::size_t s);
    [[nodiscard]] Window getWindowAt(std::size_t s, std::size_t k) const;
    [[nodiscard]] Window getWholeSpan(std::size_t s) const;
    void legalizeWindow(const Window &w);

    std::size_t globalSwap();
    std::size_t verticalSwap();
    std::size_t keepShorter(std::size_t (FastDetailedPlacer::*sweep)(), bool &batchPays);
    void legalizeBatch();
    std::size_t localReorder();
    std::size_t clusterSegments();
    std::size_t clusterWindow(const Window &w);
    [[nodiscard]] std::vector<WindowPin> getWidePins(const Window &w) const;
    [[nodiscard]] std::optional<Interval> getWideReach(std::size_t net, std::size_t own,
                                                       const Window &w,
                                                       std::span<const WindowPin> widePins) const;
    [[nodiscard]] std::vector<Move> clusterProposal(const Window &w,
                                                    std::vector<std::size_t> &order) const;
    std::size_t commitCluster(const Window &w, const std::vector<Move> &placed);
    [[nodiscard]] std::vector<Move> getBestOrder(std::size_t s, std::size_t k,
                                                 DeltaScratch &sc) const;

    void selfCheck(Stats &res) const;

    struct Snapshot {
        std::vector<double> x;
        std::vector<double> y;
        std::vector<std::size_t> spanOf;
        std::vector<Span> spans;
        std::vector<double> used;
    };
    [[nodiscard]] Snapshot getSnapshot() const;
    void restore(Snapshot saved);
    void writeFrame(const std::string &note, std::size_t step = 0) const;
    double hpwlInput = 0.0;

    FastdpOptions opts;
    const std::vector<double> &cellW = design.cells.width;
    const std::vector<double> &cellH = design.cells.height;
    const std::vector<int> &cellRegion = design.cells.region;
    std::vector<char> stranded;
    std::vector<std::size_t> spanOf;
    std::vector<Span> spans;
    std::vector<double> used;
    std::vector<std::vector<std::size_t>> spansInRow;
    std::vector<double> rowY;
    const PackedLists<NetPin> &netPins = design.nets;
    PackedLists<CellPin> cellPins;
    mutable std::vector<NetBox> netBox;
    mutable std::vector<std::size_t> staleNets;
    const std::vector<BBox> &fixedBoxes = design.fixedBoxes;
    std::vector<std::vector<std::size_t>> fixedByBand;
    double bandY = inf;
    double bandY0 = 0.0;

    std::vector<std::size_t> orderOf;
    bool batched = false;
    std::vector<std::size_t> batchSpans;
    mutable DeltaScratch deltaScratch;
};

void FastDetailedPlacer::buildSpans() {
    const std::vector<Row> &rows = design.rows;
    rowY.clear();
    for (const Row &ri : rows) {
        rowY.push_back(ri.coordinate);
    }
    stranded.assign(mov.size(), 0);
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::vector<std::vector<Interval>> blocked(rows.size());
        const auto block = [&](const BBox &b) {
            auto r = std::ranges::upper_bound(rows, b.lowerLeft.y + eps, {}, [](const Row &ri) {
                return ri.coordinate + ri.height;
            });
            for (; r != rows.end() && r->coordinate < b.upperRight.y - eps; ++r) {
                blocked[static_cast<std::size_t>(r - rows.begin())].push_back(b.getX());
            }
        };
        for (const BBox &b : design.blockages) {
            block(b);
        }
        for (std::size_t i = 0; i < mov.size(); ++i) {
            if (stranded[i]) {
                block(BBox::of(cellX[i], cellY[i], cellW[i], cellH[i]));
            }
        }

        spans.clear();
        spansInRow.assign(rows.size(), {});
        for (std::size_t r = 0; r < rows.size(); ++r) {
            const Row &ri = rows[r];
            std::vector<Interval> &obs = blocked[r];
            std::ranges::stable_sort(obs);
            for (const Subrow &sub : ri.subrows) {
                const auto emit = [&](double lo, double hi) {
                    if (hi > lo + eps) {
                        spansInRow[r].push_back(spans.size());
                        spans.push_back(Span{.box = BBox(Point(lo, ri.coordinate),
                                                         Point(hi, ri.coordinate + ri.height)),
                                             .site = ri.getPitch() > 0.0 ? ri.getPitch() : 1.0,
                                             .row = r,
                                             .region = sub.region,
                                             .cells = {}});
                    }
                };
                double cursor = sub.x.start;
                for (const Interval &o : obs) {
                    if (o.end <= cursor + eps || o.start >= sub.x.end - eps) {
                        continue;
                    }
                    emit(cursor, std::min(o.start, sub.x.end));
                    cursor = std::max(cursor, o.end);
                }
                emit(cursor, sub.x.end);
            }
        }
        assignCells();
        if (attempt == 1 || std::ranges::none_of(spanOf, [](std::size_t s) {
                return s == noSlot;
            })) {
            break;
        }
        for (std::size_t i = 0; i < mov.size(); ++i) {
            stranded[i] = spanOf[i] == noSlot ? 1 : 0;
        }
    }
    used.assign(spans.size(), 0.0);
    for (std::size_t s = 0; s < spans.size(); ++s) {
        for (const std::size_t c : spans[s].cells) {
            used[s] += cellW[c];
        }
    }
}

void FastDetailedPlacer::assignCells() {
    spanOf.assign(mov.size(), noSlot);
    for (std::size_t i = 0; i < mov.size(); ++i) {
        if (stranded[i]) {
            continue;
        }
        const std::size_t r = getNearestRow(cellY[i]);
        if (r == noSlot || std::abs(rowY[r] - cellY[i]) > eps) {
            continue;
        }
        for (const std::size_t s : spansInRow[r]) {
            if (spans[s].region == cellRegion[i] && spans[s].contains(cellX[i], cellW[i])) {
                spanOf[i] = s;
                spans[s].cells.push_back(i);
                break;
            }
        }
    }
    for (Span &sp : spans) {
        std::ranges::stable_sort(sp.cells, {}, [this](std::size_t c) {
            return cellX[c];
        });
    }
}

void FastDetailedPlacer::indexFixed() {
    bandY0 = rowY.empty() ? 0.0 : rowY.front();
    for (const Row &ri : design.rows) {
        if (ri.height > 0.0) {
            bandY = std::min(bandY, ri.height);
        }
    }
    if (!std::isfinite(bandY)) {
        bandY = 1.0;
    }
    const std::size_t bands = design.rows.size() + 2;
    fixedByBand.assign(bands, {});
    const auto band = [&](double y) {
        return std::clamp<long>(static_cast<long>(std::floor((y - bandY0) / bandY)), 0,
                                static_cast<long>(bands) - 1);
    };
    for (std::size_t i = 0; i < fixedBoxes.size(); ++i) {
        for (long b = band(fixedBoxes[i].lowerLeft.y); b <= band(fixedBoxes[i].upperRight.y); ++b) {
            fixedByBand[static_cast<std::size_t>(b)].push_back(i);
        }
    }
}

void FastDetailedPlacer::buildNetlist() {
    std::vector<std::vector<CellPin>> pinsOfCell(mov.size());
    for (std::size_t n = 0; n < netPins.size(); ++n) {
        for (const NetPin &p : netPins[n]) {
            if (p.slot != noSlot) {
                pinsOfCell[p.slot].push_back({.net = n, .offset = p.offset});
            }
        }
    }
    cellPins = {};
    for (const std::vector<CellPin> &pins : pinsOfCell) {
        cellPins.add(pins);
    }
    netBox.assign(netPins.size(), {});
    staleNets.resize(netPins.size());
    std::iota(staleNets.begin(), staleNets.end(), std::size_t{0});
    refreshBoxes();
    deltaScratch = getFreshScratch();
    orderOf.assign(mov.size(), noSlot);
}

NetBox FastDetailedPlacer::measure(std::size_t n) const {
    NetBox out{.stale = false};
    const auto at = [this](const NetPin &p) {
        return p.slot == noSlot ? p.fixedPosition
                                : Point(cellX[p.slot] + p.offset.x, cellY[p.slot] + p.offset.y);
    };
    for (const NetPin &p : netPins[n]) {
        const auto [x, y] = at(p);
        out.box.extend(x, y);
    }
    for (const NetPin &p : netPins[n]) {
        const auto [x, y] = at(p);
        out.atXlo += x == out.box.lowerLeft.x ? 1 : 0;
        out.atXhi += x == out.box.upperRight.x ? 1 : 0;
        out.atYlo += y == out.box.lowerLeft.y ? 1 : 0;
        out.atYhi += y == out.box.upperRight.y ? 1 : 0;
    }
    return out;
}

void FastDetailedPlacer::refreshBoxes() const {
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, staleNets.size()),
                      [this](const tbb::blocked_range<std::size_t> &range) {
                          for (std::size_t k = range.begin(); k < range.end(); ++k) {
                              const std::size_t n = staleNets[k];
                              if (netBox[n].stale) {
                                  netBox[n] = measure(n);
                              }
                          }
                      });
    staleNets.clear();
}

void FastDetailedPlacer::moveCell(std::size_t c, const Point &to) {
    const auto leave = [](double at, double edge, std::uint32_t &count) {
        if (at != edge) {
            return true;
        }
        if (count > 1) {
            --count;
            return true;
        }
        return false;
    };
    const auto reachLow = [](double at, double &edge, std::uint32_t &count) {
        if (at < edge) {
            edge = at;
            count = 1;
        } else if (at == edge) {
            ++count;
        }
    };
    const auto reachHigh = [](double at, double &edge, std::uint32_t &count) {
        if (at > edge) {
            edge = at;
            count = 1;
        } else if (at == edge) {
            ++count;
        }
    };
    for (const CellPin &pin : cellPins[c]) {
        const std::size_t n = pin.net;
        NetBox &b = netBox[n];
        if (b.stale) {
            continue;
        }
        const double ox = cellX[c] + pin.offset.x;
        const double oy = cellY[c] + pin.offset.y;
        if (!leave(ox, b.box.lowerLeft.x, b.atXlo) || !leave(ox, b.box.upperRight.x, b.atXhi) ||
            !leave(oy, b.box.lowerLeft.y, b.atYlo) || !leave(oy, b.box.upperRight.y, b.atYhi)) {
            b.stale = true;
            staleNets.push_back(n);
            continue;
        }
        const double nx = to.x + pin.offset.x;
        const double ny = to.y + pin.offset.y;
        reachLow(nx, b.box.lowerLeft.x, b.atXlo);
        reachHigh(nx, b.box.upperRight.x, b.atXhi);
        reachLow(ny, b.box.lowerLeft.y, b.atYlo);
        reachHigh(ny, b.box.upperRight.y, b.atYhi);
    }
    cellX[c] = to.x;
    cellY[c] = to.y;
}

double FastDetailedPlacer::getHpwl() const {
    return getNetHpwl(
        netPins.size(),
        [this](std::size_t n) {
            return netPins[n];
        },
        [this](const NetPin &p) {
            return p.slot == noSlot ? p.fixedPosition
                                    : Point(cellX[p.slot] + p.offset.x, cellY[p.slot] + p.offset.y);
        });
}

FastDetailedPlacer::DeltaScratch FastDetailedPlacer::getFreshScratch() const {
    return {.moveOf = std::vector<std::size_t>(mov.size(), noSlot),
            .slotOfNet = std::vector<ChangeSlot>(design.nets.size()),
            .changes = {},
            .stamp = 0};
}

double FastDetailedPlacer::getWirelengthDelta(std::span<const Move> moves) const {
    return getWirelengthDelta(moves, deltaScratch);
}

double FastDetailedPlacer::getNetDelta(std::size_t n, std::span<const Move> moves,
                                       const std::vector<std::size_t> &moveOf) const {
    BBox before = BBox::getEmpty();
    BBox after = BBox::getEmpty();
    for (const NetPin &p : netPins[n]) {
        if (p.slot == noSlot) {
            before.extend(p.fixedPosition);
            after.extend(p.fixedPosition);
            continue;
        }
        before.extend(cellX[p.slot] + p.offset.x, cellY[p.slot] + p.offset.y);
        if (const std::size_t k = moveOf[p.slot]; k != noSlot) {
            after.extend(moves[k].position.x + p.offset.x, moves[k].position.y + p.offset.y);
        } else {
            after.extend(cellX[p.slot] + p.offset.x, cellY[p.slot] + p.offset.y);
        }
    }
    return after.getHalfPerimeter() - before.getHalfPerimeter();
}

double FastDetailedPlacer::getWirelengthDelta(std::span<const Move> moves, DeltaScratch &sc) const {
    const bool serial = &sc == &deltaScratch;
    if (++sc.stamp == 0) {
        std::ranges::fill(sc.slotOfNet, ChangeSlot{});
        sc.stamp = 1;
    }
    const std::uint32_t stamp = sc.stamp;
    sc.changes.clear();
    for (std::size_t k = 0; k < moves.size(); ++k) {
        sc.moveOf[moves[k].cell] = k;
    }
    for (const Move &m : moves) {
        for (const CellPin &pin : cellPins[m.cell]) {
            const std::size_t n = pin.net;
            ChangeSlot &slot = sc.slotOfNet[n];
            if (slot.stamp != stamp) {
                slot = {.stamp = stamp, .change = static_cast<std::uint32_t>(sc.changes.size())};
                sc.changes.push_back({.net = n});
                if (serial && netBox[n].stale) {
                    netBox[n] = measure(n);
                }
                sc.changes.back().stale = netBox[n].stale;
            }
            NetChange &change = sc.changes[slot.change];
            if (change.stale) {
                continue;
            }
            const NetBox &b = netBox[n];
            change.countEdges(b.box,
                              Point(cellX[m.cell] + pin.offset.x, cellY[m.cell] + pin.offset.y));
            change.moved.extend(m.position.x + pin.offset.x, m.position.y + pin.offset.y);
        }
    }
    double delta = 0.0;
    for (const NetChange &change : sc.changes) {
        const NetBox &b = netBox[change.net];
        if (change.stale ||
            (change.fromXlo == b.atXlo && change.moved.lowerLeft.x > b.box.lowerLeft.x) ||
            (change.fromXhi == b.atXhi && change.moved.upperRight.x < b.box.upperRight.x) ||
            (change.fromYlo == b.atYlo && change.moved.lowerLeft.y > b.box.lowerLeft.y) ||
            (change.fromYhi == b.atYhi && change.moved.upperRight.y < b.box.upperRight.y)) {
            delta += getNetDelta(change.net, moves, sc.moveOf);
            continue;
        }
        BBox after = b.box;
        after.extend(change.moved.lowerLeft);
        after.extend(change.moved.upperRight);
        delta += after.getHalfPerimeter() - b.box.getHalfPerimeter();
    }
    for (const Move &m : moves) {
        sc.moveOf[m.cell] = noSlot;
    }
    return delta;
}

BBox FastDetailedPlacer::getBoxWithout(std::size_t c, std::span<const CellPin> pins) const {
    const std::size_t n = pins.front().net;
    if (const NetBox &b = netBox[n]; !b.stale) {
        NetChange own;
        for (const CellPin &pin : pins) {
            own.countEdges(b.box, Point(cellX[c] + pin.offset.x, cellY[c] + pin.offset.y));
        }
        if (own.fromXlo < b.atXlo && own.fromXhi < b.atXhi && own.fromYlo < b.atYlo &&
            own.fromYhi < b.atYhi) {
            return b.box;
        }
    }
    BBox others = BBox::getEmpty();
    for (const NetPin &p : netPins[n]) {
        if (p.slot == noSlot) {
            others.extend(p.fixedPosition);
        } else if (p.slot != c) {
            others.extend(cellX[p.slot] + p.offset.x, cellY[p.slot] + p.offset.y);
        }
    }
    return others;
}

OptimalRegion FastDetailedPlacer::getOptimalRegion(std::size_t c) const {
    std::vector<double> xs;
    std::vector<double> ys;
    for (const std::span<const CellPin> pins : NetsOfCell(cellPins[c])) {
        const BBox others = getBoxWithout(c, pins);
        if (others.isEmpty()) {
            continue;
        }
        const Point own = pins.front().offset;
        xs.insert(xs.end(), {others.lowerLeft.x - own.x, others.upperRight.x - own.x});
        ys.insert(ys.end(), {others.lowerLeft.y - own.y, others.upperRight.y - own.y});
    }
    if (xs.empty()) {
        return {.x = Interval(cellX[c], cellX[c]), .y = Interval(cellY[c], cellY[c])};
    }
    return {.x = getMedianInterval(xs), .y = getMedianInterval(ys)};
}

std::size_t FastDetailedPlacer::getIndexIn(std::size_t s, std::size_t c) const {
    const std::vector<std::size_t> &cells = spans[s].cells;
    auto it = std::ranges::lower_bound(cells, cellX[c] - eps, {}, [this](std::size_t a) {
        return cellX[a];
    });
    while (it != cells.end() && *it != c) {
        ++it;
    }
    if (it == cells.end()) {
        it = std::ranges::find(cells, c);
    }
    return static_cast<std::size_t>(it - cells.begin());
}

double FastDetailedPlacer::getGap(std::size_t s, std::ptrdiff_t g) const {
    const Span &sp = spans[s];
    const auto n = static_cast<std::ptrdiff_t>(sp.cells.size());
    if (g < 0 || g > n) {
        return 0.0;
    }
    double left = sp.box.lowerLeft.x;
    if (g > 0) {
        const std::size_t prev = sp.cells[static_cast<std::size_t>(g - 1)];
        left = cellX[prev] + cellW[prev];
    }
    const double right =
        g == n ? sp.box.upperRight.x : cellX[sp.cells[static_cast<std::size_t>(g)]];
    return std::max(0.0, right - left);
}

double FastDetailedPlacer::snap(double x, std::size_t s, double w) const {
    return snapWithin(x, spans[s].site, w, spans[s].box.lowerLeft.x, spans[s].box.upperRight.x);
}

double FastDetailedPlacer::getPenalty(double excess, double nearRoom, double wideRoom) const {
    return std::max(0.0, excess - nearRoom) * opts.penaltyWeight1 +
           std::max(0.0, excess - wideRoom) * opts.penaltyWeight2;
}

double FastDetailedPlacer::getCellPenalty(std::size_t s, std::size_t k, double excess) const {
    if (excess <= 0.0) {
        return 0.0;
    }
    const auto g = static_cast<std::ptrdiff_t>(k);
    const double nearRoom = getGap(s, g) + getGap(s, g + 1);
    return getPenalty(excess, nearRoom, nearRoom + getGap(s, g - 1) + getGap(s, g + 2));
}

std::size_t FastDetailedPlacer::getNearestRow(double y) const {
    if (rowY.empty()) {
        return noSlot;
    }
    const auto it = std::ranges::lower_bound(rowY, y);
    if (it == rowY.end()) {
        return rowY.size() - 1;
    }
    if (it != rowY.begin() && y - *std::prev(it) < *it - y) {
        return static_cast<std::size_t>(it - rowY.begin()) - 1;
    }
    return static_cast<std::size_t>(it - rowY.begin());
}

FastDetailedPlacer::Candidate FastDetailedPlacer::swapWith(std::size_t i, std::size_t j,
                                                           DeltaScratch &sc) const {
    const std::size_t si = spanOf[i];
    const std::size_t sj = spanOf[j];
    if (j == i || sj == noSlot || spans[si].region != cellRegion[j]) {
        return {};
    }
    if (si != sj && (used[sj] - cellW[j] + cellW[i] > spans[sj].getWidth() + eps ||
                     used[si] - cellW[i] + cellW[j] > spans[si].getWidth() + eps)) {
        return {};
    }
    const double xi = snap(cellX[j] + 0.5 * (cellW[j] - cellW[i]), sj, cellW[i]);
    const double xj = snap(cellX[i] + 0.5 * (cellW[i] - cellW[j]), si, cellW[j]);
    const std::array<Move, 2> moves{
        Move{.cell = i, .position = Point(xi, spans[sj].box.lowerLeft.y)},
        Move{.cell = j, .position = Point(xj, spans[si].box.lowerLeft.y)}};
    const double overlap = cellW[i] > cellW[j]
                               ? getCellPenalty(sj, getIndexIn(sj, j), cellW[i] - cellW[j])
                               : getCellPenalty(si, getIndexIn(si, i), cellW[j] - cellW[i]);
    return {.benefit = -getWirelengthDelta(moves, sc) - overlap,
            .partner = j,
            .span = sj,
            .x = xi,
            .partnerX = xj};
}

FastDetailedPlacer::Candidate FastDetailedPlacer::moveInto(std::size_t i, std::size_t s,
                                                           std::size_t g, double target,
                                                           DeltaScratch &sc) const {
    if (s != spanOf[i] && used[s] + cellW[i] > spans[s].getWidth() + eps) {
        return {};
    }
    const Span &sp = spans[s];
    const auto gi = static_cast<std::ptrdiff_t>(g);
    const double room = getGap(s, gi);
    const double left =
        g == 0 ? sp.box.lowerLeft.x : cellX[sp.cells[g - 1]] + cellW[sp.cells[g - 1]];
    const double x = room >= cellW[i]
                         ? snap(std::clamp(target, left, left + room - cellW[i]), s, cellW[i])
                         : snap(left + 0.5 * (room - cellW[i]), s, cellW[i]);
    const std::array<Move, 1> moves{Move{.cell = i, .position = Point(x, sp.box.lowerLeft.y)}};
    const double overlap =
        room >= cellW[i] ? 0.0
                         : getPenalty(cellW[i], room, room + getGap(s, gi - 1) + getGap(s, gi + 1));
    return {.benefit = -getWirelengthDelta(moves, sc) - overlap,
            .partner = noSlot,
            .span = s,
            .x = x,
            .partnerX = 0.0};
}

FastDetailedPlacer::Plan FastDetailedPlacer::getGlobalPlan(std::size_t i, DeltaScratch &sc) const {
    if (spanOf[i] == noSlot) {
        return {};
    }
    const OptimalRegion region = getOptimalRegion(i);
    if (region.x.contains(cellX[i], eps) && region.y.contains(cellY[i], eps)) {
        return {};
    }
    const double cx = region.x.getCenter();
    const double cy = region.y.getCenter();
    std::vector<std::size_t> rows;
    const auto lo = std::ranges::lower_bound(rowY, region.y.start - eps);
    const auto hi = std::ranges::upper_bound(rowY, region.y.end + eps);
    for (auto r = lo; r != hi; ++r) {
        rows.push_back(static_cast<std::size_t>(r - rowY.begin()));
    }
    if (rows.empty()) {
        rows.push_back(getNearestRow(cy));
    }
    std::ranges::stable_sort(rows, {}, [&](std::size_t r) {
        return std::abs(rowY[r] - cy);
    });

    struct Item {
        double distance;
        std::size_t index;
        bool isGap;
    };
    std::vector<Item> items;
    std::size_t budget = opts.swapCandidates;
    std::vector<Candidate> found;
    for (const std::size_t r : rows) {
        for (const std::size_t s : spansInRow[r]) {
            const Span &sp = spans[s];
            if (sp.region != cellRegion[i] || sp.box.upperRight.x < region.x.start ||
                sp.box.lowerLeft.x > region.x.end + cellW[i]) {
                continue;
            }
            const std::vector<std::size_t> &cells = sp.cells;
            const auto at =
                static_cast<std::size_t>(std::ranges::lower_bound(cells, cx, {},
                                                                  [this](std::size_t c) {
                                                                      return cellX[c];
                                                                  }) -
                                         cells.begin());
            const std::size_t first = at > budget ? at - budget : 0;
            const std::size_t last = std::min(cells.size(), at + budget);
            items.clear();
            for (std::size_t k = first; k < last; ++k) {
                if (region.x.contains(cellX[cells[k]], eps)) {
                    items.push_back(
                        {.distance = std::abs(cellX[cells[k]] - cx), .index = k, .isGap = false});
                }
            }
            for (std::size_t g = first; g <= last; ++g) {
                const double left =
                    g == 0 ? sp.box.lowerLeft.x : cellX[cells[g - 1]] + cellW[cells[g - 1]];
                const double right = g == cells.size() ? sp.box.upperRight.x : cellX[cells[g]];
                if (right > left + eps && right >= region.x.start - eps &&
                    left <= region.x.end + eps) {
                    items.push_back({.distance = std::abs(std::clamp(cx, left, right) - cx),
                                     .index = g,
                                     .isGap = true});
                }
            }
            std::ranges::stable_sort(items, {}, &Item::distance);
            for (const Item &item : items) {
                const Candidate c = item.isGap ? moveInto(i, s, item.index, cx, sc)
                                               : swapWith(i, cells[item.index], sc);
                if (c.span != noSlot && c.benefit > eps) {
                    found.push_back(c);
                }
                if (--budget == 0) {
                    break;
                }
            }
            if (budget == 0) {
                break;
            }
        }
        if (budget == 0) {
            break;
        }
    }
    std::ranges::stable_sort(found, std::ranges::greater{}, &Candidate::benefit);
    return {.active = true, .targetX = cx, .found = std::move(found)};
}

std::size_t FastDetailedPlacer::getGapAt(std::size_t s, double x) const {
    const std::vector<std::size_t> &cells = spans[s].cells;
    return static_cast<std::size_t>(std::ranges::lower_bound(cells, x - eps, {},
                                                             [this](std::size_t c) {
                                                                 return cellX[c];
                                                             }) -
                                    cells.begin());
}

bool FastDetailedPlacer::commit(std::size_t i, const Plan &plan) {
    if (!plan.active || spanOf[i] == noSlot) {
        return false;
    }
    std::vector<Candidate> fresh;
    const std::size_t limit = std::min(plan.found.size(), opts.refreshCandidates);
    for (std::size_t k = 0; k < limit; ++k) {
        const Candidate &c = plan.found[k];
        const Candidate now = c.partner != noSlot ? swapWith(i, c.partner, deltaScratch)
                                                  : moveInto(i, c.span, getGapAt(c.span, c.x),
                                                             plan.targetX, deltaScratch);
        if (now.span != noSlot && now.benefit > eps) {
            fresh.push_back(now);
        }
    }
    return applyFirstShorter(i, fresh);
}

std::size_t FastDetailedPlacer::sweepCells(Plan (FastDetailedPlacer::*plan)(std::size_t,
                                                                            DeltaScratch &) const) {
    tbb::enumerable_thread_specific<DeltaScratch> local([this] {
        return getFreshScratch();
    });
    const std::size_t batch = std::max<std::size_t>(opts.parallelBatch, 1);
    std::vector<Plan> plans;
    std::size_t moves = 0;
    for (std::size_t begin = 0; begin < mov.size(); begin += batch) {
        const std::size_t end = std::min(mov.size(), begin + batch);
        plans.assign(end - begin, Plan{});
        refreshBoxes();
        tbb::parallel_for(tbb::blocked_range<std::size_t>(begin, end),
                          [&](const tbb::blocked_range<std::size_t> &range) {
                              DeltaScratch &sc = local.local();
                              for (std::size_t i = range.begin(); i < range.end(); ++i) {
                                  plans[i - begin] = (this->*plan)(i, sc);
                              }
                          });
        for (std::size_t i = begin; i < end; ++i) {
            moves += commit(i, plans[i - begin]) ? 1 : 0;
        }
    }
    return moves;
}

void FastDetailedPlacer::apply(std::size_t i, const Candidate &c) {
    const std::size_t si = spanOf[i];
    if (c.partner != noSlot) {
        relocate(c.partner, c.partnerX, si);
    }
    relocate(i, c.x, c.span);
}

bool FastDetailedPlacer::applyFirstShorter(std::size_t i, std::vector<Candidate> &found) {
    std::ranges::stable_sort(found, std::ranges::greater{}, &Candidate::benefit);
    if (batched) {
        if (found.empty()) {
            return false;
        }
        batchSpans.insert(batchSpans.end(), {spanOf[i], found.front().span});
        apply(i, found.front());
        return true;
    }
    const std::size_t tries = std::min(found.size(), opts.verifiedCandidates);
    for (std::size_t k = 0; k < tries; ++k) {
        if (applyIfShorter(i, found[k])) {
            return true;
        }
    }
    return false;
}

bool FastDetailedPlacer::overlapsOthers(std::size_t s, double x, double w, const Candidate &c,
                                        std::size_t i) const {
    const std::vector<std::size_t> &cells = spans[s].cells;
    const auto at = std::ranges::lower_bound(cells, x, {}, [this](std::size_t a) {
        return cellX[a];
    });
    const auto moving = [&](std::size_t a) {
        return a == i || a == c.partner;
    };
    for (auto r = at; r != cells.end(); ++r) {
        if (!moving(*r)) {
            if (x + w > cellX[*r] + eps) {
                return true;
            }
            break;
        }
    }
    for (auto l = at; l != cells.begin();) {
        --l;
        if (!moving(*l)) {
            return cellX[*l] + cellW[*l] > x + eps;
        }
    }
    return false;
}

bool FastDetailedPlacer::overlapsAfter(std::size_t i, const Candidate &c) const {
    if (overlapsOthers(c.span, c.x, cellW[i], c, i)) {
        return true;
    }
    if (c.partner == noSlot) {
        return false;
    }
    const std::size_t home = spanOf[i];
    const double pw = cellW[c.partner];
    return overlapsOthers(home, c.partnerX, pw, c, i) ||
           (home == c.span && c.x < c.partnerX + pw - eps && c.partnerX < c.x + cellW[i] - eps);
}

bool FastDetailedPlacer::applyIfShorter(std::size_t i, const Candidate &c) {
    if (!overlapsAfter(i, c)) {
        apply(i, c);
        return true;
    }
    const std::size_t home = spanOf[i];
    const std::size_t vacated = getIndexIn(home, i);
    const std::array<double, 2> usedBefore{used[home], used[c.span]};
    std::vector<Move> before{Move{.cell = i, .position = Point(cellX[i], cellY[i])}};
    if (c.partner != noSlot) {
        before.push_back(
            Move{.cell = c.partner, .position = Point(cellX[c.partner], cellY[c.partner])});
    }

    apply(i, c);
    std::vector<std::pair<std::size_t, std::size_t>> anchors{{c.span, getIndexIn(c.span, i)}};
    if (c.partner != noSlot) {
        anchors.emplace_back(home, getIndexIn(home, c.partner));
    } else if (!spans[home].cells.empty()) {
        anchors.emplace_back(home, std::min(vacated, spans[home].cells.size() - 1));
    }
    for (const auto &[span, index] : anchors) {
        const Window w = getWindowAt(span, index);
        const std::vector<std::size_t> &cells = spans[w.span].cells;
        for (std::size_t k = w.first; k < w.last; ++k) {
            if (std::ranges::find(before, cells[k], &Move::cell) == before.end()) {
                before.push_back(
                    Move{.cell = cells[k], .position = Point(cellX[cells[k]], cellY[cells[k]])});
            }
        }
        legalizeWindow(w);
        clusterWindow(w);
    }
    std::erase_if(before, [this](const Move &m) {
        return std::abs(cellX[m.cell] - m.position.x) <= eps &&
               std::abs(cellY[m.cell] - m.position.y) <= eps;
    });
    if (getWirelengthDelta(before) > eps) {
        return true;
    }

    detach(i);
    if (c.partner != noSlot) {
        detach(c.partner);
    }
    for (const Move &m : before) {
        moveCell(m.cell, m.position);
    }
    attach(i, home);
    if (c.partner != noSlot) {
        attach(c.partner, c.span);
    }
    used[home] = usedBefore[0];
    used[c.span] = usedBefore[1];
    return false;
}

void FastDetailedPlacer::relocate(std::size_t c, double nx, std::size_t s) {
    if (spanOf[c] != noSlot) {
        detach(c);
    }
    moveCell(c, Point(nx, cellY[c]));
    attach(c, s);
}

void FastDetailedPlacer::detach(std::size_t c) {
    const std::size_t s = spanOf[c];
    std::vector<std::size_t> &cells = spans[s].cells;
    cells.erase(cells.begin() + static_cast<std::ptrdiff_t>(getIndexIn(s, c)));
    used[s] -= cellW[c];
    spanOf[c] = noSlot;
}

void FastDetailedPlacer::attach(std::size_t c, std::size_t s) {
    moveCell(c, Point(cellX[c], spans[s].box.lowerLeft.y));
    std::vector<std::size_t> &cells = spans[s].cells;
    cells.insert(std::ranges::upper_bound(cells, cellX[c], {},
                                          [this](std::size_t a) {
                                              return cellX[a];
                                          }),
                 c);
    used[s] += cellW[c];
    spanOf[c] = s;
}

FastDetailedPlacer::Window FastDetailedPlacer::getWholeSpan(std::size_t s) const {
    return {.span = s,
            .first = 0,
            .last = spans[s].cells.size(),
            .lo = spans[s].box.lowerLeft.x,
            .hi = spans[s].box.upperRight.x};
}

FastDetailedPlacer::Window FastDetailedPlacer::getWindowAt(std::size_t s, std::size_t k) const {
    const Span &sp = spans[s];
    const std::vector<std::size_t> &cells = sp.cells;
    for (std::size_t reach = std::max<std::size_t>(opts.verifyReach, 1);; reach *= 2) {
        const std::size_t first = k > reach ? k - reach : 0;
        const std::size_t last = std::min(cells.size(), k + reach + 1);
        if (first == 0 && last == cells.size()) {
            return getWholeSpan(s);
        }
        const double lo =
            first == 0 ? sp.box.lowerLeft.x : cellX[cells[first - 1]] + cellW[cells[first - 1]];
        const double hi = last == cells.size() ? sp.box.upperRight.x : cellX[cells[last]];
        double widths = 0.0;
        for (std::size_t m = first; m < last; ++m) {
            widths += cellW[cells[m]];
        }
        const double room =
            std::floor(hi / sp.site + eps) * sp.site - std::ceil(lo / sp.site - eps) * sp.site;
        if (widths <= room + eps) {
            return {.span = s, .first = first, .last = last, .lo = lo, .hi = hi};
        }
    }
}

void FastDetailedPlacer::legalizeWindow(const Window &w) {
    if (w.first == w.last) {
        return;
    }
    std::vector<std::size_t> &cells = spans[w.span].cells;
    const double site = spans[w.span].site;
    std::stable_sort(cells.begin() + static_cast<std::ptrdiff_t>(w.first),
                     cells.begin() + static_cast<std::ptrdiff_t>(w.last),
                     [this](std::size_t a, std::size_t b) {
                         return cellX[a] < cellX[b];
                     });
    struct Cluster {
        double weight;
        double q;
        double width;
        double x;
        std::size_t first;
    };
    std::vector<Cluster> clusters;
    const auto place = [&](Cluster &cl) {
        cl.x = snapWithin(cl.q / cl.weight, site, cl.width, w.lo, w.hi);
    };
    for (std::size_t k = w.first; k < w.last; ++k) {
        const std::size_t c = cells[k];
        Cluster cur{.weight = 1.0, .q = cellX[c], .width = cellW[c], .x = 0.0, .first = k};
        place(cur);
        while (!clusters.empty() && clusters.back().x + clusters.back().width > cur.x + eps) {
            Cluster prev = clusters.back();
            clusters.pop_back();
            prev.q += cur.q - cur.weight * prev.width;
            prev.weight += cur.weight;
            prev.width += cur.width;
            place(prev);
            cur = prev;
        }
        clusters.push_back(cur);
    }
    for (std::size_t m = 0; m < clusters.size(); ++m) {
        const std::size_t end = m + 1 < clusters.size() ? clusters[m + 1].first : w.last;
        double x = clusters[m].x;
        for (std::size_t k = clusters[m].first; k < end; ++k) {
            moveCell(cells[k], Point(x, cellY[cells[k]]));
            x += cellW[cells[k]];
        }
    }
}

std::size_t FastDetailedPlacer::keepShorter(std::size_t (FastDetailedPlacer::*sweep)(),
                                            bool &batchPays) {
    if (!batchPays) {
        return (this->*sweep)();
    }
    const double before = getHpwl();
    Snapshot saved = getSnapshot();
    batched = true;
    const std::size_t moves = (this->*sweep)();
    batched = false;
    legalizeBatch();
    if (getHpwl() < before) {
        return moves;
    }
    batchPays = false;
    restore(std::move(saved));
    return (this->*sweep)();
}

void FastDetailedPlacer::legalizeBatch() {
    std::ranges::stable_sort(batchSpans);
    const auto [from, to] = std::ranges::unique(batchSpans);
    batchSpans.erase(from, to);
    for (const std::size_t s : batchSpans) {
        if (used[s] <= spans[s].getWidth() + eps) {
            legalizeWindow(getWholeSpan(s));
        }
    }
    batchSpans.clear();
}

std::size_t FastDetailedPlacer::globalSwap() {
    return sweepCells(&FastDetailedPlacer::getGlobalPlan);
}

std::size_t FastDetailedPlacer::verticalSwap() {
    return sweepCells(&FastDetailedPlacer::getVerticalPlan);
}

FastDetailedPlacer::Plan FastDetailedPlacer::getVerticalPlan(std::size_t i,
                                                             DeltaScratch &sc) const {
    const std::size_t si = spanOf[i];
    if (si == noSlot) {
        return {};
    }
    const OptimalRegion region = getOptimalRegion(i);
    const std::size_t row = spans[si].row;
    std::size_t target = noSlot;
    if (region.y.start > cellY[i] + eps && row + 1 < rowY.size()) {
        target = row + 1;
    } else if (region.y.end < cellY[i] - eps && row > 0) {
        target = row - 1;
    }
    if (target == noSlot) {
        return {};
    }
    std::vector<Candidate> found;
    for (const std::size_t s : spansInRow[target]) {
        const Span &sp = spans[s];
        if (sp.region != cellRegion[i] || sp.cells.empty() || sp.box.upperRight.x < cellX[i] ||
            sp.box.lowerLeft.x > cellX[i] + cellW[i]) {
            continue;
        }
        const auto at = static_cast<std::size_t>(std::ranges::lower_bound(sp.cells, cellX[i], {},
                                                                          [this](std::size_t c) {
                                                                              return cellX[c];
                                                                          }) -
                                                 sp.cells.begin());
        const std::size_t reach = opts.verticalCandidates;
        const std::size_t first = at > reach ? at - reach : 0;
        const std::size_t last = std::min(sp.cells.size(), at + reach);
        for (std::size_t k = first; k < last; ++k) {
            const Candidate c = swapWith(i, sp.cells[k], sc);
            if (c.span != noSlot && c.benefit > eps) {
                found.push_back(c);
            }
        }
    }
    std::ranges::stable_sort(found, std::ranges::greater{}, &Candidate::benefit);
    return {.active = true, .targetX = 0.0, .found = std::move(found)};
}

std::vector<Move> FastDetailedPlacer::getBestOrder(std::size_t s, std::size_t k,
                                                   DeltaScratch &sc) const {
    const std::size_t n = std::min<std::size_t>(opts.reorderWindow, 6);
    const Span &sp = spans[s];
    const std::span<const std::size_t> group(sp.cells.data() + k, n);
    const double left = cellX[group.front()];
    const double right = cellX[group.back()] + cellW[group.back()];
    double widths = 0.0;
    for (const std::size_t c : group) {
        widths += cellW[c];
    }
    const double spacing = (right - left - widths) / static_cast<double>(n - 1);
    if (spacing < -eps) {
        return {};
    }
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), 0u);
    std::vector<Move> trial(n);
    std::vector<Move> best;
    double bestDelta = -eps;
    do {
        double x = left;
        for (std::size_t t = 0; t < n; ++t) {
            const std::size_t c = group[order[t]];
            trial[t] = Move{.cell = c,
                            .position = Point(
                                left + std::floor((x - left) / sp.site + eps) * sp.site, cellY[c])};
            x += cellW[c] + spacing;
        }
        if (const double delta = getWirelengthDelta(trial, sc); delta < bestDelta) {
            bestDelta = delta;
            best = trial;
        }
    } while (std::ranges::next_permutation(order).found);
    return best;
}

std::size_t FastDetailedPlacer::localReorder() {
    const std::size_t n = std::min<std::size_t>(opts.reorderWindow, 6);
    if (n < 2) {
        return 0;
    }
    struct Window3 {
        std::size_t span;
        std::size_t first;
    };
    tbb::enumerable_thread_specific<DeltaScratch> local([this] {
        return getFreshScratch();
    });
    std::size_t moves = 0;
    std::vector<Window3> windows;
    std::vector<std::vector<Move>> best;
    for (std::size_t offset = 0; offset < n; ++offset) {
        windows.clear();
        for (std::size_t s = 0; s < spans.size(); ++s) {
            for (std::size_t k = offset; k + n <= spans[s].cells.size(); k += n) {
                windows.push_back({.span = s, .first = k});
            }
        }
        best.assign(windows.size(), {});
        refreshBoxes();
        tbb::parallel_for(tbb::blocked_range<std::size_t>(0, windows.size()),
                          [&](const tbb::blocked_range<std::size_t> &range) {
                              DeltaScratch &sc = local.local();
                              for (std::size_t w = range.begin(); w < range.end(); ++w) {
                                  best[w] = getBestOrder(windows[w].span, windows[w].first, sc);
                              }
                          });
        for (std::size_t w = 0; w < windows.size(); ++w) {
            if (best[w].empty() || getWirelengthDelta(best[w]) >= -eps) {
                continue;
            }
            std::vector<std::size_t> &cells = spans[windows[w].span].cells;
            for (std::size_t t = 0; t < n; ++t) {
                const Move &m = best[w][t];
                moves += std::abs(cellX[m.cell] - m.position.x) > eps ? 1 : 0;
                moveCell(m.cell, Point(m.position.x, cellY[m.cell]));
                cells[windows[w].first + t] = m.cell;
            }
        }
    }
    return moves;
}

std::size_t FastDetailedPlacer::clusterSegments() {
    tbb::enumerable_thread_specific<std::vector<std::size_t>> local([this] {
        return std::vector<std::size_t>(mov.size(), noSlot);
    });
    std::vector<std::vector<Move>> proposals(spans.size());
    refreshBoxes();
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, spans.size()),
                      [&](const tbb::blocked_range<std::size_t> &range) {
                          std::vector<std::size_t> &order = local.local();
                          for (std::size_t s = range.begin(); s < range.end(); ++s) {
                              proposals[s] = clusterProposal(getWholeSpan(s), order);
                          }
                      });
    std::size_t moves = 0;
    for (std::size_t s = 0; s < spans.size(); ++s) {
        moves += commitCluster(getWholeSpan(s), proposals[s]);
    }
    return moves;
}

std::size_t FastDetailedPlacer::clusterWindow(const Window &w) {
    return commitCluster(w, clusterProposal(w, orderOf));
}

std::vector<WindowPin> FastDetailedPlacer::getWidePins(const Window &w) const {
    constexpr std::size_t wide = 6;
    std::vector<WindowPin> pins;
    for (std::size_t k = w.first; k < w.last; ++k) {
        const std::size_t c = spans[w.span].cells[k];
        for (const CellPin &pin : cellPins[c]) {
            if (netPins[pin.net].size() > wide && !netBox[pin.net].stale) {
                pins.push_back({.net = pin.net, .order = k, .x = cellX[c] + pin.offset.x});
            }
        }
    }
    std::ranges::stable_sort(pins, {}, &WindowPin::net);
    return pins;
}

std::optional<Interval> FastDetailedPlacer::getWideReach(
    std::size_t net, std::size_t own, const Window &w, std::span<const WindowPin> widePins) const {
    const NetBox &b = netBox[net];
    Interval reach = b.box.getX();
    std::uint32_t atLow = 0;
    std::uint32_t atHigh = 0;
    const auto pins = std::ranges::equal_range(widePins, net, {}, &WindowPin::net);
    for (const WindowPin &pin : pins) {
        atLow += pin.x == b.box.lowerLeft.x ? 1 : 0;
        atHigh += pin.x == b.box.upperRight.x ? 1 : 0;
        if (pin.order != own) {
            const double x = pin.order < own ? w.lo : w.hi;
            reach = Interval(std::min(reach.start, x), std::max(reach.end, x));
        }
    }
    if (pins.empty() || atLow == b.atXlo || atHigh == b.atXhi) {
        return std::nullopt;
    }
    return reach;
}

std::vector<Move> FastDetailedPlacer::clusterProposal(const Window &w,
                                                      std::vector<std::size_t> &order) const {
    struct Cluster {
        CentralBounds bounds;
        double width;
        double x;
        std::size_t first;
    };
    std::vector<Move> placed;
    std::vector<Cluster> clusters;
    const std::vector<std::size_t> &cells = spans[w.span].cells;
    const double site = spans[w.span].site;
    if (w.first == w.last) {
        return placed;
    }
    for (std::size_t k = w.first; k < w.last; ++k) {
        order[cells[k]] = k;
    }
    const std::vector<WindowPin> widePins = getWidePins(w);
    std::vector<double> bounds;
    const auto boundsOf = [&](std::size_t c) {
        bounds.clear();
        for (const std::span<const CellPin> pins : NetsOfCell(cellPins[c])) {
            const std::size_t n = pins.front().net;
            const double own = pins.front().offset.x;
            if (const auto reach = getWideReach(n, order[c], w, widePins)) {
                bounds.insert(bounds.end(), {reach->start - own, reach->end - own});
                continue;
            }
            double lo = inf;
            double hi = -inf;
            for (const NetPin &p : netPins[n]) {
                if (p.slot == c) {
                    continue;
                }
                double px = p.fixedPosition.x;
                if (p.slot != noSlot && order[p.slot] != noSlot) {
                    px = order[p.slot] < order[c] ? w.lo : w.hi;
                } else if (p.slot != noSlot) {
                    px = cellX[p.slot] + p.offset.x;
                }
                lo = std::min(lo, px);
                hi = std::max(hi, px);
            }
            if (lo <= hi) {
                bounds.insert(bounds.end(), {lo - own, hi - own});
            }
        }
        return CentralBounds(bounds);
    };
    const auto place = [&](Cluster &cl) {
        const double target = cl.bounds.empty() ? cellX[cells[cl.first]] : cl.bounds.getMedian();
        cl.x = snapWithin(target, site, cl.width, w.lo, w.hi);
    };

    for (std::size_t k = w.first; k < w.last; ++k) {
        Cluster cur{.bounds = boundsOf(cells[k]), .width = cellW[cells[k]], .x = 0.0, .first = k};
        place(cur);
        while (!clusters.empty() && clusters.back().x + clusters.back().width > cur.x + eps) {
            Cluster prev = clusters.back();
            clusters.pop_back();
            prev.bounds.merge(cur.bounds, prev.width);
            prev.width += cur.width;
            place(prev);
            cur = prev;
        }
        clusters.push_back(cur);
    }

    placed.reserve(w.last - w.first);
    for (std::size_t m = 0; m < clusters.size(); ++m) {
        const std::size_t end = m + 1 < clusters.size() ? clusters[m + 1].first : w.last;
        double x = clusters[m].x;
        for (std::size_t k = clusters[m].first; k < end; ++k) {
            placed.push_back(Move{.cell = cells[k], .position = Point(x, cellY[cells[k]])});
            x += cellW[cells[k]];
        }
    }
    for (std::size_t k = w.first; k < w.last; ++k) {
        order[cells[k]] = noSlot;
    }
    return placed;
}

std::size_t FastDetailedPlacer::commitCluster(const Window &w, const std::vector<Move> &placed) {
    if (placed.empty()) {
        return 0;
    }
    const std::vector<std::size_t> &cells = spans[w.span].cells;
    std::size_t moves = 0;
    bool overlapping = false;
    for (std::size_t k = w.first + 1; k < w.last; ++k) {
        overlapping =
            overlapping || cellX[cells[k - 1]] + cellW[cells[k - 1]] > cellX[cells[k]] + eps;
    }
    const bool fits = placed.back().position.x + cellW[cells[w.last - 1]] <= w.hi + eps;
    if (fits && (overlapping || getWirelengthDelta(placed) < -eps)) {
        for (const Move &m : placed) {
            moves += std::abs(cellX[m.cell] - m.position.x) > eps ? 1 : 0;
            moveCell(m.cell, Point(m.position.x, cellY[m.cell]));
        }
    }
    return moves;
}

void FastDetailedPlacer::writeFrame(const std::string &note, std::size_t step) const {
    if (!design.onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.hpwl = getHpwl();
    info.hpwlInitial = hpwlInput;
    info.mandatory = true;
    std::vector<float> frameX;
    std::vector<float> frameY;
    for (const Point &position : design.positions) {
        frameX.push_back(static_cast<float>(position.x));
        frameY.push_back(static_cast<float>(position.y));
    }
    for (std::size_t i = 0; i < design.cells.size(); ++i) {
        frameX[design.cells.id[i]] = static_cast<float>(cellX[i]);
        frameY[design.cells.id[i]] = static_cast<float>(cellY[i]);
    }
    design.onFrame(frameX, frameY, info);
}

void FastDetailedPlacer::selfCheck(Stats &res) const {
    res.overlappingPairs = 0;
    res.offRow = 0;
    res.leftInPlace = 0;
    res.offSite = 0;
    res.overFixed = 0;
    for (std::size_t i = 0; i < mov.size(); ++i) {
        if (spanOf[i] == noSlot) {
            ++res.leftInPlace;
            continue;
        }
        const Span &sp = spans[spanOf[i]];
        if (!sp.contains(cellX[i], cellW[i])) {
            ++res.offRow;
            continue;
        }
        const double q = cellX[i] / sp.site;
        if (std::fabs(q - std::round(q)) * sp.site > eps * std::max(1.0, std::fabs(cellX[i]))) {
            ++res.offSite;
        }
    }
    std::vector<std::size_t> all(mov.size());
    std::iota(all.begin(), all.end(), 0u);
    std::ranges::stable_sort(all, [&](std::size_t a, std::size_t b) {
        return cellY[a] != cellY[b] ? cellY[a] < cellY[b] : cellX[a] < cellX[b];
    });
    for (std::size_t k = 1; k < all.size(); ++k) {
        const std::size_t a = all[k - 1];
        const std::size_t b = all[k];
        if (cellY[a] == cellY[b] && cellX[a] + cellW[a] > cellX[b] + eps) {
            ++res.overlappingPairs;
        }
    }
    for (std::size_t i = 0; i < mov.size(); ++i) {
        const long b = std::clamp<long>(static_cast<long>(std::floor((cellY[i] - bandY0) / bandY)),
                                        0, static_cast<long>(fixedByBand.size()) - 1);
        for (const std::size_t fi : fixedByBand[static_cast<std::size_t>(b)]) {
            const BBox &f = fixedBoxes[fi];
            if (cellX[i] + cellW[i] > f.lowerLeft.x + eps && cellX[i] < f.upperRight.x - eps &&
                cellY[i] + cellH[i] > f.lowerLeft.y + eps && cellY[i] < f.upperRight.y - eps) {
                ++res.overFixed;
                break;
            }
        }
    }
}

FastDetailedPlacer::Snapshot FastDetailedPlacer::getSnapshot() const {
    return {.x = cellX, .y = cellY, .spanOf = spanOf, .spans = spans, .used = used};
}

void FastDetailedPlacer::restore(Snapshot saved) {
    cellX = std::move(saved.x);
    cellY = std::move(saved.y);
    std::ranges::fill(netBox, NetBox{});
    staleNets.resize(netPins.size());
    std::iota(staleNets.begin(), staleNets.end(), std::size_t{0});
    spanOf = std::move(saved.spanOf);
    spans = std::move(saved.spans);
    used = std::move(saved.used);
}

Stats FastDetailedPlacer::place(const FastdpOptions &params) {
    Stats res;
    ScopedTimer timer("fastdp");
    opts = params;
    bandY = inf;
    if (mov.empty()) {
        return res;
    }
    buildSpans();
    indexFixed();
    buildNetlist();
    res.hpwlBefore = getHpwl();
    hpwlInput = res.hpwlBefore;
    writeFrame("Input - legal placement");

    double globalSeconds = 0.0;
    double verticalSeconds = 0.0;
    double reorderSeconds = 0.0;
    double clusterSeconds = 0.0;
    const auto timed = [](double &total, auto &&technique) {
        const auto start = std::chrono::steady_clock::now();
        const std::size_t moves = technique();
        total += getSecondsSince(start);
        return moves;
    };
    const auto improvedEnough = [&](double before) {
        return before > 0.0 && (before - getHpwl()) / before >= opts.minImprovement;
    };
    const auto cluster = [&] {
        res.clusterMoves += timed(clusterSeconds, [&] {
            return clusterSegments();
        });
    };
    const auto keptBetter = [&](Snapshot saved, double before, std::string_view what) {
        if (getHpwl() <= before) {
            return true;
        }
        restore(std::move(saved));
        ++res.rolledBack;
        ktlog.echo("{} raised HPWL; rolled back to {:.6e}", what, before);
        return false;
    };

    std::size_t step = 0;
    if (opts.clustering) {
        cluster();
    }
    std::size_t weakPasses = 0;
    bool batchGlobal = true;
    bool batchVertical = true;
    for (std::size_t iteration = 0; iteration < opts.maxIterations; ++iteration) {
        const double before = getHpwl();
        Snapshot saved = getSnapshot();
        if (opts.globalSwap) {
            res.globalSwaps += timed(globalSeconds, [&] {
                return keepShorter(&FastDetailedPlacer::globalSwap, batchGlobal);
            });
            writeFrame(std::format("Global swap - pass {}", iteration + 1), ++step);
        }
        if (opts.verticalSwap) {
            res.verticalSwaps += timed(verticalSeconds, [&] {
                return keepShorter(&FastDetailedPlacer::verticalSwap, batchVertical);
            });
            writeFrame(std::format("Vertical swap - pass {}", iteration + 1), ++step);
        }
        if (opts.localReorder) {
            res.reorderMoves += timed(reorderSeconds, [&] {
                return localReorder();
            });
            writeFrame(std::format("Local reordering - pass {}", iteration + 1), ++step);
        }
        if (opts.clustering) {
            cluster();
        }
        if (!keptBetter(std::move(saved), before, std::format("pass {}", iteration + 1))) {
            break;
        }
        weakPasses = improvedEnough(before) ? 0 : weakPasses + 1;
        if (weakPasses == opts.weakPassLimit) {
            break;
        }
    }
    if (opts.clustering) {
        for (std::size_t iteration = 0; iteration < opts.maxIterations; ++iteration) {
            const double before = getHpwl();
            Snapshot saved = getSnapshot();
            cluster();
            writeFrame(std::format("Single-segment clustering - round {}", iteration + 1), ++step);
            if (!keptBetter(std::move(saved), before,
                            std::format("clustering round {}", iteration + 1)) ||
                !improvedEnough(before)) {
                break;
            }
        }
    }
    res.globalSeconds = globalSeconds;
    res.verticalSeconds = verticalSeconds;
    res.reorderSeconds = reorderSeconds;
    res.clusterSeconds = clusterSeconds;

    res.hpwlAfter = getHpwl();
    selfCheck(res);
    res.seconds = timer.getElapsedSeconds();
    if (design.tallCells > 0) {
        ktlog.echo("left {} multi-row cell(s) where legalization put them", design.tallCells);
    }
    return res;
}

Solution runFastdp(const ktDM &db, const FastdpOptions &options, const ProgressHooks &hooks) {
    Design design = copyDesign(db);
    design.onFrame = hooks.onFrame;
    FastDetailedPlacer placer(design);
    report(placer.place(options));
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::fastdp
