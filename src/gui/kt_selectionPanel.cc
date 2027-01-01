#include "gui/kt_selectionPanel.h"

#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_theme.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <imgui.h>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace ktplace::gui {

namespace {

std::string getCorners(const BBox &box) {
    return box.isEmpty() ? std::string()
                         : std::format("({:.0f}, {:.0f}) to ({:.0f}, {:.0f})", box.lowerLeft.x,
                                       box.lowerLeft.y, box.upperRight.x, box.upperRight.y);
}

}  // namespace

void SelectionPanel::describeCell(const LayoutFrame &frame, std::uint32_t cell) {
    const LayoutGeometry &geometry = *frame.geometry;
    title = geometry.name[cell];
    properties = {
        {"Layer", std::string(getTitle(getLayerOf(geometry.kind[cell])))},
        {"Size", std::format("{:g} x {:g}", geometry.width[cell], geometry.height[cell])},
        {"Position", std::format("({:.1f}, {:.1f})", frame.x[cell], frame.y[cell])},
    };
    if (const std::int32_t fence = geometry.fenceOf[cell];
        fence >= 0 && static_cast<std::size_t>(fence) < geometry.fences.size()) {
        properties.emplace_back("Fence", geometry.fences[static_cast<std::size_t>(fence)].name);
    }
    describeNets(frame, geometry.getNetsOf(cell));
}

void SelectionPanel::describeCells(const LayoutFrame &frame, std::span<const std::uint32_t> cells) {
    const LayoutGeometry &geometry = *frame.geometry;
    std::array<std::size_t, layers.size()> counts{};
    double area = 0.0;
    for (const std::uint32_t c : cells) {
        ++counts[static_cast<std::size_t>(getLayerOf(geometry.kind[c]))];
        area += static_cast<double>(geometry.width[c]) * geometry.height[c];
    }
    title = std::format("{} cells", getGrouped(cells.size()));
    properties.clear();
    for (const Layer layer : layers) {
        if (const std::size_t count = counts[static_cast<std::size_t>(layer)]; count > 0) {
            properties.emplace_back(getTitle(layer), getGrouped(count));
        }
    }
    properties.emplace_back("Area", std::format("{:.4g}", area));
    properties.emplace_back("Box", getCorners(frame.getCellsBounds(cells)));
}

void SelectionPanel::describeNets(const LayoutFrame &frame, std::span<const std::uint32_t> nets) {
    for (const std::uint32_t net : nets) {
        rows.push_back({.net = net,
                        .pins = frame.geometry->pins.getPinsOf(net).size(),
                        .hpwl = frame.getNetBounds(net).getHalfPerimeter()});
    }
    std::ranges::stable_sort(rows, std::ranges::greater{}, &NetRow::hpwl);
}

void SelectionPanel::update() {
    if (described == view.getVersion()) {
        return;
    }
    described = view.getVersion();
    const LayoutFrame &frame = view.getFrame();
    const SelectionSet &selection = view.getSelection();
    title.clear();
    properties.clear();
    rows.clear();
    if (!frame.isDrawable() || selection.empty()) {
        return;
    }
    const std::vector<std::uint32_t> &cells = selection.getCells();
    if (cells.size() == 1) {
        describeCell(frame, cells.front());
    } else if (!cells.empty()) {
        describeCells(frame, cells);
    } else {
        describeNets(frame, selection.getNets());
        title = rows.size() == 1 ? frame.geometry->netName[rows.front().net]
                                 : std::format("{} nets", getGrouped(rows.size()));
        properties = {{"Box", getCorners(frame.getNetsBounds(selection.getNets()))}};
    }
}

void SelectionPanel::drawNets() {
    drawHeading(std::format("Nets ({})", getGrouped(rows.size())));
    if (!ImGui::BeginTable("nets", 3,
                           ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                               ImGuiTableFlags_PadOuterX | ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2.0F);
    ImGui::TableSetupColumn("Pins", ImGuiTableColumnFlags_WidthStretch, 0.8F);
    ImGui::TableSetupColumn("HPWL", ImGuiTableColumnFlags_WidthStretch, 1.1F);
    ImGui::TableHeadersRow();
    const std::vector<std::uint32_t> &marked = view.getSelection().getNets();
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows.size()));
    std::optional<std::uint32_t> chosen;
    bool wantsZoom = false;
    while (clipper.Step()) {
        for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
            const NetRow &row = rows[static_cast<std::size_t>(k)];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(k);
            if (ImGui::Selectable(
                    view.getFrame().geometry->netName[row.net].c_str(),
                    std::ranges::binary_search(marked, row.net),
                    ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                chosen = row.net;
                wantsZoom = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            }
            ImGui::PopID();
            ImGui::TableNextColumn();
            drawText("{}", row.pins);
            ImGui::TableNextColumn();
            drawText("{:.1f}", row.hpwl);
        }
    }
    ImGui::EndTable();
    if (chosen) {
        view.getSelection().markNets({*chosen});
        if (wantsZoom) {
            view.zoomTo(view.getFrame().getNetBounds(*chosen));
        }
    }
}

void SelectionPanel::draw() {
    update();
    if (properties.empty()) {
        drawHint(
            "Click a cell in the layout to see its size, its place and its nets. Ctrl+click "
            "adds cells, Ctrl+F finds them by name.");
        return;
    }
    ImGui::TextUnformatted(title.c_str());
    if (ImGui::BeginTable("properties", 2, ImGuiTableFlags_SizingFixedFit)) {
        for (const auto &[name, value] : properties) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            drawHeading(name);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(value.c_str());
        }
        ImGui::EndTable();
    }
    if (!view.getSelection().getCells().empty()) {
        if (ImGui::SmallButton("Show nets")) {
            view.showConnectivity();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Zoom to it")) {
            view.zoomToSelection();
        }
    }
    if (!rows.empty()) {
        drawNets();
    }
}

}  // namespace ktplace::gui
