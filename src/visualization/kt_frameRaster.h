#pragma once

#include "visualization/kt_frame.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace ktplace {

struct BoundsSample {
    double upper = 0.0;
    double lower = 0.0;
};

void writeFrameRaster(const std::string &path, const FrameScene &scene, const FrameCaption &caption,
                      double zoom, bool drawRows = false);

void writeDemandRaster(const std::string &path, const FrameScene &scene,
                       const FrameCaption &caption, double zoom, std::size_t bins);

[[nodiscard]] bool writeBoundsPng(const std::string &path, std::string_view title,
                                  std::span<const BoundsSample> curve);

}  // namespace ktplace
