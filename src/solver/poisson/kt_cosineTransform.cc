#include "solver/poisson/kt_cosineTransform.h"

#include <algorithm>
#include <cmath>

namespace ktplace::solver {

namespace {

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

std::vector<std::uint32_t> getBitReversals(std::size_t n) {
    std::vector<std::uint32_t> places(2 * n, 0);
    for (std::size_t size = 1; size < n; size *= 2) {
        for (std::size_t i = 0; i < size; ++i) {
            places[2 * size + i] = 2 * places[size + i];
            places[3 * size + i] = 2 * places[size + i] + 1;
        }
    }
    return places;
}

}  // namespace

CosineTransform::CosineTransform(std::size_t length)
    : n(length), halfSecants(getHalfSecants(length)), places(getBitReversals(length)) {}

void CosineTransform::analyze(Lanes *values, std::size_t size) const {
    const std::size_t half = size / 2;
    Lanes *const odd = values + half;
    if (half == 1) {
        const Lanes difference = values[0] - odd[0];
        values[0] += odd[0];
        odd[0] = difference * halfSecants[1];
        return;
    }
    for (std::size_t i = 0, j = half - 1; i < j; ++i, --j) {
        const Lanes sumI = values[i] + odd[j];
        const Lanes sumJ = values[j] + odd[i];
        const Lanes differenceI = values[i] - odd[j];
        const Lanes differenceJ = values[j] - odd[i];
        values[i] = sumI;
        values[j] = sumJ;
        odd[i] = differenceI * halfSecants[half + i];
        odd[j] = differenceJ * halfSecants[half + j];
    }
    analyze(values, half);
    analyze(odd, half);
    const std::uint32_t *const place = &places[half];
    for (std::size_t i = 0; i + 1 < half; ++i) {
        odd[place[i]] += odd[place[i + 1]];
    }
}

void CosineTransform::synthesize(Lanes *values, std::size_t size) const {
    const std::size_t half = size / 2;
    Lanes *const odd = values + half;
    if (half == 1) {
        const Lanes scaled = odd[0] * halfSecants[1];
        odd[0] = values[0] - scaled;
        values[0] += scaled;
        return;
    }
    const std::uint32_t *const place = &places[half];
    for (std::size_t i = half - 1; i > 0; --i) {
        odd[place[i]] += odd[place[i - 1]];
    }
    synthesize(values, half);
    synthesize(odd, half);
    for (std::size_t i = 0, j = half - 1; i < j; ++i, --j) {
        const Lanes evenI = values[i];
        const Lanes evenJ = values[j];
        const Lanes oddI = odd[i] * halfSecants[half + i];
        const Lanes oddJ = odd[j] * halfSecants[half + j];
        values[i] = evenI + oddI;
        values[j] = evenJ + oddJ;
        odd[i] = evenJ - oddJ;
        odd[j] = evenI - oddI;
    }
}

void CosineTransform::synthesizeSines(Lanes *values) const {
    values[0] = 0.0F;
    for (std::size_t size = 2; size < n; size *= 2) {
        std::reverse(values + size, values + 2 * size);
    }
    synthesize(values, n);
    for (std::size_t i = 1; i < n; i += 2) {
        values[i] = -values[i];
    }
}

}  // namespace ktplace::solver
