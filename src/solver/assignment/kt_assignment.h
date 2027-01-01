#pragma once

#include <cstddef>
#include <vector>

namespace ktplace::solver {

[[nodiscard]] std::vector<std::size_t> solveAssignment(const std::vector<double> &cost,
                                                       std::size_t n);

}  // namespace ktplace::solver
