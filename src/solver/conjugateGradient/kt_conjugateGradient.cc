#include "solver/conjugateGradient/kt_conjugateGradient.h"

#include "util/kt_parallel.h"

#include <cmath>
#include <cstddef>
#include <oneapi/tbb/parallel_invoke.h>
#include <vector>

namespace ktplace::solver {

namespace {

struct ResidualSums {
    double rr = 0.0;
    double rz = 0.0;

    [[nodiscard]] ResidualSums operator+(const ResidualSums &other) const {
        return {.rr = rr + other.rr, .rz = rz + other.rz};
    }
};

}  // namespace

ConjugateGradient::ConjugateGradient(const SparseSystem &system, std::vector<double> &solution)
    : sys(system), x(solution), r(system.size()), z(system.size()), ap(system.size()) {
    parallelFor(sys.size(), [&](std::size_t i) {
        r[i] = sys.rhs[i] - sys.getRowProduct(i, x);
        z[i] = r[i] / sys.diag[i];
    });
    rhsNorm = std::sqrt(getDot(sys.rhs, sys.rhs));
    if (!(rhsNorm > 0.0)) {
        stopped = true;
        return;
    }
    p = z;
    rho = getDot(r, z);
    residual = std::sqrt(getDot(r, r)) / rhsNorm;
}

void ConjugateGradient::step() {
    const double curvature = getDeterministicSum(sys.size(), [&](std::size_t i) {
        ap[i] = sys.getRowProduct(i, p);
        return p[i] * ap[i];
    });
    if (!(curvature > 0.0)) {
        stopped = true;
        return;
    }
    const double alpha = rho / curvature;
    const ResidualSums sums = getDeterministicSum(
        sys.size(),
        [&](std::size_t i) {
            x[i] += alpha * p[i];
            r[i] -= alpha * ap[i];
            z[i] = r[i] / sys.diag[i];
            return ResidualSums{.rr = r[i] * r[i], .rz = r[i] * z[i]};
        },
        ResidualSums{});
    residual = std::sqrt(sums.rr) / rhsNorm;
    if (!(sums.rz > 0.0)) {
        stopped = true;
        return;
    }
    const double beta = sums.rz / rho;
    parallelFor(sys.size(), [&](std::size_t i) {
        p[i] = z[i] + beta * p[i];
    });
    rho = sums.rz;
}

Residuals solveBothAxes(const SparseSystem &sysX, std::vector<double> &x, const SparseSystem &sysY,
                        std::vector<double> &y, double tolerance, std::size_t maxIterations,
                        const IterateObserver &observe) {
    ConjugateGradient solverX(sysX, x);
    ConjugateGradient solverY(sysY, y);
    const auto isFinished = [&] {
        return solverX.isDone(tolerance) && solverY.isDone(tolerance);
    };
    const auto advance = [tolerance](ConjugateGradient &solver) {
        if (!solver.isDone(tolerance)) {
            solver.step();
        }
    };
    for (std::size_t it = 0; it < maxIterations && !isFinished(); ++it) {
        tbb::parallel_invoke(
            [&] {
                advance(solverX);
            },
            [&] {
                advance(solverY);
            });
        if (observe) {
            observe(it + 1, Residuals{.x = solverX.getResidual(), .y = solverY.getResidual()},
                    isFinished());
        }
    }
    return {.x = solverX.getResidual(), .y = solverY.getResidual()};
}

}  // namespace ktplace::solver
