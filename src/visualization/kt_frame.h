#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "geometry/kt_geometry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ktplace {

class ktDM;

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;

    [[nodiscard]] static constexpr Rgb of(std::uint32_t hex) {
        return {.r = static_cast<std::uint8_t>(hex >> 16U),
                .g = static_cast<std::uint8_t>(hex >> 8U),
                .b = static_cast<std::uint8_t>(hex)};
    }

    friend bool operator==(const Rgb &, const Rgb &) = default;
};

struct Image {
    int width = 0;
    int height = 0;
    std::vector<Rgb> pixels;
};

struct FrameCell {
    std::uint32_t id = 0;
    float width = 0.0F;
    float height = 0.0F;
};

struct FrameScene {
    explicit FrameScene(const ktDM &db);

    BBox die;
    const std::vector<Region> &fences;
    std::vector<double> rows;
    std::vector<BBox> fixedCells;
    std::vector<FrameCell> movableCells;
    std::size_t numPads = 0;
};

struct CellPositions {
    std::vector<float> x;
    std::vector<float> y;

    [[nodiscard]] BBox getBox(const FrameCell &cell) const {
        return BBox::of(x[cell.id], y[cell.id], cell.width, cell.height);
    }
};

struct Snapshot {
    std::string stage;
    std::string heading;
    std::string note = {};
    double hpwl = 0.0;
    double hpwlBefore = 0.0;
    double overflow = 0.0;
};

inline constexpr double frameSize = 768.0;
inline constexpr double frameMargin = 36.0;
inline constexpr std::size_t rowLineEvery = 8;
inline constexpr std::array<std::uint32_t, 8> fenceColours{0xffb74d, 0xba68c8, 0x4db6ac, 0xf06292,
                                                           0x9575cd, 0xffd54f, 0x4fc3f7, 0xa1887f};

class ViewPort {
public:
    ViewPort(const BBox &die, double zoom);

    [[nodiscard]] double getScale() const noexcept {
        return scale;
    }
    [[nodiscard]] Point getPixel(const Point &place) const noexcept {
        return Point(left + (place.x - origin.x) * scale, bottom - (place.y - origin.y) * scale);
    }
    [[nodiscard]] BBox getPixels(const BBox &box) const noexcept {
        const Point lowerLeft = getPixel(box.lowerLeft);
        const Point upperRight = getPixel(box.upperRight);
        return BBox(Point(lowerLeft.x, upperRight.y), Point(upperRight.x, lowerLeft.y));
    }

private:
    Point origin;
    double scale = 1.0;
    double left = 0.0;
    double bottom = 0.0;
};

}  // namespace ktplace
