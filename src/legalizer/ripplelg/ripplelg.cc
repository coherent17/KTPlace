#include "legalizer/ripplelg/ripplelg.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_hpwl.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "legalizer/ripplelg/ripplelg_options.h"
#include "solver/kt_assignment.h"
#include "solver/kt_networkSimplex.h"
#include "util/kt_log.h"
#include "util/kt_packedLists.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ktplace::ripplelg {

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
    BBox die;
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
    design.die = db.getPlacementDieBox();
    return design;
}

constexpr double eps = 1e-6;
constexpr double inf = std::numeric_limits<double>::infinity();
constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();

struct StageResult {
    std::string name;
    double displacement = 0.0;
    double maxDisplacement = 0.0;
    double hpwl = 0.0;
    double seconds = 0.0;
};

struct Stats {
    std::size_t movable = 0;
    std::size_t multiRow = 0;
    std::size_t tall = 0;
    std::size_t unplaced = 0;
    std::size_t windowGrowths = 0;
    std::size_t matched = 0;
    double hpwlBefore = 0.0;
    std::vector<StageResult> stages;
};

double getPhi(double delta, double tolerated) {
    if (delta <= tolerated) {
        return delta;
    }
    const double ratio = delta / tolerated;
    return delta * ratio * ratio * ratio * ratio;
}

void report(const Stats &s) {
    ReportTable t("Legalization (RippleLG)");
    t.setHeaders({"stage", "total displacement", "max displacement", "HPWL", "seconds"});
    t.addRow({"global placement", "", "", std::format("{:.6e}", s.hpwlBefore), ""});
    for (const StageResult &stage : s.stages) {
        t.addRow({stage.name, std::format("{:.6e}", stage.displacement),
                  std::format("{:.1f}", stage.maxDisplacement), std::format("{:.6e}", stage.hpwl),
                  std::format("{:.3f}", stage.seconds)});
    }
    t.emit();
    ReportTable counts("RippleLG cells");
    counts.setHeaders({"metric", "value"});
    counts.addRow({"movable cells", std::format("{}", s.movable)});
    counts.addRow({"multi-row cells", std::format("{}", s.multiRow)});
    counts.addRow({"taller than max_rows, placed first", std::format("{}", s.tall)});
    counts.addRow({"window enlargements", std::format("{}", s.windowGrowths)});
    counts.addRow({"cells moved by matching", std::format("{}", s.matched)});
    counts.addRow({"cells unplaced", std::format("{}", s.unplaced)});
    counts.emit();
    if (s.unplaced > 0) {
        ktlog.warning(
            "RippleLG: {} cell(s) found no insertion point and kept their global placement",
            s.unplaced);
    }
}

}  // namespace

class RippleLegalizer {
public:
    explicit RippleLegalizer(Design &d) : design(d) {}

    Stats run(const RipplelgOptions &options);

private:
    class Window;

    struct Insertion {
        double cost = inf;
        std::size_t bottomRow = 0;
        double x = 0.0;
        std::vector<std::pair<std::uint32_t, double>> moved;
    };

    [[nodiscard]] std::size_t getSpan(double height) const;
    [[nodiscard]] std::size_t getNearestRow(double y) const;
    [[nodiscard]] double snapUp(double x, std::size_t row) const;
    [[nodiscard]] double snapDown(double x, std::size_t row) const;
    void buildPieces();
    [[nodiscard]] std::vector<Interval> getFreeBlockX(std::size_t bottomRow, std::uint32_t v) const;
    void placeTallCells(std::vector<std::uint32_t> tall);
    void commit(std::uint32_t t, const Insertion &best);
    void legalizeCells(std::vector<std::uint32_t> cells, Stats &stats);
    using MatchingBin = std::pair<long, long>;
    [[nodiscard]] double getDisplacementAt(std::uint32_t cell, std::uint32_t slot) const;
    [[nodiscard]] MatchingBin getMatchingBin(double x, double y) const;
    [[nodiscard]] std::vector<std::vector<std::uint32_t>> getCellsByType() const;
    [[nodiscard]] std::vector<std::vector<std::uint32_t>> getMatchingGroups(
        const std::vector<std::uint32_t> &cells) const;
    std::size_t matchGroup(const std::vector<std::uint32_t> &group);
    void permute(const std::vector<std::uint32_t> &group,
                 const std::vector<std::size_t> &assignment);
    std::size_t matchDisplacement();
    bool refineFixedOrder();
    [[nodiscard]] std::size_t getSlot(std::size_t row, std::uint32_t cell) const;
    void recordStage(const std::string &name, double seconds, Stats &stats) const;
    [[nodiscard]] double getHpwl() const;
    void writeFrame(const std::string &note, std::size_t step) const;

    Design &design;
    RipplelgOptions opts;
    double rowHeight = 1.0;
    std::vector<double> xs;
    std::vector<double> ys;
    std::vector<double> gx;
    std::vector<double> gy;
    std::vector<std::size_t> spanOf;
    std::vector<std::size_t> bottomOf;
    std::vector<char> small;
    std::vector<char> placed;
    std::vector<BBox> blocked;
    std::vector<std::vector<Subrow>> pieces;
    std::vector<double> rowOrigin;
    std::vector<double> rowPitch;
    std::vector<std::vector<std::uint32_t>> rowCells;
    double widest = 0.0;
};

std::size_t RippleLegalizer::getSpan(double height) const {
    return static_cast<std::size_t>(std::max(1.0, std::ceil(height / rowHeight - 1e-6)));
}

