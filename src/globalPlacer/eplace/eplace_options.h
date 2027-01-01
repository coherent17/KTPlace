#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct EplaceOptions {
    static constexpr Component component = Component::Eplace;

    std::size_t binsPerAxis = 0;
    std::size_t enoughBins = 1024;
    std::size_t maxIters = 3000;
    double targetDensity = 0.97;
    double targetOverflow = 0.07;
    std::size_t seed = 20240607;
    double seedSpread = 1e-3;
    double firstWeight = 0.01;
    double weightGrowth = 1.015;
    double maxPushPerPull = 100.0;
    double chargeWeight = 4.0;
    double backtrackShare = 0.95;
    std::size_t maxAttempts = 10;
    std::size_t traceEvery = 10;
    std::size_t reportEvery = 50;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("grid", &EplaceOptions::binsPerAxis,
                   "density bins along each axis; 0 picks them from the number of cells"),
            option("iters", &EplaceOptions::maxIters, "most iterations"),
            option("density", &EplaceOptions::targetDensity, "most a bin may be filled"),
            option("overflow", &EplaceOptions::targetOverflow,
                   "stop when this share of the cell area is still in overfull bins"),
            option("seed", &EplaceOptions::seed, "seed of the random numbers"),
            option("first_weight", &EplaceOptions::firstWeight,
                   "push of the density over pull of the nets at the start"),
            option("growth", &EplaceOptions::weightGrowth,
                   "factor on the push per iteration; closer to 1 is slower and a little shorter"),
            option("trace_every", &EplaceOptions::traceEvery,
                   "a picture every so many iterations; 0 for none"),
            option("report_every", &EplaceOptions::reportEvery,
                   "a row of the progress table every so many iterations; 0 for no table"),
        };
    }
};

}  // namespace ktplace
