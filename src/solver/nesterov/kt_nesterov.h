#pragma once

#include <functional>
#include <vector>

namespace ktplace::solver {

struct SmoothProblem {
    std::function<void(std::vector<double> &point)> moveInside;
    std::function<void(const std::vector<double> &point, std::vector<double> &slope)> getSlope;
};

class Nesterov {
public:
    Nesterov(SmoothProblem smoothProblem, std::vector<double> start, double firstStep);

    void step();
    [[nodiscard]] const std::vector<double> &getPoint() const noexcept {
        return now.ahead;
    }
    [[nodiscard]] double getStepLength() const noexcept {
        return stepLength;
    }

private:
    struct Iterate {
        std::vector<double> settled;
        std::vector<double> ahead;
        std::vector<double> slope;
    };

    void settle();
    void lookAhead(double carry);
    [[nodiscard]] double getMeasuredStepLength() const;

    SmoothProblem problem;
    Iterate now;
    Iterate next;
    double stepLength;
    double momentum = 1.0;
};

}  // namespace ktplace::solver
