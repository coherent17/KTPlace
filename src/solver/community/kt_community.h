#pragma once

#include "util/kt_packedLists.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace ktplace::solver {

struct Neighbour {
    std::uint32_t node = 0;
    double weight = 0.0;
};

struct WeightedGraph {
    std::vector<double> nodeSizes;
    PackedLists<Neighbour> neighbours;
};

enum class CommunityMethod : std::uint8_t { Louvain, Leiden };

struct CommunityLimits {
    double largestSize = std::numeric_limits<double>::infinity();
    std::size_t enoughCommunities = 1;
    std::size_t maxLevels = 8;
    double resolution = 1.0;
};

[[nodiscard]] std::vector<std::uint32_t> getCommunities(WeightedGraph graph, CommunityMethod method,
                                                        const CommunityLimits &limits);

}  // namespace ktplace::solver
