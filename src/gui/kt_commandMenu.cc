#include "gui/kt_commandMenu.h"

#include "kt_option.h"

#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <format>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr float matchesHeight = 352.0F;
constexpr ImGuiWindowFlags dialogFlags =
    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;

constexpr std::array<std::pair<const char *, const char *>, 9> mouseHelp{{
    {"Click", "Select a cell"},
    {"Ctrl+click", "Add or remove a cell"},
    {"Ctrl+drag", "Select the cells in the box"},
    {"Drag", "Move the view"},
    {"Shift+drag", "Zoom to the box"},
    {"Wheel", "Zoom at the cursor"},
    {"M, then drag", "Measure; Shift keeps the ruler straight"},
    {"Right-click", "Connectivity, nets and heat maps"},
    {"Double-click a net", "Zoom to it"},
}};

std::string getLowered(std::string_view text) {
    std::string lowered(text);
    std::ranges::transform(lowered, lowered.begin(), [](unsigned char letter) {
        return static_cast<char>(std::tolower(letter));
    });
    return lowered;
}

bool drawRowOf(const Command &command, bool isMarked) {
    return gui::drawRow({.icon = command.icon,
                         .iconColor = command.isOn() ? Theme::accent : Theme::muted,
                         .text = command.title,
                         .note = getKeysText(command.keys),
                         .isMarked = isMarked});
}

bool beginDialog(const char *name, bool wantsOpen, float width) {
    if (wantsOpen) {
        ImGui::OpenPopup(name);
    }
    const ImGuiViewport &screen = *ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(screen.GetCenter().x, screen.Pos.y + 0.16F * screen.Size.y),
                            ImGuiCond_Always, ImVec2(0.5F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(getPixels(width), 0.0F));
    if (!ImGui::BeginPopupModal(name, nullptr, dialogFlags)) {
        return false;
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows)) {
        ImGui::CloseCurrentPopup();
    }
    return true;
}

}  // namespace

void CommandMenu::runShortcuts() const {
    for (const Command &command : commands) {
        if (command.keys != 0 && command.isEnabled() &&
            ImGui::Shortcut(command.keys, ImGuiInputFlags_RouteGlobal)) {
            command.run();
        }
    }
}

const Command &CommandMenu::getCommand(std::string_view title) const {
    const auto command = std::ranges::find(commands, title, &Command::title);
    if (command == commands.end()) {
        throw std::out_of_range(std::format("the window has no command \"{}\"", title));
    }
    return *command;
}

void CommandMenu::drawButton(std::string_view title, const char *label, ButtonLook look) const {
    const Command &command = getCommand(title);
    if (gui::drawButton({.icon = command.icon,
                         .label = label,
                         .hint = {command.title.c_str(), command.keys},
                         .look = look,
                         .isEnabled = command.isEnabled(),
                         .isOn = command.isOn()})) {
        command.run();
    }
}

void CommandMenu::drawRow(std::string_view title) const {
    const Command &command = getCommand(title);
    ImGui::BeginDisabled(!command.isEnabled());
    if (drawRowOf(command, false)) {
        command.run();
    }
    ImGui::EndDisabled();
}

std::vector<const Command *> CommandMenu::getMatches() const {
    std::vector<const Command *> matches;
    const std::string wanted = getLowered(typed);
    for (const Command &command : commands) {
        const std::string title = getLowered(command.title);
        const bool isMatching =
            std::ranges::all_of(std::views::split(wanted, ' '), [&title](const auto &word) {
                return title.contains(std::string_view(word));
            });
        if (isMatching && command.isEnabled()) {
            matches.push_back(&command);
        }
    }
    return matches;
}

void CommandMenu::drawSearch() {
    if (wantsSearch) {
        typed.clear();
        marked = 0;
    }
    if (!beginDialog("##search", std::exchange(wantsSearch, false), 600.0F)) {
        return;
    }
    ImGui::AlignTextToFramePadding();
    drawIcon(Icon::Search, 18.0F, Theme::muted);
    ImGui::SameLine();
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1.0F);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4());
    const bool isEntered = ImGui::InputTextWithHint("##typed", "Search all commands", &typed,
                                                    ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopStyleColor();
    ImGui::Separator();

    const std::vector<const Command *> matches = getMatches();
    const int step = static_cast<int>(ImGui::IsKeyPressed(ImGuiKey_DownArrow)) -
                     static_cast<int>(ImGui::IsKeyPressed(ImGuiKey_UpArrow));
    marked = static_cast<std::size_t>(
        std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(marked) + step, 0,
                                   std::max<std::ptrdiff_t>(std::ssize(matches) - 1, 0)));
    const Command *chosen = isEntered && !matches.empty() ? matches[marked] : nullptr;
    if (ImGui::BeginChild("matches", ImVec2(0.0F, getPixels(matchesHeight)))) {
        for (std::size_t k = 0; k < matches.size(); ++k) {
            if (drawRowOf(*matches[k], marked == k)) {
                chosen = matches[k];
            }
            if (marked == k && step != 0) {
                ImGui::SetScrollHereY();
            }
        }
        if (matches.empty()) {
            drawEmptyState(Icon::Search, "Nothing found", "No command has such a name.");
        }
    }
    ImGui::EndChild();
    if (chosen != nullptr) {
        ImGui::CloseCurrentPopup();
        chosen->run();
    }
    ImGui::EndPopup();
}

void CommandMenu::drawHelp() {
    if (!beginDialog("##help", std::exchange(wantsHelp, false), 780.0F)) {
        return;
    }
    drawStrong("Mouse and keys", 20.0F);
    ImGui::SameLine();
    const std::string program = std::format("KTPlace {}", version);
    alignRight(getTextWidth(program));
    drawMuted(program);
    ImGui::Spacing();
    if (ImGui::BeginTable("keys", 4, ImGuiTableFlags_SizingStretchProp)) {
        for (const auto &[gesture, meaning] : mouseHelp) {
            ImGui::TableNextColumn();
            drawMuted(gesture);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(meaning);
        }
        for (const Command &command : commands) {
            if (command.keys != 0) {
                ImGui::TableNextColumn();
                drawKeys(command.keys);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(command.title.c_str());
            }
        }
        ImGui::EndTable();
    }
    ImGui::EndPopup();
}

void CommandMenu::drawDialogs() {
    drawSearch();
    drawHelp();
}

}  // namespace ktplace::gui
