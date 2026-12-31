#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace {

struct FrameScene {
    const Graph &graph;
    const std::vector<float> &x;
    const std::vector<float> &y;
    BBox die;
    const constraintMgr *fences = nullptr;
};

struct FrameCaption {
    std::string heading;
    std::string note;
    double hpwl = 0.0;
    double hpwlInitial = 0.0;
    double overflow = 0.0;
};

inline constexpr double frameSize = 768.0;
inline constexpr double frameMargin = 36.0;
inline constexpr std::size_t rowLineEvery = 8;
inline constexpr std::array<std::string_view, 8> fenceColours{
    "#ffb74d", "#ba68c8", "#4db6ac", "#f06292", "#9575cd", "#ffd54f", "#4fc3f7", "#a1887f"};

class ViewPort {
public:
    ViewPort(const BBox &die, double zoom);

    [[nodiscard]] double getScale() const noexcept {
        return scale;
    }
    [[nodiscard]] double getX(double x) const noexcept {
        return left + (x - origin.x) * scale;
    }
    [[nodiscard]] double getY(double y) const noexcept {
        return bottom - (y - origin.y) * scale;
    }

private:
    Point origin;
    double scale = 1.0;
    double left = 0.0;
    double bottom = 0.0;
};

struct CellCounts {
    std::size_t movable = 0;
    std::size_t fixed = 0;
    std::size_t pads = 0;

    [[nodiscard]] static CellCounts of(const Graph &graph);
};

[[nodiscard]] BBox getFixedCellBBox(const Graph &graph);
[[nodiscard]] std::vector<double> getRowLines(const FrameScene &scene);

}  // namespace ktplace
