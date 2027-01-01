#include "solver/assignment/kt_assignment.h"

#include <cstddef>
#include <limits>
#include <vector>

namespace ktplace::solver {

std::vector<std::size_t> solveAssignment(const std::vector<double> &cost, std::size_t n) {
    constexpr double inf = std::numeric_limits<double>::infinity();
    std::vector<double> u(n + 1, 0.0);
    std::vector<double> v(n + 1, 0.0);
    std::vector<std::size_t> column(n + 1, 0);
    std::vector<std::size_t> way(n + 1, 0);
    for (std::size_t row = 1; row <= n; ++row) {
        column[0] = row;
        std::size_t j0 = 0;
        std::vector<double> least(n + 1, inf);
        std::vector<char> used(n + 1, 0);
        do {
            used[j0] = 1;
            const std::size_t i0 = column[j0];
            double delta = inf;
            std::size_t j1 = 0;
            for (std::size_t j = 1; j <= n; ++j) {
                if (used[j] != 0) {
                    continue;
                }
                const double reduced = cost[(i0 - 1) * n + (j - 1)] - u[i0] - v[j];
                if (reduced < least[j]) {
                    least[j] = reduced;
                    way[j] = j0;
                }
                if (least[j] < delta) {
                    delta = least[j];
                    j1 = j;
                }
            }
            for (std::size_t j = 0; j <= n; ++j) {
                if (used[j] != 0) {
                    u[column[j]] += delta;
                    v[j] -= delta;
                } else {
                    least[j] -= delta;
                }
            }
            j0 = j1;
        } while (column[j0] != 0);
        do {
            const std::size_t j1 = way[j0];
            column[j0] = column[j1];
            j0 = j1;
        } while (j0 != 0);
    }
    std::vector<std::size_t> assigned(n, 0);
    for (std::size_t j = 1; j <= n; ++j) {
        assigned[column[j] - 1] = j - 1;
    }
    return assigned;
}

}  // namespace ktplace::solver
