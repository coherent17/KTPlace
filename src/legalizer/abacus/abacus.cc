#include "legalizer/abacus/abacus.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_hpwl.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "legalizer/abacus/abacus_options.h"
#include "util/kt_log.h"
#include "util/kt_packedLists.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <numeric>
#include <oneapi/tbb/parallel_invoke.h>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::abacus {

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
    FrameHook onFrame;

    [[nodiscard]] std::vector<Point> getPositions() const {
        std::vector<Point> placed = positions;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            placed[cells.id[i]] = Point(cells.x[i], cells.y[i]);
        }
        return placed;
    }
};

Design copyDesign(const ktDM &db) {
    Design design;
    const Graph &graph = db.getGraph();
    std::vector<std::size_t> slotOf(graph.getNumCells(), noSlot);
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        design.positions.push_back(cell.position);
        if (cell.isFixed) {
            design.fixedBoxes.push_back(
                BBox::of(cell.position.x, cell.position.y, cell.width, cell.height));
        } else if (!cell.isTerminal) {
            slotOf[v] = design.cells.size();
            design.cells.id.push_back(v);
            design.cells.x.push_back(cell.position.x);
            design.cells.y.push_back(cell.position.y);
            design.cells.width.push_back(cell.width);
            design.cells.height.push_back(cell.height);
            design.cells.region.push_back(db.getRegionOf(v));
        }
    }
    design.rows = db.getFencedRows();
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

struct Span {
    double n = 0.0;
    double w = 0.0;
    double a = 0.0;

    [[nodiscard]] double getIdeal() const {
        return n > 0.0 ? -a / n : 0.0;
    }
    void append(const Span &right) {
        a += right.a + right.n * w;
        n += right.n;
        w += right.w;
    }
};

struct Cluster {
    Span span;
    double x = 0.0;
    std::vector<std::size_t> members;
};

struct Trial {
    bool isFeasible = false;
    std::size_t first = 0;
    double x = 0.0;
    Span span;
};

struct Segment {
    Interval x;
    int region = noRegion;
    std::vector<Cluster> clusters;
};

struct RowTrack {
    double y = 0.0;
    double height = 0.0;
    double siteWidth = 1.0;
    std::vector<Segment> subrows;
};

struct Choice {
    double cost = std::numeric_limits<double>::max();
    std::size_t row = 0;
    std::size_t segment = 0;
    Trial trial;

    [[nodiscard]] bool isFound() const {
        return cost < std::numeric_limits<double>::max();
    }
};

struct Pass {
    std::vector<double> xs;
    std::vector<double> ys;
    std::size_t placed = 0;
    double movement = 0.0;
};

struct Stats {
    std::size_t cellsPlaced = 0;
    std::size_t unplaced = 0;
    double totalSquaredDisplacement = 0.0;
    double maxDisplacement = 0.0;
    double hpwlBefore = 0.0;
    double hpwlAfter = 0.0;
    double seconds = 0.0;
    std::size_t overlappingPairs = 0;
    std::size_t offRow = 0;
    std::size_t offSite = 0;
    std::size_t overFixed = 0;
    std::size_t outOfRows = 0;
};

double getSquared(double value) {
    return value * value;
}

void report(const Stats &r) {
    ktReportTable t("Legalization (Abacus)");
    t.setHeaders({"metric", "value"});
    t.addRow({"cells placed", std::format("{}", r.cellsPlaced)});
    t.addRow({"cells unplaced", std::format("{}", r.unplaced)});
    t.addRow({"squared displacement", std::format("{:.6e}", r.totalSquaredDisplacement)});
    t.addRow({"max displacement", std::format("{:.1f}", r.maxDisplacement)});
    t.addRow({"HPWL before", std::format("{:.6e}", r.hpwlBefore)});
    t.addRow({"HPWL after", std::format("{:.6e}", r.hpwlAfter)});
    t.addRow(
        {"HPWL change", std::format("{:+.2f}%", 100.0 * (r.hpwlAfter - r.hpwlBefore) /
                                                    (r.hpwlBefore > 0.0 ? r.hpwlBefore : 1.0))});
    t.addRow({"seconds", std::format("{:.3f}", r.seconds)});
    t.addRow({"overlapping pairs", std::format("{}", r.overlappingPairs)});
    t.addRow({"cells off row", std::format("{}", r.offRow)});
    t.addRow({"cells off site", std::format("{}", r.offSite)});
    t.addRow({"cells over macro", std::format("{}", r.overFixed)});
    t.addRow({"cells out of rows", std::format("{}", r.outOfRows)});
    t.emit();

    if (r.overlappingPairs != 0 || r.offRow != 0 || r.overFixed != 0) {
        ktlog.warning("legalization is not legal; see the counts above");
    }
    if (r.outOfRows > 0) {
        ktlog.warning(
            "{} cell(s) could not be placed in any row and are still at their global placement "
            "positions (no room within 'abacus max_row_dist' rows, or taller than a row). "
            "The placement is not legal; see \"cells out of rows\" above.",
            r.outOfRows);
    }
}

}  // namespace