std::size_t RippleLegalizer::getNearestRow(double y) const {
    const std::vector<Row> &rows = design.rows;
    const auto above = std::ranges::lower_bound(rows, y, {}, &Row::coordinate);
    const auto k = static_cast<std::size_t>(above - rows.begin());
    if (k == rows.size()) {
        return rows.size() - 1;
    }
    if (k > 0 && y - rows[k - 1].coordinate < rows[k].coordinate - y) {
        return k - 1;
    }
    return k;
}

double RippleLegalizer::snapUp(double x, std::size_t row) const {
    const double pitch = rowPitch[row];
    return rowOrigin[row] + std::ceil((x - rowOrigin[row]) / pitch - eps) * pitch;
}

double RippleLegalizer::snapDown(double x, std::size_t row) const {
    const double pitch = rowPitch[row];
    return rowOrigin[row] + std::floor((x - rowOrigin[row]) / pitch + eps) * pitch;
}

void RippleLegalizer::buildPieces() {
    pieces.clear();
    for (const Row &row : design.rows) {
        pieces.push_back(getFreeSubrows(row, blocked, eps));
    }
}

std::vector<Interval> RippleLegalizer::getFreeBlockX(std::size_t bottomRow, std::uint32_t v) const {
    const Cell &cell = design.cells[v];
    const double y = design.rows[bottomRow].coordinate;
    const std::vector<Interval> covers = getBlockedX(Interval(y, y + cell.height), blocked, eps);
    std::vector<Interval> free{Interval(-inf, inf)};
    for (std::size_t k = bottomRow; k < bottomRow + spanOf[v]; ++k) {
        std::vector<Interval> open;
        for (const Subrow &sub : design.rows[k].subrows) {
            if (sub.region == cell.region) {
                std::ranges::copy(getUncovered(sub.x, covers), std::back_inserter(open));
            }
        }
        std::ranges::stable_sort(open);
        free = getIntersections(free, open);
    }
    return free;
}

void RippleLegalizer::placeTallCells(std::vector<std::uint32_t> tall) {
    const std::vector<Row> &rows = design.rows;
    std::ranges::stable_sort(tall, [&](std::uint32_t a, std::uint32_t b) {
        const Cell &ca = design.cells[a];
        const Cell &cb = design.cells[b];
        return ca.width * ca.height > cb.width * cb.height;
    });
    for (const std::uint32_t v : tall) {
        const Cell &cell = design.cells[v];
        double bestCost = inf;
        BBox best = BBox(Point(0.0, 0.0), Point(0.0, 0.0));
        for (std::size_t r = 0; r < rows.size(); ++r) {
            const double dy = rows[r].coordinate - gy[v];
            if (std::abs(dy) >= bestCost || !isStacked(rows, r, spanOf[v])) {
                continue;
            }
            for (const Interval &a : getFreeBlockX(r, v)) {
                const double lo = snapUp(a.start, r);
                const double hi = snapDown(a.end - cell.width, r);
                if (hi < lo - eps) {
                    continue;
                }
                const double x = std::clamp(snapDown(gx[v] + rowPitch[r] / 2.0, r), lo, hi);
                const double cost = std::abs(x - gx[v]) + std::abs(dy);
                if (cost < bestCost) {
                    bestCost = cost;
                    best = BBox::of(x, rows[r].coordinate, cell.width, cell.height);
                }
            }
        }
        if (!std::isfinite(bestCost)) {
            continue;
        }
        xs[v] = best.lowerLeft.x;
        ys[v] = best.lowerLeft.y;
        placed[v] = 1;
        blocked.push_back(best);
    }
}

class RippleLegalizer::Window {
public:
    Window(const RippleLegalizer &owner, std::uint32_t targetCell, double halfWidth,
           std::size_t halfRows);

    [[nodiscard]] Insertion getBestInsertion();

private:
    struct LocalCell {
        std::uint32_t id = 0;
        double x = 0.0;
        double width = 0.0;
        double wanted = 0.0;
        double earliest = -inf;
        double latest = inf;
        double towardRight = -inf;
        double towardLeft = -inf;

        [[nodiscard]] double getCentre() const {
            return x + width / 2.0;
        }
        [[nodiscard]] bool isPushedRight() const {
            return towardRight != -inf;
        }
        [[nodiscard]] double getPushed(double targetX) const {
            return isPushedRight() ? std::max(x, targetX + towardRight)
                                   : std::min(x, targetX - towardLeft);
        }
    };
    struct Link {
        std::size_t left;
        std::size_t right;
    };
    struct RowPiece {
        Interval x;
        int region = noRegion;
        std::vector<std::size_t> members;
    };
    struct Split {
        double lo = -inf;
        double hi = inf;
        std::vector<std::size_t> lefts;
        std::vector<std::size_t> rights;
    };

    [[nodiscard]] std::vector<std::vector<Interval>> collectCells();
    void cutPieces(std::vector<std::vector<Interval>> walls);
    [[nodiscard]] bool assignMembers();
    void linkNeighbours();
    void limitPositions();

    [[nodiscard]] bool isAllowed(std::size_t bottom) const;
    [[nodiscard]] double getRowDistance(std::size_t bottom) const;
    [[nodiscard]] std::vector<double> getMarks(std::size_t bottom) const;
    [[nodiscard]] bool cutAt(std::size_t bottom, double at);
    void measureReach();
    void reach(std::size_t i, double LocalCell::*push, double offset);
    [[nodiscard]] double getCostAt(double x) const;
    [[nodiscard]] double getCheapestX() const;
    void tryRow(std::size_t bottom, double limit, Insertion &best);
    void trySplit(std::size_t bottom, double limit, Insertion &best);
    [[nodiscard]] std::vector<std::pair<std::uint32_t, double>> getMoves(double x) const;

