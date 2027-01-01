#pragma once

#include "visualization/kt_frame.h"

#include <cstddef>
#include <functional>
#include <string>

namespace ktplace {

using DrawFrame = std::function<Image(std::size_t frame)>;

[[nodiscard]] bool writeAnimation(const std::string &path, std::size_t numFrames,
                                  const DrawFrame &drawFrame);

}  // namespace ktplace
