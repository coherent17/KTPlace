#include "globalPlacer/simpl/simpl.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/simpl/simpl_grid.h"
#include "globalPlacer/simpl/simpl_linearSystem.h"
#include "globalPlacer/simpl/simpl_lookAheadLegalizer.h"
#include "globalPlacer/simpl/simpl_options.h"
#include "solver/kt_conjugateGradient.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::simpl {

namespace {

struct Bounds {
    Solution lower;
    Solution upper;
};

class Convergence {
public:
    explicit Convergence(const SimplOptions &options) : opts(options) {}

    [[nodiscard]] bool isReachedAfter(std::size_t iterations, double gap, double upperHpwl) {
        if (iterations == opts.gapReferenceIter) {
            gapReference = gap;
        }
        stalledFor = upperHpwl < bestUpper ? 0 : stalledFor + 1;
        bestUpper = std::min(bestUpper, upperHpwl);
        const double relativeGap =
            gapReference > 0.0 ? gap / gapReference : std::numeric_limits<double>::max();
        return iterations > opts.gapReferenceIter &&
               (relativeGap < opts.gapTightFrac ||
                (relativeGap <= opts.gapRelaxedFrac && stalledFor >= opts.stallIters));
    }

private:
    const SimplOptions &opts;
    double gapReference = 0.0;
    double bestUpper = std::numeric_limits<double>::max();
    std::size_t stalledFor = 0;
};

}  // namespace

class SimplPlacer {
public:
    SimplPlacer(const ktDM &database, const SimplOptions &options, const ProgressHooks &callbacks);

    [[nodiscard]] Solution run();
    [[nodiscard]] Solution resume();

private:
    void measureAverageCell();
    void buildLegalizers();

    [[nodiscard]] Solution getInitialPlacement();
    void seedUniform(Solution &placement) const;

    [[nodiscard]] Bounds place(Solution lower, std::size_t firstIteration,
                               std::size_t endIteration);
    void solve(Solution &placement, const std::string &phase, std::size_t round,
               std::size_t frameEvery);
    void lookAheadLegalize(Solution &placement) const;
    void enforceFences(Solution &placement) const;

    [[nodiscard]] LinearSystems getLinearSystems(double springFloor) {
        return {.netlist = netlist,
                .sysX = sysX,
                .sysY = sysY,
                .floorX = springFloor * averageWidth,
                .floorY = springFloor * averageHeight};
    }
    [[nodiscard]] double getOverflow(const Solution &placement) const;
    void report(const Solution &lower, const Solution &upper) const;
    void writeFrame(const std::string &series, const Solution &placement, const std::string &note,
                    std::size_t step) const;

    const ktDM &db;
    const SimplOptions &opts;
    const ProgressHooks &hooks;
    const Graph &graph = db.getGraph();
    const ConstraintMgr &fences = db.getConstraints();
    const bool hasFences = opts.fences && fences.getNumRegions() > 0;
    const BBox die = db.getPlacementDieBox();
    const Netlist netlist{graph, db.getMovableCells()};
    const std::vector<std::size_t> &movable = netlist.movable;

    double averageWidth = 1.0;
    double averageHeight = 1.0;
    std::vector<LookAheadLegalizer> legalizers;
    SparseSystem sysX;
    SparseSystem sysY;
    std::vector<double> starX;
    std::vector<double> starY;
};

SimplPlacer::SimplPlacer(const ktDM &database, const SimplOptions &options,
                         const ProgressHooks &callbacks)
    : db(database), opts(options), hooks(callbacks) {
    const ScopedTimer timer("simpl-setup");
    measureAverageCell();
    buildLegalizers();
}

Solution SimplPlacer::run() {
    return movable.empty() ? db.getSolution()
                           : place(getInitialPlacement(), 0, opts.maxIters).upper;
}

Solution SimplPlacer::resume() {
    if (movable.empty()) {
        return db.getSolution();
    }
    const std::size_t numIters = std::min(opts.resumedIters, opts.maxIters);
    Solution lower =
        place(db.getSolution(), opts.resumedIteration, opts.resumedIteration + numIters).lower;
    enforceFences(lower);
    return lower;
}

void SimplPlacer::measureAverageCell() {
    double widthSum = 0.0;
    double heightSum = 0.0;
    for (const std::size_t c : movable) {
        widthSum += graph.getCell(c).width;
        heightSum += graph.getCell(c).height;
    }
    averageWidth = widthSum / static_cast<double>(movable.size());
    averageHeight = heightSum / static_cast<double>(movable.size());
}

