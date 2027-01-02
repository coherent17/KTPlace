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
#include "globalPlacer/simpl/simpl.h"
#include "solver/nesterov/kt_nesterov.h"
#include "util/kt_log.h"
#include "util/kt_parallel.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numeric>
#include <oneapi/tbb/parallel_invoke.h>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::eplace {

namespace {

struct Object {
    std::uint32_t cell = noCell;
    Point position = Point(0.0, 0.0);
    ChargedBox box;
    std::uint32_t placeOnCurve = 0;

    [[nodiscard]] double getArea() const {
        return box.size.x * box.size.y;
    }
};

struct Region {
    std::size_t firstObject = 0;
    std::size_t endObject = 0;
    double cellArea = 0.0;
    double typicalCharge = 0.0;
    std::vector<DensityField> fieldsFromCoarseToFine;
    double densityWeight = 1.0;

    [[nodiscard]] const DensityField &getField() const {
        return fieldsFromCoarseToFine.front();
    }
    [[nodiscard]] double getOverflow() const {
        return getField().getExcessArea() / cellArea;
    }
    [[nodiscard]] Force getPush(std::size_t object, std::span<const float> positions) const {
        return getField().getPush(object - firstObject, positions[2 * object],
                                  positions[2 * object + 1]);
    }
    void updateField(std::span<const float> positions) {
        fieldsFromCoarseToFine.front().update(
            positions.subspan(2 * firstObject, 2 * (endObject - firstObject)));
    }
};

struct Totals {
    double pull = 0.0;
    double push = 0.0;

    [[nodiscard]] Totals operator+(const Totals &other) const {
        return {.pull = pull + other.pull, .push = push + other.push};
    }
};

double getNorm(const Force &force) {
    return std::abs(force[0]) + std::abs(force[1]);
}

std::uint32_t getPlaceOnHilbertCurve(std::uint32_t x, std::uint32_t y) {
    std::uint32_t place = 0;
    for (std::uint32_t half = 1U << 15U; half > 0; half /= 2) {
        const bool isRight = (x & half) != 0;
        const bool isUpper = (y & half) != 0;
        place = 4 * place + ((isRight ? 3U : 0U) ^ (isUpper ? 1U : 0U));
        if (!isUpper) {
            if (isRight) {
                x = ~x;
                y = ~y;
            }
            std::swap(x, y);
        }
    }
    return place;
}

void sortAlongCurve(std::vector<Object> &objects, const BBox &area) {
    constexpr double mostSteps = 65535.0;
    const auto getSteps = [](double position, const Interval &range) {
        const double share = (position - range.start) / range.getLength();
        return static_cast<std::uint32_t>(mostSteps * std::clamp(share, 0.0, 1.0));
    };
    parallelFor(objects.size(), [&](std::size_t i) {
        const Point &position = objects[i].position;
        objects[i].placeOnCurve = getPlaceOnHilbertCurve(getSteps(position.x, area.getX()),
                                                         getSteps(position.y, area.getY()));
    });
    std::ranges::stable_sort(objects, {}, &Object::placeOnCurve);
}

template <typename Shape>
double getTotalArea(std::span<const Shape> shapes) {
    return std::accumulate(shapes.begin(), shapes.end(), 0.0, [](double sum, const Shape &shape) {
        return sum + shape.getArea();
    });
}

std::vector<BBox> getRegionAreas(const ktDM &db) {
    std::vector<BBox> areas{db.getDie()};
    for (int id = 0; std::cmp_less(id, db.getConstraints().getNumRegions()); ++id) {
        areas.push_back(db.getConstraints().getRegion(id)->bounds);
    }
    return areas;
}

Solution getCenteredPlacement(const ktDM &db) {
    constexpr double spread = 1e-3;
    const std::vector<BBox> areas = getRegionAreas(db);
    const std::vector<std::size_t> cells = db.getMovableCells();
    Solution placement = db.getSolution();
    for (std::size_t k = 0; k < cells.size(); ++k) {
        const std::size_t c = cells[k];
        const Vertex &cell = db.getGraph().getCell(c);
        const BBox &area = areas[static_cast<std::size_t>(cell.regionId - noRegion)];
        const double share = static_cast<double>(k) / static_cast<double>(cells.size()) - 0.5;
        const Point center = area.getCenter();
        placement.x[c] = center.x + spread * share * area.getWidth() - cell.width / 2.0;
        placement.y[c] = center.y + spread * share * area.getHeight() - cell.height / 2.0;
    }
    return placement;
}

std::vector<BBox> getRowBoxes(const ktDM &db, int region, std::span<const BBox> obstacles) {
    std::vector<BBox> boxes;
    for (const Row &row : db.getFencedRows()) {
        for (const Subrow &open : getFreeSubrows(row, obstacles, 0.0)) {
            if (open.region == region) {
                boxes.push_back(row.getBox(open.x));
            }
        }
    }
    return boxes;
}

std::vector<Object> getFillers(std::span<const BBox> rows, double areaToFill,
                               const ChargedBox &box) {
    const double length =
        std::accumulate(rows.begin(), rows.end(), 0.0, [](double sum, const BBox &row) {
            return sum + row.getWidth();
        });
    const double distance = length * box.charge / areaToFill;
    std::vector<Object> fillers;
    double next = distance / 2.0;
    for (const BBox &row : rows) {
        for (; next < row.getWidth(); next += distance) {
            const Point position(row.lowerLeft.x + next, row.lowerLeft.y);
            fillers.push_back({.position = position, .box = box});
        }
        next -= row.getWidth();
    }
    return fillers;
}

std::size_t getBinsPerAxis(double numCells, double numFillers) {
    constexpr double enoughBins = 1024.0;
    const double binsForCells = std::max(enoughBins, std::ceil(std::sqrt(numCells)));
    const double binsForAll = std::ceil(std::sqrt(numCells + numFillers));
    return std::bit_ceil(static_cast<std::size_t>(std::min(binsForCells, binsForAll)));
}

}  // namespace

