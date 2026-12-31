#include "globalPlacer/ntuplace1/ntuplace1.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/ntuplace1/ntuplace1_options.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <numeric>
#include <queue>
#include <utility>
#include <vector>

namespace ktplace::ntuplace1 {

struct HyperNet {
    std::vector<std::uint32_t> cells;
    BBox fixedPinBox = BBox::getEmpty();
    std::size_t fixedPins = 0;
};

namespace {

constexpr std::uint32_t noIndex = 0xFFFFFFFFu;

struct RatioRegion {
    BBox box;
    std::vector<std::uint32_t> cells;
    std::size_t depth = 0;
};

double getOverlap(const BBox &a, const BBox &b) {
    const BBox overlap = a.getIntersection(b);
    const double w = overlap.getWidth();
    const double h = overlap.getHeight();
    return (w > 0.0 && h > 0.0) ? w * h : 0.0;
}

constexpr int maxPasses = 8;
constexpr std::uint8_t anchoredBothSides = 3;
constexpr double balanceSlack = 0.02;

struct Stats {
    std::size_t numMovable = 0;
    std::size_t numFixed = 0;
    std::size_t nets = 0;
    std::size_t cuts = 0;
    std::size_t ratioRetries = 0;
    std::size_t maxDepth = 0;
    std::size_t minLeafCells = 0;
    double hpwlFinal = 0.0;
    double retriesPerCut = 0.0;
    std::size_t fenceRegions = 0;
    std::size_t fenceViolations = 0;
};

void report(const Stats &r) {
    ReportTable t("NTUplace1 solver results");
    t.setHeaders({"metric", "value"});
    t.addRow({"movable cells", std::format("{}", r.numMovable)});
    t.addRow({"fixed blocks", std::format("{}", r.numFixed)});
    t.addRow({"hypergraph nets", std::format("{}", r.nets)});
    t.addRow({"cuts accepted", std::format("{}", r.cuts)});
    t.addRow({"look-ahead retries", std::format("{}", r.ratioRetries)});
    t.addRow({"retries per cut", std::format("{:.3}", r.retriesPerCut)});
    t.addRow({"recursion depth reached", std::format("{}", r.maxDepth)});
    t.addRow({"smallest leaf", std::format("{}", r.minLeafCells)});
    t.addRow({"HPWL estimate (pre-legalization)", std::format("{:.6}", r.hpwlFinal)});
    if (r.fenceRegions > 0) {
        t.addRow({"fence regions", std::format("{}", r.fenceRegions)});
        t.addRow({"cells outside their fence", std::format("{}", r.fenceViolations)});
    }
    t.emit();
}

}  // namespace

class RatioPlacer {
public:
    RatioPlacer(const ktDM &database, FrameHook frameHook)
        : db(database), onFrame(std::move(frameHook)) {}

    Stats place(const Ntuplace1Options &params);

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

private:
    void build();
    void collectHyperNets();
    void collectRows();
    [[nodiscard]] double getCellArea(std::uint32_t i) const {
        return graph.getCell(movable[i]).getArea();
    }
    void copyCentres();
    double getFreeAreaIn(const BBox &area) const;
    double getMovableArea(const std::vector<std::uint32_t> &) const;
    void divide(RatioRegion r);
    [[nodiscard]] int getForcedSide(int region, const RatioRegion &r0, const RatioRegion &r1) const;
    std::size_t applyFences();
    struct CutLine {
        bool isVertical = false;
        double position = 0.0;
    };
    class Bipartition;
    [[nodiscard]] std::vector<std::int8_t> getForcedSides(const std::vector<std::uint32_t> &cells,
                                                          const RatioRegion &r0,
                                                          const RatioRegion &r1) const;
    std::size_t splitCells(const std::vector<std::uint32_t> &cells, const CutLine &cutLine,
                           double free0, double free1, RatioRegion &r0, RatioRegion &r1);
    void placeLeaf(const RatioRegion &r);
    void setRegionCentre(const RatioRegion &r);
    void writeFrame(std::size_t depth, const char *note) const;

