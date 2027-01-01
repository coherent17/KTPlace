#include "gui/kt_layoutView.h"

#include "datamodel/kt_dm.h"
#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutRenderer.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_selectionSet.h"
#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"
#include "visualization/kt_frame.h"
#include "visualization/kt_png.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <imgui_internal.h>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr double marginAroundDie = 1.08;
constexpr double zoomPerNotch = 1.25;
constexpr double longestMove = 0.6;
constexpr double shortestMove = 0.15;
constexpr double restAfterInput = 0.15;
constexpr double restBeforeRemembering = 0.8;
constexpr double slowDraw = 18.0;
constexpr double fastDraw = 7.0;
constexpr std::size_t maxNetStride = 64;
constexpr std::size_t maxNetsShownByPicking = 20000;
constexpr float minLabelHeight = 13.0F;
constexpr double leastToPoint = 3.0;
constexpr float overviewSide = 150.0F;
constexpr float scaleBarWidth = 130.0F;
constexpr float footerInset = 20.0F;
constexpr float footerHeight = 54.0F;
constexpr float leastForNotes = 700.0F;
constexpr float legendWidth = 210.0F;
constexpr float legendBarHeight = 8.0F;

class CanvasTexture {
public:
    CanvasTexture() = default;
    ~CanvasTexture() {
        retire();
        for (const std::unique_ptr<ImTextureData> &old : retired) {
            ImGui::UnregisterUserTexture(old.get());
            ImGui::GetPlatformIO().Textures.find_erase(old.get());
        }
    }

    CanvasTexture(const CanvasTexture &) = delete;
    CanvasTexture &operator=(const CanvasTexture &) = delete;

    ImageView getImage(int width, int height) {
        std::erase_if(retired, [](const std::unique_ptr<ImTextureData> &old) {
            const bool isGone = old->Status == ImTextureStatus_Destroyed;
            if (isGone) {
                ImGui::UnregisterUserTexture(old.get());
            }
            return isGone;
        });
        if (!data || data->Width != width || data->Height != height) {
            retire();
            data = std::make_unique<ImTextureData>();
            data->Create(ImTextureFormat_RGBA32, width, height);
            ImGui::RegisterUserTexture(data.get());
        }
        const auto columns = static_cast<std::size_t>(width);
        const auto rows = static_cast<std::size_t>(height);
        return {.pixels = {static_cast<std::uint32_t *>(data->GetPixels()), columns * rows},
                .width = columns,
                .height = rows};
    }

    void markChanged() {
        ImTextureDataQueueUpload(data.get(), 0, 0, data->Width, data->Height);
    }

    [[nodiscard]] ImTextureRef getReference() const {
        return data->GetTexRef();
    }

private:
    void retire() {
        if (data) {
            data->WantDestroyNextFrame = true;
            retired.push_back(std::move(data));
        }
    }

    std::unique_ptr<ImTextureData> data;
    std::vector<std::unique_ptr<ImTextureData>> retired;
};

struct Shown {
    std::shared_ptr<const LayoutFrame> frame;
    Camera camera;
    LayoutStyle style;
    double progress = 1.0;
    std::size_t selectionVersion = 0;
    std::size_t netStride = 1;
    int width = 0;
    int height = 0;

    friend bool operator==(const Shown &, const Shown &) = default;
};

enum class Drag : std::uint8_t { None, Pan, ZoomBox, SelectBox, Ruler, Overview };

struct Ruler {
    Point from;
    Point to;
};

struct View {
    Camera camera;
    bool isFitted = true;

    friend bool operator==(const View &a, const View &b) {
        return a.isFitted == b.isFitted && (a.isFitted || a.camera == b.camera);
    }
};

struct Overview {
    ImRect area;
    Point origin;
    double scale = 1.0;

    [[nodiscard]] ImVec2 getOnWindow(const Point &place) const {
        return {area.Min.x + static_cast<float>((place.x - origin.x) * scale),
                area.Max.y - static_cast<float>((place.y - origin.y) * scale)};
    }
    [[nodiscard]] Point getPlace(const ImVec2 &onWindow) const {
        return Point(origin.x + (onWindow.x - area.Min.x) / scale,
                     origin.y + (area.Max.y - onWindow.y) / scale);
    }
};

void drawNote(ImDrawList &canvas, const ImVec2 &start, const ImVec2 &end) {
    const float inset = getPixels(7.0F);
    canvas.AddRectFilled(ImVec2(start.x - inset, start.y - inset),
                         ImVec2(end.x + inset, end.y + inset), getPaint(Theme::ground, 0.78F),
                         inset);
}

std::string getHeatText(Heat heat, double value) {
    switch (heat) {
        case Heat::CellDensity:
            return std::format("{:.0f}%", 100.0 * value);
        case Heat::PinDensity:
            return std::format("{:.0f} pins", value);
        case Heat::RoutingDemand:
            return std::format("{:.1f} nets", value);
        case Heat::None:
            break;
    }
    return {};
}

