#include "solver/bipartition/kt_bipartition.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <queue>
#include <random>
#include <utility>

namespace ktplace::solver {

namespace {

constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
constexpr std::size_t coarsestNodes = 120;
constexpr std::size_t numAttempts = 2;
constexpr std::size_t numStarts = 4;
constexpr std::size_t maxPasses = 8;
constexpr std::size_t largestClusteredEdge = 32;
constexpr double leastShrink = 0.95;

std::size_t toIndex(Side side) {
    return static_cast<std::size_t>(side);
}

Side getOther(Side side) {
    return side == Side::First ? Side::Second : Side::First;
}

class EdgesOfNodes {
public:
    explicit EdgesOfNodes(const Hypergraph &graph) : first(graph.getNumNodes() + 1, 0) {
        for (std::size_t edge = 0; edge < graph.getNumEdges(); ++edge) {
            for (const std::uint32_t node : graph.getNodes(edge)) {
                ++first[node + 1];
            }
        }
        std::partial_sum(first.begin(), first.end(), first.begin());
        std::vector<std::size_t> next(first.begin(), first.end() - 1);
        edges.resize(first.back());
        for (std::uint32_t edge = 0; edge < graph.getNumEdges(); ++edge) {
            for (const std::uint32_t node : graph.getNodes(edge)) {
                edges[next[node]++] = edge;
            }
        }
    }

    [[nodiscard]] std::span<const std::uint32_t> operator[](std::size_t node) const {
        return std::span(edges).subspan(first[node], first[node + 1] - first[node]);
    }

private:
    std::vector<std::size_t> first;
    std::vector<std::uint32_t> edges;
};

std::vector<std::uint32_t> getRandomOrder(std::size_t size, std::mt19937 &random) {
    std::vector<std::uint32_t> order(size);
    std::ranges::iota(order, 0U);
    for (std::size_t i = size; i > 1; --i) {
        std::swap(order[i - 1], order[random() % i]);
    }
    return order;
}

class RankedNode {
public:
    RankedNode(double gain, std::uint32_t node)
        : key(static_cast<std::uint64_t>(getRank(static_cast<float>(gain))) << 32 | node) {}

    [[nodiscard]] std::uint32_t getNode() const {
        return static_cast<std::uint32_t>(key);
    }
    [[nodiscard]] auto operator<=>(const RankedNode &) const = default;

private:
    static std::uint32_t getRank(float gain) {
        constexpr std::uint32_t signBit = 1U << 31;
        const auto bits = std::bit_cast<std::uint32_t>(gain);
        return gain < 0.0F ? ~bits : bits | signBit;
    }

    std::uint64_t key;
};

struct Quality {
    double excessWeight = std::numeric_limits<double>::infinity();
    double cost = 0.0;

    [[nodiscard]] auto operator<=>(const Quality &) const = default;
};

class Cut {
public:
    Cut(const Hypergraph &hypergraph, const EdgesOfNodes &adjacency, const Interval &weightOfFirst,
        std::vector<Side> start);

    void improve();

    [[nodiscard]] Quality getQuality() const;
    [[nodiscard]] std::vector<Side> takeSides() {
        return std::move(sides);
    }

private:
    [[nodiscard]] double getDeviation(double weightOfFirst) const {
        return std::abs(weightOfFirst - wanted);
    }
    [[nodiscard]] double getWeightAfterMoving(std::uint32_t node) const {
        const double moved = graph.getWeight(node);
        return sides[node] == Side::First ? weight - moved : weight + moved;
    }
    [[nodiscard]] double getGain(std::uint32_t node) const;
    void startPass();
    bool runPass();
    [[nodiscard]] std::uint32_t pickNode();
    void changeGain(std::uint32_t node, double change);
    void move(std::uint32_t node);
    void undoMovesAfter(std::size_t numKept);