class EplacePlacer {
public:
    EplacePlacer(const ktDM &database, const EplaceOptions &options, const ProgressHooks &callbacks,
                 const Solution &placement);

    [[nodiscard]] Solution run();

private:
    void addRegion(int id, const BBox &area, const Solution &placement);
    [[nodiscard]] std::vector<Object> getCells(int region, const Solution &placement) const;
    [[nodiscard]] Point getTypicalSize(std::span<const Object> cells) const;
    void addObject(const Object &object, const BBox &area);

    void setFirstWeights();
    void evaluate(std::span<const float> positions);
    void writeSlopes(std::span<const float> positions, std::size_t first,
                     std::span<float> slopes) const;
    [[nodiscard]] solver::Nesterov getDescent();
    void prepareNextStep(double addedHpwl);
    [[nodiscard]] double getWeightGrowth(double addedHpwl) const;
    [[nodiscard]] double getStiffness(const Region &region, double charge) const {
        return region.densityWeight * smoothing * charge;
    }
    [[nodiscard]] bool isSpread(const Region &region) const {
        constexpr double uselessStiffness = 1000.0;
        return region.getOverflow() < opts.targetOverflow ||
               getStiffness(region, region.typicalCharge) > uselessStiffness;
    }
    void useFinerBins();

    [[nodiscard]] Solution getSolution(std::span<const float> positions) const;
    void showFrame(std::span<const float> positions, const std::string &note) const;

    const ktDM &db;
    const EplaceOptions &opts;
    const ProgressHooks &hooks;
    std::vector<std::uint32_t> cellOfObject;
    std::vector<float> chargeOfObject;
    std::vector<float> start;
    std::vector<float> lowest;
    std::vector<float> highest;
    std::vector<Region> regions;
    SmoothWirelength wirelength;
    double binSize = 0.0;
    double smoothing = 1.0;
    double overflow = 1.0;
    std::size_t numEvaluations = 0;
};