ImU32 getPaintOf(const Color &color) {
    return getPaint(ImVec4(color.red, color.green, color.blue, color.alpha));
}

double getRoundLength(double length) {
    const double power = std::pow(10.0, std::floor(std::log10(length)));
    const double lead = length / power;
    return power * (lead >= 5.0 ? 5.0 : lead >= 2.0 ? 2.0 : 1.0);
}

}  // namespace

class LayoutView::Impl {
public:
    void show(std::shared_ptr<const LayoutFrame> next, bool isSmooth);
    void draw();
    bool saveImage(const std::string &file);
    void zoomTo(const BBox &area);
    void zoomBy(double factor) {
        if (frame->isDrawable()) {
            zoomAt(factor, camera.center);
        }
    }
    void zoomFit() {
        isFitted = true;
        lastInput = ImGui::GetTime();
    }
    void stepView(int step);
    [[nodiscard]] BBox getSelectedBounds() const;
    std::size_t showConnectivity();
    [[nodiscard]] bool isMoving() const;
    [[nodiscard]] ImVec2 getOnWindow(const Point &place) const {
        const Point pixel = camera.getPixel(place, getMiddle());
        return {corner.x + static_cast<float>(pixel.x),
                corner.y + size.y - static_cast<float>(pixel.y)};
    }

    std::shared_ptr<const LayoutFrame> frame = std::make_shared<LayoutFrame>();
    std::size_t framesShown = 0;
    SelectionSet selection;
    LayoutStyle style;
    std::optional<Point> cursorPlace;
    double drawMilliseconds = 0.0;
    std::vector<Ruler> rulers;
    bool isMeasuring = false;

private:
    [[nodiscard]] Point getMiddle() const {
        return Point(0.5 * size.x, 0.5 * size.y);
    }
    [[nodiscard]] Point getPlace(const ImVec2 &onWindow) const {
        return camera.getPlace(Point(onWindow.x - corner.x, size.y - (onWindow.y - corner.y)),
                               getMiddle());
    }
    [[nodiscard]] BBox getWindowArea() const {
        return BBox(getPlace(ImVec2(corner.x, corner.y + size.y)),
                    getPlace(ImVec2(corner.x + size.x, corner.y)));
    }
    [[nodiscard]] BBox getDraggedBox() const;
    [[nodiscard]] std::vector<std::uint32_t> getCellsIn(const BBox &area) const;
    [[nodiscard]] std::optional<Overview> getOverview() const;
    [[nodiscard]] double getProgress() const;
    [[nodiscard]] Motion getMotion(double progress) const;
    [[nodiscard]] std::optional<std::uint32_t> getCellAt(const Point &place) const;
    [[nodiscard]] std::size_t chooseNetStride() const;

    void aimAt(const BBox &area);
    void zoomAt(double factor, const Point &anchor);
    void rememberView();
    void handleMouse();
    void handleClick(const ImVec2 &mouse);
    [[nodiscard]] Drag chooseDrag() const;
    void followDrag();
    void endDrag();
    void redraw();
    void updateRenderer();
    void drawLabels(ImDrawList &canvas) const;
    void drawLabel(ImDrawList &canvas, std::uint32_t cell) const;
    void drawLegend(ImDrawList &canvas) const;
    void drawScaleBar(ImDrawList &canvas) const;
    void drawCursorPlace(ImDrawList &canvas) const;
    void drawPointedCell(ImDrawList &canvas) const;
    void drawRuler(ImDrawList &canvas, const Ruler &ruler) const;
    void drawOverview(ImDrawList &canvas, const Overview &overview) const;
    void drawMouseTool(ImDrawList &canvas) const;

    std::unique_ptr<LayoutRenderer> renderer;
    std::vector<std::uint32_t> largeCells;
    std::vector<float> fromX;
    std::vector<float> fromY;
    double moveStart = 0.0;
    double moveTime = 0.0;
    double lastShown = 0.0;
    double lastInput = -1.0;
    Camera camera;
    bool isFitted = true;
    ImVec2 corner;
    ImVec2 size;
    std::vector<View> views;
    std::size_t viewAt = 0;
    Drag drag = Drag::None;
    ImVec2 dragStart;
    Shown shown;
    CanvasTexture texture;
    std::shared_ptr<const HeatMap> heatMap;
    std::shared_ptr<const LayoutFrame> heatFrame;
    Heat heatShown = Heat::None;
    double hottest = 0.0;
    std::size_t markedVersion = 0;
};

double LayoutView::Impl::getProgress() const {
    if (moveTime <= 0.0) {
        return 1.0;
    }
    const double linear = std::clamp((ImGui::GetTime() - moveStart) / moveTime, 0.0, 1.0);
    return linear * linear * (3.0 - 2.0 * linear);
}

