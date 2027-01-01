#include "solver/poisson/kt_poissonSolver.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>

namespace ktplace::solver {

namespace {

constexpr std::size_t numLanes = 16;

struct UnitCircle {
    std::vector<double> cosine;
    std::vector<double> sine;
};

UnitCircle getUnitCircle(std::size_t halfTurnSteps) {
    std::size_t levels = 0;
    while ((std::size_t{1} << levels) < halfTurnSteps) {
        ++levels;
    }
    std::vector<double> halfCos(levels + 1);
    std::vector<double> halfSin(levels + 1);
    halfCos[0] = -1.0;
    halfSin[0] = 0.0;
    if (levels >= 1) {
        halfCos[1] = 0.0;
        halfSin[1] = 1.0;
    }
    for (std::size_t k = 2; k <= levels; ++k) {
        halfCos[k] = std::sqrt((1.0 + halfCos[k - 1]) / 2.0);
        halfSin[k] = halfSin[k - 1] / (2.0 * halfCos[k]);
    }
    UnitCircle circle;
    const std::size_t steps = 2 * halfTurnSteps;
    circle.cosine.resize(steps);
    circle.sine.resize(steps);
    for (std::size_t m = 0; m < steps; ++m) {
        double c = 1.0;
        double s = 0.0;
        for (std::size_t bit = 0; bit <= levels; ++bit) {
            if (((m >> bit) & 1U) == 0) {
                continue;
            }
            const double hc = halfCos[levels - bit];
            const double hs = halfSin[levels - bit];
            const double nextC = c * hc - s * hs;
            s = s * hc + c * hs;
            c = nextC;
        }
        circle.cosine[m] = c;
        circle.sine[m] = s;
    }
    return circle;
}

std::vector<float> getHalfSecants(std::size_t n) {
    std::vector<float> halfSecants(n);
    for (std::size_t half = 1; half < n; half *= 2) {
        const UnitCircle circle = getUnitCircle(4 * half);
        for (std::size_t i = 0; i < half; ++i) {
            halfSecants[half + i] = static_cast<float>(0.5 / circle.cosine[2 * i + 1]);
        }
    }
    return halfSecants;
}

using Lanes = std::array<float, numLanes>;

void analyze(std::size_t n, const std::vector<float> &halfSecants, Lanes *values, Lanes *scratch) {
    if (n == 1) {
        return;
    }
    const std::size_t half = n / 2;
    for (std::size_t i = 0; i < half; ++i) {
        const float halfSecant = halfSecants[half + i];
        for (std::size_t k = 0; k < numLanes; ++k) {
            const float near = values[i][k];
            const float far = values[n - 1 - i][k];
            scratch[i][k] = near + far;
            scratch[half + i][k] = (near - far) * halfSecant;
        }
    }
    analyze(half, halfSecants, scratch, values);
    analyze(half, halfSecants, scratch + half, values);
    for (std::size_t i = 0; i + 1 < half; ++i) {
        for (std::size_t k = 0; k < numLanes; ++k) {
            values[2 * i][k] = scratch[i][k];
            values[2 * i + 1][k] = scratch[half + i][k] + scratch[half + i + 1][k];
        }
    }
    values[n - 2] = scratch[half - 1];
    values[n - 1] = scratch[n - 1];
}

void synthesizeCosines(std::size_t n, const std::vector<float> &halfSecants, Lanes *values,
                       Lanes *scratch) {
    if (n == 1) {
        return;
    }
    const std::size_t half = n / 2;
    scratch[0] = values[0];
    scratch[half] = values[1];
    for (std::size_t i = 1; i < half; ++i) {
        for (std::size_t k = 0; k < numLanes; ++k) {
            scratch[i][k] = values[2 * i][k];
            scratch[half + i][k] = values[2 * i - 1][k] + values[2 * i + 1][k];
        }
    }
    synthesizeCosines(half, halfSecants, scratch, values);
    synthesizeCosines(half, halfSecants, scratch + half, values);
    for (std::size_t i = 0; i < half; ++i) {
        const float halfSecant = halfSecants[half + i];
        for (std::size_t k = 0; k < numLanes; ++k) {
            const float even = scratch[i][k];
            const float odd = scratch[half + i][k] * halfSecant;
            values[i][k] = even + odd;
            values[n - 1 - i][k] = even - odd;
        }
    }
}

void synthesizeSines(std::size_t n, const std::vector<float> &halfSecants, Lanes *values,
                     Lanes *scratch) {
    values[0].fill(0.0F);
    std::reverse(values + 1, values + n);
    synthesizeCosines(n, halfSecants, values, scratch);
    for (std::size_t i = 1; i < n; i += 2) {
        for (float &value : values[i]) {
            value = -value;
        }
    }
}

template <typename Body>
void forEachStrip(std::size_t n, Body body) {
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, n / numLanes, 1),
                      [&](const tbb::blocked_range<std::size_t> &range) {
                          std::vector<Lanes> values(n);
                          std::vector<Lanes> scratch(n);
                          for (std::size_t strip = range.begin(); strip < range.end(); ++strip) {
                              body(strip * numLanes, values.data(), scratch.data());
                          }
                      });
}

