#include "solver/poisson/kt_poissonSolver.h"

#include <algorithm>
#include <array>
#include <bit>
#include <experimental/simd>
#include <numbers>
#include <oneapi/tbb/parallel_for.h>
#include <span>

namespace ktplace::solver {

namespace {

constexpr std::size_t numLanes = Lanes::size();

using std::experimental::element_aligned;
using Block = std::array<std::array<float, numLanes>, numLanes>;

Block getBlock(const Lanes *from) {
    Block block;
    for (std::size_t i = 0; i < numLanes; ++i) {
        from[i].copy_to(block[i].data(), element_aligned);
    }
    return block;
}

void transpose(const Lanes *from, Lanes *to) {
    const Block block = getBlock(from);
    for (std::size_t i = 0; i < numLanes; ++i) {
        to[i] = Lanes([&](std::size_t lane) {
            return block[lane][i];
        });
    }
}

void loadRows(const float *grid, std::span<Lanes> values) {
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = Lanes([&](std::size_t lane) {
            return grid[lane * values.size() + i];
        });
    }
}

void storeRows(std::span<const Lanes> values, float *grid) {
    for (std::size_t first = 0; first < values.size(); first += numLanes) {
        const Block block = getBlock(&values[first]);
        for (std::size_t lane = 0; lane < numLanes; ++lane) {
            for (std::size_t i = 0; i < numLanes; ++i) {
                grid[lane * values.size() + first + i] = block[i][lane];
            }
        }
    }
}

std::span<Lanes> getBuffer(std::size_t n) {
    thread_local std::vector<Lanes> buffer;
    buffer.resize(n);
    return buffer;
}

}  // namespace

PoissonSolver::PoissonSolver(const BBox &region, std::size_t bins)
    : area(region),
      n(std::bit_ceil(std::max(bins, numLanes))),
      binWidth(region.getWidth() / static_cast<double>(n)),
      binHeight(region.getHeight() / static_cast<double>(n)),
      transform(n),
      alongX(n * n / numLanes),
      alongY(n * n / numLanes),
      gradX(n * n, 0.0F),
      gradY(n * n, 0.0F) {}

void PoissonSolver::solve(std::span<const float> charge) {
    const std::size_t stripSize = rowsPerStrip * n;
    tbb::parallel_for(std::size_t{0}, n / rowsPerStrip, [&](std::size_t strip) {
        setCharge(strip, charge.subspan(strip * stripSize, stripSize));
    });
    solve();
}

void PoissonSolver::setCharge(std::size_t strip, std::span<const float> rows) {
    const std::span<Lanes> values = getBuffer(n);
    loadRows(rows.data(), values);
    transform.analyze(values.data());
    for (std::size_t first = 0; first < n; first += numLanes) {
        transpose(&values[first], &alongX[first / numLanes * n + strip * numLanes]);
    }
}

void PoissonSolver::solve() {
    const std::size_t numStrips = n / numLanes;
    tbb::parallel_for(std::size_t{0}, numStrips, [&](std::size_t columns) {
        transform.analyze(&alongX[columns * n]);
        setField(columns);
        transform.synthesizeCosines(&alongX[columns * n]);
        transform.synthesizeSines(&alongY[columns * n]);
    });
    tbb::parallel_for(std::size_t{0}, numStrips, [&](std::size_t rows) {
        const std::span<Lanes> values = getBuffer(n);
        const auto gather = [&](const std::vector<Lanes> &field) {
            for (std::size_t columns = 0; columns < numStrips; ++columns) {
                transpose(&field[columns * n + rows * numLanes], &values[columns * numLanes]);
            }
        };
        gather(alongX);
        transform.synthesizeSines(values.data());
        storeRows(values, &gradX[rows * numLanes * n]);
        gather(alongY);
        transform.synthesizeCosines(values.data());
        storeRows(values, &gradY[rows * numLanes * n]);
    });
}

void PoissonSolver::setField(std::size_t columns) {
    const auto getOmega = [this](std::size_t place, double length) {
        return static_cast<float>(std::numbers::pi / length *
                                  static_cast<double>(transform.getFrequency(place)));
    };
    const auto getShare = [this](std::size_t place) {
        return (place == 0 ? 1.0F : 2.0F) / static_cast<float>(n);
    };
    const Lanes omegaX([&](std::size_t lane) {
        return getOmega(columns * numLanes + lane, area.getWidth());
    });
    const Lanes shareX([&](std::size_t lane) {
        return getShare(columns * numLanes + lane);
    });
    for (std::size_t row = 0; row < n; ++row) {
        const float omegaY = getOmega(row, area.getHeight());
        Lanes squares = omegaX * omegaX + omegaY * omegaY;
        where(squares == 0.0F, squares) = 1.0F;
        Lanes &alongRow = alongX[columns * n + row];
        const Lanes potential = shareX * getShare(row) * alongRow / squares;
        alongRow = -potential * omegaX;
        alongY[columns * n + row] = -potential * omegaY;
    }
}

Point PoissonSolver::getGradient(const Point &p) const {
    const auto last = static_cast<double>(n - 1);
    const double fx = std::clamp((p.x - area.lowerLeft.x) / binWidth - 0.5, 0.0, last);
    const double fy = std::clamp((p.y - area.lowerLeft.y) / binHeight - 0.5, 0.0, last);
    const auto i0 = static_cast<std::size_t>(fx);
    const auto j0 = static_cast<std::size_t>(fy);
    const std::size_t i1 = std::min(i0 + 1, n - 1);
    const std::size_t j1 = std::min(j0 + 1, n - 1);
    const double tx = fx - static_cast<double>(i0);
    const double ty = fy - static_cast<double>(j0);
    const auto blend = [&](const std::vector<float> &grid) {
        const double bottom = grid[j0 * n + i0] * (1.0 - tx) + grid[j0 * n + i1] * tx;
        const double top = grid[j1 * n + i0] * (1.0 - tx) + grid[j1 * n + i1] * tx;
        return bottom * (1.0 - ty) + top * ty;
    };
    return Point(blend(gradX), blend(gradY));
}

}  // namespace ktplace::solver
