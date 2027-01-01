#include "solver/community/kt_community.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <numeric>
#include <span>
#include <utility>
#include <vector>

namespace ktplace::solver {

namespace {

constexpr double leastGain = 1e-12;
constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();

struct Neighbour {
    std::uint32_t node = 0;
    double weight = 0.0;
};

struct Network {
    std::vector<double> sizes;
    std::vector<double> degrees = {};
    std::vector<std::size_t> firstNeighbour{0};
    std::vector<Neighbour> neighbours = {};

    [[nodiscard]] std::uint32_t getNumNodes() const {
        return static_cast<std::uint32_t>(sizes.size());
    }
    [[nodiscard]] std::span<const Neighbour> getNeighbours(std::uint32_t node) const {
        return std::span(neighbours)
            .subspan(firstNeighbour[node], firstNeighbour[node + 1] - firstNeighbour[node]);
    }
};

struct Partition {
    std::vector<std::uint32_t> communityOf;
    std::vector<double> sizes;
    std::vector<double> degrees;
    std::vector<std::uint32_t> numMembers;

    explicit Partition(std::size_t numCommunities)
        : sizes(numCommunities), degrees(numCommunities), numMembers(numCommunities) {}

    void join(std::uint32_t node, std::uint32_t community, const Network &network) {
        communityOf[node] = community;
        sizes[community] += network.sizes[node];
        degrees[community] += network.degrees[node];
        ++numMembers[community];
    }
    void leave(std::uint32_t node, const Network &network) {
        const std::uint32_t community = communityOf[node];
        sizes[community] -= network.sizes[node];
        degrees[community] -= network.degrees[node];
        --numMembers[community];
    }
    [[nodiscard]] std::size_t getNumCommunities() const {
        return numMembers.size() - static_cast<std::size_t>(std::ranges::count(numMembers, 0U));
    }
};

class WeightsToCommunities {
public:
    explicit WeightsToCommunities(std::size_t numCommunities) : weights(numCommunities) {}

