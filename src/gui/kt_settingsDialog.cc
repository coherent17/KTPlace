#include "gui/kt_settingsDialog.h"

#include "kt_tclCmd.h"

#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"
#include "util/kt_configMgr.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr float listWidth = 210.0F;
constexpr float controlWidth = 250.0F;
constexpr float numberWidth = 130.0F;

struct Group {
    std::string_view title;
    std::vector<std::pair<Component, std::string_view>> members;
};

const std::array groups{
    Group{.title = "Flow",
          .members = {{Component::Flow, "Run"}, {Component::Visualizer, "Pictures"}}},
    Group{.title = "Global placement",
          .members = {{Component::GlobalPlacer, "Algorithm"},
                      {Component::Eplace, "ePlace"},
                      {Component::Simpl, "SimPL"},
                      {Component::NtuPlace1, "NTUplace1"},
                      {Component::Kraftwerk2, "Kraftwerk2"},
                      {Component::Cluster, "Clusters"}}},
    Group{.title = "Legalization",
          .members = {{Component::Legalizer, "Algorithm"},
                      {Component::Abacus, "Abacus"},
                      {Component::Tetris, "Tetris"},
                      {Component::RippleLg, "RippleLG"}}},
    Group{.title = "Detailed placement",
          .members = {{Component::DetailedPlacer, "Algorithm"},
                      {Component::FastDp, "FastDP"},
                      {Component::Abcdplace, "ABCDPlace"}}},
};

bool isChanged(const OptionRow &row) {
    return row.value != row.defaultValue;
}

std::string_view getTitle(Component component) {
    for (const Group &group : groups) {
        for (const auto &[member, title] : group.members) {
            if (member == component) {
                return title;
            }
        }
    }
    return toString(component);
}

}  // namespace

void SettingsDialog::readOptions() {
    for (std::size_t c = 0; c < options.size(); ++c) {
        options[c] = getOptionRowsOf(static_cast<Component>(c));
    }
    isOutdated = false;
}

std::string SettingsDialog::getCommands(bool wantsDefaults) const {
    std::string script;
    for (std::size_t c = 0; c < options.size(); ++c) {
        for (const OptionRow &row : options[c]) {
            if (isChanged(row)) {
                script += std::format("{}add_option {} {} {}", script.empty() ? "" : "\n",
                                      componentNames[c], row.name,
                                      toText(wantsDefaults ? row.defaultValue : row.value));
            }
        }
    }
    return script;
}

void SettingsDialog::set(const OptionRow &row, const OptionValue &value) {
    edit.reset();
    if (value != row.value) {
        handler(std::format("add_option {} {} {}", componentNames[shown], row.name, toText(value)));
    }
}

void SettingsDialog::drawComponents() {
    for (const Group &group : groups) {
        ImGui::Spacing();
        drawMuted(group.title, Theme::smallSize);
        for (const auto &[component, title] : group.members) {
            const std::size_t c = std::to_underlying(component);
            const auto changed = std::ranges::count_if(options[c], isChanged);
            if (drawRow({.text = title,
                         .note = changed > 0 ? std::to_string(changed) : std::string(),
                         .isMarked = shown == c})) {
                shown = c;
                edit.reset();
            }
        }
    }
}

void SettingsDialog::drawControl(const OptionRow &row) {
    OptionValue value = edit && edit->option == row.name ? edit->value : row.value;
    if (auto *const isOn = std::get_if<bool>(&value)) {
        alignRight(getPixels(30.0F));
        if (drawSwitch("switch", *isOn)) {
            set(row, value);
        }
        return;
    }
    if (!row.choices.empty()) {
        std::vector<std::string> titles(row.choices.begin(), row.choices.end());
        std::vector<const char *> texts;
        for (const std::string &title : titles) {
            texts.push_back(title.c_str());
        }
        auto chosen = static_cast<std::size_t>(
            std::ranges::find(titles, std::get<std::string>(value)) - titles.begin());
        drawAligned("choices", 1.0F, [&] {
            if (drawTabs(texts, chosen)) {
                set(row, titles[chosen]);
            }
        });
        return;
    }
    alignRight(getPixels(numberWidth));
    ImGui::SetNextItemWidth(getPixels(numberWidth));
    bool isTyped = false;
    if (auto *const whole = std::get_if<int>(&value)) {
        isTyped = ImGui::InputInt("##value", whole, 0, 0);
    } else if (auto *const real = std::get_if<double>(&value)) {
        isTyped = ImGui::InputDouble("##value", real, 0.0, 0.0, "%g");
    } else if (auto *const text = std::get_if<std::string>(&value)) {
        isTyped = ImGui::InputText("##value", text);
    }
    if (isTyped) {
        edit = {.option = row.name, .value = value};
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        set(row, value);
    }
}