bool LayoutView::Impl::isMoving() const {
    return moveTime > 0.0 || shown.netStride > 1;
}

Motion LayoutView::Impl::getMotion(double progress) const {
    if (progress >= 1.0 || fromX.size() != frame->x.size()) {
        return {.fromX = frame->x, .fromY = frame->y, .toX = frame->x, .toY = frame->y};
    }
    return {.fromX = fromX, .fromY = fromY, .toX = frame->x, .toY = frame->y, .progress = progress};
}

void LayoutView::Impl::show(std::shared_ptr<const LayoutFrame> next, bool isSmooth) {
    const double now = ImGui::GetTime();
    if (next->geometry != frame->geometry) {
        renderer = next->isDrawable() ? std::make_unique<LayoutRenderer>(next->geometry) : nullptr;
        selection.clear();
        largeCells.clear();
        heatFrame.reset();
        rulers.clear();
        views.clear();
        moveTime = 0.0;
        zoomFit();
        if (next->isDrawable()) {
            for (std::uint32_t c = 0; c < next->geometry->kind.size(); ++c) {
                if (getLayerOf(next->geometry->kind[c]) != Layer::StandardCells) {
                    largeCells.push_back(c);
                }
            }
        }
    } else if (isSmooth && next->isDrawable()) {
        const Motion motion = getMotion(getProgress());
        std::vector<float> x(next->x.size());
        std::vector<float> y(next->y.size());
        for (std::size_t c = 0; c < x.size(); ++c) {
            x[c] = static_cast<float>(
                std::lerp(static_cast<double>(motion.fromX[c]), motion.toX[c], motion.progress));
            y[c] = static_cast<float>(
                std::lerp(static_cast<double>(motion.fromY[c]), motion.toY[c], motion.progress));
        }
        fromX = std::move(x);
        fromY = std::move(y);
        moveStart = now;
        moveTime = std::clamp(0.9 * (now - lastShown), shortestMove, longestMove);
    } else {
        moveTime = 0.0;
    }
    lastShown = now;
    frame = std::move(next);
    ++framesShown;
}

std::optional<std::uint32_t> LayoutView::Impl::getCellAt(const Point &place) const {
    std::optional<std::uint32_t> best;
    float bestArea = std::numeric_limits<float>::max();
    const LayoutGeometry &geometry = *frame->geometry;
    for (std::uint32_t c = 0; c < frame->x.size(); ++c) {
        const double right = place.x - frame->x[c];
        const double up = place.y - frame->y[c];
        if (right < 0.0 || up < 0.0 || right > geometry.width[c] || up > geometry.height[c]) {
            continue;
        }
        const float area = geometry.width[c] * geometry.height[c];
        if (area < bestArea && style[getLayerOf(geometry.kind[c])].isShown) {
            best = c;
            bestArea = area;
        }
    }
    return best;
}

std::size_t LayoutView::Impl::showConnectivity() {
    std::vector<std::uint32_t> nets;
    if (frame->isDrawable()) {
        for (const std::uint32_t c : selection.getCells()) {
            std::ranges::copy(frame->geometry->getNetsOf(c), std::back_inserter(nets));
            if (nets.size() > maxNetsShownByPicking) {
                break;
            }
        }
    }
    selection.markNets(std::move(nets));
    return selection.getNets().size();
}

BBox LayoutView::Impl::getSelectedBounds() const {
    BBox box = BBox::getEmpty();
    if (frame->isDrawable()) {
        box.extend(frame->getCellsBounds(selection.getCells()));
        box.extend(frame->getNetsBounds(selection.getNets()));
    }
    return box;
}

void LayoutView::Impl::aimAt(const BBox &area) {
    const double least = 4.0 * frame->geometry->typicalWidth;
    const double footer = std::min(getPixels(footerHeight), 0.25F * size.y);
    camera.scale = std::min(size.x / std::max(area.getWidth(), least),
                            (size.y - footer) / std::max(area.getHeight(), least)) /
                   marginAroundDie;
    const Point middle = area.getCenter();
    camera.center = Point(middle.x, middle.y - 0.5 * footer / camera.scale);
}

void LayoutView::Impl::zoomTo(const BBox &area) {
    if (frame->isDrawable() && !area.isEmpty() && size.x > 0.0F) {
        aimAt(area);
        isFitted = false;
        lastInput = ImGui::GetTime();
    }
}

void LayoutView::Impl::zoomAt(double factor, const Point &anchor) {
    const BBox &die = frame->geometry->die;
    const double least = 0.2 * std::min(size.x / die.getWidth(), size.y / die.getHeight());
    const double scale =
        std::clamp(camera.scale * factor, least, 400.0 / frame->geometry->typicalWidth);
    const double kept = camera.scale / scale;
    camera.center = Point(anchor.x + (camera.center.x - anchor.x) * kept,
                          anchor.y + (camera.center.y - anchor.y) * kept);
    camera.scale = scale;
    isFitted = false;
    lastInput = ImGui::GetTime();
}

