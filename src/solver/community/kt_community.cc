#include "solver/community/kt_community.h"

#include "util/kt_packedLists.h"
#include "util/kt_parallel.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <span>
#include <utility>
#include <vector>

namespace ktplace::solver {

namespace {

constexpr double leastGain = 1e-12;
constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();

void joinRepeated(std::vector<Neighbour> &neighbours, std::size_t first) {
    const auto begin = neighbours.begin() + static_cast<std::ptrdiff_t>(first);
    std::sort(begin, neighbours.end(), [](const Neighbour &a, const Neighbour &b) {
        return std::pair(a.node, a.weight) < std::pair(b.node, b.weight);
    });
    auto last = begin;
    for (auto next = begin; next != neighbours.end(); ++next) {
        if (last != begin && std::prev(last)->node == next->node) {
            std::prev(last)->weight += next->weight;
        } else {
            *last++ = *next;
        }
    }
    neighbours.erase(last, neighbours.end());
}

struct Network {
    WeightedGraph graph;
    std::vector<double> degrees;

    [[nodiscard]] std::size_t getNumNodes() const {
        return graph.nodeSizes.size();
    }
};

struct Community {
    double size = 0.0;
    double degree = 0.0;
    std::uint32_t numMembers = 0;
};

class Partition {
public:
    Partition(const Network &divided, std::vector<std::uint32_t> ids)
        : network(&divided), communityOf(std::move(ids)), communities(communityOf.size()) {
        for (std::size_t node = 0; node < communityOf.size(); ++node) {
            Community &community = communities[communityOf[node]];
            community.size += network->graph.nodeSizes[node];
            community.degree += network->degrees[node];
            ++community.numMembers;
        }
    }

    void move(std::size_t node, std::uint32_t to) {
        Community &old = communities[communityOf[node]];
        old.size -= network->graph.nodeSizes[node];
        old.degree -= network->degrees[node];
        --old.numMembers;
        Community &joined = communities[to];
        joined.size += network->graph.nodeSizes[node];
        joined.degree += network->degrees[node];
        ++joined.numMembers;
        communityOf[node] = to;
    }

