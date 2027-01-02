#include "globalPlacer/kraftwerk2/kraftwerk2.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_grid.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"
#include "solver/conjugateGradient/kt_conjugateGradient.h"
#include "solver/conjugateGradient/kt_sparseSystem.h"
#include "solver/poisson/kt_poissonSolver.h"
#include "util/kt_log.h"
#include "util/kt_parallel.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <numeric>
#include <oneapi/tbb/parallel_invoke.h>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::kraftwerk2 {

namespace {

constexpr std::size_t notMovable = std::numeric_limits<std::size_t>::max();

using solver::PoissonSolver;
using solver::SparseSystem;

struct Density {
    std::vector<float> charge;
    double overlap = 0.0;
};

struct Progress {
    std::size_t iteration = 0;
    double hpwl = 0.0;
    double overlap = 0.0;
    double movement = 0.0;
    double weightScale = 0.0;
};

struct Spreading {
    std::vector<Progress> progress;
    std::size_t iterations = 0;
    double overlap = 1.0;
    std::string stopReason = "iteration limit";
};

}  // namespace

class Kraftwerk2Placer {
public:
    Kraftwerk2Placer(const ktDM &database, const ProgressHooks &callbacks);

    void place(const Kraftwerk2Options &options);

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

private:
    void buildSystem(bool horizontal, bool withRhs, SparseSystem &sys) const;
    void buildSystems(bool withRhs);
    void placeInitially();
    void clampToDie();
    [[nodiscard]] BBox getBox(std::size_t c) const {
        return BBox::of(solution.x[c], solution.y[c], graph.getCell(c).width,
                        graph.getCell(c).height);
    }
    void solveSystems(std::vector<double> &x, std::vector<double> &y) const;
    void measureCells();
    void buildGrid();
    [[nodiscard]] double getModuleDensity(double area) const;
    [[nodiscard]] double getTotalDemand() const;
    void setModuleDensities();
    [[nodiscard]] Spreading spread();
    void solveMove(const Density &density, std::vector<double> &dx, std::vector<double> &dy);
    [[nodiscard]] double getRestSpring(const SparseSystem &sys) const;
    [[nodiscard]] double moveCells(const std::vector<double> &dx, const std::vector<double> &dy);
    void report(const Spreading &spreading) const;
    [[nodiscard]] std::vector<double> getCover(std::vector<double> ofFixedCells,
                                               auto &&getDensityOf) const;
    [[nodiscard]] double getOverlap(const std::vector<double> &cover) const;
    [[nodiscard]] std::vector<double> getSupply(const std::vector<double> &cover,
                                                double demand) const;
    [[nodiscard]] Density getDensity() const;

    const ktDM &db;
    const ProgressHooks &hooks;
    const Graph &graph = db.getGraph();
    const PinsByCell pinsByCell = PinsByCell(graph);
    const std::vector<std::size_t> cells = db.getMovableCells();
    std::vector<std::size_t> indexOfCell;
    const std::vector<BBox> fixedBoxes = db.getFixedCellBoxes();
    const BBox die = db.getDie();
    Solution solution = db.getSolution();
    Kraftwerk2Options opts;
    std::unique_ptr<PoissonSolver> potential;
    std::unique_ptr<BinGrid> grid;
    std::vector<double> moduleDensity;
    std::vector<double> fixedDemand;
    std::vector<double> fixedCover;
    std::vector<double> fixedInside;
    std::vector<double> moveWeight;
    SparseSystem sysX;
    SparseSystem sysY;
    double averageArea = 1.0;
    double averageSize = 1.0;
    double targetMovement = 1.0;
    double supplyDensity = 1.0;
    double floorX = 1.0;
    double floorY = 1.0;
    double hpwlInitial = 0.0;
};

Kraftwerk2Placer::Kraftwerk2Placer(const ktDM &database, const ProgressHooks &callbacks)
    : db(database), hooks(callbacks), indexOfCell(database.getNumCells(), notMovable) {
    for (std::size_t i = 0; i < cells.size(); ++i) {
        indexOfCell[cells[i]] = i;
    }
}

