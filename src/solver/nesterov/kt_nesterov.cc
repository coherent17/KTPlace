#include "solver/nesterov/kt_nesterov.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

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

}  // namespace

Nesterov::Nesterov(SmoothProblem smoothProblem, std::vector<double> start, double firstStep)
    : problem(std::move(smoothProblem)), stepLength(firstStep) {
    now.slope.resize(start.size());
    now.settled = start;
    now.ahead = std::move(start);
    problem.getSlope(now.ahead, now.slope);
    next = now;
}

void Nesterov::step() {
    const double nextMomentum = (1.0 + std::sqrt(4.0 * momentum * momentum + 1.0)) / 2.0;
    const double carry = (momentum - 1.0) / nextMomentum;
    double triedStep = 0.0;
    std::size_t attempt = 0;
    do {
        triedStep = stepLength;
        settle();
        lookAhead(carry);
        problem.getSlope(next.ahead, next.slope);
        stepLength = getMeasuredStepLength();
    } while (stepLength < enoughOfTriedStep * triedStep && ++attempt < maxAttempts);
    std::swap(now, next);
    momentum = nextMomentum;
}

void Nesterov::settle() {
    parallelFor(next.settled.size(), [this](std::size_t i) {
        next.settled[i] = now.ahead[i] - stepLength * now.slope[i];
    });
    problem.moveInside(next.settled);
}

void Nesterov::lookAhead(double carry) {
    parallelFor(next.ahead.size(), [&](std::size_t i) {
        next.ahead[i] = next.settled[i] + carry * (next.settled[i] - now.settled[i]);
    });
    problem.moveInside(next.ahead);
}

double Nesterov::getMeasuredStepLength() const {
    const SquaredChanges changes = getDeterministicSum(
        now.ahead.size(),
        [&](std::size_t i) {
            const double move = next.ahead[i] - now.ahead[i];
            const double change = next.slope[i] - now.slope[i];
            return SquaredChanges{.point = move * move, .slope = change * change};
        },
        SquaredChanges{});
    return std::sqrt(changes.point / std::max(changes.slope, 1e-300));
}

}  // namespace ktplace::solver
