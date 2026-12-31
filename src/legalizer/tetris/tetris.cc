#include "legalizer/tetris/tetris.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "legalizer/tetris/tetris_options.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

namespace ktplace::tetris {

namespace {

constexpr double eps = 1e-9;
constexpr std::size_t noRow = std::numeric_limits<std::size_t>::max();

struct Segment {
    Interval x;
    int region = noRegion;
    std::vector<Interval> gaps;
};

struct RowTrack {
    double y = 0.0;
    double height = 0.0;
    double sitePitch = 1.0;
    std::vector<Segment> segments;
};

struct Candidate {
    double cost = std::numeric_limits<double>::infinity();
    std::size_t row = noRow;
    std::size_t segment = 0;
    std::size_t gap = 0;
    double x = 0.0;
};

struct Stats {
    std::size_t cells = 0;
    std::size_t unplaced = 0;
    std::size_t nearestFallback = 0;
    double totalDisplacement = 0.0;
    double maxDisplacement = 0.0;
    double hpwlBefore = 0.0;
    double hpwlAfter = 0.0;
    double seconds = 0.0;
};

double snapUp(double x, double pitch) {
    return std::ceil(x / pitch - eps) * pitch;
}

void report(const Stats &s) {
    ReportTable t("Legalization (Tetris)");
    t.setHeaders({"metric", "value"});
    t.addRow({"cells placed", std::format("{}", s.cells - s.unplaced)});
    t.addRow({"cells unplaced", std::format("{}", s.unplaced)});
    t.addRow({"placed at the nearest free site", std::format("{}", s.nearestFallback)});
    t.addRow({"total displacement", std::format("{:.6e}", s.totalDisplacement)});
    t.addRow({"max displacement", std::format("{:.1f}", s.maxDisplacement)});
    t.addRow({"HPWL before", std::format("{:.6e}", s.hpwlBefore)});
    t.addRow({"HPWL after", std::format("{:.6e}", s.hpwlAfter)});
    t.addRow(
        {"HPWL change", std::format("{:+.2f}%", 100.0 * (s.hpwlAfter - s.hpwlBefore) /
                                                    (s.hpwlBefore > 0.0 ? s.hpwlBefore : 1.0))});
    t.addRow({"seconds", std::format("{:.3f}", s.seconds)});
    t.emit();

    if (s.unplaced > 0) {
        ktlog.warning(
            "{} cell(s) fit in no row and are still at their global placement positions; the "
            "placement is not legal",
            s.unplaced);
    }
}

}  // namespace

class TetrisLegalizer {
public:
    TetrisLegalizer(const ktDM &database, FrameHook frameHook)
        : db(database), onFrame(std::move(frameHook)) {}

    Stats run(const TetrisOptions &options);

    [[nodiscard]] const Solution &getSolution() const {
        return placed;
    }

private:
    [[nodiscard]] std::vector<RowTrack> buildRows() const;
    [[nodiscard]] std::vector<std::size_t> getOrder(double widthFactor) const;
    [[nodiscard]] std::size_t getHomeRow(double y) const;
    [[nodiscard]] Candidate findSite(std::size_t cell, double boundary, double yWeight,
                                     bool nearest) const;
    void tryRow(std::size_t row, std::size_t cell, double boundary, double yWeight, bool nearest,
                Candidate &best) const;
    void tryNearest(std::size_t row, std::size_t cell, double rowCost, Candidate &best) const;
    void occupy(const Candidate &site, double width);
    void writeFrame(const std::string &note, std::size_t step) const;