void Kraftwerk2Placer::buildSystem(bool horizontal, bool withRhs, SparseSystem &sys) const {
    const std::size_t m = cells.size();
    const std::size_t numNets = graph.getNumNets();
    const std::vector<double> &position = horizontal ? solution.x : solution.y;
    const auto getOffset = [horizontal](const Pin &pin) {
        return horizontal ? pin.offset.x : pin.offset.y;
    };
    std::vector<double> coord(graph.getNumPins());
    std::vector<std::uint32_t> lowest(numNets, 0);
    std::vector<std::uint32_t> highest(numNets, 0);
    parallelFor(numNets, [&](std::size_t k) {
        const std::span<const Pin> pins = graph.getNetPins(k);
        double *at = coord.data() + graph.getFirstPin(k);
        std::uint32_t lo = 0;
        std::uint32_t hi = 0;
        for (std::uint32_t q = 0; q < pins.size(); ++q) {
            at[q] = position[pins[q].cellId] + getOffset(pins[q]);
            lo = at[q] < at[lo] ? q : lo;
            hi = at[q] >= at[hi] ? q : hi;
        }
        lowest[k] = lo;
        highest[k] = hi;
    });
    const double lengthFloor = horizontal ? floorX : floorY;
    const auto forEachEdge = [&](std::size_t cell, auto &&visit) {
        for (const std::uint32_t id : pinsByCell.getPinIds(cells[cell])) {
            const std::size_t k = graph.getPin(id).netId;
            const std::size_t q = id - graph.getFirstPin(k);
            const std::span<const Pin> pins = graph.getNetPins(k);
            const std::size_t p = pins.size();
            if (p < 2) {
                continue;
            }
            const double *at = coord.data() + graph.getFirstPin(k);
            const double base = graph.getNet(k).weight * 2.0 / static_cast<double>(p - 1);
            const double ownOffset = getOffset(pins[q]);
            const auto edge = [&](std::size_t other) {
                const std::size_t neighbour = indexOfCell[pins[other].cellId];
                if (neighbour == cell) {
                    return;
                }
                const double w = base / std::max(std::abs(at[q] - at[other]), lengthFloor);
                const double end = neighbour == notMovable ? at[other] : getOffset(pins[other]);
                visit(neighbour, w, end - ownOffset);
            };
            if (q == lowest[k] || q == highest[k]) {
                for (std::size_t other = 0; other < p; ++other) {
                    if (other != q) {
                        edge(other);
                    }
                }
            } else {
                edge(lowest[k]);
                edge(highest[k]);
            }
        }
    };
    sys.rowPtr.assign(m + 1, 0);
    parallelFor(m, [&](std::size_t i) {
        std::size_t count = 0;
        forEachEdge(i, [&](std::size_t neighbour, double, double) {
            count += neighbour != notMovable ? 1 : 0;
        });
        sys.rowPtr[i + 1] = count;
    });
    std::partial_sum(sys.rowPtr.begin(), sys.rowPtr.end(), sys.rowPtr.begin());
    sys.col.resize(sys.rowPtr.back());
    sys.val.resize(sys.rowPtr.back());
    sys.diag.assign(m, 0.0);
    sys.rhs.assign(m, 0.0);
    parallelFor(m, [&](std::size_t i) {
        std::size_t entry = sys.rowPtr[i];
        double diag = 0.0;
        double rhs = 0.0;
        forEachEdge(i, [&](std::size_t neighbour, double w, double pull) {
            diag += w;
            rhs += w * pull;
            if (neighbour != notMovable) {
                sys.col[entry] = static_cast<std::uint32_t>(neighbour);
                sys.val[entry] = -w;
                ++entry;
            }
        });
        sys.diag[i] = diag;
        sys.rhs[i] = withRhs ? rhs : 0.0;
    });
}

void Kraftwerk2Placer::clampToDie() {
    parallelFor(cells.size(), [&](std::size_t i) {
        const std::size_t c = cells[i];
        const Vertex &cell = graph.getCell(c);
        solution.x[c] = std::clamp(solution.x[c], die.lowerLeft.x,
                                   std::max(die.lowerLeft.x, die.upperRight.x - cell.width));
        solution.y[c] = std::clamp(solution.y[c], die.lowerLeft.y,
                                   std::max(die.lowerLeft.y, die.upperRight.y - cell.height));
    });
}

void Kraftwerk2Placer::buildSystems(bool withRhs) {
    const ScopedTimer timer("build systems");
    tbb::parallel_invoke(
        [&] {
            buildSystem(true, withRhs, sysX);
        },
        [&] {
            buildSystem(false, withRhs, sysY);
        });
}

void Kraftwerk2Placer::solveSystems(std::vector<double> &x, std::vector<double> &y) const {
    const ScopedTimer timer("solve");
    solver::solveBothAxes(sysX, x, sysY, y, opts.cgTol, opts.cgMaxIter);
}