class AbacusLegalizer {
public:
    explicit AbacusLegalizer(Design &d) : design(d) {}

    Stats run(const AbacusOptions &params);

private:
    class RowPass;

    [[nodiscard]] std::vector<RowTrack> buildTracks(bool mirrored) const;
    [[nodiscard]] Pass getBetterPass() const;
    [[nodiscard]] double getHpwlOf(const std::vector<double> &x,
                                   const std::vector<double> &y) const;
    void writeFrame(const std::vector<double> &xs, const std::vector<double> &ys,
                    const std::string &note, std::size_t step) const;

    void measureDisplacement(Stats &res) const;
    void checkRows(const std::vector<RowTrack> &tracks, Stats &res) const;
    void checkOverlaps(Stats &res) const;
    void checkFixed(Stats &res) const;

    Design &design;
    AbacusOptions opts;
    const std::vector<double> targetX = design.cells.x;
    const std::vector<double> targetY = design.cells.y;
};

class AbacusLegalizer::RowPass {
public:
    RowPass(const AbacusLegalizer &owner, bool isMirrored);

    [[nodiscard]] Pass run(std::size_t frameInterval);

private:
    [[nodiscard]] Trial getTrial(const Segment &segment, double grid, std::size_t cell) const;
    [[nodiscard]] Choice findChoice(std::size_t cell) const;
    void tryRow(std::size_t cell, std::size_t row, Choice &best) const;
    void commit(std::size_t cell, const Choice &choice);
    void copyPositions(std::vector<double> &xs, std::vector<double> &ys) const;

    const AbacusLegalizer &legalizer;
    const Cells &cells;
    const std::vector<double> &targetY;
    bool mirrored;
    std::vector<RowTrack> rows;
    std::vector<double> targetX;
};

std::vector<RowTrack> AbacusLegalizer::buildTracks(bool mirrored) const {
    std::vector<RowTrack> tracks;
    for (const Row &row : design.rows) {
        RowTrack track{.y = row.coordinate,
                       .height = row.height,
                       .siteWidth = row.getPitch() > 0.0 ? row.getPitch() : 1.0,
                       .subrows = {}};
        const double narrowest = track.siteWidth * static_cast<double>(opts.minSubrowSites);
        for (const Subrow &open : getFreeSubrows(row, design.fixedBoxes, 1e-9)) {
            if (open.x.getLength() >= narrowest) {
                track.subrows.push_back(
                    {.x = mirrored ? Interval(-open.x.end, -open.x.start) : open.x,
                     .region = open.region,
                     .clusters = {}});
            }
        }
        if (mirrored) {
            std::ranges::reverse(track.subrows);
        }
        if (!row.subrows.empty()) {
            tracks.push_back(std::move(track));
        }
    }
    return tracks;
}

AbacusLegalizer::RowPass::RowPass(const AbacusLegalizer &owner, bool isMirrored)
    : legalizer(owner),
      cells(owner.design.cells),
      targetY(owner.targetY),
      mirrored(isMirrored),
      rows(owner.buildTracks(isMirrored)),
      targetX(owner.targetX) {
    if (mirrored) {
        for (std::size_t i = 0; i < targetX.size(); ++i) {
            targetX[i] = -(targetX[i] + cells.width[i]);
        }
    }
}

