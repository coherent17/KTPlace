#include "globalPlacer/kraftwerk2/kraftwerk2.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_grid.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"
#include "solver/kt_conjugateGradient.h"
#include "solver/kt_poissonSolver.h"
#include "solver/kt_sparseSystem.h"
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
    std::vector<double> charge;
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
    Kraftwerk2Placer(const ktDM &database, FrameHook frameHook);

    void place(const Kraftwerk2Options &options);

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

private:
    void buildSystem(bool horizontal, bool withRhs, SparseSystem &sys) const;
    void placeInitially();
    void clampToDie();
    [[nodiscard]] BBox getBox(std::size_t c) const {
        return BBox::of(solution.x[c], solution.y[c], graph.getCell(c).width,
                        graph.getCell(c).height);
    }
    void solveSystems(std::vector<double> &x, std::vector<double> &y) const;
    void measureCells();
    void buildGrids();
    [[nodiscard]] double getModuleDensity(double area) const;
    [[nodiscard]] double getTotalDemand() const;
    void setModuleDensities();
    [[nodiscard]] Spreading spread();
    void solveMove(const Density &density, std::vector<double> &dx, std::vector<double> &dy);
    [[nodiscard]] double getRestSpring(const SparseSystem &sys) const;
    [[nodiscard]] double moveCells(const std::vector<double> &dx, const std::vector<double> &dy);
    void report(const Spreading &spreading, double seconds) const;
    [[nodiscard]] double getOverlap() const;
    [[nodiscard]] std::vector<double> getSupply(const std::vector<double> &demand) const;
    [[nodiscard]] Density getDensity() const;
    void writeFrame(const std::string &note, std::size_t step, double overlap) const;

    const ktDM &db;
    FrameHook onFrame;
    const Graph &graph = db.getGraph();
    const PinsByCell pinsByCell = PinsByCell(graph);
    const std::vector<std::size_t> cells = db.getMovableCells();
    std::vector<std::size_t> indexOfCell;
    const std::vector<BBox> fixedBoxes = db.getFixedCellBoxes();
    const BBox die = db.getPlacementDieBox();
    Solution solution = db.getSolution();
    Kraftwerk2Options opts;
    std::unique_ptr<PoissonSolver> potential;
    std::unique_ptr<BinGrid> densityGrid;
    std::unique_ptr<BinGrid> overlapGrid;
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