    [[nodiscard]] std::vector<RowPiece> &getPieces(std::size_t row) {
        return piecesOfRow[row - firstRow];
    }
    [[nodiscard]] RowPiece *getPieceAt(std::size_t row, double at);

    const RippleLegalizer &legalizer;
    std::uint32_t target;
    double width;
    double wantedX;
    std::size_t span;
    Interval range;
    std::size_t lowestBottom = 0;
    std::size_t highestBottom = 0;
    std::size_t firstRow = 0;
    std::size_t lastRow = 0;
    bool isUsable = false;

    std::vector<LocalCell> cells;
    std::vector<std::vector<RowPiece>> piecesOfRow;
    PackedLists<std::size_t> rightOf;
    PackedLists<std::size_t> leftOf;
    std::vector<double> gainRightFrom;
    std::vector<double> gainLeftBelow;
    double largestGain = 0.0;
    Split split;
    std::vector<std::size_t> reached;
};

RippleLegalizer::Window::Window(const RippleLegalizer &owner, std::uint32_t targetCell,
                                double halfWidth, std::size_t halfRows)
    : legalizer(owner),
      target(targetCell),
      width(owner.design.cells[targetCell].width),
      wantedX(owner.gx[targetCell]),
      span(owner.spanOf[targetCell]),
      range(wantedX - halfWidth, wantedX + width + halfWidth) {
    const std::size_t numRows = owner.design.rows.size();
    if (span > numRows) {
        return;
    }
    const std::size_t home = owner.getNearestRow(owner.gy[target]);
    lowestBottom = home > halfRows ? home - halfRows : 0;
    highestBottom = std::min(numRows - span, home + halfRows);
    if (lowestBottom > highestBottom) {
        return;
    }
    firstRow = lowestBottom;
    lastRow = highestBottom + span - 1;
    cutPieces(collectCells());
    if (!assignMembers()) {
        return;
    }
    linkNeighbours();
    limitPositions();
    isUsable = true;
}

std::vector<std::vector<Interval>> RippleLegalizer::Window::collectCells() {
    const std::vector<double> &xs = legalizer.xs;
    std::vector<std::vector<Interval>> walls(lastRow - firstRow + 1);
    for (std::size_t k = firstRow; k <= lastRow; ++k) {
        const std::vector<std::uint32_t> &list = legalizer.rowCells[k];
        auto it = std::ranges::lower_bound(list, range.start - legalizer.widest, {},
                                           [&](std::uint32_t c) {
                                               return xs[c];
                                           });
        for (; it != list.end() && xs[*it] < range.end; ++it) {
            const std::uint32_t c = *it;
            const Interval x(xs[c], xs[c] + legalizer.design.cells[c].width);
            if (x.end <= range.start) {
                continue;
            }
            const std::size_t bottom = legalizer.bottomOf[c];
            const bool inside = x.start >= range.start - eps && x.end <= range.end + eps &&
                                bottom >= firstRow && bottom + legalizer.spanOf[c] - 1 <= lastRow;
            if (!inside) {
                walls[k - firstRow].push_back(x);
            } else if (k == bottom) {
                cells.push_back({.id = c,
                                 .x = x.start,
                                 .width = legalizer.design.cells[c].width,
                                 .wanted = legalizer.gx[c]});
            }
        }
    }
    std::ranges::stable_sort(cells, {}, &LocalCell::x);
    gainRightFrom.assign(cells.size() + 1, 0.0);
    gainLeftBelow.assign(cells.size() + 1, 0.0);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        gainLeftBelow[i + 1] = gainLeftBelow[i] + std::max(0.0, cells[i].x - cells[i].wanted);
    }
    for (std::size_t i = cells.size(); i-- > 0;) {
        gainRightFrom[i] = gainRightFrom[i + 1] + std::max(0.0, cells[i].wanted - cells[i].x);
    }
    largestGain = gainRightFrom.front() + gainLeftBelow.back();
    return walls;
}

void RippleLegalizer::Window::cutPieces(std::vector<std::vector<Interval>> walls) {
    piecesOfRow.resize(walls.size());
    for (std::size_t k = firstRow; k <= lastRow; ++k) {
        std::vector<Interval> &cuts = walls[k - firstRow];
        std::ranges::stable_sort(cuts);
        for (const Subrow &piece : legalizer.pieces[k]) {
            const Interval visible(std::max(piece.x.start, range.start),
                                   std::min(piece.x.end, range.end));
            for (const Interval &open : getUncovered(visible, cuts)) {
                if (open.getLength() > eps) {
                    getPieces(k).push_back({.x = open, .region = piece.region, .members = {}});
                }
            }
        }
    }
}

RippleLegalizer::Window::RowPiece *RippleLegalizer::Window::getPieceAt(std::size_t row, double at) {
    std::vector<RowPiece> &list = getPieces(row);
    const auto found = std::ranges::find_if(list, [at](const RowPiece &piece) {
        return piece.x.contains(at, eps);
    });
    return found == list.end() ? nullptr : &*found;
}

