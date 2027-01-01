#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct FastdpOptions {
    static constexpr Component component = Component::FastDp;

    std::size_t reorderWindow = 8;
    std::size_t maxIterations = 20;
    double minImprovement = 2e-4;
    std::size_t parallelBatch = 4096;

    bool globalSwap = true;
    bool localReorder = true;
    bool clustering = true;
    std::size_t rowReach = 16;
    std::size_t cellReach = 32;
    std::size_t verifiedCandidates = 3;
    std::size_t windowReach = 8;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("window", &FastdpOptions::reorderWindow,
                   "neighbouring cells whose best order is searched at once, at most 10"),
            option("max_iterations", &FastdpOptions::maxIterations, "most passes"),
            option("min_improvement", &FastdpOptions::minImprovement,
                   "stop when a pass gains less than this share of the wirelength"),
            option("parallel_batch", &FastdpOptions::parallelBatch,
                   "cells whose moves are searched at the same time"),
        };
    }
};

}  // namespace ktplace
