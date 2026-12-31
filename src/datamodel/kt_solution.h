#pragma once

#include "geometry/kt_geometry.h"

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace ktplace {

struct Solution {
    std::vector<Point> positions;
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

using FrameHook = std::function<void(const std::vector<float> &xs, const std::vector<float> &ys,
                                     const FrameInfo &info)>;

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
