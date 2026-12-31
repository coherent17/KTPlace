#pragma once

#include "geometry/kt_geometry.h"

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace ktplace {

struct Solution {
    std::vector<double> x;
    std::vector<double> y;

    [[nodiscard]] bool operator==(const Solution &) const = default;
    [[nodiscard]] Point getPosition(std::size_t cell) const {
        return Point(x[cell], y[cell]);
    }
};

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

using FrameHook = std::function<void(const Solution &solution, const FrameInfo &info)>;

struct BoundsPoint {
    double upper = 0.0;
    double lower = 0.0;
};

using BoundsHook = std::function<void(std::span<const BoundsPoint> curve)>;

struct ProgressHooks {
    FrameHook onFrame = {};
    BoundsHook onBounds = {};
};

}  // namespace ktplace
