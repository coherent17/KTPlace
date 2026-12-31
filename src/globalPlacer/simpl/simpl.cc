#include "globalPlacer/simpl/simpl.h"

#include "datamodel/kt_dm.h"
#include "globalPlacer/simpl/simpl_grid.h"
#include "globalPlacer/simpl/simpl_linearSystem.h"
#include "globalPlacer/simpl/simpl_lookAheadLegalizer.h"
#include "solver/kt_conjugateGradient.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <numeric>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::simpl {

namespace {

std::string getFrameStep(std::size_t n) {
    std::string s = std::to_string(n);
    return std::string(s.size() < 4 ? 4 - s.size() : 0, '0') + s;
}

enum class NetModel { Star, Bound2Bound };

struct InitialRounds {
    std::size_t accepted = 0;
    std::size_t framed = 0;
};

struct Convergence {
    double gapReference = 0.0;
    double bestUpper = std::numeric_limits<double>::max();
    std::size_t stalledFor = 0;

    bool update(std::size_t iteration, double gap, double upperHpwl, const SimplOptions &opts);
};

std::string getScientific(double value) {
    return std::format("{:.6e}", value);
}

struct Stats {
    std::size_t numMovable = 0;
    std::size_t numFixed = 0;
    std::size_t nets = 0;

    std::size_t initIters = 0;
    std::size_t globalIters = 0;

    std::size_t binsX = 0;
    std::size_t binsY = 0;

    double hpwlSeed = 0.0;
    double hpwlInit = 0.0;
    double hpwlLower = 0.0;
    double hpwlFinal = 0.0;
    double gap = 0.0;

    double overflowLower = 0.0;
    double overflowFinal = 0.0;

    std::size_t fenceRegions = 0;
    std::size_t fenceClamps = 0;
    std::size_t fencePushes = 0;
    std::size_t fenceViolations = 0;

    double spreadSeconds = 0.0;
    double buildSeconds = 0.0;
    double solveSeconds = 0.0;
};

void report(const Stats &res) {
    ReportTable table("SimPL solver results");
    table.setHeaders({"metric", "initial", "final"});
    table.addRow({"HPWL", getScientific(res.hpwlSeed), getScientific(res.hpwlFinal)});
    table.addRow({"lower bound", "", getScientific(res.hpwlLower)});
    table.addRow({"gap", "", getScientific(res.gap)});
    table.addRow({"scaled overflow (lower)", "", getScientific(res.overflowLower)});
    table.addRow({"scaled overflow (final)", "", getScientific(res.overflowFinal)});
    table.addRow({"init iterations", "", std::to_string(res.initIters)});
    table.addRow({"global iterations", "", std::to_string(res.globalIters)});
    if (res.fenceRegions > 0) {
        table.addRow({"fence regions", "", std::to_string(res.fenceRegions)});
        table.addRow({"fence clamps", "", std::to_string(res.fenceClamps)});
        table.addRow({"fence pushes", "", std::to_string(res.fencePushes)});
        table.addRow({"fence violations", "", std::to_string(res.fenceViolations)});
    }
    table.emit();
}

}  // namespace

class SimplPlacer {
public:
    SimplPlacer(const ktDM &database, const SimplOptions &options, const ProgressHooks &callbacks)
        : db(database), opts(options), hooks(callbacks) {}

    Stats run();

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

private:
    Solution getInitialPlacement();
    void initialRounds(Solution &lower, NetModel model, InitialRounds &rounds);
    Solution getGlobalPlacement(Solution &lower);
    void refine(Solution &lower, Solution &upper);
    void finish(const Solution &lower, const Solution &upper);

    void collect();
    void buildGrid(std::size_t perAxis);
    [[nodiscard]] std::size_t getDefaultBinsPerAxis() const;
    void seedUniform(Solution &placement) const;

    [[nodiscard]] LinearSystems getLinearSystems() {
        return {.netlist = netlist, .sysX = sysX, .sysY = sysY, .floorX = floorX, .floorY = floorY};
    }
    void solve(Solution &placement, const std::string &tag, const std::string &label,
               std::size_t frameEvery);