bool RippleLegalizer::Window::assignMembers() {
    for (std::size_t i = 0; i < cells.size(); ++i) {
        LocalCell &cell = cells[i];
        const std::size_t bottom = legalizer.bottomOf[cell.id];
        for (std::size_t k = bottom; k < bottom + legalizer.spanOf[cell.id]; ++k) {
            RowPiece *piece = getPieceAt(k, cell.getCentre());
            if (piece == nullptr) {
                return false;
            }
            piece->members.push_back(i);
            cell.earliest = std::max(cell.earliest, legalizer.snapUp(piece->x.start, k));
            cell.latest = std::min(cell.latest, legalizer.snapDown(piece->x.end - cell.width, k));
        }
    }
    return true;
}

void RippleLegalizer::Window::linkNeighbours() {
    std::vector<Link> links;
    for (const std::vector<RowPiece> &row : piecesOfRow) {
        for (const RowPiece &piece : row) {
            for (std::size_t m = 1; m < piece.members.size(); ++m) {
                links.push_back({.left = piece.members[m - 1], .right = piece.members[m]});
            }
        }
    }
    const auto getPacked = [&](std::size_t Link::*from, std::size_t Link::*to) {
        std::ranges::stable_sort(links, {}, from);
        PackedLists<std::size_t> packed;
        std::vector<std::size_t> neighbours;
        auto link = links.begin();
        for (std::size_t i = 0; i < cells.size(); ++i) {
            neighbours.clear();
            for (; link != links.end() && (*link).*from == i; ++link) {
                neighbours.push_back((*link).*to);
            }
            packed.add(neighbours);
        }
        return packed;
    };
    rightOf = getPacked(&Link::left, &Link::right);
    leftOf = getPacked(&Link::right, &Link::left);
}

void RippleLegalizer::Window::limitPositions() {
    for (std::size_t i = 0; i < cells.size(); ++i) {
        for (const std::size_t q : leftOf[i]) {
            cells[i].earliest = std::max(cells[i].earliest, cells[q].earliest + cells[q].width);
        }
    }
    for (std::size_t i = cells.size(); i-- > 0;) {
        for (const std::size_t q : rightOf[i]) {
            cells[i].latest = std::min(cells[i].latest, cells[q].latest - cells[i].width);
        }
    }
}

bool RippleLegalizer::Window::isAllowed(std::size_t bottom) const {
    const bool offRail = legalizer.opts.powerRailAlignment && span % 2 == 0 && bottom % 2 != 0;
    return !offRail && isStacked(legalizer.design.rows, bottom, span);
}

double RippleLegalizer::Window::getRowDistance(std::size_t bottom) const {
    return std::abs(legalizer.design.rows[bottom].coordinate - legalizer.gy[target]);
}

std::vector<double> RippleLegalizer::Window::getMarks(std::size_t bottom) const {
    std::vector<double> marks{range.start, range.end};
    for (std::size_t k = bottom; k < bottom + span; ++k) {
        for (const RowPiece &piece : piecesOfRow[k - firstRow]) {
            marks.insert(marks.end(), {piece.x.start, piece.x.end});
            for (const std::size_t i : piece.members) {
                marks.push_back(cells[i].getCentre());
            }
        }
    }
    std::ranges::sort(marks);
    return marks;
}

bool RippleLegalizer::Window::cutAt(std::size_t bottom, double at) {
    split.lo = -inf;
    split.hi = inf;
    split.lefts.clear();
    split.rights.clear();
    for (std::size_t k = bottom; k < bottom + span; ++k) {
        const RowPiece *piece = getPieceAt(k, at);
        if (piece == nullptr || piece->region != legalizer.design.cells[target].region) {
            return false;
        }
        const auto after = std::ranges::partition_point(piece->members, [&](std::size_t i) {
            return cells[i].getCentre() < at;
        });
        if (after == piece->members.begin()) {
            split.lo = std::max(split.lo, legalizer.snapUp(piece->x.start, k));
        } else {
            const std::size_t before = *std::prev(after);
            split.lo = std::max(split.lo, cells[before].earliest + cells[before].width);
            split.lefts.push_back(before);
        }
        if (after == piece->members.end()) {
            split.hi = std::min(split.hi, legalizer.snapDown(piece->x.end - width, k));
        } else {
            split.hi = std::min(split.hi, cells[*after].latest - width);
            split.rights.push_back(*after);
        }
    }
    return split.lo <= split.hi + eps;
}

void RippleLegalizer::Window::reach(std::size_t i, double LocalCell::*push, double offset) {
    LocalCell &cell = cells[i];
    const bool isTouched =
        push == &LocalCell::towardRight ? split.hi + offset > cell.x : split.lo - offset < cell.x;
    if (!isTouched) {
        return;
    }
    if (cell.*push == -inf) {
        reached.push_back(i);
    }
    cell.*push = std::max(cell.*push, offset);
}

void RippleLegalizer::Window::measureReach() {
    for (const std::size_t i : reached) {
        cells[i].towardRight = -inf;
        cells[i].towardLeft = -inf;
    }
    reached.clear();
    const auto takeNext = [&](std::size_t done, auto &&isEarlier) {
        const auto rest = reached.begin() + static_cast<std::ptrdiff_t>(done);
        std::iter_swap(rest, std::min_element(rest, reached.end(), isEarlier));
        return *rest;
    };
    for (const std::size_t i : split.rights) {
        reach(i, &LocalCell::towardRight, width);
    }
    for (std::size_t done = 0; done < reached.size(); ++done) {
        const LocalCell &cell = cells[takeNext(done, std::less{})];
        for (const std::size_t q : rightOf[reached[done]]) {
            reach(q, &LocalCell::towardRight, cell.towardRight + cell.width);
        }
    }
    const std::size_t numRight = reached.size();
    for (const std::size_t i : split.lefts) {
        reach(i, &LocalCell::towardLeft, cells[i].width);
    }
    for (std::size_t done = numRight; done < reached.size(); ++done) {
        const LocalCell &cell = cells[takeNext(done, std::greater{})];
        for (const std::size_t q : leftOf[reached[done]]) {
            reach(q, &LocalCell::towardLeft, cell.towardLeft + cells[q].width);
        }
    }
    std::ranges::sort(reached);
    const auto repeated = std::ranges::unique(reached);
    reached.erase(repeated.begin(), repeated.end());
}