EplacePlacer::EplacePlacer(const ktDM &database, const EplaceOptions &options,
                           const ProgressHooks &callbacks, const Solution &placement)
    : db(database), opts(options), hooks(callbacks) {
    const ScopedTimer timer("setup");
    int id = noRegion;
    for (const BBox &area : getRegionAreas(db)) {
        addRegion(id++, area, placement);
    }
    wirelength = SmoothWirelength(db.getGraph(), placement, cellOfObject);
    const Object fixedCells;
    addObject(fixedCells, BBox(fixedCells.position, fixedCells.position));
}

void EplacePlacer::addRegion(int id, const BBox &area, const Solution &placement) {
    std::vector<Object> cells = getCells(id, placement);
    if (cells.empty()) {
        return;
    }
    sortAlongCurve(cells, area);
    const std::vector<BBox> freeBoxes = getRowBoxes(db, id, db.getFixedCellAndIoPinBoxes());
    const double freeArea = getTotalArea(std::span(freeBoxes));
    const double cellArea = getTotalArea(std::span<const Object>(cells));
    const double density = std::max(opts.targetDensity, cellArea / freeArea);
    const double areaToFill = std::max(0.0, density * freeArea - cellArea);
    const Point typicalSize = getTypicalSize(cells);
    const double numFillers = areaToFill / (typicalSize.x * typicalSize.y);
    const auto numCells = static_cast<double>(cells.size());

    const std::size_t binsPerAxis =
        opts.binsPerAxis > 0 ? opts.binsPerAxis : getBinsPerAxis(numCells, numFillers);
    std::vector<DensityField> fields;
    for (const std::size_t bins : {binsPerAxis / 2, binsPerAxis}) {
        if (bins == binsPerAxis || opts.coarseUntil > 0.0) {
            fields.emplace_back(area, bins, density, opts.smallestCharge);
            for (const BBox &box : freeBoxes) {
                fields.back().addFreeBox(box);
            }
        }
    }
    const DensityField &finest = fields.back();
    binSize = std::max(binSize, finest.getBinSize());

    std::vector<ChargedBox> boxes;
    for (Object &cell : cells) {
        cell.box.charge = finest.getCharge(cell.box.size);
        boxes.push_back(cell.box);
    }
    const double scale =
        opts.fillersPerCell > 0.0
            ? std::sqrt(std::max(1.0, numFillers / (opts.fillersPerCell * numCells)))
            : 1.0;
    const Point fillerSize(scale * typicalSize.x, scale * typicalSize.y);
    const ChargedBox filler{.size = fillerSize, .charge = finest.getCharge(fillerSize)};
    std::vector<Object> fillers = getFillers(getRowBoxes(db, id, {}), areaToFill, filler);
    sortAlongCurve(fillers, area);
    for (DensityField &field : fields) {
        field.setObjects(boxes, fillers.size(), filler);
    }

    regions.push_back({.firstObject = cellOfObject.size(),
                       .endObject = cellOfObject.size() + cells.size() + fillers.size(),
                       .cellArea = cellArea,
                       .typicalCharge = finest.getCharge(typicalSize),
                       .fieldsFromCoarseToFine = std::move(fields)});
    for (const Object &cell : cells) {
        addObject(cell, area);
    }
    for (const Object &object : fillers) {
        addObject(object, area);
    }
}

std::vector<Object> EplacePlacer::getCells(int region, const Solution &placement) const {
    std::vector<Object> cells;
    for (const std::size_t c : db.getMovableCells()) {
        if (db.getRegionOf(c) == region) {
            const Vertex &cell = db.getGraph().getCell(c);
            Point position = placement.getPosition(c);
            db.getConstraints().clampToRegion(region, position);
            cells.push_back({.cell = static_cast<std::uint32_t>(c),
                             .position = position,
                             .box = {.size = Point(cell.width, cell.height)}});
        }
    }
    return cells;
}