    const ktDM &db;
    FrameHook onFrame;
    const Graph &graph = db.getGraph();
    const std::vector<std::size_t> movable = db.getMovableCells();
    const std::vector<BBox> fixedRects = db.getFixedCellAndIoPinBoxes();
    const ConstraintMgr &fences = db.getConstraints();
    Solution solution = db.getSolution();
    std::vector<HyperNet> hyperNets;
    std::vector<std::vector<std::uint32_t>> cellNets;
    std::vector<BBox> rowRects;
    BBox rowBox = BBox::getEmpty();
    double maxRowH = 0.0;
    std::vector<double> posX, posY;
    Ntuplace1Options opts;
    Stats result;

    std::uint32_t gen = 0;
    std::vector<std::uint32_t> localGen, localOf;
    std::vector<std::uint32_t> netGen;
    std::vector<std::uint8_t> anchor;
    std::vector<std::array<std::uint32_t, 2>> sideCount;
    std::vector<std::uint32_t> regionNets;
};

void RatioPlacer::collectHyperNets() {
    std::vector<std::uint32_t> indexOf(graph.getNumCells(), noIndex);
    for (std::uint32_t i = 0; i < movable.size(); ++i) {
        indexOf[movable[i]] = i;
    }
    cellNets.assign(movable.size(), {});
    for (std::size_t n = 0; n < graph.getNumNets(); ++n) {
        const auto id = static_cast<std::uint32_t>(hyperNets.size());
        HyperNet net;
        for (const Pin &pin : graph.getNetPins(n)) {
            if (const std::uint32_t i = indexOf[pin.cellId]; i == noIndex) {
                net.fixedPinBox.extend(solution.x[pin.cellId] + pin.offset.x,
                                       solution.y[pin.cellId] + pin.offset.y);
                ++net.fixedPins;
            } else if (cellNets[i].empty() || cellNets[i].back() != id) {
                cellNets[i].push_back(id);
                net.cells.push_back(i);
            }
        }
        if (!net.cells.empty() && net.cells.size() + net.fixedPins >= 2) {
            hyperNets.push_back(std::move(net));
            continue;
        }
        for (const std::uint32_t i : net.cells) {
            cellNets[i].pop_back();
        }
    }
}

void RatioPlacer::collectRows() {
    for (const RowInfo &row : db.getRows()) {
        for (const SubrowInfo &subrow : row.subrows) {
            const BBox rect(Point(subrow.getXlo(), row.coordinate),
                            Point(subrow.getXhi(row.getPitch()), row.coordinate + row.height));
            if (rect.getWidth() > 0.0) {
                rowRects.push_back(rect);
                rowBox.extend(rect);
                maxRowH = std::max(maxRowH, rect.getHeight());
            }
        }
    }
    if (rowRects.empty()) {
        rowBox = db.getPlacementDieBox();
    }
    std::ranges::stable_sort(rowRects, {}, [](const BBox &rect) {
        return rect.lowerLeft.y;
    });
}

void RatioPlacer::build() {
    collectHyperNets();
    collectRows();
    result.numMovable = movable.size();
    result.numFixed = fixedRects.size();
    result.nets = hyperNets.size();

    localGen.assign(movable.size(), 0);
    localOf.assign(movable.size(), 0);
    netGen.assign(hyperNets.size(), 0);
    anchor.assign(hyperNets.size(), 0);
    sideCount.assign(hyperNets.size(), {0, 0});
    gen = 0;

    posX.assign(movable.size(), rowBox.getCenter().x);
    posY.assign(movable.size(), rowBox.getCenter().y);
}

double RatioPlacer::getFreeAreaIn(const BBox &area) const {
    if (rowRects.empty()) {
        return std::max(0.0, area.getArea());
    }
    double rows = 0.0;
    auto it = std::lower_bound(rowRects.begin(), rowRects.end(), area.lowerLeft.y - maxRowH,
                               [](const BBox &r, double y) {
                                   return r.lowerLeft.y < y;
                               });
    for (; it != rowRects.end() && it->lowerLeft.y < area.upperRight.y; ++it) {
        rows += getOverlap(*it, area);
    }
    const BBox clipped = area.getIntersection(rowBox);
    double fixed = 0.0;
    if (clipped.upperRight.x > clipped.lowerLeft.x && clipped.upperRight.y > clipped.lowerLeft.y) {
        for (const BBox &f : fixedRects) {
            fixed += getOverlap(f, clipped);
        }
    }
    return std::max(0.0, rows - fixed);
}

double RatioPlacer::getMovableArea(const std::vector<std::uint32_t> &cells) const {
    double a = 0.0;
    for (const std::uint32_t c : cells) {
        a += getCellArea(c);
    }
    return a;
}

class RatioPlacer::Bipartition {
public:
    Bipartition(RatioPlacer &owner, const std::vector<std::uint32_t> &regionCells,
                const CutLine &cutLine, double targetArea, double areaTolerance,
                const std::vector<std::int8_t> &forcedSides);

