#include "globalPlacer/eplace/eplace.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/eplace/eplace_density.h"
#include "globalPlacer/eplace/eplace_options.h"
#include "globalPlacer/eplace/eplace_wirelength.h"
#include "util/kt_log.h"
#include "util/kt_parallel.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numeric>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::eplace {

namespace {

struct Region {
    BBox area;
    double cellArea = 0.0;
    std::vector<std::uint32_t> objects;
    DensityField field;
    double densityWeight = 1.0;
    double pushPerPull = 0.0;
};

struct Iterate {
    Solution settled;
    Solution ahead;
    Solution slope;
};

struct Totals {
    double pull = 0.0;
    double push = 0.0;
    double squaredMove = 0.0;
    double squaredSlopeChange = 0.0;

    [[nodiscard]] double getPushPerPull() const {
        return push / std::max(pull, 1e-30);
    }
    Totals operator+(const Totals &other) const {
        return {.pull = pull + other.pull,
                .push = push + other.push,
                .squaredMove = squaredMove + other.squaredMove,
                .squaredSlopeChange = squaredSlopeChange + other.squaredSlopeChange};
    }
};

double getNorm(const Point &p) {
    return std::abs(p.x) + std::abs(p.y);
}

double getRandom(std::mt19937_64 &random, const Interval &range) {
    return range.start + static_cast<double>(random() >> 11U) * 0x1.0p-53 * range.getLength();
}

std::vector<BBox> getRegionAreas(const ktDM &db) {
    std::vector<BBox> areas{db.getPlacementDieBox()};
    for (int id = 0; std::cmp_less(id, db.getConstraints().getNumRegions()); ++id) {
        areas.push_back(db.getConstraints().getRegion(id)->bounds);
    }
    return areas;
}

std::vector<BBox> getFreeBoxes(const ktDM &db, int region) {
    const std::vector<BBox> obstacles = db.getFixedCellAndIoPinBoxes();
    std::vector<BBox> boxes;
    for (const Row &row : db.getFencedRows()) {
        for (const Subrow &open : getFreeSubrows(row, obstacles, 0.0)) {
            if (open.region == region) {
                boxes.push_back(
                    BBox::of(open.x.start, row.coordinate, open.x.getLength(), row.height));
            }
        }
    }
    return boxes;
}

std::size_t getBinsPerAxis(std::size_t numCells, std::size_t enoughBins) {
    const auto cells = static_cast<double>(numCells);
    const auto oneBinPerCell = static_cast<std::size_t>(std::ceil(std::sqrt(cells)));
    const auto twoBinsPerCell = static_cast<std::size_t>(std::ceil(std::sqrt(2.0 * cells)));
    return std::max(oneBinPerCell, std::min(twoBinsPerCell, enoughBins));
}

Solution getGatheredCells(const ktDM &db, const EplaceOptions &options) {
    const std::vector<BBox> areas = getRegionAreas(db);
    const Interval spread(-options.seedSpread / 2.0, options.seedSpread / 2.0);
    std::mt19937_64 random(options.seed);
    Solution gathered = db.getSolution();
    for (const std::size_t c : db.getMovableCells()) {
        const Vertex &cell = db.getGraph().getCell(c);
        const BBox &area = areas[db.getRegionOf(c) - noRegion];
        const Point center = area.getCenter();
        gathered.x[c] = center.x - cell.width / 2.0 + getRandom(random, spread) * area.getWidth();
        gathered.y[c] = center.y - cell.height / 2.0 + getRandom(random, spread) * area.getHeight();
    }
    return gathered;
}

}  // namespace

class EplacePlacer {
public:
    EplacePlacer(const ktDM &database, const EplaceOptions &options, const ProgressHooks &callbacks,
                 Solution cells);

    [[nodiscard]] Solution run();

private:
    void addRegion(int id, const BBox &area);
    void addFillers(Region &region, std::size_t count, const Point &size);
    [[nodiscard]] Point getFillerSize(std::span<const std::uint32_t> cells) const;