void LayoutView::Impl::handleClick(const ImVec2 &mouse) {
    const std::optional<std::uint32_t> cell = getCellAt(getPlace(mouse));
    if (ImGui::GetIO().KeyCtrl) {
        if (cell) {
            selection.toggleCell(*cell);
        }
    } else if (cell) {
        selection.markNets({});
        selection.selectCells({*cell});
    } else {
        selection.clear();
    }
}

void LayoutView::Impl::rememberView() {
    const View view{.camera = camera, .isFitted = isFitted};
    if (views.empty()) {
        views = {view};
        viewAt = 0;
    } else if (views[viewAt] != view) {
        views.resize(viewAt + 1);
        views.push_back(view);
        ++viewAt;
    }
}

void LayoutView::Impl::stepView(int step) {
    if (!frame->isDrawable()) {
        return;
    }
    rememberView();
    const auto last = static_cast<std::ptrdiff_t>(views.size()) - 1;
    viewAt = static_cast<std::size_t>(
        std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(viewAt) + step, 0, last));
    camera = views[viewAt].camera;
    isFitted = views[viewAt].isFitted;
    lastInput = ImGui::GetTime();
}

BBox LayoutView::Impl::getDraggedBox() const {
    BBox box = BBox::getEmpty();
    box.extend(getPlace(dragStart));
    box.extend(getPlace(ImGui::GetIO().MousePos));
    return box;
}

std::vector<std::uint32_t> LayoutView::Impl::getCellsIn(const BBox &area) const {
    std::vector<std::uint32_t> inside;
    for (std::uint32_t c = 0; c < frame->x.size(); ++c) {
        const BBox box = frame->getCellBounds(c);
        if (area.contains(box.lowerLeft) && area.contains(box.upperRight) &&
            style[getLayerOf(frame->geometry->kind[c])].isShown) {
            inside.push_back(c);
        }
    }
    return inside;
}

std::optional<Overview> LayoutView::Impl::getOverview() const {
    const BBox &die = frame->geometry->die;
    const BBox window = getWindowArea();
    if (window.contains(die.lowerLeft) && window.contains(die.upperRight)) {
        return std::nullopt;
    }
    const double scale = getPixels(overviewSide) / std::max(die.getWidth(), die.getHeight());
    const ImVec2 end(corner.x + size.x - getPixels(footerInset),
                     corner.y + size.y - getPixels(footerInset) - ImGui::GetFrameHeight());
    return Overview{.area = ImRect(ImVec2(end.x - static_cast<float>(die.getWidth() * scale),
                                          end.y - static_cast<float>(die.getHeight() * scale)),
                                   end),
                    .origin = die.lowerLeft,
                    .scale = scale};
}

Drag LayoutView::Impl::chooseDrag() const {
    const ImGuiIO &io = ImGui::GetIO();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        return ImGui::IsMouseDown(ImGuiMouseButton_Middle) ? Drag::Pan : Drag::None;
    }
    if (const std::optional<Overview> overview = getOverview();
        overview && overview->area.Contains(io.MousePos)) {
        return Drag::Overview;
    }
    if (isMeasuring) {
        return Drag::Ruler;
    }
    if (io.KeyShift) {
        return Drag::ZoomBox;
    }
    return io.KeyCtrl ? Drag::SelectBox : Drag::Pan;
}

void LayoutView::Impl::followDrag() {
    const ImGuiIO &io = ImGui::GetIO();
    const bool hasMoved = io.MouseDelta.x != 0.0F || io.MouseDelta.y != 0.0F;
    if (drag == Drag::Ruler) {
        Point &end = rulers.back().to;
        const Point &start = rulers.back().from;
        end = getPlace(io.MousePos);
        if (io.KeyShift) {
            const bool isFlat = std::abs(end.x - start.x) > std::abs(end.y - start.y);
            end = isFlat ? Point(end.x, start.y) : Point(start.x, end.y);
        }
    } else if (drag == Drag::Overview) {
        if (const std::optional<Overview> overview = getOverview()) {
            camera.center = overview->getPlace(io.MousePos);
            isFitted = false;
            lastInput = ImGui::GetTime();
        }
    } else if (drag == Drag::Pan && hasMoved &&
               (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0F) ||
                ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 1.0F))) {
        camera.center = Point(camera.center.x - io.MouseDelta.x / camera.scale,
                              camera.center.y + io.MouseDelta.y / camera.scale);
        isFitted = false;
        lastInput = ImGui::GetTime();
    }
}