    void run();
    [[nodiscard]] std::size_t getNumCutNets();
    [[nodiscard]] const std::vector<std::uint8_t> &getSides() const {
        return side;
    }

private:
    using GainAndCell = std::pair<int, std::uint32_t>;

    void collectNets(const CutLine &cutLine);
    [[nodiscard]] std::uint8_t getAnchor(const HyperNet &net, const CutLine &cutLine) const;
    void assignFirstSides();
    void countSides();
    void startPass();
    bool runPass();
    [[nodiscard]] int pickSide();
    void move(std::uint32_t i);
    void updateNeighbourGains(std::uint32_t net);
    void undoMovesAfter(std::size_t numKept);

    [[nodiscard]] double getArea(std::uint32_t i) const {
        return placer.getCellArea(cells[i]);
    }
    [[nodiscard]] const std::vector<std::uint32_t> &getNets(std::uint32_t i) const {
        return placer.cellNets[cells[i]];
    }
    [[nodiscard]] bool isForced(std::uint32_t i) const {
        return !forced.empty() && forced[i] >= 0;
    }
    [[nodiscard]] double getDeviation(double area) const {
        return std::fabs(area - target);
    }
    [[nodiscard]] double getAreaAfterFlip(std::uint32_t i) const {
        return side[i] == 0 ? area0 - getArea(i) : area0 + getArea(i);
    }
    [[nodiscard]] int getGain(std::uint32_t i) const;