    void setFirstWeights(Iterate &at);
    void takeStep(const Iterate &from, double carry, Iterate &to);
    void advance(const Iterate &from, double carry, Iterate &to) const;
    void evaluate(const Solution &at);
    [[nodiscard]] double getOverflow() const;
    [[nodiscard]] bool isSpread(const Region &region) const;
    Totals setSlope(const Region &region, const Iterate &before, Iterate &after) const;
    [[nodiscard]] Solution getCells(const Solution &objects) const;
    void showFrame(const Solution &at, const std::string &note) const;

    const ktDM &db;
    const EplaceOptions &opts;
    const ProgressHooks &hooks;
    const Graph &graph = db.getGraph();
    std::mt19937_64 random;
    SmoothWirelength wirelength = SmoothWirelength(graph);
    std::vector<Region> regions;
    Solution start;
    Solution sizes;
    std::vector<Force> pushes;
    double binSize = 0.0;
    double smoothing = 0.0;
    double step = 0.0;
    double overflow = 0.0;
    double pushPerPull = 0.0;
    std::size_t numEvaluations = 0;
};

EplacePlacer::EplacePlacer(const ktDM &database, const EplaceOptions &options,
                           const ProgressHooks &callbacks, Solution cells)
    : db(database), opts(options), hooks(callbacks), random(options.seed), start(std::move(cells)) {
    const ScopedTimer timer("eplace-setup");
    for (const Vertex &cell : graph.getCells()) {
        sizes.x.push_back(cell.width);
        sizes.y.push_back(cell.height);
    }
    int id = noRegion;
    for (const BBox &area : getRegionAreas(db)) {
        addRegion(id++, area);
    }
    pushes.resize(start.x.size());
}

void EplacePlacer::addRegion(int id, const BBox &area) {
    std::vector<std::uint32_t> cells;
    double cellArea = 0.0;
    for (const std::size_t c : db.getMovableCells()) {
        if (db.getRegionOf(c) == id) {
            cells.push_back(static_cast<std::uint32_t>(c));
            cellArea += graph.getCell(c).getArea();
        }
    }
    if (cells.empty()) {
        return;
    }
    const std::vector<BBox> freeBoxes = getFreeBoxes(db, id);
    const double freeArea =
        std::accumulate(freeBoxes.begin(), freeBoxes.end(), 0.0, [](double sum, const BBox &box) {
            return sum + box.getArea();
        });
    const double density = std::max(opts.targetDensity, cellArea / freeArea);
    const double fillerArea = density * freeArea - cellArea;
    const Point fillerSize = getFillerSize(cells);
    const auto numFillers =
        static_cast<std::size_t>(std::round(fillerArea / (fillerSize.x * fillerSize.y)));
    const std::size_t binsPerAxis =
        opts.binsPerAxis > 0 ? opts.binsPerAxis : getBinsPerAxis(cells.size(), opts.enoughBins);

    Region region{.area = area,
                  .cellArea = cellArea,
                  .objects = std::move(cells),
                  .field = DensityField(area, binsPerAxis, density)};
    for (const BBox &box : freeBoxes) {
        region.field.addFreeBox(box);
    }
    region.field.addCells(region.objects, sizes);
    addFillers(region, numFillers, fillerSize);
    binSize = std::max(binSize, region.field.getBinSize());
    regions.push_back(std::move(region));
}

Point EplacePlacer::getFillerSize(std::span<const std::uint32_t> cells) const {
    std::vector<double> widths;
    for (const std::uint32_t c : cells) {
        widths.push_back(sizes.x[c]);
    }
    std::ranges::stable_sort(widths);
    const std::size_t trimmed = widths.size() / 20;
    const std::span<const double> middle =
        std::span(widths).subspan(trimmed, widths.size() - 2 * trimmed);
    return Point(
        std::accumulate(middle.begin(), middle.end(), 0.0) / static_cast<double>(middle.size()),
        db.getRowHeight());
}

