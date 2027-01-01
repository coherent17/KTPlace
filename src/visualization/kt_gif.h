#pragma once

#include "visualization/kt_frame.h"

#include <cstdint>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace ktplace {

inline constexpr std::uint8_t unchangedPixel = 255;

[[nodiscard]] std::vector<std::uint8_t> getGifCompressed(std::span<const std::uint8_t> pixels);

class GifWriter {
public:
    GifWriter(const std::string &path, int imageWidth, int imageHeight,
              std::span<const Rgb> palette);

    void addFrame(std::span<const std::uint8_t> compressedPixels, int delayCs);
    [[nodiscard]] bool finish();

private:
    std::ofstream out;
    int width;
    int height;
};

}  // namespace ktplace
