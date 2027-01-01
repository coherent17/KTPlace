#pragma once

#include "util/kt_configMgr.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <tuple>

namespace ktplace {

struct SimplOptions {
    static constexpr Component component = Component::Simpl;
    static constexpr std::array<std::string_view, 3> netModels{"star", "b2b", "star_b2b"};
    static constexpr std::array<std::string_view, 3> tracedPlacements{"lss", "lal", "both"};

    std::size_t binsPerAxis = 0;
    double cgTol = 1e-4;
    std::size_t initMaxIters = 5;
    std::string initialNetModel = "star_b2b";
    std::size_t maxIters = 100;
    std::size_t seed = 20240607;
    bool fences = true;
    double densityLimit = 1.0;
    double alphaBase = 0.02;

    std::size_t maxLevel = 20;
    std::size_t minCellsToSplit = 4;
    double cellsPerBin = 5.0;
    double macroPieceRows = 2.0;
    double overfillTolerance = 1.1;
    double initialSpringFloor = 100.0;
    double springFloor = 2.0;
    std::size_t gapReferenceIter = 10;
    double gapRelaxedFrac = 0.25;
    double gapTightFrac = 0.05;
    std::size_t stallIters = 6;
    std::size_t resumedIteration = 20;
    std::size_t resumedIters = 40;
    std::size_t cgMaxIter = 60;
    std::size_t traceEvery = 2;
    std::string traceSeries = "lss";
    std::size_t reportEvery = 5;
    std::size_t cgEvery = 0;
    std::size_t initCgEvery = 4;

    [[nodiscard]] double getDensityLimit() const {
        return std::clamp(densityLimit, 0.05, 1.0);
    }

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option(
                "grid", &SimplOptions::binsPerAxis,
                "bins along each axis for look-ahead legalization; 0 picks about 5 cells per bin"),
            option("cg_tol", &SimplOptions::cgTol, "residual at which the linear solver stops"),
            option("init_iters", &SimplOptions::initMaxIters,
                   "rounds of the initial placement, without any spreading"),
            option("init_net", &SimplOptions::initialNetModel, "net model of the initial placement",
                   netModels),
            option("iters", &SimplOptions::maxIters, "most global placement iterations"),
            option("seed", &SimplOptions::seed, "seed of the random numbers"),
            option("fences", &SimplOptions::fences,
                   "keep the cells of a fence region inside it, and the others out"),
            option("density", &SimplOptions::densityLimit,
                   "most a bin may be filled, from 0.05 to 1"),
            option("alpha_base", &SimplOptions::alphaBase,
                   "how fast the pull towards the spread placement grows"),
            option("trace_every", &SimplOptions::traceEvery,
                   "a picture every so many iterations; 0 for none"),
            option("trace_series", &SimplOptions::traceSeries,
                   "which placement the pictures show: lss is the solver's, lal the look-ahead "
                   "legalized one",
                   tracedPlacements),
            option("report_every", &SimplOptions::reportEvery,
                   "a row of the convergence table every so many iterations; 0 for no table"),
            option("cg_every", &SimplOptions::cgEvery,
                   "a picture every so many solver iterations; 0 for none"),
            option(
                "init_cg_every", &SimplOptions::initCgEvery,
                "a picture every so many solver iterations of the initial placement; 0 for none"),
        };
    }
};

}  // namespace ktplace