void Kraftwerk2Placer::placeInitially() {
    const ScopedTimer timer("initial placement");
    const Point center = die.getCenter();
    for (const std::size_t c : cells) {
        solution.x[c] = center.x - graph.getCell(c).width / 2.0;
        solution.y[c] = center.y - graph.getCell(c).height / 2.0;
    }
    std::vector<double> x(cells.size());
    std::vector<double> y(cells.size());
    for (std::size_t it = 0; it < opts.initIters; ++it) {
        buildSystems(true);
        for (SparseSystem *sys : {&sysX, &sysY}) {
            for (double &value : sys->diag) {
                value = std::max(value, 1e-12);
            }
        }
        for (std::size_t i = 0; i < cells.size(); ++i) {
            x[i] = solution.x[cells[i]];
            y[i] = solution.y[cells[i]];
        }
        solveSystems(x, y);
        for (std::size_t i = 0; i < cells.size(); ++i) {
            solution.x[cells[i]] = x[i];
            solution.y[cells[i]] = y[i];
        }
        clampToDie();
    }
}

std::vector<double> Kraftwerk2Placer::getSupply(const std::vector<double> &cover,
                                                double demand) const {
    const double binArea = grid->getBinArea();
    const double fullBin = opts.targetDensity * binArea;
    if (fullBin * static_cast<double>(cover.size()) <= demand) {
        return std::vector<double>(cover.size(), demand / static_cast<double>(cover.size()));
    }
    std::vector<double> supply(cover.size(), 0.0);
    std::vector<bool> isReached(cover.size(), false);
    std::vector<std::size_t> ring;
    const auto reach = [&](std::size_t b) {
        if (!isReached[b]) {
            isReached[b] = true;
            ring.push_back(b);
        }
    };
    double missing = demand;
    for (std::size_t b = 0; b < cover.size(); ++b) {
        if (cover[b] > 0.0) {
            supply[b] = opts.targetDensity * std::min(cover[b], binArea);
            missing -= supply[b];
            if (opts.spaceAroundFixed || cover[b] > fixedCover[b]) {
                reach(b);
            }
        }
    }
    while (missing > 0.0 && !ring.empty()) {
        double room = 0.0;
        for (const std::size_t b : ring) {
            room += fullBin - supply[b];
        }
        const double share = std::min(1.0, missing / room);
        for (const std::size_t b : ring) {
            supply[b] += share * (fullBin - supply[b]);
        }
        missing = share < 1.0 ? 0.0 : missing - room;
        for (const std::size_t b : std::exchange(ring, {})) {
            grid->visitNeighbours(b, reach);
        }
    }
    return supply;
}

std::vector<double> Kraftwerk2Placer::getCover(std::vector<double> ofFixedCells,
                                               auto &&getDensityOf) const {
    grid->accumulate(
        cells.size(),
        [&](std::size_t i) {
            return getBox(cells[i]);
        },
        getDensityOf, ofFixedCells);
    return ofFixedCells;
}

Density Kraftwerk2Placer::getDensity() const {
    const ScopedTimer timer("density");
    const std::vector<double> cover = getCover(fixedCover, [](std::size_t) {
        return 1.0;
    });
    const std::vector<double> demand =
        supplyDensity == 1.0 ? cover : getCover(fixedDemand, [&](std::size_t i) {
            return moduleDensity[i];
        });
    const std::vector<double> supply =
        getSupply(cover, std::accumulate(demand.begin(), demand.end(), 0.0));
    Density density{.charge = std::vector<float>(demand.size()), .overlap = getOverlap(cover)};
    for (std::size_t b = 0; b < demand.size(); ++b) {
        density.charge[b] = static_cast<float>((demand[b] - supply[b]) / grid->getBinArea());
    }
    return density;
}

double Kraftwerk2Placer::getOverlap(const std::vector<double> &cover) const {
    const double binArea = grid->getBinArea();
    double excess = 0.0;
    for (std::size_t b = 0; b < cover.size(); ++b) {
        excess += std::max(0.0, cover[b] - binArea) - std::max(0.0, fixedCover[b] - binArea);
    }
    return excess / (averageArea * static_cast<double>(cells.size()));
}

