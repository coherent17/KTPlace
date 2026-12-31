#pragma once

#include "datamodel/kt_solution.h"

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace ktplace {

struct FrameInfo {
    std::string note;
    std::string series;
    std::size_t step = 0;
    std::size_t numSteps = 0;
    double hpwl = 0.0;
    double hpwlInitial = 0.0;
    double overflow = 0.0;
    bool mandatory = false;
};

using FrameHook = std::function<void(const std::vector<float> &xs, const std::vector<float> &ys,
                                     const FrameInfo &info)>;

struct BoundsPoint {
    double upper = 0.0;
    double lower = 0.0;
};

using BoundsHook = std::function<void(std::span<const BoundsPoint> curve)>;

class Stage {
public:
    virtual ~Stage() = default;

    virtual void run() = 0;
    [[nodiscard]] virtual Solution getSolution() const = 0;
    virtual void setFrameHook(FrameHook hook) = 0;
    virtual void setBoundsHook(BoundsHook /*hook*/) {}

protected:
    Stage() = default;
    Stage(const Stage &) = default;
    Stage &operator=(const Stage &) = default;
    Stage(Stage &&) = default;
    Stage &operator=(Stage &&) = default;
};

}  // namespace ktplace