void EplacePlacer::addFillers(Region &region, std::size_t count, const Point &size) {
    const std::size_t numCells = region.objects.size();
    region.field.update(start);
    for (const BBox &bin : region.field.getFreeBins(count)) {
        region.objects.push_back(static_cast<std::uint32_t>(start.x.size()));
        start.x.push_back(
            std::min(getRandom(random, bin.getX()), region.area.upperRight.x - size.x));
        start.y.push_back(
            std::min(getRandom(random, bin.getY()), region.area.upperRight.y - size.y));
        sizes.x.push_back(size.x);
        sizes.y.push_back(size.y);
    }
    region.field.addFillers(std::span(region.objects).subspan(numCells), sizes);
}

void EplacePlacer::evaluate(const Solution &at) {
    {
        const ScopedTimer timer("eplace-wirelength");
        wirelength.update(at, smoothing);
    }
    const ScopedTimer timer("eplace-density");
    for (Region &region : regions) {
        region.field.update(at);
        region.field.getPushes(pushes);
    }
    overflow = getOverflow();
    ++numEvaluations;
}

double EplacePlacer::getOverflow() const {
    double excess = 0.0;
    double cellArea = 0.0;
    for (const Region &region : regions) {
        excess += region.field.getExcessArea();
        cellArea += region.cellArea;
    }
    return excess / cellArea;
}

bool EplacePlacer::isSpread(const Region &region) const {
    return region.field.getExcessArea() < opts.targetOverflow * region.cellArea ||
           region.pushPerPull > opts.maxPushPerPull;
}

Totals EplacePlacer::setSlope(const Region &region, const Iterate &before, Iterate &after) const {
    const ScopedTimer timer("eplace-slope");
    return getDeterministicSum(
        region.objects.size(),
        [&](std::size_t k) {
            const std::uint32_t i = region.objects[k];
            const bool isCell = i < graph.getNumCells();
            const Point pull = isCell ? wirelength.getPull(i) : Point(0.0, 0.0);
            const Point push(pushes[i][0], pushes[i][1]);
            const double pins = isCell ? wirelength.getNumPins(i) : 0.0;
            const double charge =
                opts.chargeWeight * region.densityWeight * sizes.x[i] * sizes.y[i] * binSize;
            const double scale = 1.0 / std::max(1.0, pins + charge);
            after.slope.x[i] = (pull.x + region.densityWeight * push.x) * scale;
            after.slope.y[i] = (pull.y + region.densityWeight * push.y) * scale;
            const Point move(after.ahead.x[i] - before.ahead.x[i],
                             after.ahead.y[i] - before.ahead.y[i]);
            const Point change(after.slope.x[i] - before.slope.x[i],
                               after.slope.y[i] - before.slope.y[i]);
            return Totals{.pull = getNorm(pull),
                          .push = region.densityWeight * getNorm(push),
                          .squaredMove = move.x * move.x + move.y * move.y,
                          .squaredSlopeChange = change.x * change.x + change.y * change.y};
        },
        Totals{});
}

void EplacePlacer::setFirstWeights(Iterate &at) {
    smoothing = getSmoothing(binSize, getOverflow());
    evaluate(at.ahead);
    for (Region &region : regions) {
        const Totals totals = setSlope(region, at, at);
        region.densityWeight = opts.firstWeight / std::max(totals.getPushPerPull(), 1e-30);
        setSlope(region, at, at);
    }
}

void EplacePlacer::takeStep(const Iterate &from, double carry, Iterate &to) {
    for (std::size_t attempt = 1; attempt <= opts.maxAttempts; ++attempt) {
        advance(from, carry, to);
        evaluate(to.ahead);
        Totals totals;
        for (Region &region : regions) {
            const Totals own = setSlope(region, from, to);
            region.pushPerPull = own.getPushPerPull();
            totals = totals + own;
        }
        pushPerPull = totals.getPushPerPull();
        const double tried = step;
        step = std::sqrt(totals.squaredMove / std::max(totals.squaredSlopeChange, 1e-300));
        if (step > opts.backtrackShare * tried) {
            return;
        }
    }
}

