#include "gui/kt_designPanel.h"

#include "gui/kt_layout.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_theme.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <imgui.h>
#include <string>
#include <string_view>

namespace ktplace::gui {

namespace {

void drawProperty(std::string_view name, const std::string &value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    drawHeading(name);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(value.c_str());
}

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

void drawCount(std::size_t count) {
    const std::string text = getGrouped(count);
    const float gap = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(text.c_str()).x;
    ImGui::AlignTextToFramePadding();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(gap, 0.0F));
    drawHeading(text);
}

}  // namespace

void drawDesign(const LayoutView &view) {
    const LayoutGeometry *design = view.getFrame().geometry.get();
    if (design == nullptr) {
        drawHint("No design is open.");
        return;
    }
    if (ImGui::BeginTable("design", 2, ImGuiTableFlags_SizingFixedFit)) {
        drawProperty("Cells", getGrouped(design->name.size()));
        drawProperty("Nets", getGrouped(design->netName.size()));
        drawProperty("Pins", getGrouped(design->pins.pinCell.size()));
        drawProperty("Rows", getGrouped(design->rows.size()));
        drawProperty("Die",
                     std::format("{:g} x {:g}", design->die.getWidth(), design->die.getHeight()));
        drawProperty("Utilisation", std::format("{:.1f}%", 100.0 * design->utilisation));
        ImGui::EndTable();
    }
}

void drawLayers(LayoutView &view) {
    if (!ImGui::BeginTable("layers", 3, ImGuiTableFlags_SizingFixedFit)) {
        return;
    }
    ImGui::TableSetupColumn("color");
    ImGui::TableSetupColumn("layer", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("count");
    const LayoutGeometry *design = view.getFrame().geometry.get();
    LayoutStyle &style = view.getStyle();
    for (const Layer layer : layers) {
        LayerLook &look = style[layer];
        ImGui::PushID(static_cast<int>(layer));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::ColorEdit4("##color", &look.color.red,
                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoAlpha);
        ImGui::TableNextColumn();
        ImGui::Checkbox(getTitle(layer).data(), &look.isShown);
        ImGui::TableNextColumn();
        if (const std::size_t count = design == nullptr ? 0 : getCount(*design, layer); count > 0) {
            drawCount(count);
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
    if (ImGui::SmallButton("Default colours")) {
        style = LayoutStyle();
    }
}

}  // namespace ktplace::gui