    [[nodiscard]] const std::vector<std::uint32_t> &getCommunities() const {
        return communityOf;
    }
    [[nodiscard]] std::uint32_t getCommunityOf(std::size_t node) const {
        return communityOf[node];
    }
    [[nodiscard]] const Community &getCommunity(std::uint32_t id) const {
        return communities[id];
    }
    [[nodiscard]] bool isAlone(std::size_t node) const {
        return communities[communityOf[node]].numMembers == 1;
    }
    [[nodiscard]] std::size_t getNumCommunities() const {
        return communities.size() - static_cast<std::size_t>(std::ranges::count(
                                        communities, 0U, &Community::numMembers));
    }

private:
    const Network *network;
    std::vector<std::uint32_t> communityOf;
    std::vector<Community> communities;
};

Partition getSingletons(const Network &network) {
    std::vector<std::uint32_t> ids(network.getNumNodes());
    std::ranges::iota(ids, 0U);
    return {network, std::move(ids)};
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

Network getNetwork(WeightedGraph graph) {
    Network network{.graph = std::move(graph), .degrees = {}};
    network.degrees.resize(network.getNumNodes());
    parallelFor(network.getNumNodes(), [&](std::size_t node) {
        for (const Neighbour &neighbour : network.graph.neighbours[node]) {
            network.degrees[node] += neighbour.weight;
        }
    });
    return network;
}

Network getMerged(const Network &network, std::span<const std::uint32_t> newNodeOf,
                  std::size_t numNewNodes) {
    std::vector<double> sizes(numNewNodes);
    std::vector<double> degrees(numNewNodes);
    std::vector<std::vector<std::uint32_t>> members(numNewNodes);
    for (std::uint32_t node = 0; node < newNodeOf.size(); ++node) {
        sizes[newNodeOf[node]] += network.graph.nodeSizes[node];
        degrees[newNodeOf[node]] += network.degrees[node];
        members[newNodeOf[node]].push_back(node);
    }
    PackedLists<Neighbour> neighbours(
        numNewNodes, [&](std::size_t newNode, std::vector<Neighbour> &list) {
            const std::size_t first = list.size();
            for (const std::uint32_t member : members[newNode]) {
                for (const auto &[neighbour, weight] : network.graph.neighbours[member]) {
                    if (newNodeOf[neighbour] != newNode) {
                        list.push_back({.node = newNodeOf[neighbour], .weight = weight});
                    }
                }
            }
            joinRepeated(list, first);
        });
    return {.graph = {.nodeSizes = std::move(sizes), .neighbours = std::move(neighbours)},
            .degrees = std::move(degrees)};
}

class CommunitySearch {
public:
    CommunitySearch(const Network &weightedNetwork, const CommunityLimits &communityLimits)
        : network(weightedNetwork),
          limits(communityLimits),
          totalDegree(std::accumulate(network.degrees.begin(), network.degrees.end(), 0.0)) {}

    [[nodiscard]] bool moveNodes(Partition &partition) const;
    [[nodiscard]] Partition getRefined(const Partition &partition) const;

private:
    std::size_t moveInTurns(Partition &partition, auto &&isFree, auto &&isCandidate) const;
    [[nodiscard]] std::uint32_t getBestCommunity(std::size_t node, const Partition &partition,
                                                 auto &&isCandidate) const;
    [[nodiscard]] bool isRoomIn(const Community &community, std::size_t node) const {
        return community.size + network.graph.nodeSizes[node] <= limits.largestSize;
    }

    const Network &network;
    const CommunityLimits &limits;
    double totalDegree;
};

std::uint32_t CommunitySearch::getBestCommunity(std::size_t node, const Partition &partition,
                                                auto &&isCandidate) const {
    const std::span<const Neighbour> neighbours = network.graph.neighbours[node];
    std::vector<Neighbour> joined;
    joined.reserve(neighbours.size());
    for (const auto &[neighbour, weight] : neighbours) {
        if (isCandidate(node, neighbour)) {
            joined.push_back({.node = partition.getCommunityOf(neighbour), .weight = weight});
        }
    }
    joinRepeated(joined, 0);

    const double degree = network.degrees[node];
    const auto getGain = [&](double weight, double degreeOfOthers) {
        return weight - limits.resolution * degree * degreeOfOthers / totalDegree;
    };
    const std::uint32_t own = partition.getCommunityOf(node);
    const auto inside = std::ranges::find(joined, own, &Neighbour::node);
    std::uint32_t best = own;
    double bestGain = getGain(inside == joined.end() ? 0.0 : inside->weight,
                              partition.getCommunity(own).degree - degree);
    for (const auto &[id, weight] : joined) {
        const Community &community = partition.getCommunity(id);
        const double gain = getGain(weight, community.degree);
        if (id != own && gain > bestGain + leastGain && isRoomIn(community, node)) {
            best = id;
            bestGain = gain;
        }
    }
    return best;
}

std::size_t CommunitySearch::moveInTurns(Partition &partition, auto &&isFree,
                                         auto &&isCandidate) const {
    constexpr std::size_t numTurns = 16;
    constexpr std::size_t grain = 256;
    std::size_t numMoved = 0;
    std::vector<std::uint32_t> wanted((network.getNumNodes() + numTurns - 1) / numTurns);
    for (std::size_t turn = 0; turn < numTurns; ++turn) {
        const std::size_t count =
            (network.getNumNodes() - std::min(turn, network.getNumNodes()) + numTurns - 1) /
            numTurns;
        parallelFor(
            count,
            [&](std::size_t i) {
                wanted[i] = getBestCommunity(turn + i * numTurns, partition, isCandidate);
            },
            grain);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t node = turn + i * numTurns;
            const Community &community = partition.getCommunity(wanted[i]);
            if (wanted[i] != partition.getCommunityOf(node) && isFree(node) &&
                community.numMembers > 0 && isRoomIn(community, node)) {
                partition.move(node, wanted[i]);
                ++numMoved;
            }
        }
    }
    return numMoved;
}

bool CommunitySearch::moveNodes(Partition &partition) const {
    constexpr std::size_t maxRounds = 10;
    constexpr double fewNodes = 0.01;
    bool hasMoved = false;
    for (std::size_t round = 0; round < maxRounds; ++round) {
        const std::size_t numMoved = moveInTurns(
            partition,
            [](std::size_t) {
                return true;
            },
            [](std::size_t, std::uint32_t) {
                return true;
            });
        hasMoved = hasMoved || numMoved > 0;
        if (static_cast<double>(numMoved) <=
            fewNodes * static_cast<double>(network.getNumNodes())) {
            break;
        }
    }
    return hasMoved;
}

Partition CommunitySearch::getRefined(const Partition &partition) const {
    Partition refined = getSingletons(network);
    moveInTurns(
        refined,
        [&](std::size_t node) {
            return refined.isAlone(node);
        },
        [&](std::size_t node, std::uint32_t neighbour) {
            return partition.getCommunityOf(neighbour) == partition.getCommunityOf(node);
        });
    return refined;
}

}  // namespace

std::vector<std::uint32_t> getCommunities(WeightedGraph graph, CommunityMethod method,
                                          const CommunityLimits &limits) {
    Network network = getNetwork(std::move(graph));
    std::vector<std::uint32_t> nodeOf(network.getNumNodes());
    std::ranges::iota(nodeOf, 0U);
    std::vector<std::uint32_t> communityOf = nodeOf;
    for (std::size_t level = 1; level <= limits.maxLevels; ++level) {
        const CommunitySearch search(network, limits);
        Partition partition(network, std::move(communityOf));
        const bool hasMoved = search.moveNodes(partition);
        communityOf = partition.getCommunities();
        if (!hasMoved || level == limits.maxLevels ||
            partition.getNumCommunities() <= limits.enoughCommunities) {
            break;
        }
        std::vector<std::uint32_t> newNodeOf = method == CommunityMethod::Leiden
                                                   ? search.getRefined(partition).getCommunities()
                                                   : communityOf;
        const std::size_t numNewNodes = numberFromZero(newNodeOf);
        if (numNewNodes == network.getNumNodes()) {
            break;
        }
        std::vector<std::uint32_t> communityOfNew(numNewNodes);
        for (std::size_t node = 0; node < newNodeOf.size(); ++node) {
            communityOfNew[newNodeOf[node]] = communityOf[node];
        }
        numberFromZero(communityOfNew);
        for (std::uint32_t &node : nodeOf) {
            node = newNodeOf[node];
        }
        communityOf = std::move(communityOfNew);
        network = getMerged(network, newNodeOf, numNewNodes);
    }
    for (std::uint32_t &node : nodeOf) {
        node = communityOf[node];
    }
    numberFromZero(nodeOf);
    return nodeOf;
}

}  // namespace ktplace::solver