    const Hypergraph &graph;
    const EdgesOfNodes &edgesOf;
    std::vector<Side> sides;
    double wanted;
    double slack;
    double weight = 0.0;
    std::vector<std::array<std::uint32_t, 2>> numNodes;
    std::vector<double> gains;
    std::vector<bool> isLocked;
    std::vector<std::uint32_t> changed;
    std::vector<std::uint32_t> moves;
    std::array<std::priority_queue<RankedNode>, 2> heaps;
};

Cut::Cut(const Hypergraph &hypergraph, const EdgesOfNodes &adjacency, const Interval &weightOfFirst,
         std::vector<Side> start)
    : graph(hypergraph),
      edgesOf(adjacency),
      sides(std::move(start)),
      wanted(weightOfFirst.getCenter()),
      slack(0.5 * weightOfFirst.getLength()),
      numNodes(graph.getNumEdges()),
      gains(graph.getNumNodes()),
      isLocked(graph.getNumNodes()) {
    for (std::size_t node = 0; node < sides.size(); ++node) {
        sides[node] = graph.getSide(node) == Side::Either ? sides[node] : graph.getSide(node);
        slack = std::max(slack, graph.getWeight(node));
        weight += sides[node] == Side::First ? graph.getWeight(node) : 0.0;
    }
    for (std::size_t edge = 0; edge < numNodes.size(); ++edge) {
        if (graph.getSideOfEdge(edge) != Side::Either) {
            ++numNodes[edge][toIndex(graph.getSideOfEdge(edge))];
        }
        for (const std::uint32_t node : graph.getNodes(edge)) {
            ++numNodes[edge][toIndex(sides[node])];
        }
    }
}

Quality Cut::getQuality() const {
    Quality quality{.excessWeight = std::max(0.0, getDeviation(weight) - slack)};
    for (std::size_t edge = 0; edge < numNodes.size(); ++edge) {
        quality.cost += numNodes[edge][0] > 0 && numNodes[edge][1] > 0 ? graph.getCost(edge) : 0.0;
    }
    return quality;
}

double Cut::getGain(std::uint32_t node) const {
    const std::size_t from = toIndex(sides[node]);
    double gain = 0.0;
    for (const std::uint32_t edge : edgesOf[node]) {
        gain += numNodes[edge][from] == 1 ? graph.getCost(edge) : 0.0;
        gain -= numNodes[edge][1 - from] == 0 ? graph.getCost(edge) : 0.0;
    }
    return gain;
}

void Cut::startPass() {
    moves.clear();
    std::array<std::vector<RankedNode>, 2> entries;
    for (std::uint32_t node = 0; node < sides.size(); ++node) {
        isLocked[node] = graph.getSide(node) != Side::Either;
        if (!isLocked[node]) {
            gains[node] = getGain(node);
            entries[toIndex(sides[node])].emplace_back(gains[node], node);
        }
    }
    for (std::size_t side = 0; side < heaps.size(); ++side) {
        heaps[side] = std::priority_queue<RankedNode>({}, std::move(entries[side]));
    }
}

std::uint32_t Cut::pickNode() {
    std::uint32_t picked = none;
    for (const Side side : {Side::First, Side::Second}) {
        auto &heap = heaps[toIndex(side)];
        const auto isOutdated = [&](const RankedNode &entry) {
            const std::uint32_t node = entry.getNode();
            return isLocked[node] || sides[node] != side || entry != RankedNode(gains[node], node);
        };
        while (!heap.empty() && isOutdated(heap.top())) {
            heap.pop();
        }
        if (heap.empty()) {
            continue;
        }
        const std::uint32_t node = heap.top().getNode();
        const double deviation = getDeviation(getWeightAfterMoving(node));
        if ((picked == none || gains[node] > gains[picked]) &&
            (deviation <= slack || deviation < getDeviation(weight))) {
            picked = node;
        }
    }
    return picked;
}

void Cut::changeGain(std::uint32_t node, double change) {
    if (!isLocked[node]) {
        gains[node] += change;
        changed.push_back(node);
    }
}

void Cut::move(std::uint32_t node) {
    const std::size_t from = toIndex(sides[node]);
    const std::size_t to = 1 - from;
    isLocked[node] = true;
    changed.clear();
    for (const std::uint32_t edge : edgesOf[node]) {
        std::array<std::uint32_t, 2> &count = numNodes[edge];
        const double cost = graph.getCost(edge);
        if (count[to] <= 1) {
            for (const std::uint32_t other : graph.getNodes(edge)) {
                if (count[to] == 0) {
                    changeGain(other, cost);
                } else if (toIndex(sides[other]) == to) {
                    changeGain(other, -cost);
                }
            }
        }
        --count[from];
        ++count[to];
        if (count[from] <= 1) {
            for (const std::uint32_t other : graph.getNodes(edge)) {
                if (count[from] == 0) {
                    changeGain(other, -cost);
                } else if (toIndex(sides[other]) == from && other != node) {
                    changeGain(other, cost);
                }
            }
        }
    }
    weight = getWeightAfterMoving(node);
    sides[node] = getOther(sides[node]);
    moves.push_back(node);
    for (const std::uint32_t other : changed) {
        heaps[toIndex(sides[other])].emplace(gains[other], other);
    }
}

void Cut::undoMovesAfter(std::size_t numKept) {
    for (; moves.size() > numKept; moves.pop_back()) {
        const std::uint32_t node = moves.back();
        const std::size_t from = toIndex(sides[node]);
        for (const std::uint32_t edge : edgesOf[node]) {
            --numNodes[edge][from];
            ++numNodes[edge][1 - from];
        }
        weight = getWeightAfterMoving(node);
        sides[node] = getOther(sides[node]);
    }
}

bool Cut::runPass() {
    startPass();
    const std::size_t patience = 100 + sides.size() / 50;
    double gain = 0.0;
    double bestGain = 0.0;
    double bestDeviation = getDeviation(weight);
    std::size_t numKept = 0;
    while (moves.size() < numKept + patience) {
        const std::uint32_t node = pickNode();
        if (node == none) {
            break;
        }
        gain += gains[node];
        move(node);
        const double deviation = getDeviation(weight);
        const bool isBalanced = deviation <= slack;
        if (bestDeviation > slack
                ? deviation < bestDeviation
                : isBalanced &&
                      (gain > bestGain || (gain == bestGain && deviation < bestDeviation))) {
            bestGain = gain;
            bestDeviation = deviation;
            numKept = moves.size();
        }
    }
    undoMovesAfter(numKept);
    return numKept > 0;
}

void Cut::improve() {
    for (std::size_t pass = 0; pass < maxPasses && runPass(); ++pass) {
    }
}

struct Clusters {
    std::vector<std::uint32_t> clusterOf;
    Hypergraph graph;
    std::vector<Side> sides;
};

Clusters getClusters(const Hypergraph &graph, const EdgesOfNodes &edgesOf,
                     std::span<const Side> sides, std::mt19937 &random) {
    struct Cluster {
        double weight = 0.0;
        Side side = Side::Either;
    };
    double heaviest = 0.0;
    for (std::size_t node = 0; node < graph.getNumNodes(); ++node) {
        heaviest += graph.getWeight(node) * 2.0 / static_cast<double>(coarsestNodes);
    }
    Clusters result{.clusterOf = std::vector(graph.getNumNodes(), none), .graph = {}, .sides = {}};
    std::vector<std::uint32_t> &clusterOf = result.clusterOf;
    std::vector<Cluster> clusters;
    std::vector<double> attraction(graph.getNumNodes(), 0.0);
    std::vector<std::uint32_t> neighbours;
    for (const std::uint32_t node : getRandomOrder(graph.getNumNodes(), random)) {
        if (clusterOf[node] != none) {
            continue;
        }
        neighbours.clear();
        for (const std::uint32_t edge : edgesOf[node]) {
            const std::span<const std::uint32_t> nodes = graph.getNodes(edge);
            if (nodes.size() > largestClusteredEdge) {
                continue;
            }
            for (const std::uint32_t other : nodes) {
                if (other != node) {
                    if (attraction[other] == 0.0) {
                        neighbours.push_back(other);
                    }
                    attraction[other] +=
                        graph.getCost(edge) / static_cast<double>(nodes.size() - 1);
                }
            }
        }
        const auto getCluster = [&](std::uint32_t other) {
            return clusterOf[other] != none
                       ? clusters[clusterOf[other]]
                       : Cluster{.weight = graph.getWeight(other), .side = graph.getSide(other)};
        };
        const Cluster own = getCluster(node);
        std::uint32_t closest = none;
        double strongest = 0.0;
        for (const std::uint32_t other : neighbours) {
            const double pull = std::exchange(attraction[other], 0.0);
            const auto [weight, side] = getCluster(other);
            if (pull > strongest && side == own.side && weight + own.weight <= heaviest &&
                (sides.empty() || sides[other] == sides[node])) {
                strongest = pull;
                closest = other;
            }
        }
        if (closest == none || clusterOf[closest] == none) {
            clusterOf[node] = static_cast<std::uint32_t>(clusters.size());
            clusters.push_back(own);
        }
        if (closest != none) {
            const bool isNew = clusterOf[closest] == none;
            const std::uint32_t cluster = isNew ? clusterOf[node] : clusterOf[closest];
            clusters[cluster].weight += isNew ? graph.getWeight(closest) : own.weight;
            clusterOf[node] = cluster;
            clusterOf[closest] = cluster;
        }
    }
    for (const auto &[weight, side] : clusters) {
        result.graph.addNode(weight, side);
    }
    result.sides.resize(sides.empty() ? 0 : clusters.size());
    for (std::size_t node = 0; node < sides.size(); ++node) {
        result.sides[clusterOf[node]] = sides[node];
    }
    std::vector<std::uint32_t> lastEdge(clusters.size(), none);
    std::vector<std::uint32_t> ends;
    for (std::uint32_t edge = 0; edge < graph.getNumEdges(); ++edge) {
        ends.clear();
        for (const std::uint32_t node : graph.getNodes(edge)) {
            if (std::exchange(lastEdge[clusterOf[node]], edge) != edge) {
                ends.push_back(clusterOf[node]);
            }
        }
        result.graph.addEdge(ends, graph.getCost(edge), graph.getSideOfEdge(edge));
    }
    return result;
}

std::vector<Side> getRandomSides(const Hypergraph &graph, double weightOfFirst,
                                 std::mt19937 &random) {
    std::vector<Side> sides(graph.getNumNodes());
    double weight = 0.0;
    for (std::size_t node = 0; node < sides.size(); ++node) {
        sides[node] = graph.getSide(node);
        weight += sides[node] == Side::First ? graph.getWeight(node) : 0.0;
    }
    for (const std::uint32_t node : getRandomOrder(sides.size(), random)) {
        if (sides[node] == Side::Either) {
            const bool fits = weight + 0.5 * graph.getWeight(node) <= weightOfFirst;
            sides[node] = fits ? Side::First : Side::Second;
            weight += fits ? graph.getWeight(node) : 0.0;
        }
    }
    return sides;
}

struct Bipartition {
    Quality quality;
    std::vector<Side> sides;
};

Bipartition getImproved(const Hypergraph &graph, const EdgesOfNodes &edgesOf,
                        const Interval &weightOfFirst, std::vector<Side> sides) {
    Cut cut(graph, edgesOf, weightOfFirst, std::move(sides));
    cut.improve();
    return {.quality = cut.getQuality(), .sides = cut.takeSides()};
}

Bipartition getBestOfRandomStarts(const Hypergraph &graph, const EdgesOfNodes &edgesOf,
                                  const Interval &weightOfFirst, std::mt19937 &random) {
    std::array<Bipartition, numStarts> found;
    for (Bipartition &bipartition : found) {
        bipartition = getImproved(graph, edgesOf, weightOfFirst,
                                  getRandomSides(graph, weightOfFirst.getCenter(), random));
    }
    return std::move(*std::ranges::min_element(found, {}, &Bipartition::quality));
}

Bipartition getBipartition(const Hypergraph &graph, const Interval &weightOfFirst,
                           std::vector<Side> sides, std::mt19937 &random) {
    const EdgesOfNodes edgesOf(graph);
    if (graph.getNumNodes() > coarsestNodes) {
        Clusters clusters = getClusters(graph, edgesOf, sides, random);
        if (static_cast<double>(clusters.graph.getNumNodes()) <
            leastShrink * static_cast<double>(graph.getNumNodes())) {
            clusters.sides =
                getBipartition(clusters.graph, weightOfFirst, std::move(clusters.sides), random)
                    .sides;
            sides.resize(graph.getNumNodes());
            for (std::size_t node = 0; node < sides.size(); ++node) {
                sides[node] = clusters.sides[clusters.clusterOf[node]];
            }
        }
    }
    return sides.empty() ? getBestOfRandomStarts(graph, edgesOf, weightOfFirst, random)
                         : getImproved(graph, edgesOf, weightOfFirst, std::move(sides));
}

}  // namespace

void Hypergraph::addNode(double weight, Side side) {
    nodes.push_back({.weight = weight, .side = side});
}

void Hypergraph::addEdge(std::span<const std::uint32_t> edgeNodes, double cost, Side side) {
    if (cost <= 0.0 || edgeNodes.size() + (side == Side::Either ? 0 : 1) <= 1) {
        return;
    }
    const auto added = static_cast<std::uint32_t>(edges.size());
    edges.push_back({.cost = cost, .first = ends.size(), .side = side});
    ends.insert(ends.end(), edgeNodes.begin(), edgeNodes.end());
    std::ranges::sort(std::span(ends).subspan(edges.back().first));
    if (edgeTable.size() < 2 * edges.size()) {
        edgeTable.assign(std::bit_ceil(4 * edges.size()), none);
        for (std::uint32_t edge = 0; edge < added; ++edge) {
            findEqualEdge(edge) = edge;
        }
    }
    std::uint32_t &equal = findEqualEdge(added);
    if (equal == none) {
        equal = added;
    } else {
        edges[equal].cost += cost;
        ends.resize(edges.back().first);
        edges.pop_back();
    }
}

std::uint32_t &Hypergraph::findEqualEdge(std::uint32_t edge) {
    const std::span<const std::uint32_t> nodesOfEdge = getNodes(edge);
    std::uint64_t hash = toIndex(getSideOfEdge(edge)) + 1;
    for (const std::uint32_t node : nodesOfEdge) {
        hash = (hash ^ node) * 0x9E3779B97F4A7C15;
        hash ^= hash >> 32;
    }
    for (std::size_t slot = hash;; ++slot) {
        std::uint32_t &other = edgeTable[slot & (edgeTable.size() - 1)];
        if (other == none || (getSideOfEdge(other) == getSideOfEdge(edge) &&
                              std::ranges::equal(getNodes(other), nodesOfEdge))) {
            return other;
        }
    }
}

std::vector<Side> getCheapestBipartition(const Hypergraph &graph, const Interval &weightOfFirst,
                                         std::span<const Side> start) {
    std::array<Bipartition, numAttempts> attempts;
    parallelFor(
        numAttempts,
        [&](std::size_t attempt) {
            std::mt19937 random(static_cast<std::uint32_t>(attempt + 1));
            std::vector<Side> sides = start.empty()
                                          ? getBipartition(graph, weightOfFirst, {}, random).sides
                                          : std::vector(start.begin(), start.end());
            attempts[attempt] = getBipartition(graph, weightOfFirst, std::move(sides), random);
        },
        1);
    return std::ranges::min_element(attempts, {}, &Bipartition::quality)->sides;
}

}  // namespace ktplace::solver
