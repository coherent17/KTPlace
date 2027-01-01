#include "gui/kt_locatePanel.h"

#include "gui/kt_layout.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"
#include "util/kt_glob.h"

#include <array>
#include <cstddef>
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
        found = getMatches(done.target == Target::Cells ? done.design->name : done.design->netName,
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
    if (ImGui::BeginChild("matches", ImVec2(0.0F, -ImGui::GetFrameHeightWithSpacing()))) {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(found.size()));
        while (clipper.Step()) {
            for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
                const std::uint32_t id = found[static_cast<std::size_t>(k)];
                if (drawRow({.text = names[id]})) {
                    chosen = id;
                }
            }
        }
    }
    ImGui::EndChild();
    if (chosen) {
        choose({*chosen}, true);
    }
}

void LocatePanel::drawHeader() {
    constexpr std::array targets{"Cells", "Nets"};
    auto target = static_cast<std::size_t>(wanted.target);
    drawTabs(targets, target);
    wanted.target = static_cast<Target>(target);
    ImGui::SameLine();
    alignRight(ImGui::GetFrameHeight());
    if (drawButton({.icon = Icon::Close, .hint = {"Close", ImGuiKey_Escape}}) ||
        (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && takeEscape())) {
        isOpen = false;
    }
    if (std::exchange(wantsFocus, false)) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1.0F);
    ImGui::InputTextWithHint("##pattern", "Name or pattern: o12*, *clk*", &wanted.pattern);
}

void LocatePanel::draw() {
    if (!isOpen || !view.getFrame().isDrawable()) {
        isOpen = false;
        done = {};
        wanted.design.reset();
        return;
    }
    const ImGuiViewport &screen = *ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(getPixels(400.0F), getPixels(440.0F)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(
        ImVec2(screen.Pos.x + 0.2F * screen.Size.x, screen.Pos.y + getPixels(70.0F)),
        ImGuiCond_FirstUseEver);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
    if (ImGui::Begin("Locate", nullptr, ImGuiWindowFlags_NoTitleBar)) {
        drawHeader();
        update();
        drawMatches();
        drawMuted(done.pattern.empty() ? std::string("Type a name or a pattern")
                                       : std::format("{} found", getGrouped(found.size())));
        ImGui::SameLine();
        alignRight(getPixels(92.0F));
        if (drawButton(
                {.label = "Select all", .look = ButtonLook::Soft, .isEnabled = !found.empty()})) {
            choose(found, true);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

}  // namespace ktplace::gui
