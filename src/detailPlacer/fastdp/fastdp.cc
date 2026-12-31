#include "detailPlacer/fastdp/fastdp.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "detailPlacer/fastdp/fastdp_options.h"
#include "geometry/kt_geometry.h"
#include "util/kt_log.h"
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

double getSmallestRowHeight(const std::vector<Row> &rows) {
    double height = std::numeric_limits<double>::infinity();
    for (const Row &row : rows) {
        if (row.height > 0.0) {
            height = std::min(height, row.height);
        }
    }
    return std::isfinite(height) ? height : 1.0;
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
    NetsOfCell(const Graph &pinOwner, std::size_t cell)
        : graph(pinOwner), pinIds(pinOwner.getCellPins(cell)) {}

    struct Iterator {
        const Graph &graph;
        std::span<const std::size_t> rest;

        [[nodiscard]] std::span<const std::size_t> operator*() const {
            const std::size_t net = graph.getPin(rest.front()).netId;
            const auto end = std::ranges::find_if(rest, [&](std::size_t id) {
                return graph.getPin(id).netId != net;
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
        return {.graph = graph, .rest = pinIds};
    }
    [[nodiscard]] static std::default_sentinel_t end() {
        return {};
    }

private:
    const Graph &graph;
    std::span<const std::size_t> pinIds;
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
    ReportTable t("Detailed placement (FastDP)");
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

std::size_t getTimed(double &seconds, auto &&technique) {
    const auto start = std::chrono::steady_clock::now();
    const std::size_t moves = technique();
    seconds += getSecondsSince(start);
    return moves;
}

}  // namespace

class FastDetailedPlacer {
public:
    FastDetailedPlacer(const ktDM &database, FrameHook frameHook);

    Stats place(const FastdpOptions &params);

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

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

    [[nodiscard]] double getHpwl() const {
        return db.getHpwl(solution);
    }
    [[nodiscard]] double getWidth(std::size_t c) const {
        return graph.getCell(c).width;
    }
    [[nodiscard]] double getRight(std::size_t c) const {
        return cellX[c] + getWidth(c);
    }
    [[nodiscard]] Point getPosition(const Pin &pin) const {
        return Point(cellX[pin.cellId] + pin.offset.x, cellY[pin.cellId] + pin.offset.y);
    }
    [[nodiscard]] double getWirelengthDelta(std::span<const Move> moves) const;
    [[nodiscard]] double getWirelengthDelta(std::span<const Move> moves, DeltaScratch &sc) const;
    [[nodiscard]] DeltaScratch getFreshScratch() const;
    [[nodiscard]] double getNetDelta(std::size_t n, std::span<const Move> moves,
                                     const std::vector<std::size_t> &moveOf) const;
    [[nodiscard]] NetBox measure(std::size_t n) const;
    void refreshBoxes() const;
    void moveCell(std::size_t c, const Point &to);
    [[nodiscard]] BBox getBoxWithout(std::size_t c, std::span<const std::size_t> pins) const;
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
        Solution solution;
        std::vector<std::size_t> spanOf;
        std::vector<Span> spans;
        std::vector<double> used;
    };
    [[nodiscard]] Snapshot getSnapshot() const;
    void restore(Snapshot saved);
    void writeFrame(const std::string &note, std::size_t step = 0) const;
    [[nodiscard]] bool rollBackIfLonger(Snapshot saved, double before, std::string_view what);
    [[nodiscard]] bool isWeakGain(double before) const;
    void runClustering();
    void runPass(std::size_t pass);
    void repeatPasses();
    void repeatClustering();

    Stats result;
    std::size_t frameStep = 0;
    bool batchGlobal = true;
    bool batchVertical = true;

    FastdpOptions opts;
    const ktDM &db;
    FrameHook onFrame;
    const Graph &graph = db.getGraph();
    const std::vector<Row> rows = db.getFencedRows();
    std::vector<std::size_t> movable;
    std::size_t tallCells = 0;
    std::vector<BBox> fixedBoxes;
    std::vector<BBox> blockages;
    Solution solution = db.getSolution();
    std::vector<double> &cellX = solution.x;
    std::vector<double> &cellY = solution.y;
    std::vector<char> stranded;
    std::vector<std::size_t> spanOf;
    std::vector<Span> spans;
    std::vector<double> used;
    std::vector<std::vector<std::size_t>> spansInRow;
    std::vector<double> rowY;
    mutable std::vector<NetBox> netBox;
    mutable std::vector<std::size_t> staleNets;
    std::vector<std::vector<std::size_t>> fixedByBand;
    double bandY = inf;
    double bandY0 = 0.0;

    std::vector<std::size_t> orderOf;
    bool batched = false;
    std::vector<std::size_t> batchSpans;
    mutable DeltaScratch deltaScratch;
};

FastDetailedPlacer::FastDetailedPlacer(const ktDM &database, FrameHook frameHook)
    : db(database), onFrame(std::move(frameHook)) {
    const double macroHeight = db.getMacroHeight();
    const double rowHeight = getSmallestRowHeight(rows);
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        const bool isMacro = cell.isFixed || cell.height > macroHeight;
        const bool isTall = cell.height > rowHeight + eps;
        if (cell.isMovable() && !isMacro && !isTall) {
            movable.push_back(v);
            continue;
        }
        tallCells += cell.isMovable() && !isMacro ? 1 : 0;
        if (isMacro || isTall) {
            fixedBoxes.push_back(cell.getBox());
        }
        if (cell.width > 0.0 && cell.height > 0.0) {
            blockages.push_back(cell.getBox());
        }
    }
}

void FastDetailedPlacer::buildSpans() {
    rowY.clear();
    for (const Row &ri : rows) {
        rowY.push_back(ri.coordinate);
    }
    stranded.assign(graph.getNumCells(), 0);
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
        for (const BBox &b : blockages) {
            block(b);
        }
        for (const std::size_t i : movable) {
            if (stranded[i]) {
                block(BBox::of(cellX[i], cellY[i], getWidth(i), graph.getCell(i).height));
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
        for (const std::size_t i : movable) {
            stranded[i] = spanOf[i] == noSlot ? 1 : 0;
        }
    }
    used.assign(spans.size(), 0.0);
    for (std::size_t s = 0; s < spans.size(); ++s) {
        for (const std::size_t c : spans[s].cells) {
            used[s] += getWidth(c);
        }
    }
}

void FastDetailedPlacer::assignCells() {
    spanOf.assign(graph.getNumCells(), noSlot);
    for (const std::size_t i : movable) {
        if (stranded[i]) {
            continue;
        }
        const std::size_t r = getNearestRow(cellY[i]);
        if (r == noSlot || std::abs(rowY[r] - cellY[i]) > eps) {
            continue;
        }
        for (const std::size_t s : spansInRow[r]) {
            if (spans[s].region == db.getRegionOf(i) && spans[s].contains(cellX[i], getWidth(i))) {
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
    for (const Row &ri : rows) {
        if (ri.height > 0.0) {
            bandY = std::min(bandY, ri.height);
        }
    }
    if (!std::isfinite(bandY)) {
        bandY = 1.0;
    }
    const std::size_t bands = rows.size() + 2;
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
    netBox.assign(graph.getNumNets(), {});
    staleNets.resize(graph.getNumNets());
    std::iota(staleNets.begin(), staleNets.end(), std::size_t{0});
    refreshBoxes();
    deltaScratch = getFreshScratch();
    orderOf.assign(graph.getNumCells(), noSlot);
}

NetBox FastDetailedPlacer::measure(std::size_t n) const {
    NetBox out{.stale = false};
    for (const Pin &pin : graph.getNetPins(n)) {
        const auto [x, y] = getPosition(pin);
        out.box.extend(x, y);
    }
    for (const Pin &pin : graph.getNetPins(n)) {
        const auto [x, y] = getPosition(pin);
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
    for (const std::size_t id : graph.getCellPins(c)) {
        const Pin &pin = graph.getPin(id);
        const std::size_t n = pin.netId;
        NetBox &b = netBox[n];
        if (b.stale) {
            continue;
        }
        const auto [ox, oy] = getPosition(pin);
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

FastDetailedPlacer::DeltaScratch FastDetailedPlacer::getFreshScratch() const {
    return {.moveOf = std::vector<std::size_t>(graph.getNumCells(), noSlot),
            .slotOfNet = std::vector<ChangeSlot>(graph.getNumNets()),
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
    for (const Pin &pin : graph.getNetPins(n)) {
        const Point at = getPosition(pin);
        before.extend(at);
        if (const std::size_t k = moveOf[pin.cellId]; k != noSlot) {
            after.extend(moves[k].position.x + pin.offset.x, moves[k].position.y + pin.offset.y);
        } else {
            after.extend(at);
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
        for (const std::size_t id : graph.getCellPins(m.cell)) {
            const Pin &pin = graph.getPin(id);
            const std::size_t n = pin.netId;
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
            change.countEdges(b.box, getPosition(pin));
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

BBox FastDetailedPlacer::getBoxWithout(std::size_t c, std::span<const std::size_t> pins) const {
    const std::size_t n = graph.getPin(pins.front()).netId;
    if (const NetBox &b = netBox[n]; !b.stale) {
        NetChange own;
        for (const std::size_t id : pins) {
            own.countEdges(b.box, getPosition(graph.getPin(id)));
        }
        if (own.fromXlo < b.atXlo && own.fromXhi < b.atXhi && own.fromYlo < b.atYlo &&
            own.fromYhi < b.atYhi) {
            return b.box;
        }
    }
    BBox others = BBox::getEmpty();
    for (const Pin &pin : graph.getNetPins(n)) {
        if (pin.cellId != c) {
            others.extend(getPosition(pin));
        }
    }
    return others;
}

OptimalRegion FastDetailedPlacer::getOptimalRegion(std::size_t c) const {
    std::vector<double> xs;
    std::vector<double> ys;
    for (const std::span<const std::size_t> pins : NetsOfCell(graph, c)) {
        const BBox others = getBoxWithout(c, pins);
        if (others.isEmpty()) {
            continue;
        }
        const Point own = graph.getPin(pins.front()).offset;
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
        left = getRight(prev);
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
    if (j == i || sj == noSlot || spans[si].region != db.getRegionOf(j)) {
        return {};
    }
    if (si != sj && (used[sj] - getWidth(j) + getWidth(i) > spans[sj].getWidth() + eps ||
                     used[si] - getWidth(i) + getWidth(j) > spans[si].getWidth() + eps)) {
        return {};
    }
    const double xi = snap(cellX[j] + 0.5 * (getWidth(j) - getWidth(i)), sj, getWidth(i));
    const double xj = snap(cellX[i] + 0.5 * (getWidth(i) - getWidth(j)), si, getWidth(j));
    const std::array<Move, 2> moves{
        Move{.cell = i, .position = Point(xi, spans[sj].box.lowerLeft.y)},
        Move{.cell = j, .position = Point(xj, spans[si].box.lowerLeft.y)}};
    const double overlap = getWidth(i) > getWidth(j)
                               ? getCellPenalty(sj, getIndexIn(sj, j), getWidth(i) - getWidth(j))
                               : getCellPenalty(si, getIndexIn(si, i), getWidth(j) - getWidth(i));
    return {.benefit = -getWirelengthDelta(moves, sc) - overlap,
            .partner = j,
            .span = sj,
            .x = xi,
            .partnerX = xj};
}

FastDetailedPlacer::Candidate FastDetailedPlacer::moveInto(std::size_t i, std::size_t s,
                                                           std::size_t g, double target,
                                                           DeltaScratch &sc) const {
    if (s != spanOf[i] && used[s] + getWidth(i) > spans[s].getWidth() + eps) {
        return {};
    }
    const Span &sp = spans[s];
    const auto gi = static_cast<std::ptrdiff_t>(g);
    const double room = getGap(s, gi);
    const double left = g == 0 ? sp.box.lowerLeft.x : getRight(sp.cells[g - 1]);
    const double x = room >= getWidth(i)
                         ? snap(std::clamp(target, left, left + room - getWidth(i)), s, getWidth(i))
                         : snap(left + 0.5 * (room - getWidth(i)), s, getWidth(i));
    const std::array<Move, 1> moves{Move{.cell = i, .position = Point(x, sp.box.lowerLeft.y)}};
    const double overlap =
        room >= getWidth(i)
            ? 0.0
            : getPenalty(getWidth(i), room, room + getGap(s, gi - 1) + getGap(s, gi + 1));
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
    std::vector<std::size_t> nearbyRows;
    const auto lo = std::ranges::lower_bound(rowY, region.y.start - eps);
    const auto hi = std::ranges::upper_bound(rowY, region.y.end + eps);
    for (auto r = lo; r != hi; ++r) {
        nearbyRows.push_back(static_cast<std::size_t>(r - rowY.begin()));
    }
    if (nearbyRows.empty()) {
        nearbyRows.push_back(getNearestRow(cy));
    }
    std::ranges::stable_sort(nearbyRows, {}, [&](std::size_t r) {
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
    for (const std::size_t r : nearbyRows) {
        for (const std::size_t s : spansInRow[r]) {
            const Span &sp = spans[s];
            if (sp.region != db.getRegionOf(i) || sp.box.upperRight.x < region.x.start ||
                sp.box.lowerLeft.x > region.x.end + getWidth(i)) {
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
                const double left = g == 0 ? sp.box.lowerLeft.x : getRight(cells[g - 1]);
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
    for (std::size_t begin = 0; begin < movable.size(); begin += batch) {
        const std::size_t end = std::min(movable.size(), begin + batch);
        plans.assign(end - begin, Plan{});
        refreshBoxes();
        tbb::parallel_for(tbb::blocked_range<std::size_t>(begin, end),
                          [&](const tbb::blocked_range<std::size_t> &range) {
                              DeltaScratch &sc = local.local();
                              for (std::size_t i = range.begin(); i < range.end(); ++i) {
                                  plans[i - begin] = (this->*plan)(movable[i], sc);
                              }
                          });
        for (std::size_t i = begin; i < end; ++i) {
            moves += commit(movable[i], plans[i - begin]) ? 1 : 0;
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
            return getRight(*l) > x + eps;
        }
    }
    return false;
}

bool FastDetailedPlacer::overlapsAfter(std::size_t i, const Candidate &c) const {
    if (overlapsOthers(c.span, c.x, getWidth(i), c, i)) {
        return true;
    }
    if (c.partner == noSlot) {
        return false;
    }
    const std::size_t home = spanOf[i];
    const double pw = getWidth(c.partner);
    return overlapsOthers(home, c.partnerX, pw, c, i) ||
           (home == c.span && c.x < c.partnerX + pw - eps && c.partnerX < c.x + getWidth(i) - eps);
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
    used[s] -= getWidth(c);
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
    used[s] += getWidth(c);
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
        const double lo = first == 0 ? sp.box.lowerLeft.x : getRight(cells[first - 1]);
        const double hi = last == cells.size() ? sp.box.upperRight.x : cellX[cells[last]];
        double widths = 0.0;
        for (std::size_t m = first; m < last; ++m) {
            widths += getWidth(cells[m]);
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
        Cluster cur{.weight = 1.0, .q = cellX[c], .width = getWidth(c), .x = 0.0, .first = k};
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
            x += getWidth(cells[k]);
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
        if (sp.region != db.getRegionOf(i) || sp.cells.empty() || sp.box.upperRight.x < cellX[i] ||
            sp.box.lowerLeft.x > getRight(i)) {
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
    const double right = getRight(group.back());
    double widths = 0.0;
    for (const std::size_t c : group) {
        widths += getWidth(c);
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
            x += getWidth(c) + spacing;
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
        return std::vector<std::size_t>(graph.getNumCells(), noSlot);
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
        for (const std::size_t id : graph.getCellPins(c)) {
            const Pin &pin = graph.getPin(id);
            if (graph.getNetPins(pin.netId).size() > wide && !netBox[pin.netId].stale) {
                pins.push_back({.net = pin.netId, .order = k, .x = cellX[c] + pin.offset.x});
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
        for (const std::span<const std::size_t> pins : NetsOfCell(graph, c)) {
            const std::size_t n = graph.getPin(pins.front()).netId;
            const double own = graph.getPin(pins.front()).offset.x;
            if (const auto reach = getWideReach(n, order[c], w, widePins)) {
                bounds.insert(bounds.end(), {reach->start - own, reach->end - own});
                continue;
            }
            double lo = inf;
            double hi = -inf;
            for (const Pin &pin : graph.getNetPins(n)) {
                if (pin.cellId == c) {
                    continue;
                }
                const std::size_t place = order[pin.cellId];
                const double px = place == noSlot    ? cellX[pin.cellId] + pin.offset.x
                                  : place < order[c] ? w.lo
                                                     : w.hi;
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
        Cluster cur{
            .bounds = boundsOf(cells[k]), .width = getWidth(cells[k]), .x = 0.0, .first = k};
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
            x += getWidth(cells[k]);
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
        overlapping = overlapping || getRight(cells[k - 1]) > cellX[cells[k]] + eps;
    }
    const bool fits = placed.back().position.x + getWidth(cells[w.last - 1]) <= w.hi + eps;
    if (fits && (overlapping || getWirelengthDelta(placed) < -eps)) {
        for (const Move &m : placed) {
            moves += std::abs(cellX[m.cell] - m.position.x) > eps ? 1 : 0;
            moveCell(m.cell, Point(m.position.x, cellY[m.cell]));
        }
    }
    return moves;
}

void FastDetailedPlacer::writeFrame(const std::string &note, std::size_t step) const {
    if (!onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.hpwl = getHpwl();
    info.hpwlInitial = result.hpwlBefore;
    info.mandatory = true;
    onFrame(solution, info);
}

void FastDetailedPlacer::selfCheck(Stats &res) const {
    res.overlappingPairs = 0;
    res.offRow = 0;
    res.leftInPlace = 0;
    res.offSite = 0;
    res.overFixed = 0;
    for (const std::size_t i : movable) {
        if (spanOf[i] == noSlot) {
            ++res.leftInPlace;
            continue;
        }
        const Span &sp = spans[spanOf[i]];
        if (!sp.contains(cellX[i], getWidth(i))) {
            ++res.offRow;
            continue;
        }
        const double q = cellX[i] / sp.site;
        if (std::fabs(q - std::round(q)) * sp.site > eps * std::max(1.0, std::fabs(cellX[i]))) {
            ++res.offSite;
        }
    }
    std::vector<std::size_t> all = movable;
    std::ranges::stable_sort(all, [&](std::size_t a, std::size_t b) {
        return cellY[a] != cellY[b] ? cellY[a] < cellY[b] : cellX[a] < cellX[b];
    });
    for (std::size_t k = 1; k < all.size(); ++k) {
        const std::size_t a = all[k - 1];
        const std::size_t b = all[k];
        if (cellY[a] == cellY[b] && getRight(a) > cellX[b] + eps) {
            ++res.overlappingPairs;
        }
    }
    for (const std::size_t i : movable) {
        const long b = std::clamp<long>(static_cast<long>(std::floor((cellY[i] - bandY0) / bandY)),
                                        0, static_cast<long>(fixedByBand.size()) - 1);
        for (const std::size_t fi : fixedByBand[static_cast<std::size_t>(b)]) {
            const BBox &f = fixedBoxes[fi];
            if (getRight(i) > f.lowerLeft.x + eps && cellX[i] < f.upperRight.x - eps &&
                cellY[i] + graph.getCell(i).height > f.lowerLeft.y + eps &&
                cellY[i] < f.upperRight.y - eps) {
                ++res.overFixed;
                break;
            }
        }
    }
}

FastDetailedPlacer::Snapshot FastDetailedPlacer::getSnapshot() const {
    return {.solution = solution, .spanOf = spanOf, .spans = spans, .used = used};
}

void FastDetailedPlacer::restore(Snapshot saved) {
    solution = std::move(saved.solution);
    std::ranges::fill(netBox, NetBox{});
    staleNets.resize(graph.getNumNets());
    std::iota(staleNets.begin(), staleNets.end(), std::size_t{0});
    spanOf = std::move(saved.spanOf);
    spans = std::move(saved.spans);
    used = std::move(saved.used);
}

bool FastDetailedPlacer::rollBackIfLonger(Snapshot saved, double before, std::string_view what) {
    if (getHpwl() <= before) {
        return false;
    }
    restore(std::move(saved));
    ++result.rolledBack;
    ktlog.echo("{} raised HPWL; rolled back to {:.6e}", what, before);
    return true;
}

bool FastDetailedPlacer::isWeakGain(double before) const {
    return before <= 0.0 || (before - getHpwl()) / before < opts.minImprovement;
}

void FastDetailedPlacer::runClustering() {
    if (opts.clustering) {
        result.clusterMoves += getTimed(result.clusterSeconds, [&] {
            return clusterSegments();
        });
    }
}

void FastDetailedPlacer::runPass(std::size_t pass) {
    if (opts.globalSwap) {
        result.globalSwaps += getTimed(result.globalSeconds, [&] {
            return keepShorter(&FastDetailedPlacer::globalSwap, batchGlobal);
        });
        writeFrame(std::format("Global swap - pass {}", pass), ++frameStep);
    }
    if (opts.verticalSwap) {
        result.verticalSwaps += getTimed(result.verticalSeconds, [&] {
            return keepShorter(&FastDetailedPlacer::verticalSwap, batchVertical);
        });
        writeFrame(std::format("Vertical swap - pass {}", pass), ++frameStep);
    }
    if (opts.localReorder) {
        result.reorderMoves += getTimed(result.reorderSeconds, [&] {
            return localReorder();
        });
        writeFrame(std::format("Local reordering - pass {}", pass), ++frameStep);
    }
    runClustering();
}

void FastDetailedPlacer::repeatPasses() {
    std::size_t weakPasses = 0;
    for (std::size_t pass = 1; pass <= opts.maxIterations; ++pass) {
        const double before = getHpwl();
        Snapshot saved = getSnapshot();
        runPass(pass);
        if (rollBackIfLonger(std::move(saved), before, std::format("pass {}", pass))) {
            return;
        }
        weakPasses = isWeakGain(before) ? weakPasses + 1 : 0;
        if (weakPasses == opts.weakPassLimit) {
            return;
        }
    }
}

void FastDetailedPlacer::repeatClustering() {
    for (std::size_t round = 1; opts.clustering && round <= opts.maxIterations; ++round) {
        const double before = getHpwl();
        Snapshot saved = getSnapshot();
        runClustering();
        writeFrame(std::format("Single-segment clustering - round {}", round), ++frameStep);
        if (rollBackIfLonger(std::move(saved), before, std::format("clustering round {}", round)) ||
            isWeakGain(before)) {
            return;
        }
    }
}

Stats FastDetailedPlacer::place(const FastdpOptions &params) {
    ScopedTimer timer("fastdp");
    opts = params;
    if (movable.empty()) {
        return result;
    }
    buildSpans();
    indexFixed();
    buildNetlist();
    result.hpwlBefore = getHpwl();
    writeFrame("Input - legal placement");

    runClustering();
    repeatPasses();
    repeatClustering();

    result.hpwlAfter = getHpwl();
    selfCheck(result);
    result.seconds = timer.getElapsedSeconds();
    if (tallCells > 0) {
        ktlog.echo("left {} multi-row cell(s) where legalization put them", tallCells);
    }
    return result;
}

Solution runFastdp(const ktDM &db, const FastdpOptions &options, const ProgressHooks &hooks) {
    FastDetailedPlacer placer(db, hooks.onFrame);
    report(placer.place(options));
    return placer.getSolution();
}

}  // namespace ktplace::fastdp
