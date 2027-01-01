#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace ktplace::solver {

struct WeightedEdge {
    std::uint32_t from = 0;
    std::uint32_t to = 0;
    double weight = 0.0;
};

enum class CommunityMethod : std::uint8_t { Louvain, Leiden };

struct CommunityLimits {
    double largestSize = std::numeric_limits<double>::infinity();
    std::size_t enoughCommunities = 1;
    std::size_t maxLevels = 8;
    double resolution = 1.0;
};

[[nodiscard]] std::vector<std::uint32_t> getCommunities(std::vector<double> nodeSizes,
                                                        std::span<const WeightedEdge> edges,
                                                        CommunityMethod method,
                                                        const CommunityLimits &limits);

}  // namespace ktplace::solver
