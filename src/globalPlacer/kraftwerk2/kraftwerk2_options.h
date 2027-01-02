#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct Kraftwerk2Options {
    static constexpr Component component = Component::Kraftwerk2;

    std::size_t binsPerAxis = 0;
    std::size_t initIters = 5;
    std::size_t maxIters = 1000;
    double targetOverlap = 0.2;
    double targetMovement = 8.0;
    double targetDensity = 1.0;
    bool spaceAroundFixed = false;
    double largeModuleArea = 50.0;
    double cgTol = 1e-3;
    std::size_t cgMaxIter = 150;
    double restSpringShare = 1e-4;
    double shortestSpring = 2.0;
    std::size_t stallIters = 8;
    std::size_t traceEvery = 2;
    std::size_t reportEvery = 5;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("grid", &Kraftwerk2Options::binsPerAxis,
                   "bins along each axis of the potential; 0 makes them as large as a cell"),
            option("init_iters", &Kraftwerk2Options::initIters,
                   "rounds of the initial placement, without any spreading"),
            option("iters", &Kraftwerk2Options::maxIters, "most iterations"),
            option("overlap", &Kraftwerk2Options::targetOverlap,
                   "stop once the overlap is below this share of the cell area"),
            option("stall_iters", &Kraftwerk2Options::stallIters,
                   "stop when the overlap has not fallen for this many iterations; 0, as in the "
                   "paper, never does"),
            option("movement", &Kraftwerk2Options::targetMovement,
                   "target movement per iteration in average cell sizes: larger is faster, smaller "
                   "is better"),
            option("density", &Kraftwerk2Options::targetDensity,
                   "target density; 0 spreads the cells over the whole chip"),
            option("space_around_fixed", &Kraftwerk2Options::spaceAroundFixed,
                   "the cells spread into the free space around the movable cells; 1, as in the "
                   "paper, adds the space around the fixed ones"),
            option("large_area", &Kraftwerk2Options::largeModuleArea,
                   "a cell counts as large from this many average cell areas"),
            option("cg_tol", &Kraftwerk2Options::cgTol,
                   "residual at which the linear solver stops"),
            option("cg_iters", &Kraftwerk2Options::cgMaxIter,
                   "most iterations of the linear solver"),
            option("trace_every", &Kraftwerk2Options::traceEvery,
                   "a picture every so many iterations; 0 for none"),
            option("report_every", &Kraftwerk2Options::reportEvery,
                   "a row of the convergence table every so many iterations; 0 for no table"),
        };
    }
};

}  // namespace ktplace
