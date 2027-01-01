#pragma once

#include <cstddef>
#include <optional>
#include <vector>

namespace ktplace::solver {

class LeastMovement {
public:
    explicit LeastMovement(std::size_t count) : numValues(count) {}

    void addWanted(std::size_t i, double value, double weight);
    void addLowerLimit(std::size_t i, double limit);
    void addUpperLimit(std::size_t i, double limit);
    void addDistance(std::size_t before, std::size_t after, double atLeast);

    [[nodiscard]] std::optional<std::vector<double>> solve() const;

private:
    struct Arc {
        std::size_t from = 0;
        std::size_t to = 0;
        double capacity = 0.0;
        double cost = 0.0;
    };
    struct Group {
        std::vector<std::size_t> members;
        std::vector<Arc> arcs;
    };

    [[nodiscard]] std::vector<Group> getIndependentGroups() const;

    std::size_t numValues;
    std::vector<Arc> arcs;
};

}  // namespace ktplace::solver
