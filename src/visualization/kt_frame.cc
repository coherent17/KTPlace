#include "visualization/kt_frame.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cstdint>

namespace ktplace {

FrameScene::FrameScene(const ktDM &db)
    : die(db.getPlacementDieBox()), fences(db.getConstraints().getRegions()) {
    for (const RowInfo &row : db.getRows()) {
        rows.push_back(row.coordinate);
    }
    std::ranges::stable_sort(rows);
    const auto repeated = std::ranges::unique(rows);
    rows.erase(repeated.begin(), repeated.end());

    std::uint32_t id = 0;
    for (const Vertex &cell : db.getGraph().getCells()) {
        if (cell.isMovable()) {
            movableCells.push_back({.id = id,
                                    .width = static_cast<float>(cell.width),
                                    .height = static_cast<float>(cell.height)});
        } else {
            fixedCells.push_back(cell.getBox());
            numPads += cell.isFixed ? 0 : 1;
        }
        ++id;
    }
}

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

}  // namespace ktplace
