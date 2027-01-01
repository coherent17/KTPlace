#pragma once

#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_selectionSet.h"

#include <cstddef>
#include <imgui.h>
#include <memory>
#include <optional>
#include <string>

namespace ktplace::gui {

class LayoutView {
public:
    LayoutView();
    ~LayoutView();

    LayoutView(const LayoutView &) = delete;
    LayoutView &operator=(const LayoutView &) = delete;

    void show(std::shared_ptr<const LayoutFrame> frame, bool isSmooth);
    [[nodiscard]] const LayoutFrame &getFrame() const;
    [[nodiscard]] SelectionSet &getSelection();
    [[nodiscard]] LayoutStyle &getStyle();
    [[nodiscard]] std::size_t getVersion() const;

    std::size_t showConnectivity();
    void hideConnectivity();
    void zoomFit();
    void zoomTo(const BBox &area);
    bool zoomToSelection();
    void zoomBy(double factor);
    void stepView(int step);
    void toggleMeasuring();
    void clearRulers();
    [[nodiscard]] bool isMeasuring() const;
    [[nodiscard]] std::size_t getNumRulers() const;

    void draw();
    [[nodiscard]] bool isMoving() const;
    [[nodiscard]] ImVec2 getOnWindow(const Point &place) const;
    [[nodiscard]] std::optional<Point> getCursorPlace() const;
    bool saveImage(const std::string &file);

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};

}  // namespace ktplace::gui