void Kraftwerk2Placer::measureCells() {
    double areaSum = 0.0;
    double widthSum = 0.0;
    double heightSum = 0.0;
    for (const std::size_t c : cells) {
        const Vertex &cell = graph.getCell(c);
        areaSum += cell.getArea();
        widthSum += cell.width;
        heightSum += cell.height;
    }
    const auto count = static_cast<double>(cells.size());
    averageArea = areaSum / count;
    averageSize = std::max(1e-9, (widthSum + heightSum) / (2.0 * count));
    floorX = std::max(1e-9, opts.shortestSpring * widthSum / count);
    floorY = std::max(1e-9, opts.shortestSpring * heightSum / count);
    targetMovement = opts.targetMovement * averageSize;
}

void Kraftwerk2Placer::buildGrid() {
    const double bins = std::max(die.getWidth(), die.getHeight()) / averageSize;
    potential = std::make_unique<PoissonSolver>(
        die, opts.binsPerAxis > 0 ? opts.binsPerAxis
                                  : static_cast<std::size_t>(std::clamp(bins, 16.0, 4096.0)));
    grid = std::make_unique<BinGrid>(die, potential->getBins(), potential->getBins());
    fixedInside.assign(fixedBoxes.size(), 0.0);
    fixedCover.assign(grid->size(), 0.0);
    for (std::size_t f = 0; f < fixedBoxes.size(); ++f) {
        grid->rasterize(fixedBoxes[f], [&](std::size_t b, double area) {
            fixedCover[b] += area;
            fixedInside[f] += area;
        });
    }
}

double Kraftwerk2Placer::getModuleDensity(double area) const {
    const double largeArea = opts.largeModuleArea * averageArea;
    if (area < largeArea || !(area > 0.0)) {
        return 1.0;
    }
    return std::sqrt(largeArea / area) * (1.0 - supplyDensity) + supplyDensity;
}

double Kraftwerk2Placer::getTotalDemand() const {
    double total = 0.0;
    for (const std::size_t c : cells) {
        const Vertex &cell = graph.getCell(c);
        total += getModuleDensity(cell.getArea()) * cell.width * cell.height;
    }
    for (std::size_t f = 0; f < fixedBoxes.size(); ++f) {
        total += getModuleDensity(fixedBoxes[f].getArea()) * fixedInside[f];
    }
    return total;
}

void Kraftwerk2Placer::setModuleDensities() {
    if (opts.targetDensity > 0.0) {
        supplyDensity = std::min(1.0, opts.targetDensity);
    } else {
        supplyDensity = 1.0;
        for (int pass = 0; pass < 2; ++pass) {
            supplyDensity = std::min(1.0, getTotalDemand() / die.getArea());
        }
    }
    moduleDensity.resize(cells.size());
    moveWeight.resize(cells.size());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const double area = graph.getCell(cells[i]).getArea();
        moduleDensity[i] = getModuleDensity(area);
        moveWeight[i] = area / (averageArea * averageSize * static_cast<double>(cells.size()));
    }
    fixedDemand.assign(grid->size(), 0.0);
    for (const BBox &box : fixedBoxes) {
        const double density = getModuleDensity(box.getArea());
        grid->rasterize(box, [&](std::size_t b, double area) {
            fixedDemand[b] += density * area;
        });
    }
}

void Kraftwerk2Placer::solveMove(const Density &density, std::vector<double> &dx,
                                 std::vector<double> &dy) {
    {
        const ScopedTimer timer("potential");
        potential->solve(density.charge);
    }
    buildSystems(false);
    const double restX = getRestSpring(sysX);
    const double restY = getRestSpring(sysY);
    parallelFor(cells.size(), [&](std::size_t i) {
        const std::size_t c = cells[i];
        const Vertex &cell = graph.getCell(c);
        const Point gradient = potential->getGradient(
            Point(solution.x[c] + cell.width / 2.0, solution.y[c] + cell.height / 2.0));
        sysX.diag[i] += restX + moveWeight[i];
        sysY.diag[i] += restY + moveWeight[i];
        sysX.rhs[i] = -moveWeight[i] * gradient.x;
        sysY.rhs[i] = -moveWeight[i] * gradient.y;
    });
    solveSystems(dx, dy);
}

double Kraftwerk2Placer::getRestSpring(const SparseSystem &sys) const {
    const double stiffness = getDeterministicSum(cells.size(), [&sys](std::size_t i) {
        return sys.diag[i];
    });
    return opts.restSpringShare * stiffness / static_cast<double>(cells.size());
}