double RippleLegalizer::Window::getCostAt(double x) const {
    double cost = std::abs(x - wantedX);
    for (const std::size_t i : reached) {
        const LocalCell &cell = cells[i];
        cost += std::abs(cell.getPushed(x) - cell.wanted) - std::abs(cell.x - cell.wanted);
    }
    return cost;
}

double RippleLegalizer::Window::getCheapestX() const {
    struct Break {
        double at;
        double slopeChange;
        auto operator<=>(const Break &) const = default;
    };
    std::vector<Break> breaks;
    double slope = -1.0;
    const auto addBreak = [&](double at, double slopeChange) {
        if (at <= split.lo) {
            slope += slopeChange;
        } else if (at < split.hi) {
            breaks.push_back({.at = at, .slopeChange = slopeChange});
        }
    };
    addBreak(wantedX, 2.0);
    for (const std::size_t i : reached) {
        const LocalCell &cell = cells[i];
        const bool right = cell.isPushedRight();
        const double offset = right ? -cell.towardRight : cell.towardLeft;
        slope -= right ? 0.0 : 1.0;
        const bool gains = right ? cell.wanted > cell.x : cell.wanted < cell.x;
        addBreak(cell.x + offset, gains ? -1.0 : 1.0);
        if (gains) {
            addBreak(cell.wanted + offset, 2.0);
        }
    }
    std::ranges::sort(breaks);

    double position = split.lo;
    double value = getCostAt(split.lo);
    double bestValue = value;
    double bestX = split.lo;
    for (const Break &next : breaks) {
        value += slope * (next.at - position);
        position = next.at;
        slope += next.slopeChange;
        if (value < bestValue - eps) {
            bestValue = value;
            bestX = position;
        }
    }
    value += slope * (split.hi - position);
    return value < bestValue - eps ? split.hi : bestX;
}

std::vector<std::pair<std::uint32_t, double>> RippleLegalizer::Window::getMoves(double x) const {
    std::vector<std::pair<std::uint32_t, double>> moves;
    for (const std::size_t i : reached) {
        if (const double to = cells[i].getPushed(x); std::abs(to - cells[i].x) > eps) {
            moves.emplace_back(cells[i].id, to);
        }
    }
    return moves;
}

void RippleLegalizer::Window::trySplit(std::size_t bottom, double limit, Insertion &best) {
    const auto getClamped = [&](double x) {
        return std::max(split.lo, std::min(split.hi, x));
    };
    const double dy = getRowDistance(bottom);
    const double least = dy + std::abs(getClamped(wantedX) - wantedX);
    const std::size_t firstRight =
        split.rights.empty() ? cells.size() : std::ranges::min(split.rights);
    const std::size_t endLeft = split.lefts.empty() ? 0 : std::ranges::max(split.lefts) + 1;
    if (least - gainRightFrom[firstRight] - gainLeftBelow[endLeft] > limit) {
        return;
    }
    measureReach();
    const double ideal = getCheapestX();
    const double down = getClamped(legalizer.snapDown(ideal, bottom));
    const double up = getClamped(legalizer.snapUp(ideal, bottom));
    const double costDown = getCostAt(down);
    const double costUp = getCostAt(up);
    const double total = std::min(costDown, costUp) + dy;
    if (total < best.cost - eps) {
        const double x = costUp < costDown - eps ? up : down;
        best = {.cost = total, .bottomRow = bottom, .x = x, .moved = getMoves(x)};
    }
}

void RippleLegalizer::Window::tryRow(std::size_t bottom, double limit, Insertion &best) {
    if (getRowDistance(bottom) - largestGain > limit) {
        return;
    }
    const std::vector<double> marks = getMarks(bottom);
    for (std::size_t m = 0; m + 1 < marks.size(); ++m) {
        if (marks[m + 1] - marks[m] >= eps && cutAt(bottom, (marks[m] + marks[m + 1]) / 2.0)) {
            trySplit(bottom, std::min(limit, best.cost), best);
        }
    }
}

RippleLegalizer::Insertion RippleLegalizer::Window::getBestInsertion() {
    Insertion best;
    if (!isUsable) {
        return best;
    }
    std::vector<std::size_t> bottoms;
    for (std::size_t bottom = lowestBottom; bottom <= highestBottom; ++bottom) {
        if (isAllowed(bottom)) {
            bottoms.push_back(bottom);
        }
    }
    if (bottoms.empty()) {
        return best;
    }
    Insertion nearest;
    tryRow(*std::ranges::min_element(bottoms, {},
                                     [this](std::size_t bottom) {
                                         return getRowDistance(bottom);
                                     }),
           inf, nearest);
    for (const std::size_t bottom : bottoms) {
        tryRow(bottom, nearest.cost + 2.0 * eps, best);
    }
    return best;
}

