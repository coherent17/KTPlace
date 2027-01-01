#include "solver/nesterov/kt_nesterov.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace ktplace::solver {

namespace {

constexpr std::size_t maxAttempts = 10;
constexpr double enoughOfTriedStep = 0.95;

struct SquaredChanges {
    double point = 0.0;
    double slope = 0.0;

    [[nodiscard]] SquaredChanges operator+(const SquaredChanges &other) const {
        return {.point = point + other.point, .slope = slope + other.slope};
    }
};

double getSquare(double value) {
    return value * value;
}

}  // namespace

Nesterov::Nesterov(SmoothProblem smoothProblem, std::vector<float> start, double firstStep)
    : problem(std::move(smoothProblem)), stepLength(firstStep) {
    now.slopes.resize(start.size());
    now.settled = start;
    now.ahead = std::move(start);
    next = now;
    evaluateNext();
    std::swap(now, next);
}

void Nesterov::step() {
    const double nextInertia = (1.0 + std::sqrt(4.0 * inertia * inertia + 1.0)) / 2.0;
    double triedStep = 0.0;
    std::size_t attempt = 0;
    do {
        triedStep = stepLength;
        move((inertia - 1.0) / nextInertia);
        stepLength = evaluateNext();
    } while (stepLength < enoughOfTriedStep * triedStep && ++attempt < maxAttempts);
    std::swap(now, next);
    inertia = nextInertia;
}

void Nesterov::move(double momentum) {
    const auto length = static_cast<float>(stepLength);
    const auto carry = static_cast<float>(momentum);
    parallelFor(next.ahead.size(), [&, length, carry](std::size_t i) {
        const float low = problem.lowest[i];
        const float high = problem.highest[i];
        const float settled = std::clamp(now.ahead[i] - length * now.slopes[i], low, high);
        next.ahead[i] = std::clamp(settled + carry * (settled - now.settled[i]), low, high);
        next.settled[i] = settled;
    });
}

double Nesterov::evaluateNext() {
    problem.evaluate(next.ahead);
    const std::size_t size = next.ahead.size();
    std::vector<SquaredChanges> changes((size + blockSize - 1) / blockSize);
    parallelFor(
        changes.size(),
        [&](std::size_t block) {
            const std::size_t first = block * blockSize;
            const std::size_t last = std::min(size, first + blockSize);
            problem.writeSlopes(next.ahead, first,
                                std::span(next.slopes).subspan(first, last - first));
            SquaredChanges sum;
            for (std::size_t i = first; i < last; ++i) {
                sum.point += getSquare(next.ahead[i] - now.ahead[i]);
                sum.slope += getSquare(next.slopes[i] - now.slopes[i]);
            }
            changes[block] = sum;
        },
        1);
    const SquaredChanges total = std::accumulate(changes.begin(), changes.end(), SquaredChanges{});
    return std::sqrt(total.point / std::max(total.slope, 1e-300));
}

}  // namespace ktplace::solver