Trial AbacusLegalizer::RowPass::getTrial(const Segment &segment, double grid,
                                         std::size_t cell) const {
    const auto getPosition = [&](const Span &span) {
        double x = std::clamp(span.getIdeal(), segment.x.start,
                              std::max(segment.x.start, segment.x.end - span.w));
        x = std::round(x / grid) * grid;
        if (x + span.w > segment.x.end + 1e-9) {
            x -= grid;
        }
        if (x < segment.x.start - 1e-9) {
            x += grid;
        }
        return x;
    };

    const double target = targetX[cell];
    Span span{.n = 1.0, .w = cells.width[cell], .a = -target};
    std::size_t first = segment.clusters.size();
    double x = getPosition(span);
    while (first > 0 &&
           segment.clusters[first - 1].x + segment.clusters[first - 1].span.w > x + 1e-9) {
        --first;
        Span merged = segment.clusters[first].span;
        merged.append(span);
        span = merged;
        x = getPosition(span);
    }
    if (x < segment.x.start - 1e-9 || x + span.w > segment.x.end + 1e-9) {
        return {};
    }
    return {.isFeasible = true, .first = first, .x = x, .span = span};
}

void AbacusLegalizer::RowPass::tryRow(std::size_t cell, std::size_t row, Choice &best) const {
    const RowTrack &track = rows[row];
    const double width = cells.width[cell];
    const double target = targetX[cell];
    if (cells.height[cell] > track.height + 1e-9) {
        return;
    }
    const double rowCost = getSquared(track.y - targetY[cell]);
    for (std::size_t s = 0; s < track.subrows.size(); ++s) {
        const Segment &segment = track.subrows[s];
        if (segment.region != cells.region[cell] || width > segment.x.getLength() + 1e-9) {
            continue;
        }
        const double reachable =
            std::clamp(target, segment.x.start, std::max(segment.x.start, segment.x.end - width));
        if (getSquared(reachable - target) + rowCost >= best.cost) {
            continue;
        }
        const Trial trial = getTrial(segment, track.siteWidth, cell);
        if (!trial.isFeasible) {
            continue;
        }
        const double cost = getSquared(trial.x + trial.span.w - width - target) + rowCost;
        if (cost < best.cost) {
            best = {.cost = cost, .row = row, .segment = s, .trial = trial};
        }
    }
}

Choice AbacusLegalizer::RowPass::findChoice(std::size_t cell) const {
    const double y = targetY[cell];
    const auto above = static_cast<std::size_t>(
        std::ranges::lower_bound(rows, y, {}, &RowTrack::y) - rows.begin());
    const auto search = [&](std::size_t reach) {
        const std::size_t lowest = above > reach ? above - reach : 0;
        const std::size_t end = reach < rows.size() - above ? above + reach : rows.size();
        Choice best;
        visitNearestRows(
            end - lowest, above - lowest, TieBreak::Above,
            [&](std::size_t r) {
                return std::abs(rows[lowest + r].y - y);
            },
            [&](double dy) {
                return getSquared(dy) < best.cost;
            },
            [&](std::size_t r) {
                tryRow(cell, lowest + r, best);
            });
        return best;
    };
    const std::size_t limit = legalizer.opts.maxRowDistance;
    if (limit > 0) {
        if (const Choice nearby = search(limit); nearby.isFound()) {
            return nearby;
        }
    }
    return search(rows.size());
}

void AbacusLegalizer::RowPass::commit(std::size_t cell, const Choice &choice) {
    std::vector<Cluster> &clusters = rows[choice.row].subrows[choice.segment].clusters;
    const auto firstMerged = clusters.begin() + static_cast<std::ptrdiff_t>(choice.trial.first);
    Cluster merged{.span = choice.trial.span, .x = choice.trial.x, .members = {}};
    for (auto cluster = firstMerged; cluster != clusters.end(); ++cluster) {
        merged.members.insert(merged.members.end(), cluster->members.begin(),
                              cluster->members.end());
    }
    merged.members.push_back(cell);
    clusters.erase(firstMerged, clusters.end());
    clusters.push_back(std::move(merged));
}