void RippleLegalizer::commit(std::uint32_t t, const Insertion &best) {
    for (const auto &[c, x] : best.moved) {
        xs[c] = x;
    }
    xs[t] = best.x;
    ys[t] = design.rows[best.bottomRow].coordinate;
    bottomOf[t] = best.bottomRow;
    placed[t] = 1;
    for (std::size_t k = best.bottomRow; k < best.bottomRow + spanOf[t]; ++k) {
        std::vector<std::uint32_t> &list = rowCells[k];
        const auto at = std::ranges::lower_bound(list, xs[t], {}, [&](std::uint32_t c) {
            return xs[c];
        });
        list.insert(at, t);
    }
}

void RippleLegalizer::legalizeCells(std::vector<std::uint32_t> cells, Stats &stats) {
    std::ranges::stable_sort(cells, [&](std::uint32_t a, std::uint32_t b) {
        return gx[a] < gx[b];
    });
    const std::size_t frameInterval =
        design.onFrame && opts.frames > 0 ? (cells.size() + opts.frames - 1) / opts.frames : 0;
    std::size_t visited = 0;
    for (const std::uint32_t t : cells) {
        double halfWidth = opts.windowWidth * rowHeight;
        std::size_t halfRows = opts.windowRows;
        bool done = false;
        for (std::size_t attempt = 0; attempt <= opts.windowGrowth && !done; ++attempt) {
            const Insertion best = Window(*this, t, halfWidth, halfRows).getBestInsertion();
            if (std::isfinite(best.cost)) {
                commit(t, best);
                done = true;
                stats.windowGrowths += attempt;
            }
            halfWidth *= 2.0;
            halfRows *= 2;
        }
        stats.unplaced += done ? 0 : 1;
        ++visited;
        if (frameInterval > 0 && visited % frameInterval == 0) {
            writeFrame("Inserting cells (MGL)", visited);
        }
    }
}

std::size_t RippleLegalizer::getSlot(std::size_t row, std::uint32_t cell) const {
    const std::vector<std::uint32_t> &list = rowCells[row];
    auto it = std::ranges::lower_bound(list, xs[cell] - eps, {}, [&](std::uint32_t c) {
        return xs[c];
    });
    while (it != list.end() && *it != cell) {
        ++it;
    }
    return static_cast<std::size_t>(it - list.begin());
}

double RippleLegalizer::getDisplacementAt(std::uint32_t cell, std::uint32_t slot) const {
    return (std::abs(xs[slot] - gx[cell]) + std::abs(ys[slot] - gy[cell])) / rowHeight;
}

RippleLegalizer::MatchingBin RippleLegalizer::getMatchingBin(double x, double y) const {
    const double size = 8.0 * rowHeight;
    const auto getIndex = [size](double offset, double length) {
        const double last = std::max(1.0, std::ceil(length / size)) - 1.0;
        return static_cast<long>(std::min(last, std::max(0.0, offset / size)));
    };
    return {getIndex(x - design.die.lowerLeft.x, design.die.getWidth()),
            getIndex(y - design.die.lowerLeft.y, design.die.getHeight())};
}

std::vector<std::vector<std::uint32_t>> RippleLegalizer::getCellsByType() const {
    std::map<std::tuple<double, double, int>, std::vector<std::uint32_t>> types;
    for (std::uint32_t c = 0; c < design.cells.size(); ++c) {
        if (small[c] != 0 && placed[c] != 0) {
            types[{design.cells[c].width, design.cells[c].height, design.cells[c].region}]
                .push_back(c);
        }
    }
    std::vector<std::vector<std::uint32_t>> cellsByType;
    for (auto &[type, cells] : types) {
        std::ranges::stable_sort(cells, [&](std::uint32_t a, std::uint32_t b) {
            return getDisplacementAt(a, a) > getDisplacementAt(b, b);
        });
        cellsByType.push_back(std::move(cells));
    }
    return cellsByType;
}

std::vector<std::vector<std::uint32_t>> RippleLegalizer::getMatchingGroups(
    const std::vector<std::uint32_t> &cells) const {
    std::map<MatchingBin, std::vector<std::size_t>> binned;
    for (std::size_t k = 0; k < cells.size(); ++k) {
        binned[getMatchingBin(xs[cells[k]], ys[cells[k]])].push_back(k);
    }
    std::vector<char> taken(cells.size(), 0);
    const auto addFromBin = [&](std::vector<std::uint32_t> &group, long x, long y) {
        const auto found = binned.find({x, y});
        if (found == binned.end()) {
            return;
        }
        for (const std::size_t k : found->second) {
            if (group.size() < opts.matchingGroup && taken[k] == 0) {
                taken[k] = 1;
                group.push_back(cells[k]);
            }
        }
    };
    std::vector<std::vector<std::uint32_t>> groups;
    for (std::size_t seed = 0; seed < cells.size(); ++seed) {
        if (taken[seed] != 0) {
            continue;
        }
        taken[seed] = 1;
        std::vector<std::uint32_t> &group = groups.emplace_back(1, cells[seed]);
        const auto [x, y] = getMatchingBin(gx[cells[seed]], gy[cells[seed]]);
        for (long ring = 0; ring <= 16 && group.size() < opts.matchingGroup; ++ring) {
            for (long d = -ring; d <= ring; ++d) {
                addFromBin(group, x + d, y - ring);
                addFromBin(group, x + d, y + ring);
            }
            for (long d = -ring + 1; d <= ring - 1; ++d) {
                addFromBin(group, x - ring, y + d);
                addFromBin(group, x + ring, y + d);
            }
        }
    }
    return groups;
}