    const ktDM &db;
    FrameHook onFrame;
    const Graph &graph = db.getGraph();
    const std::vector<std::size_t> cells = db.getMovableCells();
    const Solution target = db.getSolution();
    Solution placed = target;
    std::vector<RowTrack> rows;
};

std::vector<RowTrack> TetrisLegalizer::buildRows() const {
    std::vector<RowTrack> out;
    const std::vector<BBox> fixedBoxes = db.getFixedCellBoxes();
    for (const Row &info : db.getFencedRows()) {
        RowTrack track;
        track.y = info.coordinate;
        track.height = info.height;
        track.sitePitch = info.sitePitch > 0.0 ? info.sitePitch : 1.0;
        for (const Subrow &open : getFreeSubrows(info, fixedBoxes, eps)) {
            track.segments.push_back({.x = open.x, .region = open.region, .gaps = {open.x}});
        }
        if (!track.segments.empty()) {
            out.push_back(std::move(track));
        }
    }
    std::ranges::stable_sort(out, {}, &RowTrack::y);
    return out;
}

std::vector<std::size_t> TetrisLegalizer::getOrder(double widthFactor) const {
    std::vector<std::size_t> order = cells;
    std::ranges::stable_sort(order, {}, [&](std::size_t c) {
        return target.x[c] - widthFactor * graph.getCell(c).width;
    });
    return order;
}

std::size_t TetrisLegalizer::getHomeRow(double y) const {
    const auto above = std::ranges::lower_bound(rows, y, {}, &RowTrack::y);
    const auto k = static_cast<std::size_t>(above - rows.begin());
    if (k == rows.size()) {
        return k - 1;
    }
    if (k > 0 && y - rows[k - 1].y <= rows[k].y - y) {
        return k - 1;
    }
    return k;
}

void TetrisLegalizer::tryRow(std::size_t row, std::size_t cell, double boundary, double yWeight,
                             bool nearest, Candidate &best) const {
    const RowTrack &track = rows[row];
    if (graph.getCell(cell).height > track.height + eps) {
        return;
    }
    const double dy = track.y - target.y[cell];
    const double rowCost = yWeight * dy * dy;
    if (rowCost >= best.cost) {
        return;
    }
    if (nearest) {
        tryNearest(row, cell, rowCost, best);
        return;
    }
    const int region = db.getRegionOf(cell);
    for (std::size_t s = 0; s < track.segments.size(); ++s) {
        const Segment &segment = track.segments[s];
        if (segment.region != region) {
            continue;
        }
        auto gap = std::ranges::upper_bound(segment.gaps, boundary, {}, &Interval::end);
        for (; gap != segment.gaps.end(); ++gap) {
            const double x = snapUp(std::max(gap->start, boundary), track.sitePitch);
            if (x + graph.getCell(cell).width > gap->end + eps) {
                continue;
            }
            const double dx = x - target.x[cell];
            const double cost = dx * dx + rowCost;
            if (cost < best.cost) {
                best = Candidate{.cost = cost,
                                 .row = row,
                                 .segment = s,
                                 .gap = static_cast<std::size_t>(gap - segment.gaps.begin()),
                                 .x = x};
            }
            return;
        }
    }
}

void TetrisLegalizer::tryNearest(std::size_t row, std::size_t cell, double rowCost,
                                 Candidate &best) const {
    const RowTrack &track = rows[row];
    const double pitch = track.sitePitch;
    const int region = db.getRegionOf(cell);
    for (std::size_t s = 0; s < track.segments.size(); ++s) {
        const Segment &segment = track.segments[s];
        if (segment.region != region) {
            continue;
        }
        for (std::size_t g = 0; g < segment.gaps.size(); ++g) {
            const Interval &gap = segment.gaps[g];
            const double lo = snapUp(gap.start, pitch);
            const double hi =
                std::floor((gap.end - graph.getCell(cell).width) / pitch + eps) * pitch;
            if (hi < lo - eps) {
                continue;
            }
            const double x = std::clamp(std::round(target.x[cell] / pitch) * pitch, lo, hi);
            const double dx = x - target.x[cell];
            const double cost = dx * dx + rowCost;
            if (cost < best.cost) {
                best = Candidate{.cost = cost, .row = row, .segment = s, .gap = g, .x = x};
            }
        }
    }
}

Candidate TetrisLegalizer::findSite(std::size_t cell, double boundary, double yWeight,
                                    bool nearest) const {
    Candidate best;
    const double y = target.y[cell];
    const std::size_t home = getHomeRow(y);
    tryRow(home, cell, boundary, yWeight, nearest, best);
    for (std::size_t step = 1; step < rows.size(); ++step) {
        const bool up = home + step < rows.size();
        const bool down = step <= home;
        if (!up && !down) {
            break;
        }
        const double dyUp = up ? rows[home + step].y - y : std::numeric_limits<double>::max();
        const double dyDown = down ? y - rows[home - step].y : std::numeric_limits<double>::max();
        const double closest = std::min(std::abs(dyUp), std::abs(dyDown));
        if (yWeight * closest * closest >= best.cost) {
            break;
        }
        if (up) {
            tryRow(home + step, cell, boundary, yWeight, nearest, best);
        }
        if (down) {
            tryRow(home - step, cell, boundary, yWeight, nearest, best);
        }
    }
    return best;
}

void TetrisLegalizer::occupy(const Candidate &site, double width) {
    std::vector<Interval> &gaps = rows[site.row].segments[site.segment].gaps;
    const Interval gap = gaps[site.gap];
    std::vector<Interval> rest;
    if (site.x - gap.start > eps) {
        rest.emplace_back(gap.start, site.x);
    }
    if (gap.end - (site.x + width) > eps) {
        rest.emplace_back(site.x + width, gap.end);
    }
    const auto at = gaps.erase(gaps.begin() + static_cast<std::ptrdiff_t>(site.gap));
    gaps.insert(at, rest.begin(), rest.end());
}

void TetrisLegalizer::writeFrame(const std::string &note, std::size_t step) const {
    if (!onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.numSteps = cells.size();
    info.hpwl = db.getHpwl(placed);
    info.hpwlInitial = db.getHpwl(target);
    info.mandatory = true;
    onFrame(placed, info);
}

Stats TetrisLegalizer::run(const TetrisOptions &options) {
    ScopedTimer timer("tetris");
    Stats stats;
    stats.cells = cells.size();
    stats.hpwlBefore = db.getHpwl(target);
    rows = buildRows();
    writeFrame("Input - global placement", 0);

    double widest = 0.0;
    for (const std::size_t c : cells) {
        widest = std::max(widest, graph.getCell(c).width);
    }
    const std::size_t frameInterval =
        options.frames > 0 ? (cells.size() + options.frames - 1) / options.frames : 0;
    std::size_t visited = 0;
    for (const std::size_t c : getOrder(options.widthFactor)) {
        ++visited;
        Candidate site;
        if (!rows.empty()) {
            site = findSite(c, target.x[c] - options.leftFactor * widest, options.yWeight, false);
            if (site.row == noRow) {
                site = findSite(c, 0.0, options.yWeight, true);
                stats.nearestFallback += site.row != noRow ? 1 : 0;
            }
        }
        if (site.row == noRow) {
            ++stats.unplaced;
        } else {
            occupy(site, graph.getCell(c).width);
            placed.x[c] = site.x;
            placed.y[c] = rows[site.row].y;
        }
        if (frameInterval > 0 && visited % frameInterval == 0) {
            writeFrame("Placing cells into rows", visited);
        }
    }

    for (const std::size_t c : cells) {
        const double dx = placed.x[c] - target.x[c];
        const double dy = placed.y[c] - target.y[c];
        const double moved = std::sqrt(dx * dx + dy * dy);
        stats.totalDisplacement += moved;
        stats.maxDisplacement = std::max(stats.maxDisplacement, moved);
    }
    stats.hpwlAfter = db.getHpwl(placed);
    writeFrame("Legal placement", cells.size() - stats.unplaced);
    stats.seconds = timer.getElapsedSeconds();
    return stats;
}

Solution runTetris(const ktDM &db, const TetrisOptions &options, const ProgressHooks &hooks) {
    TetrisLegalizer legalizer(db, hooks.onFrame);
    report(legalizer.run(options));
    return legalizer.getSolution();
}

}  // namespace ktplace::tetris