void SimplPlacer::buildLegalizers() {
    const std::vector<BBox> obstacles = db.getFixedCellAndIoPinBoxes();
    std::vector<Row> openRows = db.getFencedRows();
    for (Row &row : openRows) {
        row.subrows = getFreeSubrows(row, obstacles, 0.0);
    }
    const int numRegions = hasFences ? static_cast<int>(fences.getNumRegions()) : 0;
    for (int region = noRegion; region < numRegions; ++region) {
        std::vector<std::size_t> cells;
        std::ranges::copy_if(movable, std::back_inserter(cells), [&](std::size_t c) {
            return !hasFences || db.getRegionOf(c) == region;
        });
        if (cells.empty()) {
            continue;
        }
        std::vector<FreeSpace::Row> freeRows;
        for (const Row &row : openRows) {
            FreeSpace::Row &open = freeRows.emplace_back(
                Interval(row.coordinate, row.coordinate + row.height), std::vector<Interval>{});
            for (const Subrow &subrow : row.subrows) {
                if (!hasFences || subrow.region == region) {
                    open.spans.push_back(subrow.x);
                }
            }
        }
        const BBox area = region == noRegion ? die : fences.getRegion(region)->bounds;
        legalizers.emplace_back(db, cells, std::move(freeRows), area, opts);
    }
}

Solution SimplPlacer::getInitialPlacement() {
    Solution lower = db.getSolution();
    seedUniform(lower);
    writeFrame("LSS_init_seed", lower, "Initial placement - random seed", 0);

    std::size_t rounds = 0;
    double bestHpwl = std::numeric_limits<double>::max();
    const auto improve = [&](auto buildSystems) {
        for (std::size_t round = 0; round < opts.initMaxIters; ++round) {
            const ScopedTimer timer("simpl-init");
            Solution next = lower;
            buildSystems(next);
            solve(next, "initial", rounds, rounds == 0 ? opts.initCgEvery : 0);
            const double hpwl = db.getHpwl(next);
            ktlog.trace("initial round {}: hpwl {:.6e}", rounds, hpwl);
            if (hpwl >= bestHpwl) {
                return;
            }
            bestHpwl = hpwl;
            lower = std::move(next);
            ++rounds;
            writeFrame("LSS_init", lower, std::format("Initial placement - round {}", rounds),
                       rounds);
        }
    };

    LinearSystems systems = getLinearSystems(opts.initialSpringFloor);
    if (opts.initialNetModel != "b2b") {
        const std::size_t numStars = systems.buildStar(lower) - movable.size();
        starX.assign(numStars, die.getCenter().x);
        starY.assign(numStars, die.getCenter().y);
        improve([](const Solution &) {});
        starX.clear();
        starY.clear();
    }
    if (opts.initialNetModel != "star") {
        improve([&systems](const Solution &placement) {
            systems.buildB2B(placement, 0.0, placement);
        });
    }
    return lower;
}

void SimplPlacer::seedUniform(Solution &placement) const {
    std::mt19937_64 rng(opts.seed);
    const auto unit = [&rng] {
        return static_cast<double>(rng() >> 11) * 0x1.0p-53;
    };
    for (const std::size_t c : movable) {
        const Vertex &cell = graph.getCell(c);
        placement.x[c] = die.lowerLeft.x + unit() * std::max(die.getWidth() - cell.width, 0.0);
        placement.y[c] = die.lowerLeft.y + unit() * std::max(die.getHeight() - cell.height, 0.0);
    }
}

Bounds SimplPlacer::place(Solution lower, std::size_t firstIteration, std::size_t endIteration) {
    Solution upper;
    std::vector<BoundsPoint> bounds;
    Convergence convergence(opts);
    ReportTable table("convergence");
    table.setHeaders({"iteration", "lower bound", "upper bound", "gap", "overflow"});
    for (std::size_t it = firstIteration;; ++it) {
        {
            const ScopedTimer timer("simpl-legalize");
            upper = lower;
            lookAheadLegalize(upper);
        }
        const double lowerHpwl = db.getHpwl(lower);
        const double upperHpwl = db.getHpwl(upper);
        const double gap = upperHpwl - lowerHpwl;
        bounds.push_back({.upper = upperHpwl, .lower = lowerHpwl});
        ktlog.trace("iter {:3d}: lower {:.6e} upper {:.6e} gap {:.4e}", it, lowerHpwl, upperHpwl,
                    gap);
        if (opts.traceEvery > 0 && it % opts.traceEvery == 0) {
            if (opts.traceSeries != "lal") {
                writeFrame("LSS", lower,
                           std::format("Linear system solve (lower bound) - iteration {}", it), it);
            }
            if (opts.traceSeries != "lss") {
                writeFrame("LAL", upper,
                           std::format("Look-ahead legalization (upper bound) - iteration {}", it),
                           it);
            }
        }

        const bool isLast =
            convergence.isReachedAfter(it + 1, gap, upperHpwl) || it + 1 >= endIteration;
        if (opts.reportEvery > 0 && (it % opts.reportEvery == 0 || isLast)) {
            table.addRow({std::to_string(it), std::format("{:.6e}", lowerHpwl),
                          std::format("{:.6e}", upperHpwl), std::format("{:.6e}", gap),
                          std::format("{:.4f}", getOverflow(upper))});
        }
        if (isLast) {
            break;
        }

        {
            const ScopedTimer timer("simpl-build");
            getLinearSystems(opts.springFloor)
                .buildB2B(lower, opts.alphaBase * static_cast<double>(it + 1), upper);
        }
        {
            const ScopedTimer timer("simpl-solve");
            solve(lower, "global", it, opts.cgEvery);
        }
    }

    if (opts.reportEvery > 0) {
        table.emit();
    }
    if (hooks.onBounds) {
        hooks.onBounds(bounds);
    }
    report(lower, upper);
    return {.lower = std::move(lower), .upper = std::move(upper)};
}