    RatioPlacer &placer;
    const std::vector<std::uint32_t> &cells;
    const std::vector<std::int8_t> &forced;
    double target;
    double tolerance;
    double area0 = 0.0;
    std::vector<std::uint8_t> side;
    std::vector<int> gain;
    std::vector<char> locked;
    std::vector<std::uint32_t> moves;
    std::array<std::priority_queue<GainAndCell>, 2> heaps;
};

RatioPlacer::Bipartition::Bipartition(RatioPlacer &owner,
                                      const std::vector<std::uint32_t> &regionCells,
                                      const CutLine &cutLine, double targetArea,
                                      double areaTolerance,
                                      const std::vector<std::int8_t> &forcedSides)
    : placer(owner),
      cells(regionCells),
      forced(forcedSides),
      target(targetArea),
      tolerance(areaTolerance),
      side(regionCells.size(), 0),
      gain(regionCells.size(), 0),
      locked(regionCells.size(), 0) {
    moves.reserve(cells.size());
    collectNets(cutLine);
    assignFirstSides();
}

void RatioPlacer::Bipartition::collectNets(const CutLine &cutLine) {
    ++placer.gen;
    for (std::uint32_t i = 0; i < cells.size(); ++i) {
        placer.localGen[cells[i]] = placer.gen;
        placer.localOf[cells[i]] = i;
    }
    placer.regionNets.clear();
    for (std::uint32_t i = 0; i < cells.size(); ++i) {
        for (const std::uint32_t net : getNets(i)) {
            if (placer.netGen[net] != placer.gen) {
                placer.netGen[net] = placer.gen;
                placer.regionNets.push_back(net);
                placer.anchor[net] = getAnchor(placer.hyperNets[net], cutLine);
            }
        }
    }
}

std::uint8_t RatioPlacer::Bipartition::getAnchor(const HyperNet &net,
                                                 const CutLine &cutLine) const {
    std::uint8_t anchor = 0;
    for (const std::uint32_t c : net.cells) {
        if (placer.localGen[c] != placer.gen) {
            const double p = cutLine.isVertical ? placer.posX[c] : placer.posY[c];
            anchor |= (p < cutLine.position) ? 1 : (p > cutLine.position) ? 2 : 0;
        }
    }
    if (net.fixedPins > 0) {
        const Interval span = cutLine.isVertical ? net.fixedPinBox.getX() : net.fixedPinBox.getY();
        anchor |= (span.end < cutLine.position) ? 1 : (span.start > cutLine.position) ? 2 : 3;
    }
    return anchor;
}

void RatioPlacer::Bipartition::assignFirstSides() {
    for (std::uint32_t i = 0; i < cells.size(); ++i) {
        if (isForced(i) && forced[i] == 0) {
            area0 += getArea(i);
        }
    }
    for (std::uint32_t i = 0; i < cells.size(); ++i) {
        if (isForced(i)) {
            side[i] = static_cast<std::uint8_t>(forced[i]);
        } else if (area0 + 0.5 * getArea(i) <= target) {
            area0 += getArea(i);
        } else {
            side[i] = 1;
        }
    }
}

int RatioPlacer::Bipartition::getGain(std::uint32_t i) const {
    const std::uint8_t from = side[i];
    const std::uint8_t to = 1 - from;
    int total = 0;
    for (const std::uint32_t net : getNets(i)) {
        if (placer.anchor[net] == anchoredBothSides) {
            continue;
        }
        total += placer.sideCount[net][from] == 1 ? 1 : 0;
        total -= placer.sideCount[net][to] == 0 ? 1 : 0;
    }
    return total;
}

void RatioPlacer::Bipartition::countSides() {
    for (const std::uint32_t net : placer.regionNets) {
        const std::uint8_t anchor = placer.anchor[net];
        placer.sideCount[net] = {(anchor & 1) != 0 ? 1u : 0u, (anchor & 2) != 0 ? 1u : 0u};
    }
    for (std::uint32_t i = 0; i < cells.size(); ++i) {
        for (const std::uint32_t net : getNets(i)) {
            ++placer.sideCount[net][side[i]];
        }
    }
}

void RatioPlacer::Bipartition::startPass() {
    countSides();
    moves.clear();
    heaps = {};
    for (std::uint32_t i = 0; i < cells.size(); ++i) {
        gain[i] = getGain(i);
        locked[i] = isForced(i) ? 1 : 0;
        if (locked[i] == 0) {
            heaps[side[i]].emplace(gain[i], i);
        }
    }
}

int RatioPlacer::Bipartition::pickSide() {
    int picked = -1;
    int pickedGain = std::numeric_limits<int>::min();
    for (int s = 0; s < 2; ++s) {
        auto &heap = heaps[s];
        const auto isStale = [&](const GainAndCell &entry) {
            const auto [value, i] = entry;
            return locked[i] != 0 || gain[i] != value || side[i] != s;
        };
        while (!heap.empty() && isStale(heap.top())) {
            heap.pop();
        }
        if (heap.empty()) {
            continue;
        }
        const auto [value, i] = heap.top();
        const double deviation = getDeviation(getAreaAfterFlip(i));
        const bool keepsBalance = deviation <= tolerance || deviation < getDeviation(area0);
        if (keepsBalance && value > pickedGain) {
            pickedGain = value;
            picked = s;
        }
    }
    return picked;
}

void RatioPlacer::Bipartition::updateNeighbourGains(std::uint32_t net) {
    for (const std::uint32_t c : placer.hyperNets[net].cells) {
        if (placer.localGen[c] != placer.gen) {
            continue;
        }
        const std::uint32_t j = placer.localOf[c];
        if (locked[j] != 0) {
            continue;
        }
        if (const int updated = getGain(j); updated != gain[j]) {
            gain[j] = updated;
            heaps[side[j]].emplace(updated, j);
        }
    }
}

void RatioPlacer::Bipartition::move(std::uint32_t i) {
    const std::uint8_t from = side[i];
    const std::uint8_t to = 1 - from;
    area0 = getAreaAfterFlip(i);
    side[i] = to;
    locked[i] = 1;
    moves.push_back(i);
    for (const std::uint32_t net : getNets(i)) {
        if (placer.anchor[net] == anchoredBothSides) {
            continue;
        }
        std::array<std::uint32_t, 2> &count = placer.sideCount[net];
        const bool isCritical = count[to] <= 1 || count[from] <= 2;
        --count[from];
        ++count[to];
        if (isCritical) {
            updateNeighbourGains(net);
        }
    }
}

void RatioPlacer::Bipartition::undoMovesAfter(std::size_t numKept) {
    for (; moves.size() > numKept; moves.pop_back()) {
        const std::uint32_t i = moves.back();
        area0 = getAreaAfterFlip(i);
        side[i] = 1 - side[i];
    }
}

bool RatioPlacer::Bipartition::runPass() {
    startPass();
    int totalGain = 0;
    int bestGain = 0;
    std::size_t numKept = 0;
    double bestDeviation = getDeviation(area0);
    for (int from = pickSide(); from >= 0; from = pickSide()) {
        const auto [value, i] = heaps[from].top();
        heaps[from].pop();
        totalGain += value;
        move(i);
        const double deviation = getDeviation(area0);
        if (deviation <= tolerance &&
            (totalGain > bestGain || (totalGain == bestGain && deviation < bestDeviation))) {
            bestGain = totalGain;
            bestDeviation = deviation;
            numKept = moves.size();
        }
    }
    undoMovesAfter(numKept);
    return numKept > 0;
}

void RatioPlacer::Bipartition::run() {
    for (int pass = 0; pass < maxPasses && runPass(); ++pass) {
    }
}

std::size_t RatioPlacer::Bipartition::getNumCutNets() {
    countSides();
    return static_cast<std::size_t>(
        std::ranges::count_if(placer.regionNets, [&](std::uint32_t net) {
            return placer.anchor[net] != anchoredBothSides && placer.sideCount[net][0] > 0 &&
                   placer.sideCount[net][1] > 0;
        }));
}

void RatioPlacer::setRegionCentre(const RatioRegion &r) {
    const auto [cx, cy] = r.box.getCenter();
    for (const std::uint32_t c : r.cells) {
        posX[c] = cx;
        posY[c] = cy;
    }
}

void RatioPlacer::placeLeaf(const RatioRegion &r) {
    const std::size_t k = r.cells.size();
    if (k == 0) {
        return;
    }
    const double w = std::max(r.box.getWidth(), 1e-9), h = std::max(r.box.getHeight(), 1e-9);
    const std::size_t cols =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::sqrt(k * w / h))));
    const std::size_t rowsN = (k + cols - 1) / cols;
    for (std::size_t q = 0; q < k; ++q) {
        const std::size_t cx = q % cols, cy = q / cols;
        posX[r.cells[q]] =
            r.box.lowerLeft.x + w * (static_cast<double>(cx) + 0.5) / static_cast<double>(cols);
        posY[r.cells[q]] =
            r.box.lowerLeft.y + h * (static_cast<double>(cy) + 0.5) / static_cast<double>(rowsN);
    }
}