Kraftwerk2Placer::Kraftwerk2Placer(const ktDM &database, FrameHook frameHook)
    : db(database), onFrame(std::move(frameHook)), indexOfCell(database.getNumCells(), notMovable) {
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

void Kraftwerk2Placer::solveSystems(std::vector<double> &x, std::vector<double> &y) const {
    solver::solveBothAxes(sysX, x, sysY, y, opts.cgTol, opts.cgMaxIter);
}

void Kraftwerk2Placer::placeInitially() {
    const Point center = die.getCenter();
    for (const std::size_t c : cells) {
        solution.x[c] = center.x - graph.getCell(c).width / 2.0;
        solution.y[c] = center.y - graph.getCell(c).height / 2.0;
    }
    std::vector<double> x(cells.size());
    std::vector<double> y(cells.size());
    for (std::size_t it = 0; it < opts.initIters; ++it) {
        tbb::parallel_invoke(
            [&] {
                buildSystem(true, true, sysX);
            },
            [&] {
                buildSystem(false, true, sysY);
            });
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

std::vector<double> Kraftwerk2Placer::getSupply(const std::vector<double> &demand) const {
    const std::size_t n = potential->getBins();
    const double binArea = potential->getBinWidth() * potential->getBinHeight();
    const double total = std::accumulate(demand.begin(), demand.end(), 0.0);
    const double chipArea = static_cast<double>(n * n) * binArea;
    const double density = opts.targetDensity;
    if (!(density > 0.0) || density * chipArea <= total) {
        return std::vector<double>(n * n, total / static_cast<double>(n * n));
    }

    constexpr std::size_t unreached = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> ring(n * n, unreached);
    std::vector<std::size_t> queue;
    for (std::size_t b = 0; b < demand.size(); ++b) {
        if (demand[b] > 0.0) {
            ring[b] = 0;
            queue.push_back(b);
        }
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::size_t b = queue[head];
        const std::size_t i = b % n;
        const std::size_t j = b / n;
        for (std::size_t nj = j == 0 ? 0 : j - 1; nj <= std::min(n - 1, j + 1); ++nj) {
            for (std::size_t ni = i == 0 ? 0 : i - 1; ni <= std::min(n - 1, i + 1); ++ni) {
                const std::size_t next = nj * n + ni;
                if (ring[next] == unreached) {
                    ring[next] = ring[b] + 1;
                    queue.push_back(next);
                }
            }
        }
    }
    std::vector<double> capacity;
    for (const std::size_t r : ring) {
        if (r >= capacity.size()) {
            capacity.resize(r + 1, 0.0);
        }
        capacity[r] += density * binArea;
    }
    double filled = 0.0;
    std::size_t last = 0;
    while (filled + capacity[last] < total) {
        filled += capacity[last];
        ++last;
    }
    const double fraction = (total - filled) / capacity[last];
    std::vector<double> supply(n * n, 0.0);
    for (std::size_t b = 0; b < supply.size(); ++b) {
        if (ring[b] < last) {
            supply[b] = density * binArea;
        } else if (ring[b] == last) {
            supply[b] = fraction * density * binArea;
        }
    }
    return supply;
}

Density Kraftwerk2Placer::getDensity() const {
    const std::size_t n = potential->getBins();
    const double binArea = potential->getBinWidth() * potential->getBinHeight();
    std::vector<double> demand = fixedDemand;
    densityGrid->accumulate(
        cells.size(),
        [&](std::size_t i) {
            return getBox(cells[i]);
        },
        [&](std::size_t i) {
            return moduleDensity[i];
        },
        demand);
    const std::vector<double> supply = getSupply(demand);
    Density out;
    out.charge.resize(n * n);
    for (std::size_t b = 0; b < out.charge.size(); ++b) {
        out.charge[b] = (demand[b] - supply[b]) / binArea;
    }
    out.overlap = getOverlap();
    return out;
}

double Kraftwerk2Placer::getOverlap() const {
    std::vector<double> covered = fixedCover;
    overlapGrid->accumulate(
        cells.size(),
        [&](std::size_t i) {
            return getBox(cells[i]);
        },
        [](std::size_t) {
            return 1.0;
        },
        covered);
    const double binArea = overlapGrid->getBinArea();
    double excess = 0.0;
    for (std::size_t b = 0; b < covered.size(); ++b) {
        excess += std::max(0.0, covered[b] - binArea) - std::max(0.0, fixedCover[b] - binArea);
    }
    return excess / (averageArea * static_cast<double>(cells.size()));
}

void Kraftwerk2Placer::writeFrame(const std::string &note, std::size_t step, double overlap) const {
    if (!onFrame) {
        return;
    }
    FrameInfo info;
    info.note = note;
    info.step = step;
    info.numSteps = opts.maxIters;
    info.hpwl = db.getHpwl(solution);
    info.hpwlInitial = hpwlInitial;
    info.overflow = overlap;
    info.mandatory = step == 0;
    onFrame(solution, info);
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
    floorX = std::max(1e-9, widthSum / count);
    floorY = std::max(1e-9, heightSum / count);
    averageSize = (floorX + floorY) / 2.0;
    targetMovement = opts.targetMovement * averageSize;
}

void Kraftwerk2Placer::buildGrids() {
    const auto autoBins =
        static_cast<std::size_t>(std::sqrt(static_cast<double>(cells.size())) / 2.0);
    potential = std::make_unique<PoissonSolver>(
        die, opts.binsPerAxis > 0 ? opts.binsPerAxis : std::clamp<std::size_t>(autoBins, 16, 512));
    densityGrid = std::make_unique<BinGrid>(die, potential->getBins(), potential->getBins());
    const auto getOverlapBins = [this](double length) {
        return std::clamp<std::size_t>(static_cast<std::size_t>(length / averageSize), 1, 2048);
    };
    overlapGrid = std::make_unique<BinGrid>(die, getOverlapBins(die.getWidth()),
                                            getOverlapBins(die.getHeight()));
    fixedInside.assign(fixedBoxes.size(), 0.0);
    fixedCover.assign(overlapGrid->size(), 0.0);
    for (std::size_t f = 0; f < fixedBoxes.size(); ++f) {
        overlapGrid->rasterize(fixedBoxes[f], [&](std::size_t b, double area) {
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
    fixedDemand.assign(densityGrid->size(), 0.0);
    for (const BBox &box : fixedBoxes) {
        const double density = getModuleDensity(box.getArea());
        densityGrid->rasterize(box, [&](std::size_t b, double area) {
            fixedDemand[b] += density * area;
        });
    }
}

void Kraftwerk2Placer::solveMove(const Density &density, std::vector<double> &dx,
                                 std::vector<double> &dy) {
    potential->solve(density.charge);
    tbb::parallel_invoke(
        [&] {
            buildSystem(true, false, sysX);
        },
        [&] {
            buildSystem(false, false, sysY);
        });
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
        if (stalledFor == opts.stallIters) {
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
            writeFrame(std::format("Kraftwerk2 iteration {}", iteration), iteration,
                       density.overlap);
        }
    }
    return result;
}

void Kraftwerk2Placer::report(const Spreading &spreading, double seconds) const {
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
    summary.addRow({"seconds", std::format("{:.3f}", seconds)});
    summary.emit();
}

void Kraftwerk2Placer::place(const Kraftwerk2Options &options) {
    const ScopedTimer timer("kraftwerk2");
    opts = options;
    if (cells.empty() || !(die.getWidth() > 0.0) || !(die.getHeight() > 0.0)) {
        return;
    }
    measureCells();
    placeInitially();
    hpwlInitial = db.getHpwl(solution);
    writeFrame("Initial placement", 0, 1.0);

    buildGrids();
    setModuleDensities();
    const Spreading spreading = spread();
    writeFrame("Global placement - Kraftwerk2", spreading.iterations, spreading.overlap);
    report(spreading, timer.getElapsedSeconds());
}

Solution runKraftwerk2(const ktDM &db, const Kraftwerk2Options &options,
                       const ProgressHooks &hooks) {
    if (db.hasFences()) {
        ktlog.warning("Kraftwerk2 does not model fence regions; legalization enforces them");
    }
    Kraftwerk2Placer placer(db, hooks.onFrame);
    placer.place(options);
    return placer.getSolution();
}

}  // namespace ktplace::kraftwerk2
