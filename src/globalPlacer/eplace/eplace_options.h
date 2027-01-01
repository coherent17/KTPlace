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
            option("grid", &EplaceOptions::binsPerAxis),
            option("iters", &EplaceOptions::maxIters),
            option("density", &EplaceOptions::targetDensity),
            option("overflow", &EplaceOptions::targetOverflow),
            option("seed", &EplaceOptions::seed),
            option("first_weight", &EplaceOptions::firstWeight),
            option("growth", &EplaceOptions::weightGrowth),
            option("trace_every", &EplaceOptions::traceEvery),
            option("report_every", &EplaceOptions::reportEvery),
        };
    }
};

}  // namespace ktplace
