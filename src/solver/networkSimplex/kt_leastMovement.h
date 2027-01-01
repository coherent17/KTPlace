#pragma once

#include "solver/networkSimplex/kt_networkSimplex.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace ktplace::solver {

class LeastMovement {
public:
    explicit LeastMovement(std::size_t count) : flow(count + 1), numValues(count) {}

    void addWanted(std::size_t i, double value, double weight);
    void addLowerLimit(std::size_t i, double limit);
    void addUpperLimit(std::size_t i, double limit);
    void addDistance(std::size_t before, std::size_t after, double atLeast);

    [[nodiscard]] std::optional<std::vector<double>> solve();

private:
    NetworkSimplex flow;
    std::size_t numValues;
};

}  // namespace ktplace::solver