void AbacusLegalizer::RowPass::copyPositions(std::vector<double> &xs,
                                             std::vector<double> &ys) const {
    for (const RowTrack &track : rows) {
        for (const Segment &segment : track.subrows) {
            for (const Cluster &cluster : segment.clusters) {
                double offset = 0.0;
                for (const std::size_t m : cluster.members) {
                    const double x = cluster.x + offset;
                    xs[m] = mirrored ? -(x + cells.width[m]) : x;
                    ys[m] = track.y;
                    offset += cells.width[m];
                }
            }
        }
    }
}

Pass AbacusLegalizer::RowPass::run(std::size_t frameInterval) {
    std::vector<std::size_t> order(cells.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::stable_sort(order, {}, [this](std::size_t i) {
        return targetX[i];
    });

    Pass pass{.xs = legalizer.targetX, .ys = targetY};
    for (const std::size_t i : order) {
        const Choice best = findChoice(i);
        if (!best.isFound()) {
            continue;
        }
        commit(i, best);
        ++pass.placed;
        if (frameInterval > 0 && pass.placed % frameInterval == 0) {
            std::vector<double> xs = legalizer.targetX;
            std::vector<double> ys = targetY;
            copyPositions(xs, ys);
            legalizer.writeFrame(xs, ys, "Placing cells into rows", pass.placed);
        }
    }

    copyPositions(pass.xs, pass.ys);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        pass.movement += std::sqrt(getSquared(pass.xs[i] - legalizer.targetX[i]) +
                                   getSquared(pass.ys[i] - targetY[i]));
    }
    return pass;
}

double AbacusLegalizer::getHpwlOf(const std::vector<double> &x,
                                  const std::vector<double> &y) const {
    return getNetHpwl(
        design.nets.size(),
        [this](std::size_t n) {
            return design.nets[n];
        },
        [&](const NetPin &pin) {
            return pin.slot == noSlot
                       ? pin.fixedPosition
                       : Point(x[pin.slot] + pin.offset.x, y[pin.slot] + pin.offset.y);
        });
}

void AbacusLegalizer::writeFrame(const std::vector<double> &xs, const std::vector<double> &ys,
                                 const std::string &note, std::size_t step) const {
    if (!design.onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.numSteps = design.cells.size();
    info.hpwl = getHpwlOf(xs, ys);
    info.hpwlInitial = getHpwlOf(targetX, targetY);
    info.mandatory = true;
    std::vector<float> frameX;
    std::vector<float> frameY;
    for (const Point &position : design.positions) {
        frameX.push_back(static_cast<float>(position.x));
        frameY.push_back(static_cast<float>(position.y));
    }
    for (std::size_t i = 0; i < design.cells.size(); ++i) {
        frameX[design.cells.id[i]] = static_cast<float>(xs[i]);
        frameY[design.cells.id[i]] = static_cast<float>(ys[i]);
    }
    design.onFrame(frameX, frameY, info);
}

void AbacusLegalizer::measureDisplacement(Stats &res) const {
    const Cells &cells = design.cells;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const double squared =
            getSquared(cells.x[i] - targetX[i]) + getSquared(cells.y[i] - targetY[i]);
        res.totalSquaredDisplacement += squared;
        res.maxDisplacement = std::max(res.maxDisplacement, std::sqrt(squared));
    }
}

void AbacusLegalizer::checkRows(const std::vector<RowTrack> &tracks, Stats &res) const {
    constexpr double tolerance = 1e-6;
    const Cells &cells = design.cells;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const Interval x(cells.x[i], cells.x[i] + cells.width[i]);
        const auto track =
            std::ranges::lower_bound(tracks, cells.y[i] - tolerance, {}, &RowTrack::y);
        if (track == tracks.end() || std::abs(track->y - cells.y[i]) > tolerance) {
            ++res.offRow;
            ++res.outOfRows;
            continue;
        }
        const double site = x.start / track->siteWidth;
        const double offSite = std::abs(site - std::round(site)) * track->siteWidth;
        res.offSite += offSite > tolerance * std::max(1.0, std::abs(x.start)) ? 1 : 0;
        const bool inside = std::ranges::any_of(track->subrows, [&](const Segment &segment) {
            return x.start >= segment.x.start - tolerance && x.end <= segment.x.end + tolerance;
        });
        res.outOfRows += inside ? 0 : 1;
    }
}

