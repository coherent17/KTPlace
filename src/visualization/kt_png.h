#pragma once

#include "visualization/kt_frame.h"

#include <string>

namespace ktplace {

[[nodiscard]] bool writePng(const std::string &path, const Image &image);

}