std::size_t RippleLegalizer::matchGroup(const std::vector<std::uint32_t> &group) {
    const std::size_t k = group.size();
    std::vector<double> cost(k * k);
    for (std::size_t i = 0; i < k; ++i) {
        for (std::size_t j = 0; j < k; ++j) {
            cost[i * k + j] =
                getPhi(getDisplacementAt(group[i], group[j]), opts.toleratedDisplacement);
        }
    }
    const std::vector<std::size_t> assignment = solver::solveAssignment(cost, k);
    double before = 0.0;
    double after = 0.0;
    for (std::size_t i = 0; i < k; ++i) {
        before += cost[i * k + i];
        after += cost[i * k + assignment[i]];
    }
    if (after >= before - eps) {
        return 0;
    }
    permute(group, assignment);
    std::size_t moved = 0;
    for (std::size_t i = 0; i < k; ++i) {
        moved += assignment[i] != i ? 1 : 0;
    }
    return moved;
}

void RippleLegalizer::permute(const std::vector<std::uint32_t> &group,
                              const std::vector<std::size_t> &assignment) {
    struct Place {
        double x = 0.0;
        double y = 0.0;
        std::size_t bottomRow = 0;
        std::vector<std::size_t> slots = {};
    };
    std::vector<Place> places;
    places.reserve(group.size());
    for (const std::uint32_t c : group) {
        Place &place = places.emplace_back(xs[c], ys[c], bottomOf[c]);
        for (std::size_t row = bottomOf[c]; row < bottomOf[c] + spanOf[c]; ++row) {
            place.slots.push_back(getSlot(row, c));
        }
    }
    for (std::size_t i = 0; i < group.size(); ++i) {
        const std::uint32_t c = group[i];
        const Place &place = places[assignment[i]];
        xs[c] = place.x;
        ys[c] = place.y;
        bottomOf[c] = place.bottomRow;
        for (std::size_t s = 0; s < place.slots.size(); ++s) {
            rowCells[place.bottomRow + s][place.slots[s]] = c;
        }
    }
}

std::size_t RippleLegalizer::matchDisplacement() {
    std::size_t moved = 0;
    for (const std::vector<std::uint32_t> &cells : getCellsByType()) {
        for (const std::vector<std::uint32_t> &group : getMatchingGroups(cells)) {
            moved += group.size() > 1 ? matchGroup(group) : 0;
        }
    }
    return moved;
}

bool RippleLegalizer::refineFixedOrder() {
    std::vector<std::size_t> nodeOf(design.cells.size(), 0);
    std::vector<std::uint32_t> cellOf{none};
    for (std::uint32_t c = 0; c < design.cells.size(); ++c) {
        if (small[c] != 0 && placed[c] != 0) {
            nodeOf[c] = cellOf.size();
            cellOf.push_back(c);
        }
    }
    if (cellOf.size() < 2) {
        return true;
    }
    solver::NetworkSimplex flow(cellOf.size());
    std::vector<std::pair<std::uint32_t, std::uint32_t>> neighbours;
    std::vector<std::tuple<std::uint32_t, double, double>> ranges;
    for (std::size_t node = 1; node < cellOf.size(); ++node) {
        const std::uint32_t c = cellOf[node];
        const double target = std::round((gx[c] - rowOrigin[bottomOf[c]]) / rowPitch[bottomOf[c]]) *
                                  rowPitch[bottomOf[c]] +
                              rowOrigin[bottomOf[c]];
        flow.addArc(node, 0, 1.0, target);
        flow.addArc(0, node, 1.0, -target);
    }
    for (std::size_t k = 0; k < rowCells.size(); ++k) {
        const std::vector<std::uint32_t> &list = rowCells[k];
        std::size_t p = 0;
        for (std::size_t m = 0; m < list.size(); ++m) {
            const std::uint32_t c = list[m];
            const double width = design.cells[c].width;
            while (p < pieces[k].size() && pieces[k][p].x.end < xs[c] + width - eps) {
                ++p;
            }
            if (p == pieces[k].size()) {
                return false;
            }
            const Subrow &piece = pieces[k][p];
            const bool first = m == 0 || xs[list[m - 1]] < piece.x.start - eps;
            const bool last = m + 1 == list.size() || xs[list[m + 1]] >= piece.x.end - eps;
            const double lo = snapUp(piece.x.start, k);
            const double hi = snapDown(piece.x.end - width, k);
            ranges.emplace_back(c, lo, hi);
            if (first) {
                flow.addArc(0, nodeOf[c], solver::unlimited, -lo);
            } else {
                const std::uint32_t left = list[m - 1];
                neighbours.emplace_back(left, c);
                flow.addArc(nodeOf[left], nodeOf[c], solver::unlimited, -design.cells[left].width);
            }
            if (last) {
                flow.addArc(nodeOf[c], 0, solver::unlimited, hi);
            }
        }
    }
    if (!flow.solve(200 * cellOf.size() + 1000000)) {
        ktlog.warning(
            "RippleLG: the fixed-order flow did not finish; keeping the matched placement");
        return false;
    }
    const std::vector<double> &potential = flow.getPotentials();
    std::vector<double> next = xs;
    for (std::size_t node = 1; node < cellOf.size(); ++node) {
        const std::uint32_t c = cellOf[node];
        const std::size_t row = bottomOf[c];
        const double x = potential[0] - potential[node];
        next[c] = rowOrigin[row] + std::round((x - rowOrigin[row]) / rowPitch[row]) * rowPitch[row];
    }
    const bool legal =
        std::ranges::all_of(neighbours,
                            [&](const auto &pair) {
                                return next[pair.first] + design.cells[pair.first].width <=
                                       next[pair.second] + eps;
                            }) &&
        std::ranges::all_of(ranges, [&](const auto &range) {
            const auto &[c, lo, hi] = range;
            return next[c] >= lo - eps && next[c] <= hi + eps;
        });
    if (!legal) {
        ktlog.warning(
            "RippleLG: the fixed-order solution is not legal; keeping the matched placement");
        return false;
    }
    xs = std::move(next);
    return true;
}

