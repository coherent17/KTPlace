#pragma once

#include "gui/kt_theme.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <imgui.h>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace ktplace::gui {

struct Hint {
    const char *words = "";
    ImGuiKeyChord keys = 0;
};

enum class ButtonLook : std::uint8_t { Plain, Soft, Primary, Danger };

struct Button {
    Icon icon = Icon::None;
    const char *label = "";
    Hint hint = {};
    ButtonLook look = ButtonLook::Plain;
    bool isEnabled = true;
    bool isOn = false;
};

struct Row {
    Icon icon = Icon::None;
    ImVec4 iconColor = Theme::muted;
    std::string_view text = {};
    std::string_view note = {};
    bool isMarked = false;
};

bool drawButton(const Button &button);
bool drawRow(const Row &row);
bool drawMarkable(const char *name, bool isMarked, const ImVec2 &size, ImGuiSelectableFlags flags);
bool drawSwitch(const char *name, bool &isOn);
bool drawTabs(std::span<const char *const> titles, std::size_t &chosen);
void drawHintOf(const Hint &hint);
void drawKeys(ImGuiKeyChord keys);

void drawIcon(ImDrawList &canvas, Icon icon, const ImVec2 &center, float size, ImU32 color);
void drawIcon(Icon icon, float size, const ImVec4 &color);
void drawSpinner(float size);
void drawWindowShadows();

void drawMuted(std::string_view text, float size = Theme::textSize);
void drawStrong(std::string_view text, float size = Theme::textSize);
void drawFitting(std::string_view text, float width, const ImVec4 &color = Theme::text);
void drawNumber(std::string_view text, const ImVec4 &color);
void drawChip(const std::string &text, const ImVec4 &color);
void drawEmptyState(Icon icon, std::string_view title, const std::string &hint);

bool beginCard(const char *name, const ImVec2 &size, ImGuiChildFlags flags = 0,
               ImGuiWindowFlags windowFlags = 0);
bool beginFloating(const char *name, const ImVec2 &corner, const ImVec2 &size);
void drawAligned(const char *name, float share, const std::function<void()> &drawItems);
void alignRight(float width);

bool takeEscape();
[[nodiscard]] bool isEasing();
[[nodiscard]] float getEased(ImGuiID id, bool isOn);
[[nodiscard]] float getTextWidth(std::string_view text);
[[nodiscard]] std::string getGrouped(std::uint64_t value);
[[nodiscard]] std::string getKeysText(ImGuiKeyChord keys);

template <typename... Args>
void drawText(std::format_string<Args...> format, Args &&...args) {
    const std::string text = std::format(format, std::forward<Args>(args)...);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
}

}  // namespace ktplace::gui
