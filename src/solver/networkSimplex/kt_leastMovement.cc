#include "solver/networkSimplex/kt_leastMovement.h"

namespace ktplace::solver {

namespace {

constexpr std::size_t originNode = 0;

constexpr std::size_t getNode(std::size_t value) {
    return value + 1;
}

}  // namespace

void LeastMovement::addWanted(std::size_t i, double value, double weight) {
    flow.addArc(getNode(i), originNode, weight, value);
    flow.addArc(originNode, getNode(i), weight, -value);
}

void LeastMovement::addLowerLimit(std::size_t i, double limit) {
    flow.addArc(originNode, getNode(i), unlimited, -limit);
}

void LeastMovement::addUpperLimit(std::size_t i, double limit) {
    flow.addArc(getNode(i), originNode, unlimited, limit);
}

void LeastMovement::addDistance(std::size_t before, std::size_t after, double atLeast) {
    flow.addArc(getNode(before), getNode(after), unlimited, -atLeast);
}

std::optional<std::vector<double>> LeastMovement::solve() {
    if (!flow.solve(200 * numValues + 1000000)) {
        return std::nullopt;
    }
    const std::vector<double> &potentials = flow.getPotentials();
    std::vector<double> values(numValues);
    for (std::size_t i = 0; i < numValues; ++i) {
        values[i] = potentials[originNode] - potentials[getNode(i)];
    }
    return values;
}

}  // namespace ktplace::solver