double RippleLegalizer::getHpwl() const {
    return getNetHpwl(
        design.nets.size(),
        [this](std::size_t n) {
            return design.nets[n];
        },
        [this](const NetPin &pin) {
            return Point(xs[pin.cellId] + pin.offset.x, ys[pin.cellId] + pin.offset.y);
        });
}

void RippleLegalizer::recordStage(const std::string &name, double seconds, Stats &stats) const {
    StageResult result{.name = name,
                       .displacement = 0.0,
                       .maxDisplacement = 0.0,
                       .hpwl = getHpwl(),
                       .seconds = seconds};
    for (std::uint32_t c = 0; c < design.cells.size(); ++c) {
        if (design.cells[c].isMovable) {
            const double moved = std::abs(xs[c] - gx[c]) + std::abs(ys[c] - gy[c]);
            result.displacement += moved;
            result.maxDisplacement = std::max(result.maxDisplacement, moved);
        }
    }
    stats.stages.push_back(result);
}

void RippleLegalizer::writeFrame(const std::string &note, std::size_t step) const {
    if (!design.onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.numSteps = xs.size();
    info.hpwl = getHpwl();
    info.mandatory = true;
    design.onFrame({xs.begin(), xs.end()}, {ys.begin(), ys.end()}, info);
}

Stats RippleLegalizer::run(const RipplelgOptions &options) {
    ScopedTimer timer("ripplelg");
    opts = options;
    Stats stats;
    const std::vector<Row> &rows = design.rows;
    rowHeight = inf;
    for (const Row &row : rows) {
        if (row.height > 0.0 && !row.subrows.empty()) {
            rowHeight = std::min(rowHeight, row.height);
        }
    }
    const std::size_t n = design.cells.size();
    xs.resize(n);
    ys.resize(n);
    gx.resize(n);
    gy.resize(n);
    spanOf.assign(n, 1);
    bottomOf.assign(n, 0);
    small.assign(n, 0);
    placed.assign(n, 0);
    for (std::size_t c = 0; c < n; ++c) {
        xs[c] = gx[c] = design.cells[c].position.x;
        ys[c] = gy[c] = design.cells[c].position.y;
    }
    stats.hpwlBefore = getHpwl();
    if (rows.empty() || !std::isfinite(rowHeight)) {
        return stats;
    }
    rowOrigin.assign(rows.size(), 0.0);
    rowPitch.assign(rows.size(), 1.0);
    for (std::size_t k = 0; k < rows.size(); ++k) {
        rowOrigin[k] = rows[k].subrows.empty() ? 0.0 : rows[k].subrows.front().x.start;
        rowPitch[k] = rows[k].getPitch() > 0.0 ? rows[k].getPitch() : 1.0;
    }
    blocked = design.blockages;
    std::vector<std::uint32_t> tall;
    std::vector<std::uint32_t> cells;
    for (std::uint32_t c = 0; c < n; ++c) {
        const Cell &cell = design.cells[c];
        if (!cell.isMovable) {
            continue;
        }
        ++stats.movable;
        spanOf[c] = getSpan(cell.height);
        stats.multiRow += spanOf[c] > 1 ? 1 : 0;
        if (spanOf[c] > opts.maxCellRows) {
            tall.push_back(c);
        } else {
            small[c] = 1;
            cells.push_back(c);
            widest = std::max(widest, cell.width);
        }
    }
    stats.tall = tall.size();
    writeFrame("Input - global placement", 0);
    const auto clock = [] {
        return std::chrono::steady_clock::now();
    };
    auto start = clock();
    placeTallCells(tall);
    buildPieces();
    rowCells.assign(rows.size(), {});
    legalizeCells(cells, stats);
    recordStage("multi-row global legalization",
                std::chrono::duration<double>(clock() - start).count(), stats);
    writeFrame("After MGL", 1);
    if (opts.matching) {
        start = clock();
        stats.matched = matchDisplacement();
        recordStage("max displacement matching",
                    std::chrono::duration<double>(clock() - start).count(), stats);
        writeFrame("After matching", 2);
    }
    if (opts.fixedOrder) {
        start = clock();
        refineFixedOrder();
        recordStage("fixed row and order (min-cost flow)",
                    std::chrono::duration<double>(clock() - start).count(), stats);
    }
    writeFrame("Legal placement", 3);
    for (std::size_t c = 0; c < n; ++c) {
        if (design.cells[c].isMovable) {
            design.cells[c].position = Point(xs[c], ys[c]);
        }
    }
    return stats;
}

Solution runRipplelg(const ktDM &db, const RipplelgOptions &options, const ProgressHooks &hooks) {
    Design design = copyDesign(db);
    design.onFrame = hooks.onFrame;
    RippleLegalizer legalizer(design);
    report(legalizer.run(options));
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::ripplelg
