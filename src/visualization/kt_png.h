#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace ktplace {

[[nodiscard]] bool writePng(const std::string &path, int width, int height,
                            std::span<const std::uint8_t> rgb);

}  // namespace ktplace