void LayoutView::Impl::endDrag() {
    const ImGuiIO &io = ImGui::GetIO();
    const bool isClick = io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < 16.0F;
    if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        return;
    }
    if (drag == Drag::Ruler && isClick) {
        rulers.pop_back();
    } else if ((drag == Drag::Pan || drag == Drag::SelectBox) && isClick) {
        handleClick(io.MousePos);
    } else if (drag == Drag::SelectBox) {
        selection.addCells(getCellsIn(getDraggedBox()));
    } else if (drag == Drag::ZoomBox && !isClick) {
        zoomTo(getDraggedBox());
    }
}

void LayoutView::Impl::handleMouse() {
    const ImGuiIO &io = ImGui::GetIO();
    const bool isHovered = ImGui::IsItemHovered();
    cursorPlace = isHovered ? std::optional(getPlace(io.MousePos)) : std::nullopt;
    if (isHovered && io.MouseWheel != 0.0F) {
        zoomAt(std::pow(zoomPerNotch, io.MouseWheel), getPlace(io.MousePos));
    }
    if (ImGui::IsItemActivated()) {
        drag = chooseDrag();
        dragStart = io.MousePos;
        if (drag == Drag::Ruler) {
            const Point start = getPlace(dragStart);
            rulers.push_back({.from = start, .to = start});
        }
    }
    if (ImGui::IsItemActive()) {
        followDrag();
    } else if (drag != Drag::None) {
        endDrag();
        drag = Drag::None;
    } else if (isMeasuring && takeEscape()) {
        isMeasuring = false;
    }
}

std::size_t LayoutView::Impl::chooseNetStride() const {
    const bool isBusy = moveTime > 0.0 || ImGui::GetTime() - lastInput < restAfterInput;
    if (!style.showsNets() || !isBusy) {
        return 1;
    }
    if (drawMilliseconds > slowDraw) {
        return std::min(maxNetStride, 2 * shown.netStride);
    }
    return drawMilliseconds < fastDraw ? std::max<std::size_t>(1, shown.netStride / 2)
                                       : shown.netStride;
}

void LayoutView::Impl::updateRenderer() {
    if (markedVersion != selection.getVersion()) {
        renderer->setMarked(selection.getCells(), selection.getNets());
        markedVersion = selection.getVersion();
    }
    if (style.heat != Heat::None && (heatFrame != frame || heatShown != style.heat)) {
        heatFrame = frame;
        heatShown = style.heat;
        heatMap = std::make_shared<HeatMap>(frame->getHeatMap(style.heat));
        hottest = style.heat == Heat::CellDensity ? 1.0 : heatMap->p99;
        renderer->setHeatMap(heatMap, hottest);
    }
}

void LayoutView::Impl::redraw() {
    const double progress = getProgress();
    if (progress >= 1.0) {
        moveTime = 0.0;
    }
    const Shown next{.frame = frame,
                     .camera = camera,
                     .style = style,
                     .progress = progress,
                     .selectionVersion = selection.getVersion(),
                     .netStride = chooseNetStride(),
                     .width = static_cast<int>(size.x),
                     .height = static_cast<int>(size.y)};
    if (next == shown) {
        return;
    }
    updateRenderer();
    shown = next;
    const ImageView image = texture.getImage(shown.width, shown.height);
    const auto start = std::chrono::steady_clock::now();
    renderer->draw(getMotion(progress), camera, style, image, shown.netStride);
    drawMilliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    texture.markChanged();
}

void LayoutView::Impl::drawLabel(ImDrawList &canvas, std::uint32_t cell) const {
    const BBox box = frame->getCellBounds(cell);
    const ImVec2 from = getOnWindow(Point(box.lowerLeft.x, box.upperRight.y));
    const ImVec2 to = getOnWindow(Point(box.upperRight.x, box.lowerLeft.y));
    const std::string &name = frame->geometry->name[cell];
    const ImVec2 words = ImGui::CalcTextSize(name.c_str());
    if (to.y - from.y >= minLabelHeight && to.x - from.x > words.x + 6.0F) {
        canvas.AddText(ImVec2(0.5F * (from.x + to.x - words.x), 0.5F * (from.y + to.y - words.y)),
                       ImGui::GetColorU32(ImGuiCol_Text, 0.9F), name.c_str());
    }
}

void LayoutView::Impl::drawLabels(ImDrawList &canvas) const {
    const LayoutGeometry &geometry = *frame->geometry;
    const BBox window = getWindowArea();
    for (const std::uint32_t c : largeCells) {
        if (style[getLayerOf(geometry.kind[c])].isShown &&
            frame->getCellBounds(c).isOverlapping(window)) {
            drawLabel(canvas, c);
        }
    }
    const double rowHeight = geometry.rows.empty() ? 1.0 : geometry.rows.front().getHeight();
    if (rowHeight * camera.scale < minLabelHeight || !style[Layer::StandardCells].isShown) {
        return;
    }
    for (std::uint32_t c = 0; c < frame->x.size(); ++c) {
        if (geometry.kind[c] == CellKind::Movable &&
            frame->getCellBounds(c).isOverlapping(window)) {
            drawLabel(canvas, c);
        }
    }
}

