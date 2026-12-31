#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ktplace::solver {

struct SparseSystem {
    std::vector<std::size_t> rowPtr;
    std::vector<std::uint32_t> col;
    std::vector<double> val;
    std::vector<double> diag;
    std::vector<double> rhs;

    [[nodiscard]] std::size_t size() const {
        return diag.size();
    }

    [[nodiscard]] double getRowProduct(std::size_t row, const std::vector<double> &in) const {
        double sum = diag[row] * in[row];
        for (std::size_t e = rowPtr[row]; e < rowPtr[row + 1]; ++e) {
            sum += val[e] * in[col[e]];
        }
        return sum;
    }
};

}  // namespace ktplace::solver
