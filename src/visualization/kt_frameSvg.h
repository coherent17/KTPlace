#pragma once

#include "visualization/kt_frame.h"

#include <cstddef>
#include <string>

namespace ktplace {

void writeFrameSvg(const std::string &path, const FrameScene &scene, const FrameCaption &caption,
                   std::size_t step, std::size_t numSteps);

}  // namespace ktplace
