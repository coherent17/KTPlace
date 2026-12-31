#include "legalizer/abacus/abacus.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "legalizer/abacus/abacus_options.h"
#include "util/kt_log.h"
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
    Solution solution;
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
    ReportTable t("Legalization (Abacus)");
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
    AbacusLegalizer(const ktDM &database, FrameHook frameHook)
        : db(database), onFrame(std::move(frameHook)) {}

    Stats run(const AbacusOptions &params);

    [[nodiscard]] const Solution &getSolution() const {
        return placed;
    }

private:
    class RowPass;

    [[nodiscard]] std::vector<RowTrack> buildTracks(bool mirrored) const;
    [[nodiscard]] Pass getBetterPass() const;
    void writeFrame(const Solution &solution, const std::string &note, std::size_t step) const;

    void measureDisplacement(Stats &res) const;
    void checkRows(const std::vector<RowTrack> &tracks, Stats &res) const;
    void checkOverlaps(Stats &res) const;
    void checkFixed(Stats &res) const;

    const ktDM &db;
    FrameHook onFrame;
    AbacusOptions opts;
    const Graph &graph = db.getGraph();
    const std::vector<std::size_t> cells = db.getMovableCells();
    const std::vector<BBox> fixedBoxes = db.getFixedCellBoxes();
    const Solution target = db.getSolution();
    Solution placed = target;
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
    [[nodiscard]] Solution getSolution() const;

    const AbacusLegalizer &legalizer;
    const Graph &graph = legalizer.graph;
    const std::vector<double> &targetY = legalizer.target.y;
    bool mirrored;
    std::vector<RowTrack> rows;
    std::vector<double> targetX = legalizer.target.x;
};