    void add(std::uint32_t community, double weight) {
        if (weights[community] == 0.0) {
            touched.push_back(community);
        }
        weights[community] += weight;
    }
    [[nodiscard]] double operator[](std::uint32_t community) const {
        return weights[community];
    }
    [[nodiscard]] std::span<const std::uint32_t> getCommunities() const {
        return touched;
    }
    void clear() {
        for (const std::uint32_t community : touched) {
            weights[community] = 0.0;
        }
        touched.clear();
    }

private:
    std::vector<double> weights;
    std::vector<std::uint32_t> touched;
};

Network getNetwork(std::vector<double> sizes, std::span<const WeightedEdge> edges) {
    Network network{.sizes = std::move(sizes)};
    const std::size_t numNodes = network.sizes.size();
    std::vector<std::size_t> firstEdge(numNodes + 1);
    for (const auto &[from, to, weight] : edges) {
        ++firstEdge[from + 1];
        ++firstEdge[to + 1];
    }
    std::partial_sum(firstEdge.begin(), firstEdge.end(), firstEdge.begin());
    std::vector<Neighbour> ends(firstEdge.back());
    std::vector<std::size_t> next(firstEdge.begin(), firstEdge.end() - 1);
    for (const auto &[from, to, weight] : edges) {
        ends[next[from]++] = {.node = to, .weight = weight};
        ends[next[to]++] = {.node = from, .weight = weight};
    }
    std::vector<std::size_t> numNeighbours(numNodes + 1);
    network.degrees.resize(numNodes);
    parallelFor(numNodes, [&](std::size_t node) {
        const auto own =
            std::span(ends).subspan(firstEdge[node], firstEdge[node + 1] - firstEdge[node]);
        std::ranges::stable_sort(own, {}, &Neighbour::node);
        std::size_t last = 0;
        for (const auto &[neighbour, weight] : own) {
            network.degrees[node] += weight;
            if (numNeighbours[node + 1] > 0 && own[last].node == neighbour) {
                own[last].weight += weight;
            } else {
                last = numNeighbours[node + 1]++;
                own[last] = {.node = neighbour, .weight = weight};
            }
        }
    });
    std::partial_sum(numNeighbours.begin(), numNeighbours.end(), numNeighbours.begin());
    network.neighbours.resize(numNeighbours.back());
    parallelFor(numNodes, [&](std::size_t node) {
        const auto first = ends.begin() + static_cast<std::ptrdiff_t>(firstEdge[node]);
        std::copy_n(first, numNeighbours[node + 1] - numNeighbours[node],
                    network.neighbours.begin() + static_cast<std::ptrdiff_t>(numNeighbours[node]));
    });
    network.firstNeighbour = std::move(numNeighbours);
    return network;
}

Network getMerged(const Network &network, std::span<const std::uint32_t> newNodeOf,
                  std::size_t numNewNodes) {
    Network merged{.sizes = std::vector<double>(numNewNodes),
                   .degrees = std::vector<double>(numNewNodes)};
    std::vector<std::vector<std::uint32_t>> members(numNewNodes);
    for (std::uint32_t node = 0; node < network.getNumNodes(); ++node) {
        merged.sizes[newNodeOf[node]] += network.sizes[node];
        merged.degrees[newNodeOf[node]] += network.degrees[node];
        members[newNodeOf[node]].push_back(node);
    }
    WeightsToCommunities weights(numNewNodes);
    for (std::uint32_t newNode = 0; newNode < numNewNodes; ++newNode) {
        for (const std::uint32_t member : members[newNode]) {
            for (const auto &[neighbour, weight] : network.getNeighbours(member)) {
                if (newNodeOf[neighbour] != newNode) {
                    weights.add(newNodeOf[neighbour], weight);
                }
            }
        }
        for (const std::uint32_t neighbour : weights.getCommunities()) {
            merged.neighbours.push_back({.node = neighbour, .weight = weights[neighbour]});
        }
        weights.clear();
        merged.firstNeighbour.push_back(merged.neighbours.size());
    }
    return merged;
}

Partition getPartition(const Network &network, std::vector<std::uint32_t> communityOf) {
    Partition partition(network.sizes.size());
    partition.communityOf = std::move(communityOf);
    for (std::uint32_t node = 0; node < network.getNumNodes(); ++node) {
        partition.join(node, partition.communityOf[node], network);
    }
    return partition;
}

Partition getSingletons(const Network &network) {
    std::vector<std::uint32_t> communityOf(network.sizes.size());
    std::ranges::iota(communityOf, 0U);
    return getPartition(network, std::move(communityOf));
}

std::size_t numberFromZero(std::vector<std::uint32_t> &ids) {
    std::vector<std::uint32_t> numberOf(ids.empty() ? 0 : std::ranges::max(ids) + 1, none);
    std::uint32_t count = 0;
    for (std::uint32_t &id : ids) {
        if (numberOf[id] == none) {
            numberOf[id] = count++;
        }
        id = numberOf[id];
    }
    return count;
}

class CommunitySearch {
public:
    CommunitySearch(const Network &weightedNetwork, const CommunityLimits &communityLimits)
        : network(weightedNetwork),
          limits(communityLimits),
          totalDegree(std::accumulate(network.degrees.begin(), network.degrees.end(), 0.0)),
          weights(network.sizes.size()) {}

    bool moveNodes(Partition &partition);
    [[nodiscard]] Partition getRefined(const Partition &partition);

private:
    template <typename IsCandidate>
    std::uint32_t getBestCommunity(std::uint32_t node, const Partition &partition,
                                   IsCandidate isCandidate);

