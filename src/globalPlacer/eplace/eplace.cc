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
#include "solver/nesterov/kt_nesterov.h"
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

struct Totals {
    double pull = 0.0;
    double push = 0.0;

    [[nodiscard]] double getPushPerPull() const {
        return push / std::max(pull, 1e-30);
    }
    [[nodiscard]] Totals operator+(const Totals &other) const {
        return {.pull = pull + other.pull, .push = push + other.push};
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

    void setFirstWeights();
    void moveInside(std::vector<double> &positions) const;
    void evaluate(std::span<const double> x, std::span<const double> y);
    void setSlope(const std::vector<double> &positions, std::vector<double> &slope);
    Totals setSlope(const Region &region, std::vector<double> &slope) const;
    [[nodiscard]] double getOverflow() const;
    [[nodiscard]] bool isSpread(const Region &region) const;
    [[nodiscard]] Solution getCells(const std::vector<double> &positions) const;
    void showFrame(const std::vector<double> &positions, const std::string &note) const;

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
    region.field.update(start.x, start.y);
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

void EplacePlacer::setFirstWeights() {
    smoothing = getSmoothing(binSize, getOverflow());
    evaluate(start.x, start.y);
    std::vector<double> slope(2 * sizes.x.size());
    for (Region &region : regions) {
        region.densityWeight =
            opts.firstWeight / std::max(setSlope(region, slope).getPushPerPull(), 1e-30);
    }
}

void EplacePlacer::moveInside(std::vector<double> &positions) const {
    const ScopedTimer timer("eplace-inside");
    const std::size_t firstY = sizes.y.size();
    const auto move = [](double &position, const Interval &inside, double size) {
        position = std::clamp(position, inside.start, std::max(inside.start, inside.end - size));
    };
    for (const Region &region : regions) {
        parallelFor(region.objects.size(), [&](std::size_t k) {
            const std::uint32_t i = region.objects[k];
            move(positions[i], region.area.getX(), sizes.x[i]);
            move(positions[firstY + i], region.area.getY(), sizes.y[i]);
        });
    }
}

void EplacePlacer::evaluate(std::span<const double> x, std::span<const double> y) {
    {
        const ScopedTimer timer("eplace-wirelength");
        wirelength.update(x, y, smoothing);
    }
    const ScopedTimer timer("eplace-density");
    for (Region &region : regions) {
        region.field.update(x, y);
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

void EplacePlacer::setSlope(const std::vector<double> &positions, std::vector<double> &slope) {
    const std::span<const double> both(positions);
    evaluate(both.first(sizes.x.size()), both.last(sizes.y.size()));
    Totals totals;
    for (Region &region : regions) {
        const Totals own = setSlope(region, slope);
        region.pushPerPull = own.getPushPerPull();
        totals = totals + own;
    }
    pushPerPull = totals.getPushPerPull();
}

Totals EplacePlacer::setSlope(const Region &region, std::vector<double> &slope) const {
    const ScopedTimer timer("eplace-slope");
    const std::size_t firstY = sizes.y.size();
    return getDeterministicSum(
        region.objects.size(),
        [&](std::size_t k) {
            const std::uint32_t i = region.objects[k];
            const bool isCell = i < graph.getNumCells();
            const Point pull = isCell ? wirelength.getPull(i) : Point(0.0, 0.0);
            const Point push(region.densityWeight * pushes[i][0],
                             region.densityWeight * pushes[i][1]);
            const double pins = isCell ? wirelength.getNumPins(i) : 0.0;
            const double charge =
                opts.chargeWeight * region.densityWeight * sizes.x[i] * sizes.y[i] * binSize;
            const double scale = 1.0 / std::max(1.0, pins + charge);
            slope[i] = (pull.x + push.x) * scale;
            slope[firstY + i] = (pull.y + push.y) * scale;
            return Totals{.pull = getNorm(pull), .push = getNorm(push)};
        },
        Totals{});
}

Solution EplacePlacer::getCells(const std::vector<double> &positions) const {
    const auto numCells = static_cast<std::ptrdiff_t>(graph.getNumCells());
    const auto x = positions.begin();
    const auto y = x + std::ssize(sizes.x);
    return {.x = {x, x + numCells}, .y = {y, y + numCells}};
}

void EplacePlacer::showFrame(const std::vector<double> &positions, const std::string &note) const {
    if (hooks.onFrame) {
        hooks.onFrame(getCells(positions), {.note = note, .overflow = overflow});
    }
}

Solution EplacePlacer::run() {
    if (regions.empty()) {
        return start;
    }
    setFirstWeights();
    std::vector<double> positions = start.x;
    positions.insert(positions.end(), start.y.begin(), start.y.end());
    solver::Nesterov descent(
        {.moveInside =
             [this](std::vector<double> &at) {
                 moveInside(at);
             },
         .getSlope =
             [this](const std::vector<double> &at, std::vector<double> &slope) {
                 setSlope(at, slope);
             }},
        std::move(positions), binSize);
    showFrame(descent.getPoint(), "Initial placement");

    ReportTable table("ePlace convergence");
    table.setHeaders({"iteration", "HPWL", "overflow", "push / pull", "smoothing", "step"});
    std::size_t iteration = 0;
    for (bool isDone = false; !isDone; ++iteration) {
        descent.step();
        isDone = iteration + 1 >= opts.maxIters ||
                 std::ranges::all_of(regions, [this](const Region &region) {
                     return isSpread(region);
                 });
        if (opts.reportEvery > 0 && (iteration % opts.reportEvery == 0 || isDone)) {
            table.addRow({std::format("{}", iteration), std::format("{:.6e}", wirelength.getHpwl()),
                          std::format("{:.4f}", overflow), std::format("{:.3g}", pushPerPull),
                          std::format("{:.3g}", smoothing),
                          std::format("{:.3g}", descent.getStepLength())});
        }
        if (opts.traceEvery > 0 && iteration % opts.traceEvery == 0) {
            showFrame(descent.getPoint(), std::format("ePlace iteration {}", iteration));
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
    showFrame(descent.getPoint(), "Spread placement");
    return getCells(descent.getPoint());
}

Solution runEplace(const ktDM &db, const EplaceOptions &options, const ProgressHooks &hooks) {
    return EplacePlacer(db, options, hooks, getGatheredCells(db, options)).run();
}

Solution resumeEplace(const ktDM &db, const EplaceOptions &options, const ProgressHooks &hooks) {
    return EplacePlacer(db, options, hooks, db.getSolution()).run();
}

}  // namespace ktplace::eplace
