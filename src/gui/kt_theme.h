#pragma once

#include <cstdint>
#include <format>
#include <imgui.h>
#include <string>
#include <string_view>
#include <utility>

namespace ktplace::gui {

enum class Icon : std::uint8_t { Open, Run, Stop, Pause, Fit, Locate, Nets, Demand };

struct Theme {
    static constexpr ImVec4 accent{0.24F, 0.55F, 0.83F, 1.0F};
    static constexpr ImVec4 muted{0.55F, 0.60F, 0.66F, 1.0F};
    static constexpr ImVec4 good{0.36F, 0.76F, 0.55F, 1.0F};
    static constexpr ImVec4 warning{0.93F, 0.70F, 0.30F, 1.0F};
    static constexpr ImVec4 error{0.95F, 0.42F, 0.40F, 1.0F};
};

void loadTheme(float scale);
void pushFixedFont();

void drawIcon(ImDrawList &canvas, Icon icon, const ImVec2 &corner, float size, ImU32 color);
bool drawIconButton(Icon icon, std::string_view label, const char *hint, bool isEnabled = true,
                    bool isOn = false);
void drawHeading(std::string_view text);
void drawHint(std::string_view text);

[[nodiscard]] std::string getGrouped(std::uint64_t value);

template <typename... Args>
void drawText(std::format_string<Args...> format, Args &&...args) {
    const std::string text = std::format(format, std::forward<Args>(args)...);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
}

}  // namespace ktplace::gui
