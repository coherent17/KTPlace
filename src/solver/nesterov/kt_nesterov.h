#pragma once

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

namespace ktplace::solver {

struct SmoothProblem {
    std::vector<float> lowest;
    std::vector<float> highest;
    std::function<void(std::span<const float> point)> evaluate;
    std::function<void(std::span<const float> point, std::size_t first, std::span<float> slopes)>
        writeSlopes;
};

class Nesterov {
public:
    static constexpr std::size_t blockSize = 4096;

    Nesterov(SmoothProblem smoothProblem, std::vector<float> start, double firstStep);

    void step();
    [[nodiscard]] std::span<const float> getPoint() const noexcept {
        return now.ahead;
    }
    [[nodiscard]] double getStepLength() const noexcept {
        return stepLength;
    }

private:
    struct Iterate {
        std::vector<float> settled;
        std::vector<float> ahead;
        std::vector<float> slopes;
    };

    void move(double momentum);
    double evaluateNext();

    SmoothProblem problem;
    Iterate now;
    Iterate next;
    double stepLength;
    double inertia = 1.0;
};

}  // namespace ktplace::solver