    [[nodiscard]] double getOverflow(const Solution &placement) const;
    void lookAheadLegalize(Solution &placement) const;

    void enforceFences(Solution &placement);

    void writeFrame(const std::string &series, const Solution &placement, const std::string &note,
                    std::size_t step, std::size_t total) const;

    const ktDM &db;
    const SimplOptions &opts;
    const ProgressHooks &hooks;
    const Graph &graph = db.getGraph();
    const ConstraintMgr &fences = db.getConstraints();
    const std::vector<BBox> obstacles = db.getFixedCellAndIoPinBoxes();
    const Netlist netlist{graph, db.getMovableCells()};
    const std::vector<std::size_t> &movable = netlist.movable;
    Solution solution = db.getSolution();
    Stats result;

    SparseSystem sysX;
    SparseSystem sysY;
    double floorX = 1.0;
    double floorY = 1.0;

    BinGrid grid;
    FreeSpace freeSpace;
    const BBox die = db.getPlacementDieBox();
    std::vector<double> starX;
    std::vector<double> starY;
    double densityLimit = 1.0;
};

void SimplPlacer::collect() {
    result.numFixed = graph.getNumCells() - movable.size();
    result.numMovable = movable.size();
    result.nets = netlist.nets.size();
    if (movable.empty()) {
        return;
    }
    double widthSum = 0.0;
    double heightSum = 0.0;
    for (const std::size_t c : movable) {
        widthSum += graph.getCell(c).width;
        heightSum += graph.getCell(c).height;
    }
    floorX = widthSum / static_cast<double>(movable.size());
    floorY = heightSum / static_cast<double>(movable.size());
}

std::size_t SimplPlacer::getDefaultBinsPerAxis() const {
    return opts.binsPerAxis > 0
               ? opts.binsPerAxis
               : static_cast<std::size_t>(std::clamp(
                     std::sqrt(static_cast<double>(std::max<std::size_t>(movable.size(), 1)) /
                               51.0),
                     16.0, 256.0));
}

void SimplPlacer::buildGrid(std::size_t perAxis) {
    grid.origin = die.lowerLeft;
    grid.nx = perAxis;
    grid.ny = perAxis;
    grid.dx = std::max(die.getWidth(), 1e-9) / static_cast<double>(perAxis);
    grid.dy = std::max(die.getHeight(), 1e-9) / static_cast<double>(perAxis);
    grid.avail.assign(grid.size(), 0.0);

    std::vector<FreeSpace::Row> rows;
    double smallestSite = std::numeric_limits<double>::max();
    for (const RowInfo &row : db.getRows()) {
        if (!(row.height > 0.0) || !(row.getPitch() > 0.0)) {
            continue;
        }
        smallestSite = std::min(smallestSite, row.getPitch() * row.height);
        FreeSpace::Row r{.y = Interval(row.coordinate, row.coordinate + row.height), .spans = {}};
        for (const SubrowInfo &subrow : row.subrows) {
            r.spans.emplace_back(subrow.getXlo(), subrow.getXhi(row.getPitch()));
        }
        rows.push_back(std::move(r));
    }
    freeSpace.build(std::move(rows), obstacles);
    for (const FreeSpace::Row &row : freeSpace.rows) {
        for (const Interval &span : row.spans) {
            grid.deposit(BBox(Point(span.start, row.y.start), Point(span.end, row.y.end)), 1.0);
        }
    }
    const double sliver =
        smallestSite < std::numeric_limits<double>::max() ? 1e-3 * smallestSite : 0.0;
    for (double &a : grid.avail) {
        a = a < sliver ? 0.0 : a;
    }
    grid.totalAvail = std::accumulate(grid.avail.begin(), grid.avail.end(), 0.0);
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

void SimplPlacer::solve(Solution &placement, const std::string &tag, const std::string &label,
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
            writeFrame("cg_" + tag, placement,
                       std::format("{} - CG iterate {}, residual {:.1e}", label, iterate,
                                   std::max(residuals.x, residuals.y)),
                       iterate, opts.cgMaxIter);
        }
    };
    const solver::Residuals residuals =
        solver::solveBothAxes(sysX, x, sysY, y, opts.cgTol, opts.cgMaxIter, observe);
    ktlog.trace("  cg {}: residual x {:.3e} y {:.3e}", tag, residuals.x, residuals.y);
    moveCells();
    starX.assign(x.begin() + static_cast<std::ptrdiff_t>(m), x.end());
    starY.assign(y.begin() + static_cast<std::ptrdiff_t>(m), y.end());
}

