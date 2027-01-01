#pragma once

#include "solver/conjugateGradient/kt_sparseSystem.h"

#include <cstddef>
#include <functional>
#include <vector>

namespace ktplace::solver {

class ConjugateGradient {
public:
    ConjugateGradient(const SparseSystem &system, std::vector<double> &solution);

    void step();
    [[nodiscard]] bool isDone(double tolerance) const noexcept {
        return stopped || !(residual > tolerance);
    }
    [[nodiscard]] double getResidual() const noexcept {
        return residual;
    }

private:
    const SparseSystem &sys;
    std::vector<double> &x;
    std::vector<double> r;
    std::vector<double> z;
    std::vector<double> p;
    std::vector<double> ap;
    double rhsNorm = 0.0;
    double rho = 0.0;
    double residual = 0.0;
    bool stopped = false;
};

struct Residuals {
    double x = 0.0;
    double y = 0.0;
};

using IterateObserver =
    std::function<void(std::size_t iterate, const Residuals &residuals, bool last)>;

Residuals solveBothAxes(const SparseSystem &sysX, std::vector<double> &x, const SparseSystem &sysY,
                        std::vector<double> &y, double tolerance, std::size_t maxIterations,
                        const IterateObserver &observe = {});

}  // namespace ktplace::solver
