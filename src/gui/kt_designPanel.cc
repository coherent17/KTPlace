#include "gui/kt_designPanel.h"

#include "gui/kt_layout.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"

#include <array>
#include <cstddef>
#include <format>
#include <imgui.h>
#include <string>
#include <string_view>

namespace ktplace::gui {

namespace {

std::size_t getCount(const LayoutGeometry &geometry, Layer layer) {
    if (layer == Layer::Rows) {
        return geometry.rows.size();
    }
    if (layer == Layer::Fences) {
        return geometry.fences.size();
    }
    for (const CellKind kind : cellKinds) {
        if (getLayerOf(kind) == layer) {
            return geometry.getCount(kind);
        }
    }
    return 0;
}

void drawTile(std::string_view name, std::size_t count) {
    ImGui::TableNextColumn();
    drawStrong(getGrouped(count), 21.0F);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - getPixels(6.0F));
    drawMuted(name, Theme::smallSize);
}

void drawProperty(std::string_view name, const std::string &value) {
    drawMuted(name);
    ImGui::SameLine();
    alignRight(ImGui::CalcTextSize(value.c_str()).x);
    ImGui::TextUnformatted(value.c_str());
}

void drawBar(float share) {
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, getPixels(5.0F));
    ImGui::Dummy(size);
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    const auto fill = [&](float width, ImU32 color) {
        canvas.AddRectFilled(corner, ImVec2(corner.x + width, corner.y + size.y), color,
                             0.5F * size.y);
    };
    fill(size.x, getPaint(getColor(0xffffff), 0.08F));
    fill(share * size.x, getPaint(Theme::accent));
}

void drawColorDot(Color &color) {
    const float side = getPixels(14.0F);
    const float line = ImGui::GetTextLineHeight();
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("color", ImVec2(side, line))) {
        ImGui::OpenPopup("picker");
    }
    const float hover = getEased(ImGui::GetItemID(), ImGui::IsItemHovered());
    drawHintOf({.words = "Choose the colour"});
    const ImVec2 middle(corner.x + 0.5F * side, corner.y + 0.5F * line);
    ImGui::GetWindowDrawList()->AddCircleFilled(
        middle, getPixels(5.5F + 1.5F * hover),
        getPaint(ImVec4(color.red, color.green, color.blue, 1.0F)));
    if (ImGui::BeginPopup("picker")) {
        ImGui::SetNextItemWidth(getPixels(220.0F));
        ImGui::ColorPicker3("##picker", &color.red,
                            ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoLabel |
                                ImGuiColorEditFlags_DisplayHex);
        ImGui::EndPopup();
    }
}

void drawLayer(LayerLook &look, std::string_view title, std::size_t count) {
    drawColorDot(look.color);
    ImGui::SameLine(0.0F, getPixels(11.0F));
    ImGui::PushStyleColor(ImGuiCol_Text, look.isShown ? Theme::text : Theme::muted);
    drawText("{}", title);
    ImGui::PopStyleColor();
    ImGui::SameLine();
    const std::string number = count > 0 ? getGrouped(count) : std::string();
    alignRight(ImGui::CalcTextSize(number.c_str()).x + getPixels(42.0F));
    drawMuted(number);
    ImGui::SameLine();
    alignRight(getPixels(30.0F));
    drawSwitch("shown", look.isShown);
}

}  // namespace

void drawDesign(const LayoutView &view) {
    drawStrong("Design");
    const LayoutGeometry *design = view.getFrame().geometry.get();
    if (design == nullptr) {
        drawMuted("No design is open");
        return;
    }
    if (ImGui::BeginTable("counts", 2, ImGuiTableFlags_SizingStretchSame)) {
        drawTile("Cells", design->name.size());
        drawTile("Nets", design->netName.size());
        drawTile("Pins", design->pins.pinCell.size());
        drawTile("Rows", design->rows.size());
        ImGui::EndTable();
    }
    ImGui::Spacing();
    drawProperty("Die",
                 std::format("{:g} \u00d7 {:g}", design->die.getWidth(), design->die.getHeight()));
    drawProperty("Utilisation", std::format("{:.1f}%", 100.0 * design->utilisation));
    drawBar(static_cast<float>(design->utilisation));
}

void drawLayers(LayoutView &view) {
    LayoutStyle &style = view.getStyle();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, getPixels(11.0F));
    const ImVec2 start = ImGui::GetCursorPos();
    drawStrong("Layers");
    const ImVec2 after = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(start.x, start.y - ImGui::GetStyle().FramePadding.y));
    alignRight(ImGui::GetFrameHeight());
    if (drawButton({.icon = Icon::Reset, .hint = {"Back to the first colours and layers"}})) {
        style = LayoutStyle();
    }
    ImGui::SetCursorPos(after);
    const LayoutGeometry *design = view.getFrame().geometry.get();
    for (const Layer layer : layers) {
        ImGui::PushID(static_cast<int>(layer));
        drawLayer(style[layer], getTitle(layer), design == nullptr ? 0 : getCount(*design, layer));
        ImGui::PopID();
    }
    ImGui::Spacing();
    drawStrong("Heat map");
    static constexpr std::array<const char *, heats.size()> titles{"Off", "Cells", "Pins",
                                                                   "Routing"};
    auto chosen = static_cast<std::size_t>(style.heat);
    if (drawTabs(titles, chosen)) {
        style.heat = heats[chosen];
    }
    ImGui::PopStyleVar();
}

}  // namespace ktplace::gui