void AbacusLegalizer::checkOverlaps(Stats &res) const {
    constexpr double tolerance = 1e-6;
    const Cells &cells = design.cells;
    std::vector<std::size_t> order(cells.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::stable_sort(order, {}, [&](std::size_t i) {
        return std::pair(cells.y[i], cells.x[i]);
    });
    for (std::size_t k = 1; k < order.size(); ++k) {
        const std::size_t left = order[k - 1];
        const std::size_t right = order[k];
        res.overlappingPairs +=
            cells.y[left] == cells.y[right] &&
                    cells.x[left] + cells.width[left] > cells.x[right] + tolerance
                ? 1
                : 0;
    }
}

void AbacusLegalizer::checkFixed(Stats &res) const {
    constexpr double tolerance = 1e-6;
    const Cells &cells = design.cells;
    std::vector<std::size_t> byRow(cells.size());
    std::iota(byRow.begin(), byRow.end(), std::size_t{0});
    std::ranges::stable_sort(byRow, {}, [&](std::size_t i) {
        return cells.y[i];
    });
    std::vector<Interval> blocked;
    double blockedY = std::numeric_limits<double>::quiet_NaN();
    double blockedHeight = 0.0;
    for (const std::size_t i : byRow) {
        if (cells.y[i] != blockedY || cells.height[i] != blockedHeight) {
            blockedY = cells.y[i];
            blockedHeight = cells.height[i];
            blocked = getBlockedX(Interval(blockedY, blockedY + blockedHeight), design.fixedBoxes,
                                  tolerance);
        }
        const double left = cells.x[i] + tolerance;
        const double right = cells.x[i] + cells.width[i] - tolerance;
        res.overFixed += std::ranges::any_of(blocked,
                                             [&](const Interval &x) {
                                                 return x.start < right && x.end > left;
                                             })
                             ? 1
                             : 0;
    }
}

Pass AbacusLegalizer::getBetterPass() const {
    Pass forward;
    Pass backward;
    tbb::parallel_invoke(
        [&] {
            forward = RowPass(*this, false).run(0);
        },
        [&] {
            backward = RowPass(*this, true).run(0);
        });
    const bool useBackward =
        backward.placed > forward.placed ||
        (backward.placed == forward.placed && backward.movement < forward.movement);
    ktlog.trace("  abacus: movement {:.6e} increasing x, {:.6e} decreasing x; using {}",
                forward.movement, backward.movement, useBackward ? "decreasing" : "increasing");
    if (design.onFrame && opts.frames > 0) {
        const std::size_t interval = (design.cells.size() + opts.frames - 1) / opts.frames;
        (void)RowPass(*this, useBackward).run(interval);
    }
    return useBackward ? backward : forward;
}

Stats AbacusLegalizer::run(const AbacusOptions &params) {
    const ScopedTimer timer("abacus");
    opts = params;
    Cells &cells = design.cells;
    Stats res;
    if (cells.size() == 0) {
        return res;
    }
    res.hpwlBefore = getHpwlOf(targetX, targetY);
    const std::vector<RowTrack> tracks = buildTracks(false);
    if (tracks.empty()) {
        res.unplaced = cells.size();
        res.hpwlAfter = res.hpwlBefore;
        return res;
    }

    writeFrame(targetX, targetY, "Input - global placement", 0);
    Pass best = getBetterPass();
    cells.x = std::move(best.xs);
    cells.y = std::move(best.ys);
    writeFrame(cells.x, cells.y, "Legal placement", best.placed);

    res.cellsPlaced = best.placed;
    res.unplaced = cells.size() - best.placed;
    res.hpwlAfter = getHpwlOf(cells.x, cells.y);
    measureDisplacement(res);
    checkRows(tracks, res);
    checkOverlaps(res);
    checkFixed(res);
    res.seconds = timer.getElapsedSeconds();
    return res;
}

Solution runAbacus(const ktDM &db, const AbacusOptions &options, const ProgressHooks &hooks) {
    Design design = copyDesign(db);
    design.onFrame = hooks.onFrame;
    AbacusLegalizer legalizer(design);
    report(legalizer.run(options));
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::abacus
