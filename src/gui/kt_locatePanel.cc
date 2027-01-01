#include "gui/kt_locatePanel.h"

#include "gui/kt_layout.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_theme.h"

#include <array>
#include <cstdint>
#include <format>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

void LocatePanel::open() {
    isOpen = true;
    wantsFocus = true;
}

void LocatePanel::search(const std::string &pattern, Target target) {
    wanted.pattern = pattern;
    wanted.target = target;
    update();
}

void LocatePanel::update() {
    wanted.design = view.getFrame().geometry;
    if (wanted == done) {
        return;
    }
    done = wanted;
    found.clear();
    if (done.design && !done.pattern.empty()) {
        found = matchNames(done.target == Target::Cells ? done.design->name : done.design->netName,
                           std::array{done.pattern});
    }
}

void LocatePanel::choose(std::vector<std::uint32_t> ids, bool wantsZoom) {
    if (done.target == Target::Cells) {
        view.getSelection().selectCells(std::move(ids));
    } else {
        view.getSelection().markNets(std::move(ids));
    }
    if (wantsZoom) {
        view.zoomToSelection();
    }
}

void LocatePanel::drawMatches() {
    const std::vector<std::string> &names =
        done.target == Target::Cells ? done.design->name : done.design->netName;
    std::optional<std::uint32_t> chosen;
    bool wantsZoom = false;
    if (ImGui::BeginChild("matches", ImVec2(0.0F, -ImGui::GetFrameHeightWithSpacing()),
                          ImGuiChildFlags_Borders)) {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(found.size()));
        while (clipper.Step()) {
            for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
                const std::uint32_t id = found[static_cast<std::size_t>(k)];
                ImGui::PushID(k);
                if (ImGui::Selectable(names[id].c_str(), false,
                                      ImGuiSelectableFlags_AllowDoubleClick)) {
                    chosen = id;
                    wantsZoom = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                }
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();
    if (chosen) {
        choose({*chosen}, wantsZoom);
    }
}

void LocatePanel::draw() {
    if (!isOpen) {
        done = {};
        wanted.design.reset();
        return;
    }
    const float unit = ImGui::GetFontSize();
    const ImGuiViewport &window = *ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(26.0F * unit, 30.0F * unit), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(window.Pos.x + 0.2F * window.Size.x, window.Pos.y + 7.0F * unit),
                            ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Locate cells and nets", &isOpen, ImGuiWindowFlags_NoDocking)) {
        if (wantsFocus) {
            ImGui::SetKeyboardFocusHere();
            wantsFocus = false;
        }
        ImGui::SetNextItemWidth(-10.0F * unit);
        ImGui::InputTextWithHint("##pattern", "Name or pattern: o12*, *clk*", &wanted.pattern);
        for (const auto &[title, target] :
             {std::pair("Cells", Target::Cells), std::pair("Nets", Target::Nets)}) {
            ImGui::SameLine();
            if (ImGui::RadioButton(title, wanted.target == target)) {
                wanted.target = target;
            }
        }
        update();
        drawHeading(!done.design           ? std::string("No design is open.")
                    : done.pattern.empty() ? std::string("Type a name or a pattern.")
                                           : std::format("{} found", getGrouped(found.size())));
        if (done.design) {
            drawMatches();
            ImGui::BeginDisabled(found.empty());
            if (ImGui::Button("Select all")) {
                choose(found, false);
            }
            ImGui::SameLine();
            if (ImGui::Button("Select all and zoom")) {
                choose(found, true);
            }
            ImGui::EndDisabled();
        }
    }
    ImGui::End();
}

}  // namespace ktplace::gui