double Kraftwerk2Placer::moveCells(const std::vector<double> &dx, const std::vector<double> &dy) {
    const Solution before = solution;
    parallelFor(cells.size(), [&](std::size_t i) {
        solution.x[cells[i]] += dx[i];
        solution.y[cells[i]] += dy[i];
    });
    clampToDie();
    const double total = getDeterministicSum(cells.size(), [&](std::size_t i) {
        const double ex = solution.x[cells[i]] - before.x[cells[i]];
        const double ey = solution.y[cells[i]] - before.y[cells[i]];
        return std::sqrt(ex * ex + ey * ey);
    });
    return total / static_cast<double>(cells.size());
}

Spreading Kraftwerk2Placer::spread() {
    Spreading result;
    double weightScale = 1.0;
    double leastOverlap = std::numeric_limits<double>::max();
    std::size_t stalledFor = 0;
    std::vector<double> dx(cells.size(), 0.0);
    std::vector<double> dy(cells.size(), 0.0);
    while (result.iterations < opts.maxIters) {
        const Density density = getDensity();
        result.overlap = density.overlap;
        if (density.overlap <= opts.targetOverlap) {
            result.stopReason = std::format("overlap below {}", opts.targetOverlap);
            break;
        }
        stalledFor = density.overlap < leastOverlap ? 0 : stalledFor + 1;
        leastOverlap = std::min(leastOverlap, density.overlap);
        if (opts.stallIters > 0 && stalledFor == opts.stallIters) {
            result.stopReason = "overlap no longer falls";
            break;
        }
        const std::size_t iteration = ++result.iterations;
        solveMove(density, dx, dy);
        const double movement = moveCells(dx, dy);
        const double ratio = targetMovement / std::max(movement, 1e-12);
        const double kappa = 2.0 * ratio * ratio / (ratio * ratio + 1.0);
        for (double &w : moveWeight) {
            w *= kappa;
        }
        weightScale *= kappa;
        if (opts.reportEvery > 0 && iteration % opts.reportEvery == 0) {
            result.progress.push_back(Progress{.iteration = iteration,
                                               .hpwl = db.getHpwl(solution),
                                               .overlap = density.overlap,
                                               .movement = movement,
                                               .weightScale = weightScale});
        }
        if (opts.traceEvery > 0 && iteration % opts.traceEvery == 0) {
            hooks.showFrame(solution, {.note = std::format("Kraftwerk2 iteration {}", iteration),
                                       .overflow = density.overlap});
        }
    }
    return result;
}

void Kraftwerk2Placer::report(const Spreading &spreading) const {
    ReportTable table("Kraftwerk2 convergence");
    table.setHeaders({"iteration", "HPWL", "overlap", "movement", "move weight x"});
    for (const Progress &row : spreading.progress) {
        table.addRow({std::format("{}", row.iteration), std::format("{:.6e}", row.hpwl),
                      std::format("{:.3f}", row.overlap), std::format("{:.3g}", row.movement),
                      std::format("{:.3g}", row.weightScale)});
    }
    table.emit();

    ReportTable summary("Global placement (Kraftwerk2)");
    summary.setHeaders({"metric", "value"});
    summary.addRow({"iterations", std::format("{}", spreading.iterations)});
    summary.addRow({"stopped because", spreading.stopReason});
    summary.addRow({"final overlap", std::format("{:.3f}", spreading.overlap)});
    summary.addRow({"potential grid", std::format("{0}x{0}", potential->getBins())});
    summary.addRow({"target movement", std::format("{:.3g}", targetMovement)});
    summary.addRow({"HPWL after initial placement", std::format("{:.6e}", hpwlInitial)});
    summary.addRow({"HPWL final", std::format("{:.6e}", db.getHpwl(solution))});
    summary.emit();
}

void Kraftwerk2Placer::place(const Kraftwerk2Options &options) {
    opts = options;
    if (cells.empty() || !(die.getWidth() > 0.0) || !(die.getHeight() > 0.0)) {
        return;
    }
    measureCells();
    placeInitially();
    hpwlInitial = db.getHpwl(solution);
    hooks.showFrame(solution, {.note = "Initial placement", .overflow = 1.0});

    buildGrid();
    setModuleDensities();
    const Spreading spreading = spread();
    hooks.showFrame(solution, {.note = "Spread placement", .overflow = spreading.overlap});
    report(spreading);
}

Solution runKraftwerk2(const ktDM &db, const Kraftwerk2Options &options,
                       const ProgressHooks &hooks) {
    if (db.hasFences()) {
        ktlog.warning("Kraftwerk2 does not model fence regions; legalization enforces them");
    }
    Kraftwerk2Placer placer(db, hooks);
    placer.place(options);
    return placer.getSolution();
}

}  // namespace ktplace::kraftwerk2