void EplacePlacer::advance(const Iterate &from, double carry, Iterate &to) const {
    const ScopedTimer timer("eplace-advance");
    for (const Region &region : regions) {
        parallelFor(region.objects.size(), [&](std::size_t k) {
            const std::uint32_t i = region.objects[k];
            const auto move = [&](std::vector<double> Solution::*axis, const Interval &inside) {
                const double settled = (from.ahead.*axis)[i] - step * (from.slope.*axis)[i];
                (to.settled.*axis)[i] = settled;
                (to.ahead.*axis)[i] =
                    std::clamp(settled + carry * (settled - (from.settled.*axis)[i]), inside.start,
                               std::max(inside.start, inside.end - (sizes.*axis)[i]));
            };
            move(&Solution::x, region.area.getX());
            move(&Solution::y, region.area.getY());
        });
    }
}

Solution EplacePlacer::getCells(const Solution &objects) const {
    const auto numCells = static_cast<std::ptrdiff_t>(graph.getNumCells());
    return {.x = {objects.x.begin(), objects.x.begin() + numCells},
            .y = {objects.y.begin(), objects.y.begin() + numCells}};
}

void EplacePlacer::showFrame(const Solution &at, const std::string &note) const {
    if (hooks.onFrame) {
        hooks.onFrame(getCells(at), {.note = note, .overflow = overflow});
    }
}

Solution EplacePlacer::run() {
    if (regions.empty()) {
        return start;
    }
    const std::vector<double> none(start.x.size(), 0.0);
    Iterate now{.settled = start, .ahead = start, .slope = {.x = none, .y = none}};
    Iterate next = now;
    setFirstWeights(now);
    showFrame(now.ahead, "Initial placement");

    ReportTable table("ePlace convergence");
    table.setHeaders({"iteration", "HPWL", "overflow", "push / pull", "smoothing", "step"});
    step = binSize;
    double momentum = 1.0;
    std::size_t iteration = 0;
    for (bool isDone = false; !isDone; ++iteration) {
        const double nextMomentum = (1.0 + std::sqrt(4.0 * momentum * momentum + 1.0)) / 2.0;
        takeStep(now, (momentum - 1.0) / nextMomentum, next);
        std::swap(now, next);
        momentum = nextMomentum;
        isDone = iteration + 1 >= opts.maxIters ||
                 std::ranges::all_of(regions, [this](const Region &region) {
                     return isSpread(region);
                 });
        if (opts.reportEvery > 0 && (iteration % opts.reportEvery == 0 || isDone)) {
            table.addRow({std::format("{}", iteration), std::format("{:.6e}", wirelength.getHpwl()),
                          std::format("{:.4f}", overflow), std::format("{:.3g}", pushPerPull),
                          std::format("{:.3g}", smoothing), std::format("{:.3g}", step)});
        }
        if (opts.traceEvery > 0 && iteration % opts.traceEvery == 0) {
            showFrame(now.ahead, std::format("ePlace iteration {}", iteration));
        }
        for (Region &region : regions) {
            region.densityWeight *= isSpread(region) ? 1.0 : opts.weightGrowth;
        }
        smoothing = getSmoothing(binSize, overflow);
    }
    if (opts.reportEvery > 0) {
        table.emit();
    }
    ktlog.echo("ePlace: {} iterations, {} evaluations, HPWL {:.6e}, overflow {:.4f}", iteration,
               numEvaluations, wirelength.getHpwl(), overflow);
    showFrame(now.ahead, "Spread placement");
    return getCells(now.ahead);
}

Solution runEplace(const ktDM &db, const EplaceOptions &options, const ProgressHooks &hooks) {
    return EplacePlacer(db, options, hooks, getGatheredCells(db, options)).run();
}

Solution resumeEplace(const ktDM &db, const EplaceOptions &options, const ProgressHooks &hooks) {
    return EplacePlacer(db, options, hooks, db.getSolution()).run();
}

}  // namespace ktplace::eplace