std::vector<RowTrack> AbacusLegalizer::buildTracks(bool mirrored) const {
    std::vector<RowTrack> tracks;
    for (const Row &row : db.getFencedRows()) {
        RowTrack track{.y = row.coordinate,
                       .height = row.height,
                       .siteWidth = row.getPitch() > 0.0 ? row.getPitch() : 1.0,
                       .subrows = {}};
        const double narrowest = track.siteWidth * static_cast<double>(opts.minSubrowSites);
        for (const Subrow &open : getFreeSubrows(row, fixedBoxes, 1e-9)) {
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
    : legalizer(owner), mirrored(isMirrored), rows(owner.buildTracks(isMirrored)) {
    if (mirrored) {
        for (const std::size_t c : legalizer.cells) {
            targetX[c] = -(targetX[c] + graph.getCell(c).width);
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
    Span span{.n = 1.0, .w = graph.getCell(cell).width, .a = -target};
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
    const double width = graph.getCell(cell).width;
    const int region = legalizer.db.getRegionOf(cell);
    const double target = targetX[cell];
    if (graph.getCell(cell).height > track.height + 1e-9) {
        return;
    }
    const double rowCost = getSquared(track.y - targetY[cell]);
    for (std::size_t s = 0; s < track.subrows.size(); ++s) {
        const Segment &segment = track.subrows[s];
        if (segment.region != region || width > segment.x.getLength() + 1e-9) {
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

Solution AbacusLegalizer::RowPass::getSolution() const {
    Solution solution = legalizer.target;
    for (const RowTrack &track : rows) {
        for (const Segment &segment : track.subrows) {
            for (const Cluster &cluster : segment.clusters) {
                double offset = 0.0;
                for (const std::size_t c : cluster.members) {
                    const double x = cluster.x + offset;
                    const double width = graph.getCell(c).width;
                    solution.x[c] = mirrored ? -(x + width) : x;
                    solution.y[c] = track.y;
                    offset += width;
                }
            }
        }
    }
    return solution;
}

Pass AbacusLegalizer::RowPass::run(std::size_t frameInterval) {
    std::vector<std::size_t> order = legalizer.cells;
    std::ranges::stable_sort(order, {}, [this](std::size_t c) {
        return targetX[c];
    });

    Pass pass;
    for (const std::size_t c : order) {
        const Choice best = findChoice(c);
        if (!best.isFound()) {
            continue;
        }
        commit(c, best);
        ++pass.placed;
        if (frameInterval > 0 && pass.placed % frameInterval == 0) {
            legalizer.writeFrame(getSolution(), "Placing cells into rows", pass.placed);
        }
    }

    pass.solution = getSolution();
    for (const std::size_t c : legalizer.cells) {
        pass.movement += std::sqrt(getSquared(pass.solution.x[c] - legalizer.target.x[c]) +
                                   getSquared(pass.solution.y[c] - targetY[c]));
    }
    return pass;
}

void AbacusLegalizer::writeFrame(const Solution &solution, const std::string &note,
                                 std::size_t step) const {
    if (!onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.numSteps = cells.size();
    info.hpwl = db.getHpwl(solution);
    info.hpwlInitial = db.getHpwl(target);
    info.mandatory = true;
    onFrame(solution, info);
}

void AbacusLegalizer::measureDisplacement(Stats &res) const {
    for (const std::size_t c : cells) {
        const double squared =
            getSquared(placed.x[c] - target.x[c]) + getSquared(placed.y[c] - target.y[c]);
        res.totalSquaredDisplacement += squared;
        res.maxDisplacement = std::max(res.maxDisplacement, std::sqrt(squared));
    }
}

void AbacusLegalizer::checkRows(const std::vector<RowTrack> &tracks, Stats &res) const {
    constexpr double tolerance = 1e-6;
    for (const std::size_t c : cells) {
        const Interval x(placed.x[c], placed.x[c] + graph.getCell(c).width);
        const auto track =
            std::ranges::lower_bound(tracks, placed.y[c] - tolerance, {}, &RowTrack::y);
        if (track == tracks.end() || std::abs(track->y - placed.y[c]) > tolerance) {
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
    std::vector<std::size_t> order = cells;
    std::ranges::stable_sort(order, {}, [&](std::size_t c) {
        return std::pair(placed.y[c], placed.x[c]);
    });
    for (std::size_t k = 1; k < order.size(); ++k) {
        const std::size_t left = order[k - 1];
        const std::size_t right = order[k];
        res.overlappingPairs +=
            placed.y[left] == placed.y[right] &&
                    placed.x[left] + graph.getCell(left).width > placed.x[right] + tolerance
                ? 1
                : 0;
    }
}

void AbacusLegalizer::checkFixed(Stats &res) const {
    constexpr double tolerance = 1e-6;
    std::vector<std::size_t> byRow = cells;
    std::ranges::stable_sort(byRow, {}, [&](std::size_t c) {
        return placed.y[c];
    });
    std::vector<Interval> blocked;
    double blockedY = std::numeric_limits<double>::quiet_NaN();
    double blockedHeight = 0.0;
    for (const std::size_t c : byRow) {
        if (placed.y[c] != blockedY || graph.getCell(c).height != blockedHeight) {
            blockedY = placed.y[c];
            blockedHeight = graph.getCell(c).height;
            blocked =
                getBlockedX(Interval(blockedY, blockedY + blockedHeight), fixedBoxes, tolerance);
        }
        const double left = placed.x[c] + tolerance;
        const double right = placed.x[c] + graph.getCell(c).width - tolerance;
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
    if (onFrame && opts.frames > 0) {
        const std::size_t interval = (cells.size() + opts.frames - 1) / opts.frames;
        (void)RowPass(*this, useBackward).run(interval);
    }
    return useBackward ? backward : forward;
}

Stats AbacusLegalizer::run(const AbacusOptions &params) {
    const ScopedTimer timer("abacus");
    opts = params;
    Stats res;
    if (cells.empty()) {
        return res;
    }
    res.hpwlBefore = db.getHpwl(target);
    const std::vector<RowTrack> tracks = buildTracks(false);
    if (tracks.empty()) {
        res.unplaced = cells.size();
        res.hpwlAfter = res.hpwlBefore;
        return res;
    }

    writeFrame(target, "Input - global placement", 0);
    Pass best = getBetterPass();
    placed = std::move(best.solution);
    writeFrame(placed, "Legal placement", best.placed);

    res.cellsPlaced = best.placed;
    res.unplaced = cells.size() - best.placed;
    res.hpwlAfter = db.getHpwl(placed);
    measureDisplacement(res);
    checkRows(tracks, res);
    checkOverlaps(res);
    checkFixed(res);
    res.seconds = timer.getElapsedSeconds();
    return res;
}

Solution runAbacus(const ktDM &db, const AbacusOptions &options, const ProgressHooks &hooks) {
    AbacusLegalizer legalizer(db, hooks.onFrame);
    report(legalizer.run(options));
    return legalizer.getSolution();
}

}  // namespace ktplace::abacus
