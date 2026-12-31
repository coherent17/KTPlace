#pragma once

#include "datamodel/kt_solution.h"
#include "visualization/kt_frame.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace ktplace {

void writeFrameRaster(const std::string &path, const FrameScene &scene, const FrameCaption &caption,
                      double zoom, bool drawRows = false);

void writeDemandRaster(const std::string &path, const FrameScene &scene,
                       const FrameCaption &caption, double zoom, std::size_t bins);

[[nodiscard]] bool writeBoundsPng(const std::string &path, std::string_view title,
                                  std::span<const BoundsPoint> curve);

}  // namespace ktplace