Point EplacePlacer::getTypicalSize(std::span<const Object> cells) const {
    std::vector<double> widths;
    widths.reserve(cells.size());
    for (const Object &cell : cells) {
        widths.push_back(cell.box.size.x);
    }
    std::ranges::stable_sort(widths);
    const std::size_t trimmed = widths.size() / 10;
    const std::span<const double> middle =
        std::span(widths).subspan(trimmed, widths.size() - 2 * trimmed);
    return Point(
        std::accumulate(middle.begin(), middle.end(), 0.0) / static_cast<double>(middle.size()),
        db.getRowHeight());
}

void EplacePlacer::addObject(const Object &object, const BBox &area) {
    const auto addCoordinate = [this](double position, const Interval &inside, double size) {
        const double last = std::max(inside.start, inside.end - size);
        lowest.push_back(static_cast<float>(inside.start));
        highest.push_back(static_cast<float>(last));
        start.push_back(static_cast<float>(std::clamp(position, inside.start, last)));
    };
    cellOfObject.push_back(object.cell);
    chargeOfObject.push_back(static_cast<float>(object.box.charge));
    addCoordinate(object.position.x, area.getX(), object.box.size.x);
    addCoordinate(object.position.y, area.getY(), object.box.size.y);
}

void EplacePlacer::setFirstWeights() {
    evaluate(start);
    smoothing = getSmoothing(binSize, overflow);
    useFinerBins();
    evaluate(start);
    for (Region &region : regions) {
        const auto [pull, push] = getDeterministicSum(
            region.endObject - region.firstObject,
            [&](std::size_t k) {
                const std::size_t object = region.firstObject + k;
                return Totals{.pull = getNorm(wirelength.getPull(object)),
                              .push = getNorm(region.getPush(object, start))};
            },
            Totals{});
        region.densityWeight = opts.firstWeight * pull / std::max(push, 1e-30);
    }
}

void EplacePlacer::evaluate(std::span<const float> positions) {
    const ScopedTimer timer("evaluate");
    tbb::parallel_invoke(
        [&] {
            wirelength.update(positions, smoothing);
        },
        [&] {
            parallelFor(
                regions.size(),
                [&](std::size_t r) {
                    regions[r].updateField(positions);
                },
                1);
        });
    double excess = 0.0;
    double cellArea = 0.0;
    for (const Region &region : regions) {
        excess += region.getField().getExcessArea();
        cellArea += region.cellArea;
    }
    overflow = excess / cellArea;
    ++numEvaluations;
}

void EplacePlacer::writeSlopes(std::span<const float> positions, std::size_t first,
                               std::span<float> slopes) const {
    for (const Region &region : regions) {
        const auto weight = static_cast<float>(region.densityWeight);
        const auto stiffnessPerCharge = static_cast<float>(getStiffness(region, 1.0));
        const std::size_t end = std::min((first + slopes.size()) / 2, region.endObject);
        for (std::size_t object = std::max(first / 2, region.firstObject); object < end; ++object) {
            const Force pull = wirelength.getPull(object);
            const Force push = region.getPush(object, positions);
            const float stiffness = stiffnessPerCharge * chargeOfObject[object];
            const float scale = 1.0F / std::max(1.0F, wirelength.getNumPins(object) + stiffness);
            slopes[2 * object - first] = scale * (pull[0] + weight * push[0]);
            slopes[2 * object - first + 1] = scale * (pull[1] + weight * push[1]);
        }
    }
}

solver::Nesterov EplacePlacer::getDescent() {
    return {
        {.lowest = std::move(lowest),
         .highest = std::move(highest),
         .evaluate =
             [this](std::span<const float> positions) {
                 evaluate(positions);
             },
         .writeSlopes =
             [this](std::span<const float> positions, std::size_t first, std::span<float> slopes) {
                 writeSlopes(positions, first, slopes);
             }},
        std::move(start),
        binSize};
}

void EplacePlacer::prepareNextStep(double addedHpwl) {
    const double growth = getWeightGrowth(addedHpwl);
    for (Region &region : regions) {
        region.densityWeight *= isSpread(region) ? 1.0 : growth;
    }
    smoothing = getSmoothing(binSize, overflow);
    useFinerBins();
}