void LayoutView::Impl::drawLegend(ImDrawList &canvas) const {
    const float line = ImGui::GetFontSize() + getPixels(5.0F);
    const float barHeight = getPixels(legendBarHeight);
    const ImVec2 start(corner.x + getPixels(footerInset), corner.y + getPixels(footerInset));
    const ImVec2 end(start.x + getPixels(legendWidth), start.y + 2.0F * line + barHeight);
    drawNote(canvas, start, end);
    const auto drawWords = [&](float top, const std::string &left, const std::string &right,
                               const ImVec4 &color) {
        canvas.AddText(ImVec2(start.x, top), getPaint(color), left.c_str());
        canvas.AddText(ImVec2(end.x - getTextWidth(right), top), getPaint(color), right.c_str());
    };
    std::string here;
    if (cursorPlace && frame->geometry->die.contains(*cursorPlace)) {
        const Point bin = heatMap->getBin(*cursorPlace);
        here = getHeatText(heatShown,
                           heatMap->at(std::min(static_cast<std::size_t>(bin.x), heatMap->nx - 1),
                                       std::min(static_cast<std::size_t>(bin.y), heatMap->ny - 1)));
    }
    drawWords(start.y, std::string(getTitle(heatShown)), here, Theme::text);
    const float step = (end.x - start.x) / static_cast<float>(heatColors.size() - 1);
    for (std::size_t k = 0; k + 1 < heatColors.size(); ++k) {
        const float left = start.x + static_cast<float>(k) * step;
        const ImU32 from = getPaintOf(heatColors[k]);
        const ImU32 to = getPaintOf(heatColors[k + 1]);
        canvas.AddRectFilledMultiColor(ImVec2(left, start.y + line),
                                       ImVec2(left + step, start.y + line + barHeight), from, to,
                                       to, from);
    }
    drawWords(end.y - ImGui::GetFontSize(), getHeatText(heatShown, 0.0),
              getHeatText(heatShown, hottest), Theme::muted);
}

void LayoutView::Impl::drawScaleBar(ImDrawList &canvas) const {
    const double length = getRoundLength(getPixels(scaleBarWidth) / camera.scale);
    const std::string words = std::format("{:g}", length);
    const auto width = static_cast<float>(length * camera.scale);
    const float notch = getPixels(5.0F);
    const ImVec2 start(corner.x + getPixels(footerInset),
                       corner.y + size.y - getPixels(footerInset));
    const ImVec2 end(start.x + width, start.y);
    const float top = start.y - ImGui::GetFontSize() - getPixels(3.0F);
    drawNote(canvas, ImVec2(start.x, top), end);
    const std::array line{ImVec2(start.x, start.y - notch), start, end,
                          ImVec2(end.x, end.y - notch)};
    canvas.AddPolyline(line.data(), static_cast<int>(line.size()), getPaint(Theme::muted),
                       getPixels(1.5F));
    canvas.AddText(ImVec2(start.x + 0.5F * (width - getTextWidth(words)), top),
                   getPaint(Theme::muted), words.c_str());
}

void LayoutView::Impl::drawCursorPlace(ImDrawList &canvas) const {
    const std::string words = std::format("{:.1f}, {:.1f}", cursorPlace->x, cursorPlace->y);
    const ImVec2 end(corner.x + size.x - getPixels(footerInset),
                     corner.y + size.y - getPixels(footerInset));
    const ImVec2 start(end.x - getTextWidth(words), end.y - ImGui::GetFontSize());
    drawNote(canvas, start, end);
    canvas.AddText(start, getPaint(Theme::muted), words.c_str());
}

void LayoutView::Impl::drawPointedCell(ImDrawList &canvas) const {
    if (frame->geometry->typicalWidth * camera.scale < leastToPoint || moveTime > 0.0) {
        return;
    }
    const std::optional<std::uint32_t> cell = getCellAt(*cursorPlace);
    if (!cell) {
        return;
    }
    const BBox box = frame->getCellBounds(*cell);
    const ImVec2 from = getOnWindow(Point(box.lowerLeft.x, box.upperRight.y));
    const ImVec2 to = getOnWindow(Point(box.upperRight.x, box.lowerLeft.y));
    canvas.AddRect(from, to, getPaint(Theme::text), 0.0F, 0, getPixels(1.5F));
    const std::string words = std::format("{}   {:g} \u00d7 {:g}", frame->geometry->name[*cell],
                                          box.getWidth(), box.getHeight());
    const float inset = getPixels(footerInset);
    const float line = ImGui::GetFontSize();
    const ImVec2 start(std::max(corner.x + inset, from.x + getPixels(7.0F)),
                       std::max(corner.y + inset, from.y - line - getPixels(11.0F)));
    drawNote(canvas, start, ImVec2(start.x + getTextWidth(words), start.y + line));
    canvas.AddText(start, getPaint(Theme::text), words.c_str());
}

