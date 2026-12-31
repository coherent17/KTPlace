#include "visualization/kt_frame.h"

#include <algorithm>
#include <cmath>

namespace ktplace {

ViewPort::ViewPort(const BBox &die, double zoom) {
    constexpr double captionHeight = 116.0;
    constexpr double padding = 0.01;
    const double width = std::max(die.getWidth(), 1.0);
    const double height = std::max(die.getHeight(), 1.0);
    const double availableWidth = zoom * (frameSize - 2.0 * frameMargin) - 2.0;
    const double availableHeight = zoom * (frameSize - captionHeight - frameMargin) - 2.0;
    const double padded = 1.0 + 2.0 * padding;
    scale = std::min(availableWidth, availableHeight) / (padded * std::max(width, height));
    origin = Point(die.lowerLeft.x - padding * width, die.lowerLeft.y - padding * height);
    const double spare = zoom * (frameSize - 2.0 * frameMargin) - padded * width * scale;
    left = zoom * frameMargin + std::max(0.0, 0.5 * spare);
    bottom = zoom * (frameSize - frameMargin);
}

CellCounts CellCounts::of(const Graph &graph) {
    CellCounts counts;
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        ++(cell.isFixed ? counts.fixed : cell.isTerminal ? counts.pads : counts.movable);
    }
    return counts;
}

BBox getFixedCellBBox(const Graph &graph) {
    BBox fixed = BBox::getEmpty();
    BBox all = BBox::getEmpty();
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        const BBox box = BBox::of(cell.position.x, cell.position.y, std::max(cell.width, 1.0),
                                  std::max(cell.height, 1.0));
        all.extend(box);
        if (cell.isFixed || cell.isTerminal) {
            fixed.extend(box);
        }
    }
    if (!fixed.isEmpty()) {
        return fixed;
    }
    return all.isEmpty() ? BBox(Point(0.0, 0.0), Point(1.0, 1.0)) : all;
}

std::vector<double> getRowLines(const FrameScene &scene) {
    constexpr std::size_t maxRows = 8192;
    std::vector<double> ys;
    std::vector<double> heights;
    for (std::size_t v = 0; v < scene.graph.getNumCells(); ++v) {
        const Vertex &cell = scene.graph.getCell(v);
        if (!cell.isFixed && !cell.isTerminal) {
            ys.push_back(scene.y[v]);
            heights.push_back(cell.height);
        }
    }
    if (ys.empty()) {
        return {};
    }
    std::ranges::sort(ys);
    std::ranges::sort(heights);
    const double tolerance = std::max(heights[heights.size() / 2], 1e-9) * 0.25;

    std::vector<Interval> bands{Interval(ys.front(), ys.front())};
    for (const double y : ys) {
        if (y - bands.back().end > tolerance) {
            bands.emplace_back(y, y);
        }
        bands.back().end = y;
    }
    if (bands.size() < 2 || bands.size() > maxRows) {
        return {};
    }

    std::vector<double> gaps;
    for (std::size_t i = 1; i < bands.size(); ++i) {
        gaps.push_back(bands[i].start - bands[i - 1].start);
    }
    std::ranges::sort(gaps);
    const double pitch = gaps[gaps.size() / 2];
    const bool isRegular = std::ranges::all_of(gaps, [pitch](double gap) {
        const double rows = std::round(gap / pitch);
        return rows >= 1.0 && std::abs(gap - rows * pitch) <= 0.1 * pitch;
    });
    if (pitch <= tolerance || !isRegular) {
        return {};
    }
    std::vector<double> lines;
    for (const Interval &band : bands) {
        lines.push_back(band.end);
    }
    return lines;
}

}  // namespace ktplace
