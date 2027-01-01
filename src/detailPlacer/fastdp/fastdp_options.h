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
    bool verticalSwap = true;
    bool localReorder = true;
    bool clustering = true;
    std::size_t globalRows = 32;
    std::size_t globalReach = 32;
    std::size_t verticalReach = 3;
    double verticalRange = 20.0;
    std::size_t verifiedCandidates = 3;
    std::size_t windowReach = 8;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("window", &FastdpOptions::reorderWindow),
            option("max_iterations", &FastdpOptions::maxIterations),
            option("min_improvement", &FastdpOptions::minImprovement),
            option("parallel_batch", &FastdpOptions::parallelBatch),
        };
    }
};

}  // namespace ktplace