void LayoutView::Impl::drawRuler(ImDrawList &canvas, const Ruler &ruler) const {
    const ImVec2 from = getOnWindow(ruler.from);
    const ImVec2 to = getOnWindow(ruler.to);
    const ImVec2 along(to.x - from.x, to.y - from.y);
    const float length = std::hypot(along.x, along.y);
    if (length < 1.0F) {
        return;
    }
    const float reach = getPixels(5.0F) / length;
    const ImVec2 across(-along.y * reach, along.x * reach);
    const ImU32 color = getPaint(Theme::warning);
    const float width = getPixels(1.5F);
    canvas.AddLine(from, to, color, width);
    for (const ImVec2 &end : {from, to}) {
        canvas.AddLine(ImVec2(end.x - across.x, end.y - across.y),
                       ImVec2(end.x + across.x, end.y + across.y), color, width);
    }
    const double right = std::abs(ruler.to.x - ruler.from.x);
    const double up = std::abs(ruler.to.y - ruler.from.y);
    std::string words = std::format("{:.1f}", std::hypot(right, up));
    if (right > 0.0 && up > 0.0) {
        words += std::format("   ({:.1f}, {:.1f})", right, up);
    }
    const ImVec2 middle(0.5F * (from.x + to.x), 0.5F * (from.y + to.y));
    const ImVec2 start(middle.x - 0.5F * getTextWidth(words),
                       middle.y - ImGui::GetFontSize() - getPixels(12.0F));
    drawNote(canvas, start, ImVec2(start.x + getTextWidth(words), start.y + ImGui::GetFontSize()));
    canvas.AddText(start, color, words.c_str());
}

void LayoutView::Impl::drawOverview(ImDrawList &canvas, const Overview &overview) const {
    const LayoutGeometry &geometry = *frame->geometry;
    const ImRect &area = overview.area;
    drawNote(canvas, area.Min, area.Max);
    canvas.AddRectFilled(area.Min, area.Max, getPaint(Theme::text, 0.07F));
    for (const std::uint32_t c : largeCells) {
        const BBox box = frame->getCellBounds(c);
        const ImVec2 from = overview.getOnWindow(Point(box.lowerLeft.x, box.upperRight.y));
        const ImVec2 to = overview.getOnWindow(Point(box.upperRight.x, box.lowerLeft.y));
        const Layer layer = getLayerOf(geometry.kind[c]);
        if (to.x - from.x > 1.0F && to.y - from.y > 1.0F && style[layer].isShown) {
            Color fill = style[layer].color;
            fill.alpha = 0.5F;
            canvas.AddRectFilled(from, to, getPaintOf(fill));
        }
    }
    const BBox window = getWindowArea();
    ImRect shownArea(overview.getOnWindow(Point(window.lowerLeft.x, window.upperRight.y)),
                     overview.getOnWindow(Point(window.upperRight.x, window.lowerLeft.y)));
    const float least = getPixels(8.0F);
    shownArea.Expand(ImVec2(std::max(0.0F, 0.5F * (least - shownArea.GetWidth())),
                            std::max(0.0F, 0.5F * (least - shownArea.GetHeight()))));
    canvas.PushClipRect(area.Min, area.Max, true);
    canvas.AddRectFilled(shownArea.Min, shownArea.Max, getPaint(Theme::accent, 0.2F));
    canvas.AddRect(shownArea.Min, shownArea.Max, getPaint(Theme::accent), 0.0F, 0, getPixels(1.5F));
    canvas.PopClipRect();
}

void LayoutView::Impl::drawMouseTool(ImDrawList &canvas) const {
    const ImVec2 mouse = ImGui::GetMousePos();
    if (drag == Drag::ZoomBox || drag == Drag::SelectBox) {
        const ImVec4 color =
            drag == Drag::ZoomBox
                ? Theme::accent
                : ImGui::ColorConvertU32ToFloat4(getPaintOf(style[Layer::Selection].color));
        canvas.AddRectFilled(dragStart, mouse, getPaint(color, 0.15F));
        canvas.AddRect(dragStart, mouse, getPaint(color));
    } else if (isMeasuring && cursorPlace) {
        const ImU32 color = getPaint(Theme::warning, 0.35F);
        canvas.AddLine(ImVec2(corner.x, mouse.y), ImVec2(corner.x + size.x, mouse.y), color);
        canvas.AddLine(ImVec2(mouse.x, corner.y), ImVec2(mouse.x, corner.y + size.y), color);
    }
}