void RatioPlacer::writeFrame(std::size_t depth, const char *note) const {
    if (!onFrame) {
        return;
    }
    Solution frame = solution;
    for (std::size_t i = 0; i < movable.size(); ++i) {
        frame.x[movable[i]] = posX[i] - 0.5 * graph.getCell(movable[i]).width;
        frame.y[movable[i]] = posY[i] - 0.5 * graph.getCell(movable[i]).height;
    }
    FrameInfo info;
    info.note = note;
    info.step = depth;
    info.numSteps = opts.maxLevels;
    onFrame(frame, info);
}

int RatioPlacer::getForcedSide(int region, const RatioRegion &r0, const RatioRegion &r1) const {
    const Region *reg = fences.getRegion(region);
    if (reg == nullptr) {
        return -1;
    }
    const auto overlapArea = [&](const RatioRegion &b) {
        double a = 0.0;
        for (const BBox &rc : reg->rects) {
            a += getOverlap(rc, b.box);
        }
        return a;
    };
    const double a0 = overlapArea(r0), a1 = overlapArea(r1);
    if (a0 > 0.0 && a1 <= 0.0) {
        return 0;
    }
    if (a1 > 0.0 && a0 <= 0.0) {
        return 1;
    }
    return -1;
}

std::size_t RatioPlacer::applyFences() {
    if (fences.getNumRegions() == 0) {
        return 0;
    }
    std::size_t outside = 0;
    for (const std::size_t c : movable) {
        const int region = graph.getCell(c).regionId;
        Point p = solution.getPosition(c);
        if (region != noRegion) {
            fences.clampToRegion(region, p);
            outside += fences.contains(region, p) ? 0u : 1u;
        } else {
            (void)fences.pushOutOfRegions(p, rowBox);
        }
        solution.x[c] = p.x;
        solution.y[c] = p.y;
    }
    return outside;
}