void SettingsDialog::drawOption(const OptionRow &row) {
    const ImVec2 corner = ImGui::GetCursorPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    pushFont(Font::Code, Theme::textSize);
    drawText("{}", row.name);
    ImGui::PopFont();
    if (isChanged(row)) {
        ImGui::SameLine();
        drawChip(std::format("default {}", toText(row.defaultValue)), Theme::accent);
    }
    ImGui::PushTextWrapPos(corner.x + width - getPixels(controlWidth));
    drawMuted(row.meaning, Theme::smallSize);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    const float height = ImGui::GetItemRectSize().y;
    ImGui::SetCursorPos(
        ImVec2(corner.x, corner.y + std::max(0.0F, 0.5F * (height - ImGui::GetFrameHeight()))));
    drawControl(row);
    ImGui::SetCursorPos(ImVec2(corner.x, corner.y + height));
    ImGui::Dummy(ImVec2(width, getPixels(8.0F)));
}

void SettingsDialog::drawOptions() {
    drawStrong(getTitle(static_cast<Component>(shown)), 20.0F);
    ImGui::Spacing();
    const std::vector<OptionRow> rows = options[shown];
    for (const OptionRow &row : rows) {
        ImGui::PushID(row.name.data(), row.name.data() + row.name.size());
        drawOption(row);
        ImGui::PopID();
    }
}

void SettingsDialog::drawFooter() {
    const std::string changed = getCommands(false);
    if (drawButton({.icon = Icon::Copy,
                    .label = "Copy as Tcl",
                    .hint = {"The commands that set every changed option"},
                    .look = ButtonLook::Soft,
                    .isEnabled = !changed.empty()})) {
        ImGui::SetClipboardText(changed.c_str());
    }
    ImGui::SameLine();
    if (drawButton({.icon = Icon::Reset,
                    .label = "Back to the defaults",
                    .look = ButtonLook::Soft,
                    .isEnabled = !changed.empty()})) {
        handler(getCommands(true));
    }
    ImGui::SameLine();
    drawAligned("close", 1.0F, [] {
        if (drawButton({.label = "Done", .look = ButtonLook::Primary})) {
            ImGui::CloseCurrentPopup();
        }
    });
}

void SettingsDialog::draw(bool isBusy) {
    if (std::exchange(wantsOpen, false)) {
        ImGui::OpenPopup("settings");
    }
    ImGui::SetNextWindowSize(ImVec2(getPixels(860.0F), getPixels(620.0F)), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));
    if (!ImGui::BeginPopupModal("settings", nullptr,
                                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        return;
    }
    if (isOutdated && !isBusy) {
        readOptions();
    }
    const float height = -ImGui::GetFrameHeight() - getPixels(Theme::gap);
    if (ImGui::BeginChild("components", ImVec2(getPixels(listWidth), height),
                          ImGuiChildFlags_NavFlattened)) {
        drawComponents();
    }
    ImGui::EndChild();
    ImGui::SameLine(0.0F, getPixels(24.0F));
    ImGui::BeginDisabled(isBusy);
    if (ImGui::BeginChild("options", ImVec2(0.0F, height), ImGuiChildFlags_NavFlattened)) {
        drawOptions();
    }
    ImGui::EndChild();
    ImGui::EndDisabled();
    drawFooter();
    ImGui::EndPopup();
}

}  // namespace ktplace::gui
