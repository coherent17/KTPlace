#pragma once

#include "visualization/kt_gif.h"

#include <filesystem>
#include <string>

namespace ktplace {

[[nodiscard]] bool writeAnimatedGif(const std::filesystem::path &stillsDir,
                                    const std::string &gifPath, const GifTiming &timing);

}