double EplacePlacer::getWeightGrowth(double addedHpwl) const {
    constexpr double leastGrowth = 0.75;
    constexpr double overflowWhenOrdered = 0.3;
    const double growth = overflow > overflowWhenOrdered ? opts.weightGrowth : opts.lateGrowth;
    if (opts.hpwlStep <= 0.0) {
        return growth;
    }
    const double power = 1.0 - addedHpwl / opts.hpwlStep;
    return std::clamp(getExponential(std::log(growth) * power), leastGrowth, growth);
}

void EplacePlacer::useFinerBins() {
    for (Region &region : regions) {
        std::vector<DensityField> &fields = region.fieldsFromCoarseToFine;
        if (fields.size() > 1 && region.getOverflow() < opts.coarseUntil) {
            fields.erase(fields.begin());
        }
    }
}

Solution EplacePlacer::getSolution(std::span<const float> positions) const {
    Solution solution = db.getSolution();
    for (std::size_t object = 0; object < cellOfObject.size(); ++object) {
        if (const std::uint32_t cell = cellOfObject[object]; cell != noCell) {
            solution.x[cell] = positions[2 * object];
            solution.y[cell] = positions[2 * object + 1];
        }
    }
    return solution;
}

void EplacePlacer::showFrame(std::span<const float> positions, const std::string &note) const {
    if (hooks.onFrame) {
        hooks.onFrame(getSolution(positions), {.note = note, .overflow = overflow});
    }
}

Solution EplacePlacer::run() {
    if (regions.empty()) {
        return db.getSolution();
    }
    setFirstWeights();
    showFrame(start, "Initial placement");
    solver::Nesterov descent = getDescent();

    ReportTable table("ePlace convergence");
    table.setHeaders({"iteration", "HPWL", "overflow", "smoothing", "step"});
    std::size_t iteration = 0;
    for (bool isDone = false; !isDone; ++iteration) {
        const double lastHpwl = wirelength.getHpwl();
        {
            const ScopedTimer timer("descent step");
            descent.step();
        }
        isDone = iteration + 1 >= opts.maxIters ||
                 std::ranges::all_of(regions, [this](const Region &region) {
                     return isSpread(region);
                 });
        if (opts.reportEvery > 0 && (iteration % opts.reportEvery == 0 || isDone)) {
            table.addRow({std::format("{}", iteration), std::format("{:.6e}", wirelength.getHpwl()),
                          std::format("{:.4f}", overflow), std::format("{:.3g}", smoothing),
                          std::format("{:.3g}", descent.getStepLength())});
        }
        if (opts.traceEvery > 0 && iteration % opts.traceEvery == 0) {
            showFrame(descent.getPoint(), std::format("ePlace iteration {}", iteration));
        }
        prepareNextStep(wirelength.getHpwl() - lastHpwl);
    }
    if (opts.reportEvery > 0) {
        table.emit();
    }
    ktlog.echo("ePlace: {} iterations, {} evaluations, HPWL {:.6e}, overflow {:.4f}", iteration,
               numEvaluations, wirelength.getHpwl(), overflow);
    showFrame(descent.getPoint(), "Spread placement");
    return getSolution(descent.getPoint());
}

Solution runEplace(const ktDM &db, const EplaceOptions &options, const ProgressHooks &hooks) {
    const bool isQuadratic = options.start == "quadratic";
    return EplacePlacer(db, options, hooks,
                        isQuadratic ? simpl::getQuadraticPlacement(db) : getCenteredPlacement(db))
        .run();
}

Solution placeClusters(const ktDM &db, const EplaceOptions &options, const ProgressHooks &hooks) {
    EplaceOptions clusterOptions = options;
    clusterOptions.targetOverflow = options.clusterOverflow;
    return runEplace(db, clusterOptions, hooks);
}

Solution resumeEplace(const ktDM &db, const EplaceOptions &options, const ProgressHooks &hooks) {
    return EplacePlacer(db, options, hooks, db.getSolution()).run();
}

}  // namespace ktplace::eplace