std::vector<std::int8_t> RatioPlacer::getForcedSides(const std::vector<std::uint32_t> &cells,
                                                     const RatioRegion &r0,
                                                     const RatioRegion &r1) const {
    if (fences.getNumRegions() == 0) {
        return {};
    }
    std::vector<std::int8_t> forced(cells.size(), -1);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const int region = graph.getCell(movable[cells[i]]).regionId;
        if (region != noRegion) {
            forced[i] = static_cast<std::int8_t>(getForcedSide(region, r0, r1));
        }
    }
    return forced;
}

std::size_t RatioPlacer::splitCells(const std::vector<std::uint32_t> &cells, const CutLine &cutLine,
                                    double free0, double free1, RatioRegion &r0, RatioRegion &r1) {
    const double total = getMovableArea(cells);
    const double target = total * free0 / (free0 + free1);
    double maxCell = 0.0;
    for (const std::uint32_t c : cells) {
        maxCell = std::max(maxCell, getCellArea(c));
    }
    const std::vector<std::int8_t> forced = getForcedSides(cells, r0, r1);
    double tolerance = std::max(balanceSlack * total, 2.0 * maxCell);
    for (std::size_t attempt = 0;; ++attempt) {
        Bipartition bipartition(*this, cells, cutLine, target, tolerance, forced);
        bipartition.run();
        r0.cells.clear();
        r1.cells.clear();
        for (std::size_t i = 0; i < cells.size(); ++i) {
            (bipartition.getSides()[i] == 0 ? r0 : r1).cells.push_back(cells[i]);
        }
        const double area0 = getMovableArea(r0.cells);
        const bool fits = (area0 <= free0 && total - area0 <= free1) || total > free0 + free1;
        if (fits || attempt >= opts.maxRatioRetries || tolerance <= 2.0 * maxCell) {
            return bipartition.getNumCutNets();
        }
        ++result.ratioRetries;
        tolerance = std::max(0.5 * tolerance, 2.0 * maxCell);
    }
}