    const Network &network;
    const CommunityLimits &limits;
    double totalDegree;
    WeightsToCommunities weights;
};

template <typename IsCandidate>
std::uint32_t CommunitySearch::getBestCommunity(std::uint32_t node, const Partition &partition,
                                                IsCandidate isCandidate) {
    for (const auto &[neighbour, weight] : network.getNeighbours(node)) {
        if (isCandidate(neighbour)) {
            weights.add(partition.communityOf[neighbour], weight);
        }
    }
    const auto getGain = [&](std::uint32_t community) {
        return weights[community] - limits.resolution * network.degrees[node] *
                                        partition.degrees[community] / totalDegree;
    };
    std::uint32_t best = partition.communityOf[node];
    double bestGain = getGain(best);
    for (const std::uint32_t community : weights.getCommunities()) {
        const double gain = getGain(community);
        if (gain > bestGain + leastGain &&
            partition.sizes[community] + network.sizes[node] <= limits.largestSize) {
            best = community;
            bestGain = gain;
        }
    }
    weights.clear();
    return best;
}

bool CommunitySearch::moveNodes(Partition &partition) {
    std::deque<std::uint32_t> waiting(network.sizes.size());
    std::ranges::iota(waiting, 0U);
    std::vector<bool> isWaiting(waiting.size(), true);
    bool hasMoved = false;
    while (!waiting.empty()) {
        const std::uint32_t node = waiting.front();
        waiting.pop_front();
        isWaiting[node] = false;
        const std::uint32_t old = partition.communityOf[node];
        partition.leave(node, network);
        const std::uint32_t best = getBestCommunity(node, partition, [](std::uint32_t) {
            return true;
        });
        partition.join(node, best, network);
        if (best == old) {
            continue;
        }
        hasMoved = true;
        for (const auto &[neighbour, weight] : network.getNeighbours(node)) {
            if (partition.communityOf[neighbour] != best && !isWaiting[neighbour]) {
                isWaiting[neighbour] = true;
                waiting.push_back(neighbour);
            }
        }
    }
    return hasMoved;
}

Partition CommunitySearch::getRefined(const Partition &partition) {
    Partition refined = getSingletons(network);
    for (std::uint32_t node = 0; node < network.getNumNodes(); ++node) {
        if (refined.communityOf[node] != node || refined.numMembers[node] != 1) {
            continue;
        }
        refined.leave(node, network);
        const std::uint32_t best = getBestCommunity(node, refined, [&](std::uint32_t neighbour) {
            return partition.communityOf[neighbour] == partition.communityOf[node];
        });
        refined.join(node, best, network);
    }
    return refined;
}

}  // namespace

std::vector<std::uint32_t> getCommunities(std::vector<double> nodeSizes,
                                          std::span<const WeightedEdge> edges,
                                          CommunityMethod method, const CommunityLimits &limits) {
    Network network = getNetwork(std::move(nodeSizes), edges);
    Partition partition = getSingletons(network);
    std::vector<std::uint32_t> nodeOf = partition.communityOf;
    for (std::size_t level = 1; level <= limits.maxLevels; ++level) {
        CommunitySearch search(network, limits);
        if (!search.moveNodes(partition) || level == limits.maxLevels ||
            partition.getNumCommunities() <= limits.enoughCommunities) {
            break;
        }
        std::vector<std::uint32_t> newNodeOf = method == CommunityMethod::Leiden
                                                   ? search.getRefined(partition).communityOf
                                                   : partition.communityOf;
        const std::size_t numNewNodes = numberFromZero(newNodeOf);
        if (numNewNodes == network.sizes.size()) {
            break;
        }
        std::vector<std::uint32_t> communityOf(numNewNodes);
        for (std::uint32_t node = 0; node < network.getNumNodes(); ++node) {
            communityOf[newNodeOf[node]] = partition.communityOf[node];
        }
        numberFromZero(communityOf);
        for (std::uint32_t &node : nodeOf) {
            node = newNodeOf[node];
        }
        network = getMerged(network, newNodeOf, numNewNodes);
        partition = getPartition(network, std::move(communityOf));
    }
    for (std::uint32_t &node : nodeOf) {
        node = partition.communityOf[node];
    }
    numberFromZero(nodeOf);
    return nodeOf;
}

}  // namespace ktplace::solver
