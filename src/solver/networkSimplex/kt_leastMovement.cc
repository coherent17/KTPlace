#include "solver/networkSimplex/kt_leastMovement.h"

#include "solver/networkSimplex/kt_networkSimplex.h"
#include "util/kt_parallel.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace ktplace::solver {

namespace {

constexpr std::size_t originNode = 0;

constexpr std::size_t getNode(std::size_t value) {
    return value + 1;
}

constexpr std::size_t getValue(std::size_t node) {
    return node - 1;
}

class DisjointSets {
public:
    explicit DisjointSets(std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            parents.push_back(i);
        }
    }

    [[nodiscard]] std::size_t getFirst(std::size_t i) {
        while (parents[i] != i) {
            parents[i] = parents[parents[i]];
            i = parents[i];
        }
        return i;
    }

    void join(std::size_t a, std::size_t b) {
        const auto [first, second] = std::minmax({getFirst(a), getFirst(b)});
        parents[second] = first;
    }

private:
    std::vector<std::size_t> parents;
};

}  // namespace

void LeastMovement::addWanted(std::size_t i, double value, double weight) {
    arcs.push_back({.from = getNode(i), .to = originNode, .capacity = weight, .cost = value});
    arcs.push_back({.from = originNode, .to = getNode(i), .capacity = weight, .cost = -value});
}

void LeastMovement::addLowerLimit(std::size_t i, double limit) {
    arcs.push_back({.from = originNode, .to = getNode(i), .capacity = unlimited, .cost = -limit});
}

void LeastMovement::addUpperLimit(std::size_t i, double limit) {
    arcs.push_back({.from = getNode(i), .to = originNode, .capacity = unlimited, .cost = limit});
}

void LeastMovement::addDistance(std::size_t before, std::size_t after, double atLeast) {
    arcs.push_back(
        {.from = getNode(before), .to = getNode(after), .capacity = unlimited, .cost = -atLeast});
}

std::vector<LeastMovement::Group> LeastMovement::getIndependentGroups() const {
    DisjointSets sets(numValues);
    for (const Arc &arc : arcs) {
        if (arc.from != originNode && arc.to != originNode) {
            sets.join(getValue(arc.from), getValue(arc.to));
        }
    }
    std::vector<Group> groups;
    std::vector<std::size_t> groupOf(numValues);
    std::vector<std::size_t> nodeInGroup(numValues + 1, originNode);
    for (std::size_t i = 0; i < numValues; ++i) {
        const std::size_t first = sets.getFirst(i);
        groupOf[i] = first == i ? groups.size() : groupOf[first];
        if (first == i) {
            groups.emplace_back();
        }
        groups[groupOf[i]].members.push_back(i);
        nodeInGroup[getNode(i)] = groups[groupOf[i]].members.size();
    }
    for (Arc arc : arcs) {
        const std::size_t value = getValue(std::max(arc.from, arc.to));
        arc.from = nodeInGroup[arc.from];
        arc.to = nodeInGroup[arc.to];
        groups[groupOf[value]].arcs.push_back(arc);
    }
    return groups;
}

std::optional<std::vector<double>> LeastMovement::solve() const {
    const std::vector<Group> groups = getIndependentGroups();
    std::vector<double> values(numValues);
    std::atomic<bool> isSolved = true;
    parallelFor(
        groups.size(),
        [&](std::size_t g) {
            const std::vector<std::size_t> &members = groups[g].members;
            NetworkSimplex flow(members.size() + 1);
            for (const Arc &arc : groups[g].arcs) {
                flow.addArc(arc.from, arc.to, arc.capacity, arc.cost);
            }
            if (!flow.solve(200 * members.size() + 1000000)) {
                isSolved = false;
                return;
            }
            const std::vector<double> &potentials = flow.getPotentials();
            for (std::size_t k = 0; k < members.size(); ++k) {
                values[members[k]] = potentials[originNode] - potentials[k + 1];
            }
        },
        1);
    return isSolved ? std::optional(std::move(values)) : std::nullopt;
}

}  // namespace ktplace::solver
