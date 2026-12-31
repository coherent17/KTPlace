#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ktplace {

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;

    [[nodiscard]] bool operator==(const Rgb &) const = default;
};

struct GifTiming {
    int delayCs = 0;
    int lastDelayCs = 0;
};

struct GifScreen {
    int width = 0;
    int height = 0;
    std::vector<Rgb> palette;

    [[nodiscard]] int getBitsPerPixel() const;
};

[[nodiscard]] std::vector<std::uint8_t> gifCompress(std::span<const std::uint8_t> pixels,
                                                    int bitsPerPixel);

[[nodiscard]] bool writeGif(const std::string &path, const GifScreen &screen,
                            std::span<const std::vector<std::uint8_t>> compressedFrames,
                            const GifTiming &timing);

}  // namespace ktplace