void loadRows(std::size_t n, const float *grid, Lanes *values) {
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = 0; k < numLanes; ++k) {
            values[i][k] = grid[k * n + i];
        }
    }
}

void storeRows(std::size_t n, const Lanes *values, float *grid) {
    for (std::size_t k = 0; k < numLanes; ++k) {
        for (std::size_t i = 0; i < n; ++i) {
            grid[k * n + i] = values[i][k];
        }
    }
}

void loadColumns(std::size_t n, const float *grid, Lanes *values) {
    for (std::size_t j = 0; j < n; ++j) {
        std::copy_n(grid + j * n, numLanes, values[j].begin());
    }
}

void storeColumns(std::size_t n, const Lanes *values, float *grid) {
    for (std::size_t j = 0; j < n; ++j) {
        std::ranges::copy(values[j], grid + j * n);
    }
}

}  // namespace

PoissonSolver::PoissonSolver(const BBox &region, std::size_t bins)
    : area(region),
      n(std::bit_ceil(std::max(bins, numLanes))),
      binWidth(region.getWidth() / static_cast<double>(n)),
      binHeight(region.getHeight() / static_cast<double>(n)),
      halfSecants(getHalfSecants(n)),
      spectrum(n * n),
      gradX(n * n, 0.0F),
      gradY(n * n, 0.0F) {}

void PoissonSolver::solve(const std::vector<float> &charge) {
    forEachStrip(n, [&](std::size_t row, Lanes *values, Lanes *scratch) {
        loadRows(n, &charge[row * n], values);
        analyze(n, halfSecants, values, scratch);
        storeRows(n, values, &spectrum[row * n]);
    });

    const auto size = static_cast<double>(n);
    const double stepX = std::numbers::pi / area.getWidth();
    const double stepY = std::numbers::pi / area.getHeight();
    forEachStrip(n, [&](std::size_t column, Lanes *values, Lanes *scratch) {
        loadColumns(n, &spectrum[column], values);
        analyze(n, halfSecants, values, scratch);
        std::vector<Lanes> alongY(n);
        for (std::size_t v = 0; v < n; ++v) {
            const double omegaY = stepY * static_cast<double>(v);
            for (std::size_t k = 0; k < numLanes; ++k) {
                const std::size_t u = column + k;
                const double omegaX = stepX * static_cast<double>(u);
                const double scale = (u == 0 ? 1.0 : 2.0) * (v == 0 ? 1.0 : 2.0) / (size * size);
                const double squares = omegaX * omegaX + omegaY * omegaY;
                const double phi = squares > 0.0 ? scale * values[v][k] / squares : 0.0;
                values[v][k] = static_cast<float>(-phi * omegaX);
                alongY[v][k] = static_cast<float>(-phi * omegaY);
            }
        }
        synthesizeCosines(n, halfSecants, values, scratch);
        storeColumns(n, values, &gradX[column]);
        synthesizeSines(n, halfSecants, alongY.data(), scratch);
        storeColumns(n, alongY.data(), &gradY[column]);
    });

    forEachStrip(n, [&](std::size_t row, Lanes *values, Lanes *scratch) {
        loadRows(n, &gradX[row * n], values);
        synthesizeSines(n, halfSecants, values, scratch);
        storeRows(n, values, &gradX[row * n]);
        loadRows(n, &gradY[row * n], values);
        synthesizeCosines(n, halfSecants, values, scratch);
        storeRows(n, values, &gradY[row * n]);
    });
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