void RatioPlacer::divide(RatioRegion r) {
    result.maxDepth = std::max(result.maxDepth, r.depth);
    if (r.cells.size() <= opts.targetLeafCells || r.depth >= opts.maxLevels) {
        if (!r.cells.empty()) {
            result.minLeafCells = (result.minLeafCells == 0)
                                      ? r.cells.size()
                                      : std::min(result.minLeafCells, r.cells.size());
        }
        placeLeaf(r);
        return;
    }

    const double w = r.box.getWidth();
    const double h = r.box.getHeight();
    const bool isVertical = w >= h;
    const CutLine cutLine{
        .isVertical = isVertical,
        .position = isVertical ? r.box.lowerLeft.x + 0.5 * w : r.box.lowerLeft.y + 0.5 * h};

    RatioRegion r0{.box = r.box, .cells = {}, .depth = r.depth + 1};
    RatioRegion r1 = r0;
    (isVertical ? r0.box.upperRight.x : r0.box.upperRight.y) = cutLine.position;
    (isVertical ? r1.box.lowerLeft.x : r1.box.lowerLeft.y) = cutLine.position;

    const double free0 = getFreeAreaIn(r0.box);
    const double free1 = getFreeAreaIn(r1.box);
    if (free0 <= 0.0 && free1 <= 0.0) {
        placeLeaf(r);
        return;
    }
    if (free0 <= 0.0 || free1 <= 0.0) {
        RatioRegion &keep = free0 > 0.0 ? r0 : r1;
        keep.cells = std::move(r.cells);
        setRegionCentre(keep);
        divide(std::move(keep));
        return;
    }

    const std::size_t numCutNets = splitCells(r.cells, cutLine, free0, free1, r0, r1);
    ++result.cuts;
    ktlog.trace("  ratio cut depth {}: {} cells -> {} / {} (target {:.1f}%), {} nets cut", r.depth,
                r.cells.size(), r0.cells.size(), r1.cells.size(), 100.0 * free0 / (free0 + free1),
                numCutNets);
    setRegionCentre(r0);
    setRegionCentre(r1);
    writeFrame(r.depth, "ratio bipartition");
    divide(std::move(r0));
    divide(std::move(r1));
}

void RatioPlacer::copyCentres() {
    for (std::size_t i = 0; i < movable.size(); ++i) {
        const double width = graph.getCell(movable[i]).width;
        const double height = graph.getCell(movable[i]).height;
        solution.x[movable[i]] =
            std::clamp(posX[i] - 0.5 * width, rowBox.lowerLeft.x,
                       std::max(rowBox.lowerLeft.x, rowBox.upperRight.x - width));
        solution.y[movable[i]] =
            std::clamp(posY[i] - 0.5 * height, rowBox.lowerLeft.y,
                       std::max(rowBox.lowerLeft.y, rowBox.upperRight.y - height));
    }
}

Stats RatioPlacer::place(const Ntuplace1Options &params) {
    opts = params;
    build();
    if (movable.empty()) {
        return result;
    }
    ktlog.trace("  ratio build: {} movable movable, {} fixed blocks, {} hypernets",
                result.numMovable, result.numFixed, result.nets);

    RatioRegion root;
    root.box = rowBox;
    root.cells.resize(movable.size());
    std::iota(root.cells.begin(), root.cells.end(), 0u);
    divide(std::move(root));

    copyCentres();
    result.fenceRegions = fences.getNumRegions();
    result.fenceViolations = applyFences();

    double total = 0.0;
    for (const HyperNet &n : hyperNets) {
        BBox box = BBox::getEmpty();
        for (const std::uint32_t c : n.cells) {
            box.extend(posX[c], posY[c]);
        }
        box.extend(n.fixedPinBox);
        total += box.getHalfPerimeter();
    }
    result.hpwlFinal = total;
    result.retriesPerCut = result.cuts > 0 ? static_cast<double>(result.ratioRetries) /
                                                 static_cast<double>(result.cuts)
                                           : 0.0;
    ktlog.trace("  ratio placement: {} cuts, {} retries, {} levels, HPWL {:.6e}", result.cuts,
                result.ratioRetries, result.maxDepth, result.hpwlFinal);
    return result;
}

Solution runNtuplace1(const ktDM &db, const Ntuplace1Options &options, const ProgressHooks &hooks) {
    RatioPlacer placer(db, hooks.onFrame);
    report(placer.place(options));
    return placer.getSolution();
}

}  // namespace ktplace::ntuplace1
