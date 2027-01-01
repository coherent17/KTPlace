#pragma once

#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutStyle.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace ktplace {
struct HeatMap;
}

namespace ktplace::gui {

struct ImageView {
    std::span<std::uint32_t> pixels;
    std::size_t width = 0;
    std::size_t height = 0;
};

struct Camera {
    Point center;
    double scale = 1.0;

    [[nodiscard]] Point getPixel(const Point &place, const Point &middle) const {
        return Point(middle.x + (place.x - center.x) * scale,
                     middle.y + (place.y - center.y) * scale);
    }
    [[nodiscard]] Point getPlace(const Point &pixel, const Point &middle) const {
        return Point(center.x + (pixel.x - middle.x) / scale,
                     center.y + (pixel.y - middle.y) / scale);
    }

    friend bool operator==(const Camera &, const Camera &) = default;
};

struct Motion {
    std::span<const float> fromX;
    std::span<const float> fromY;
    std::span<const float> toX;
    std::span<const float> toY;
    double progress = 1.0;
};

class LayoutRenderer {
public:
    explicit LayoutRenderer(std::shared_ptr<const LayoutGeometry> geometry);
    ~LayoutRenderer();

    LayoutRenderer(const LayoutRenderer &) = delete;
    LayoutRenderer &operator=(const LayoutRenderer &) = delete;

    void setFences(std::shared_ptr<const LayoutFences> fences);
    void setMarked(std::span<const std::uint32_t> cells, std::span<const std::uint32_t> nets);
    void setHeatMap(std::shared_ptr<const HeatMap> map, double hottest);
    void draw(const Motion &motion, const Camera &camera, const LayoutStyle &style,
              const ImageView &image, std::size_t netStride = 1);

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};

}  // namespace ktplace::gui
