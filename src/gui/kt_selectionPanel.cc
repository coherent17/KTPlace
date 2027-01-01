#include "gui/kt_selectionPanel.h"

#include "datamodel/kt_rows.h"
#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"
#include "util/kt_parallel.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <imgui.h>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr std::size_t numLongest = 100;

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
        {"Size", std::format("{:g} \u00d7 {:g}", geometry.width[cell], geometry.height[cell])},
        {"Position", std::format("({:.1f}, {:.1f})", frame.x[cell], frame.y[cell])},
    };
    if (const std::int32_t region = frame.fences->regionOfCell[cell]; region != noRegion) {
        properties.emplace_back("Fence",
                                frame.fences->regions[static_cast<std::size_t>(region)].name);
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

void SelectionPanel::findLongestNets(const LayoutFrame &frame) {
    std::vector<float> length(frame.geometry->netName.size());
    parallelFor(length.size(), [&](std::size_t net) {
        length[net] = static_cast<float>(
            frame.getNetBounds(static_cast<std::uint32_t>(net)).getHalfPerimeter());
    });
    longest.resize(length.size());
    std::ranges::iota(longest, 0U);
    const std::size_t count = std::min(numLongest, longest.size());
    std::ranges::partial_sort(longest, longest.begin() + static_cast<std::ptrdiff_t>(count), {},
                              [&length](std::uint32_t net) {
                                  return std::pair(-length[net], net);
                              });
    longest.resize(count);
    std::ranges::sort(longest);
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
    if (!frame.isDrawable()) {
        longest.clear();
        return;
    }
    if (const std::size_t framesShown = described - selection.getVersion();
        frame.isCommitted && framesSeen != framesShown) {
        framesSeen = framesShown;
        findLongestNets(frame);
    }
    const std::vector<std::uint32_t> &cells = selection.getCells();
    if (cells.empty() && std::ranges::includes(longest, selection.getNets())) {
        title = "Longest nets";
        describeNets(frame, longest);
        return;
    }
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
    if (!properties.empty()) {
        ImGui::Spacing();
        drawStrong(std::format("{} net{}", getGrouped(rows.size()), rows.size() == 1 ? "" : "s"));
    }
    const float padding = ImGui::GetStyle().CellPadding.x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() - padding);
    if (!ImGui::BeginTable(
            "nets", 3,
            ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX,
            ImVec2(ImGui::GetContentRegionAvail().x + padding, 0.0F))) {
        return;
    }
    const float numberWidth = getPixels(64.0F);
    ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("pins", ImGuiTableColumnFlags_WidthFixed, numberWidth);
    ImGui::TableSetupColumn("length", ImGuiTableColumnFlags_WidthFixed, numberWidth);
    const auto drawNumber = [](const std::string &number) {
        ImGui::TableNextColumn();
        alignRight(ImGui::CalcTextSize(number.c_str()).x);
        drawMuted(number);
    };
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
            if (drawMarkable(
                    view.getFrame().geometry->netName[row.net].c_str(),
                    std::ranges::binary_search(marked, row.net), ImVec2(),
                    ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                chosen = row.net;
                wantsZoom = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            }
            ImGui::PopID();
            drawNumber(std::format("{} pins", row.pins));
            drawNumber(std::format("{:.0f}", row.hpwl));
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
    if (title.empty()) {
        drawEmptyState(Icon::Pointer, "Nothing selected",
                       "Click a cell to see its size, place and nets.");
        return;
    }
    pushFont(Font::Strong, 20.0F);
    drawFitting(title, ImGui::GetContentRegionAvail().x);
    ImGui::PopFont();
    for (const auto &[name, value] : properties) {
        drawMuted(name);
        ImGui::SameLine();
        alignRight(ImGui::CalcTextSize(value.c_str()).x);
        ImGui::TextUnformatted(value.c_str());
    }
    if (!view.getSelection().getCells().empty()) {
        ImGui::Spacing();
        bool &showsConnectivity = view.getStyle()[Layer::Connectivity].isShown;
        if (drawButton({.icon = Icon::Connectivity,
                        .label = "Connectivity",
                        .hint = {"Draw its nets and the cells on them", ImGuiMod_Ctrl | ImGuiKey_E},
                        .look = ButtonLook::Soft,
                        .isOn = showsConnectivity})) {
            showsConnectivity = !showsConnectivity;
        }
        ImGui::SameLine();
        if (drawButton({.icon = Icon::Fit,
                        .label = "Zoom",
                        .hint = {"Zoom to it", ImGuiKey_Z},
                        .look = ButtonLook::Soft})) {
            view.zoomToSelection();
        }
    }
    if (!rows.empty()) {
        drawNets();
    }
}

}  // namespace ktplace::gui
