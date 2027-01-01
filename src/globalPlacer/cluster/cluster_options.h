#pragma once

#include "util/kt_configMgr.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <tuple>

namespace ktplace {

struct ClusterOptions {
    static constexpr Component component = Component::Cluster;
    static constexpr std::array<std::string_view, 3> algorithms{"none", "louvain", "leiden"};

    std::string algorithm = "none";
    double cellsPerCluster = 8.0;
    double areaLimit = 2.0;
    std::size_t largestNet = 32;
    double resolution = 1.0;
    std::size_t maxLevels = 8;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("algorithm", &ClusterOptions::algorithm,
                   "place clusters of connected cells first, found with this algorithm, then the "
                   "cells from there",
                   algorithms),
            option("cells_per_cluster", &ClusterOptions::cellsPerCluster,
                   "stop joining clusters when they hold this many cells on average"),
            option("area_limit", &ClusterOptions::areaLimit,
                   "area of the largest cluster, as a multiple of cells_per_cluster average cells"),
            option("largest_net", &ClusterOptions::largestNet,
                   "nets of more pins do not count as a connection"),
            option("resolution", &ClusterOptions::resolution, "higher gives smaller clusters"),
        };
    }
};

}  // namespace ktplace