void LayoutView::Impl::draw() {
    corner = ImGui::GetCursorScreenPos();
    size = ImGui::GetContentRegionAvail();
    size = ImVec2(std::floor(size.x), std::floor(size.y));
    if (size.x < 8.0F || size.y < 8.0F) {
        return;
    }
    ImGui::InvisibleButton("layout", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
                               ImGuiButtonFlags_MouseButtonRight);
    if (!frame->isDrawable()) {
        return;
    }
    handleMouse();
    if (isFitted) {
        aimAt(frame->geometry->die);
    }
    if (drag == Drag::None && ImGui::GetTime() - lastInput > restBeforeRemembering) {
        rememberView();
    }
    redraw();
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    const ImVec2 end(corner.x + size.x, corner.y + size.y);
    canvas.AddImageRounded(texture.getReference(), corner, end, ImVec2(0.0F, 1.0F),
                           ImVec2(1.0F, 0.0F), IM_COL32_WHITE, getPixels(Theme::cardRounding));
    canvas.PushClipRect(corner, end, true);
    if (moveTime <= 0.0) {
        drawLabels(canvas);
    }
    for (const Ruler &ruler : rulers) {
        drawRuler(canvas, ruler);
    }
    if (cursorPlace && drag == Drag::None) {
        drawPointedCell(canvas);
    }
    drawMouseTool(canvas);
    if (style.heat != Heat::None) {
        drawLegend(canvas);
    }
    if (const std::optional<Overview> overview = getOverview()) {
        drawOverview(canvas, *overview);
    }
    if (size.x > getPixels(leastForNotes)) {
        drawScaleBar(canvas);
        if (cursorPlace) {
            drawCursorPlace(canvas);
        }
    }
    canvas.PopClipRect();
}

bool LayoutView::Impl::saveImage(const std::string &file) {
    if (!renderer || shown.width == 0) {
        return false;
    }
    updateRenderer();
    const auto width = static_cast<std::size_t>(shown.width);
    const auto height = static_cast<std::size_t>(shown.height);
    std::vector<std::uint32_t> pixels(width * height);
    renderer->draw(getMotion(1.0), camera, style,
                   {.pixels = pixels, .width = width, .height = height});
    Image image{.width = shown.width, .height = shown.height, .pixels = {}};
    image.pixels.reserve(pixels.size());
    for (std::size_t row = height; row-- > 0;) {
        for (const std::uint32_t pixel : std::span(pixels).subspan(row * width, width)) {
            image.pixels.push_back({.r = static_cast<std::uint8_t>(pixel),
                                    .g = static_cast<std::uint8_t>(pixel >> 8U),
                                    .b = static_cast<std::uint8_t>(pixel >> 16U)});
        }
    }
    return writePng(file, image);
}

LayoutView::LayoutView() : pImpl(std::make_unique<Impl>()) {}

LayoutView::~LayoutView() = default;

void LayoutView::show(std::shared_ptr<const LayoutFrame> frame, bool isSmooth) {
    pImpl->show(std::move(frame), isSmooth);
}

const LayoutFrame &LayoutView::getFrame() const {
    return *pImpl->frame;
}

SelectionSet &LayoutView::getSelection() {
    return pImpl->selection;
}

LayoutStyle &LayoutView::getStyle() {
    return pImpl->style;
}

std::size_t LayoutView::getVersion() const {
    return pImpl->framesShown + pImpl->selection.getVersion();
}

std::size_t LayoutView::showConnectivity() {
    return pImpl->showConnectivity();
}

void LayoutView::hideConnectivity() {
    pImpl->selection.markNets({});
}

void LayoutView::zoomFit() {
    pImpl->zoomFit();
}

void LayoutView::zoomTo(const BBox &area) {
    pImpl->zoomTo(area);
}

bool LayoutView::zoomToSelection() {
    const BBox area = pImpl->getSelectedBounds();
    zoomTo(area);
    return !area.isEmpty();
}

void LayoutView::zoomBy(double factor) {
    pImpl->zoomBy(factor);
}

void LayoutView::stepView(int step) {
    pImpl->stepView(step);
}

void LayoutView::toggleMeasuring() {
    pImpl->isMeasuring = !pImpl->isMeasuring;
}

void LayoutView::clearRulers() {
    pImpl->rulers.clear();
}

bool LayoutView::isMeasuring() const {
    return pImpl->isMeasuring;
}

std::size_t LayoutView::getNumRulers() const {
    return pImpl->rulers.size();
}

void LayoutView::draw() {
    pImpl->draw();
}

bool LayoutView::isMoving() const {
    return pImpl->isMoving();
}

ImVec2 LayoutView::getOnWindow(const Point &place) const {
    return pImpl->getOnWindow(place);
}

std::optional<Point> LayoutView::getCursorPlace() const {
    return pImpl->cursorPlace;
}

bool LayoutView::saveImage(const std::string &file) {
    return pImpl->saveImage(file);
}

}  // namespace ktplace::gui