void SimplPlacer::solve(Solution &placement, const std::string &phase, std::size_t round,
                        std::size_t frameEvery) {
    const std::size_t m = movable.size();
    std::vector<double> x(m);
    std::vector<double> y(m);
    for (std::size_t i = 0; i < m; ++i) {
        x[i] = placement.x[movable[i]];
        y[i] = placement.y[movable[i]];
    }
    x.insert(x.end(), starX.begin(), starX.end());
    y.insert(y.end(), starY.begin(), starY.end());
    const auto moveCells = [&] {
        for (std::size_t i = 0; i < m; ++i) {
            placement.x[movable[i]] = x[i];
            placement.y[movable[i]] = y[i];
        }
    };
    const auto observe = [&](std::size_t iterate, const solver::Residuals &residuals, bool last) {
        if (frameEvery > 0 && (iterate % frameEvery == 0 || last)) {
            moveCells();
            writeFrame(std::format("CG_{}{:04}", phase, round), placement,
                       std::format("CG iterate {} of {} round {}, residual {:.1e}", iterate, phase,
                                   round, std::max(residuals.x, residuals.y)),
                       iterate);
        }
    };
    const solver::Residuals residuals =
        solver::solveBothAxes(sysX, x, sysY, y, opts.cgTol, opts.cgMaxIter, observe);
    ktlog.trace("  {} round {}: residual x {:.3e} y {:.3e}", phase, round, residuals.x,
                residuals.y);
    moveCells();
    starX.assign(x.begin() + static_cast<std::ptrdiff_t>(m), x.end());
    starY.assign(y.begin() + static_cast<std::ptrdiff_t>(m), y.end());
}

void SimplPlacer::lookAheadLegalize(Solution &placement) const {
    for (const LookAheadLegalizer &legalizer : legalizers) {
        legalizer.legalize(placement);
    }
    enforceFences(placement);
}

void SimplPlacer::enforceFences(Solution &placement) const {
    if (!hasFences) {
        return;
    }
    for (const std::size_t c : movable) {
        Point p = placement.getPosition(c);
        const int region = graph.getCell(c).regionId;
        if (region != noRegion) {
            fences.clampToRegion(region, p);
        } else {
            fences.pushOutOfRegions(p, die);
        }
        placement.x[c] = p.x;
        placement.y[c] = p.y;
    }
}

double SimplPlacer::getOverflow(const Solution &placement) const {
    double excess = 0.0;
    double available = 0.0;
    for (const LookAheadLegalizer &legalizer : legalizers) {
        excess += legalizer.getExcessArea(placement);
        available += legalizer.getGrid().totalAvail;
    }
    return available > 0.0 ? excess / available : 0.0;
}

void SimplPlacer::report(const Solution &lower, const Solution &upper) const {
    ReportTable table("SimPL results");
    table.setHeaders({"metric", "lower bound", "upper bound"});
    table.addRow({"HPWL", std::format("{:.6e}", db.getHpwl(lower)),
                  std::format("{:.6e}", db.getHpwl(upper))});
    table.addRow({"scaled overflow", std::format("{:.6e}", getOverflow(lower)),
                  std::format("{:.6e}", getOverflow(upper))});
    table.emit();
}

void SimplPlacer::writeFrame(const std::string &series, const Solution &placement,
                             const std::string &note, std::size_t step) const {
    if (!hooks.onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.series = series;
    info.step = step;
    info.hpwl = db.getHpwl(placement);
    info.overflow = getOverflow(placement);
    info.mandatory = true;
    hooks.onFrame(placement, info);
}

Solution runSimpl(const ktDM &db, const SimplOptions &options, const ProgressHooks &hooks) {
    return SimplPlacer(db, options, hooks).run();
}

Solution resumeSimpl(const ktDM &db, const SimplOptions &options, const ProgressHooks &hooks) {
    return SimplPlacer(db, options, hooks).resume();
}

}  // namespace ktplace::simpl