double SimplPlacer::getOverflow(const Solution &placement) const {
    std::vector<double> occ(grid.size(), 0.0);
    for (const std::size_t c : movable) {
        const Vertex &cell = graph.getCell(c);
        occ[grid.getBinOf(Point(placement.x[c] + 0.5 * cell.width,
                                placement.y[c] + 0.5 * cell.height))] += cell.getArea();
    }
    double excess = 0.0;
    for (std::size_t k = 0; k < occ.size(); ++k) {
        excess += std::max(occ[k] - densityLimit * grid.avail[k], 0.0);
    }
    return grid.totalAvail > 0.0 ? excess / grid.totalAvail : 0.0;
}

void SimplPlacer::lookAheadLegalize(Solution &placement) const {
    const LookAheadLegalizer legalizer{.grid = grid,
                                       .freeSpace = freeSpace,
                                       .obstacles = obstacles,
                                       .graph = graph,
                                       .movable = movable,
                                       .opts = opts,
                                       .densityLimit = densityLimit,
                                       .die = die};
    legalizer.legalize(placement);
}

void SimplPlacer::enforceFences(Solution &placement) {
    if (result.fenceRegions == 0) {
        return;
    }
    for (const std::size_t c : movable) {
        Point p = placement.getPosition(c);
        const int region = graph.getCell(c).regionId;
        if (region != noRegion) {
            result.fenceClamps += fences.clampToRegion(region, p) ? 1 : 0;
        } else {
            result.fencePushes += fences.pushOutOfRegions(p, die) ? 1 : 0;
        }
        placement.x[c] = p.x;
        placement.y[c] = p.y;
    }
}

