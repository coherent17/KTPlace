#pragma once

#include "geometry/kt_geometry.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ktplace::solver {

enum class Side : std::uint8_t { First, Second, Either };

class Hypergraph {
public:
    void addNode(double weight, Side side = Side::Either);
    void addEdge(std::span<const std::uint32_t> nodes, double cost, Side side = Side::Either);

    [[nodiscard]] std::size_t getNumNodes() const {
        return nodes.size();
    }
    [[nodiscard]] std::size_t getNumEdges() const {
        return edges.size();
    }
    [[nodiscard]] double getWeight(std::size_t node) const {
        return nodes[node].weight;
    }
    [[nodiscard]] Side getSide(std::size_t node) const {
        return nodes[node].side;
    }
    [[nodiscard]] double getCost(std::size_t edge) const {
        return edges[edge].cost;
    }
    [[nodiscard]] Side getSideOfEdge(std::size_t edge) const {
        return edges[edge].side;
    }
    [[nodiscard]] std::span<const std::uint32_t> getNodes(std::size_t edge) const {
        const std::size_t last = edge + 1 < edges.size() ? edges[edge + 1].first : ends.size();
        return std::span(ends).subspan(edges[edge].first, last - edges[edge].first);
    }

private:
    struct Node {
        double weight = 0.0;
        Side side = Side::Either;
    };
    struct Edge {
        double cost = 0.0;
        std::size_t first = 0;
        Side side = Side::Either;
    };

    [[nodiscard]] std::uint32_t &findEqualEdge(std::uint32_t edge);

    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::vector<std::uint32_t> ends;
    std::vector<std::uint32_t> edgeTable;
};

[[nodiscard]] std::vector<Side> getCheapestBipartition(const Hypergraph &graph,
                                                       const Interval &weightOfFirst,
                                                       std::span<const Side> start = {});

}  // namespace ktplace::solver