void SimplPlacer::writeFrame(const std::string &series, const Solution &placement,
                             const std::string &note, std::size_t step, std::size_t total) const {
    if (!hooks.onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.series = series;
    info.step = step;
    info.numSteps = total;
    info.hpwl = db.getHpwl(placement);
    info.overflow = getOverflow(placement);
    info.mandatory = true;
    hooks.onFrame(placement, info);
}

Stats SimplPlacer::run() {
    densityLimit = std::clamp(opts.densityLimit, 0.05, 1.0);
    result.fenceRegions = opts.fences ? fences.getNumRegions() : 0;

    {
        ScopedTimer setup("simpl-setup");
        collect();
        buildGrid(getDefaultBinsPerAxis());
        result.binsX = grid.nx;
        result.binsY = grid.ny;
    }

    if (movable.empty()) {
        return result;
    }

    Solution lower = getInitialPlacement();
    Solution upper = getGlobalPlacement(lower);
    finish(lower, upper);
    return result;
}

Solution SimplPlacer::getInitialPlacement() {
    Solution lower = solution;
    seedUniform(lower);
    result.hpwlSeed = db.getHpwl(lower);
    ktlog.echo("grid {}x{}, available area {:.4g}, density limit g = {:.2f}, seed {} (HPWL {:.6e})",
               grid.nx, grid.ny, grid.totalAvail, densityLimit, opts.seed, result.hpwlSeed);
    writeFrame("LSS_init_seed", lower, "Initial placement - random seed", 0, 0);

    result.hpwlInit = result.hpwlSeed;
    InitialRounds rounds;
    if (opts.initialNetModel != "b2b") {
        initialRounds(lower, NetModel::Star, rounds);
    }
    if (opts.initialNetModel != "star") {
        initialRounds(lower, NetModel::Bound2Bound, rounds);
    }
    if (rounds.accepted > 0 && rounds.framed != rounds.accepted) {
        writeFrame("LSS_init", lower, std::format("Initial placement - round {}", rounds.accepted),
                   rounds.accepted, 0);
    }
    return lower;
}

void SimplPlacer::initialRounds(Solution &lower, NetModel model, InitialRounds &rounds) {
    const bool star = model == NetModel::Star;
    if (star) {
        ScopedTimer timer("simpl-init");
        const std::size_t numStars = getLinearSystems().buildStar(lower) - movable.size();
        starX.assign(numStars, die.getCenter().x);
        starY.assign(numStars, die.getCenter().y);
    }
    for (std::size_t round = 0; round < opts.initMaxIters; ++round) {
        ScopedTimer timer("simpl-init");
        Solution next = lower;
        if (!star) {
            getLinearSystems().buildB2B(next, 0.0, next);
        }
        solve(next, "init" + getFrameStep(result.initIters), "Initial placement",
              result.initIters == 0 ? opts.initCgEvery : 0);
        const double roundHpwl = db.getHpwl(next);
        ktlog.trace("init iter {:2d} ({}): hpwl {:.6e}", result.initIters, star ? "star" : "b2b",
                    roundHpwl);
        ++result.initIters;
        const bool first = star && round == 0;
        if (!first && !(roundHpwl < result.hpwlInit)) {
            break;
        }
        lower = std::move(next);
        result.hpwlInit = roundHpwl;
        rounds.accepted = result.initIters;
        if ((rounds.accepted & (rounds.accepted - 1)) == 0) {
            rounds.framed = rounds.accepted;
            writeFrame("LSS_init", lower,
                       std::format("Initial placement - round {}", rounds.accepted),
                       rounds.accepted, 0);
        }
    }
    starX.clear();
    starY.clear();
}

bool Convergence::update(std::size_t iteration, double gap, double upperHpwl,
                         const SimplOptions &opts) {
    if (iteration == opts.gapReferenceIter) {
        gapReference = gap;
    }
    stalledFor = upperHpwl < bestUpper ? 0 : stalledFor + 1;
    bestUpper = std::min(bestUpper, upperHpwl);
    const bool upperStalled = stalledFor >= opts.stallIters;
    return iteration > opts.gapReferenceIter && gapReference > 0.0 &&
           (gap < opts.gapTightFrac * gapReference ||
            (gap <= opts.gapRelaxedFrac * gapReference && upperStalled));
}

Solution SimplPlacer::getGlobalPlacement(Solution &lower) {
    Solution upper;
    std::vector<BoundsPoint> bounds;
    Convergence convergence;
    ReportTable convergenceTable("convergence");
    convergenceTable.setHeaders({"iteration", "lower bound", "upper bound", "gap", "overflow"});
    for (std::size_t it = 0; it < opts.maxIters; ++it) {
        result.globalIters = it + 1;
        {
            ScopedTimer timer("simpl-legalize");
            upper = lower;
            lookAheadLegalize(upper);
            enforceFences(upper);
            result.spreadSeconds += timer.getElapsedSeconds();
        }

        const double upperHpwl = db.getHpwl(upper);
        const double lowerHpwl = db.getHpwl(lower);
        const double gap = upperHpwl - lowerHpwl;
        const double upperOverflow = getOverflow(upper);
        bounds.push_back({.upper = upperHpwl, .lower = lowerHpwl});
        ktlog.trace("iter {:3d}: lower {:.6e} upper {:.6e} gap {:.4e} overflow {:.4f} -> {:.4f}",
                    it, lowerHpwl, upperHpwl, gap, getOverflow(lower), upperOverflow);
        if (opts.traceEvery > 0 && it % opts.traceEvery == 0) {
            if (opts.traceSeries != "lal") {
                writeFrame("LSS", lower,
                           std::format("Linear system solve (lower bound) - iteration {}", it), it,
                           0);
            }
            if (opts.traceSeries != "lss") {
                writeFrame("LAL", upper,
                           std::format("Look-ahead legalization (upper bound) - iteration {}", it),
                           it, 0);
            }
        }

        const bool converged = convergence.update(it + 1, gap, upperHpwl, opts);
        if (opts.reportEvery > 0 &&
            (it % opts.reportEvery == 0 || converged || it + 1 == opts.maxIters)) {
            convergenceTable.addRow({std::to_string(it), std::format("{:.6e}", lowerHpwl),
                                     std::format("{:.6e}", upperHpwl), std::format("{:.6e}", gap),
                                     std::format("{:.4f}", upperOverflow)});
        }
        if (converged) {
            ktlog.trace("converged at iteration {}: gap {:.4e}, reference {:.4e}", it, gap,
                        convergence.gapReference);
            break;
        }

        const double alpha = opts.alphaBase * (1.0 + static_cast<double>(it));
        {
            ScopedTimer timer("simpl-build");
            getLinearSystems().buildB2B(lower, alpha, upper);
            result.buildSeconds += timer.getElapsedSeconds();
        }
        {
            ScopedTimer timer("simpl-solve");
            solve(lower, "g" + getFrameStep(it), std::format("Iteration {}", it), opts.cgEvery);
            result.solveSeconds += timer.getElapsedSeconds();
        }
    }

    if (opts.reportEvery > 0) {
        convergenceTable.emit();
    }
    if (!upper.x.empty() && opts.refineIters > 0) {
        refine(lower, upper);
    }
    if (upper.x.empty()) {
        upper = lower;
        enforceFences(upper);
    }
    if (hooks.onBounds) {
        hooks.onBounds(bounds);
    }
    return upper;
}

void SimplPlacer::refine(Solution &lower, Solution &upper) {
    const std::size_t done = result.globalIters;
    buildGrid(grid.nx * opts.refineGridFactor);
    double bestHpwl = std::numeric_limits<double>::max();
    Solution bestLower;
    Solution bestUpper;
    for (std::size_t r = 0; r < opts.refineIters; ++r) {
        const double alpha = opts.alphaBase * (1.0 + static_cast<double>(done + r));
        getLinearSystems().buildB2B(lower, alpha, upper);
        solve(lower, "refine" + getFrameStep(r), std::format("Refinement {}", r), opts.cgEvery);
        upper = lower;
        lookAheadLegalize(upper);
        enforceFences(upper);
        const double upperHpwl = db.getHpwl(upper);
        if (upperHpwl < bestHpwl) {
            bestHpwl = upperHpwl;
            bestLower = lower;
            bestUpper = upper;
        }
        ktlog.trace("refine {:2d} on {}x{} bins: lower {:.6e} upper {:.6e} overflow {:.4f}", r,
                    grid.nx, grid.ny, db.getHpwl(lower), upperHpwl, getOverflow(upper));
    }
    lower = std::move(bestLower);
    upper = std::move(bestUpper);
}

void SimplPlacer::finish(const Solution &lower, const Solution &upper) {
    result.hpwlFinal = db.getHpwl(upper);
    result.hpwlLower = db.getHpwl(lower);
    result.gap = result.hpwlFinal - result.hpwlLower;
    result.overflowLower = getOverflow(lower);
    result.overflowFinal = getOverflow(upper);
    if (result.fenceRegions > 0) {
        result.fenceViolations =
            static_cast<std::size_t>(std::ranges::count_if(movable, [&](std::size_t c) {
                return !fences.contains(graph.getCell(c).regionId, upper.getPosition(c));
            }));
    }
    solution = upper;

    writeFrame("FINAL_LAL", upper, "Result - look-ahead legalized placement", result.globalIters,
               std::max<std::size_t>(result.globalIters, 1));
}

Solution runSimpl(const ktDM &db, const SimplOptions &options, const ProgressHooks &hooks) {
    if (!options.fences) {
        ktlog.echo("SimPL: fence enforcement disabled by 'add_option simpl fences 0'");
    }
    SimplPlacer placer(db, options, hooks);
    report(placer.run());
    return placer.getSolution();
}

}  // namespace ktplace::simpl
