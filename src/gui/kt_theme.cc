#include "gui/kt_theme.h"

#include "gui/kt_layoutStyle.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <implot.h>
#include <span>

extern const unsigned char robotoStart[] asm("_binary_Roboto_Medium_ttf_start");
extern const unsigned char robotoEnd[] asm("_binary_Roboto_Medium_ttf_end");
extern const unsigned char cousineStart[] asm("_binary_Cousine_Regular_ttf_start");
extern const unsigned char cousineEnd[] asm("_binary_Cousine_Regular_ttf_end");

namespace ktplace::gui {

namespace {

constexpr float textSize = 15.0F;
constexpr float fixedSize = 13.0F;

ImVec4 getColor(std::uint32_t rgb, float alpha = 1.0F) {
    const Color color = Color::of(rgb, alpha);
    return {color.red, color.green, color.blue, color.alpha};
}

void loadFont(std::span<const unsigned char> bytes) {
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false;
    ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(bytes.data()),
                                               static_cast<int>(bytes.size()), 0.0F, &config);
}

void setColors(ImVec4 *colors) {
    const ImVec4 window = getColor(0x171b21);
    const ImVec4 panel = getColor(0x1d222a);
    const ImVec4 field = getColor(0x262d37);
    const ImVec4 raised = getColor(0x303945);
    const ImVec4 accent = Theme::accent;
    const ImVec4 clear = getColor(0x000000, 0.0F);
    const auto getTinted = [&accent](float alpha) {
        return ImVec4(accent.x, accent.y, accent.z, alpha);
    };
    for (const auto &[index, color] : std::to_array<std::pair<ImGuiCol, ImVec4>>({
             {ImGuiCol_Text, getColor(0xd9dee5)},
             {ImGuiCol_TextDisabled, Theme::muted},
             {ImGuiCol_WindowBg, window},
             {ImGuiCol_ChildBg, clear},
             {ImGuiCol_PopupBg, panel},
             {ImGuiCol_Border, getColor(0x2c343f)},
             {ImGuiCol_FrameBg, field},
             {ImGuiCol_FrameBgHovered, raised},
             {ImGuiCol_FrameBgActive, raised},
             {ImGuiCol_TitleBg, panel},
             {ImGuiCol_TitleBgActive, panel},
             {ImGuiCol_TitleBgCollapsed, panel},
             {ImGuiCol_MenuBarBg, panel},
             {ImGuiCol_ScrollbarBg, clear},
             {ImGuiCol_ScrollbarGrab, raised},
             {ImGuiCol_ScrollbarGrabHovered, getColor(0x3c4755)},
             {ImGuiCol_ScrollbarGrabActive, accent},
             {ImGuiCol_CheckMark, accent},
             {ImGuiCol_SliderGrab, accent},
             {ImGuiCol_SliderGrabActive, accent},
             {ImGuiCol_Button, field},
             {ImGuiCol_ButtonHovered, raised},
             {ImGuiCol_ButtonActive, getTinted(0.7F)},
             {ImGuiCol_Header, getTinted(0.28F)},
             {ImGuiCol_HeaderHovered, getTinted(0.20F)},
             {ImGuiCol_HeaderActive, getTinted(0.40F)},
             {ImGuiCol_Separator, getColor(0x2c343f)},
             {ImGuiCol_SeparatorHovered, accent},
             {ImGuiCol_SeparatorActive, accent},
             {ImGuiCol_ResizeGrip, clear},
             {ImGuiCol_ResizeGripHovered, accent},
             {ImGuiCol_ResizeGripActive, accent},
             {ImGuiCol_Tab, panel},
             {ImGuiCol_TabHovered, raised},
             {ImGuiCol_TabSelected, window},
             {ImGuiCol_TabSelectedOverline, accent},
             {ImGuiCol_TabDimmed, panel},
             {ImGuiCol_TabDimmedSelected, window},
             {ImGuiCol_TabDimmedSelectedOverline, getColor(0x3c4755)},
             {ImGuiCol_DockingPreview, getTinted(0.5F)},
             {ImGuiCol_DockingEmptyBg, window},
             {ImGuiCol_TableHeaderBg, panel},
             {ImGuiCol_TableBorderStrong, getColor(0x2c343f)},
             {ImGuiCol_TableBorderLight, getColor(0x252c35)},
             {ImGuiCol_TableRowBgAlt, getColor(0xffffff, 0.02F)},
             {ImGuiCol_TextSelectedBg, getTinted(0.45F)},
             {ImGuiCol_NavCursor, accent},
             {ImGuiCol_ModalWindowDimBg, getColor(0x000000, 0.55F)},
         })) {
        colors[index] = color;
    }
}

}  // namespace

void loadTheme(float scale) {
    ImGuiStyle &style = ImGui::GetStyle();
    style.FontSizeBase = textSize;
    style.FontScaleDpi = scale;
    style.WindowPadding = ImVec2(10.0F, 8.0F);
    style.FramePadding = ImVec2(9.0F, 5.0F);
    style.ItemSpacing = ImVec2(8.0F, 6.0F);
    style.CellPadding = ImVec2(6.0F, 3.0F);
    style.ScrollbarSize = 11.0F;
    style.WindowRounding = 6.0F;
    style.FrameRounding = 5.0F;
    style.PopupRounding = 6.0F;
    style.GrabRounding = 5.0F;
    style.TabRounding = 5.0F;
    style.ScrollbarRounding = 6.0F;
    style.WindowBorderSize = 1.0F;
    style.TabBarBorderSize = 0.0F;
    style.TabCloseButtonMinWidthSelected = 0.0F;
    style.TabCloseButtonMinWidthUnselected = 0.0F;
    style.DockingSeparatorSize = 2.0F;
    style.WindowMenuButtonPosition = ImGuiDir_None;
    setColors(style.Colors);
    style.ScaleAllSizes(scale);

    ImPlotStyle &plot = ImPlot::GetStyle();
    plot.Colors[ImPlotCol_PlotBg] = getColor(0x12161b);
    plot.Colors[ImPlotCol_FrameBg] = getColor(0x000000, 0.0F);
    plot.Colors[ImPlotCol_PlotBorder] = getColor(0x2c343f);
    plot.Colors[ImPlotCol_AxisGrid] = getColor(0xffffff, 0.10F);
    plot.PlotPadding = ImVec2(4.0F, 4.0F);

    loadFont({robotoStart, robotoEnd});
    loadFont({cousineStart, cousineEnd});
}

void pushFixedFont() {
    ImGui::PushFont(ImGui::GetIO().Fonts->Fonts[1], fixedSize);
}

void drawIcon(ImDrawList &canvas, Icon icon, const ImVec2 &corner, float size, ImU32 color) {
    const auto at = [&](float x, float y) {
        return ImVec2(corner.x + x * size, corner.y + y * size);
    };
    const float line = std::max(1.2F, 0.09F * size);
    switch (icon) {
        case Icon::Open:
            canvas.AddRectFilled(at(0.05F, 0.2F), at(0.45F, 0.45F), color, 0.08F * size);
            canvas.AddRectFilled(at(0.05F, 0.32F), at(0.95F, 0.84F), color, 0.08F * size);
            break;
        case Icon::Run:
            canvas.AddTriangleFilled(at(0.2F, 0.1F), at(0.2F, 0.9F), at(0.9F, 0.5F), color);
            break;
        case Icon::Stop:
            canvas.AddRectFilled(at(0.18F, 0.18F), at(0.82F, 0.82F), color, 0.08F * size);
            break;
        case Icon::Pause:
            canvas.AddRectFilled(at(0.2F, 0.15F), at(0.4F, 0.85F), color);
            canvas.AddRectFilled(at(0.6F, 0.15F), at(0.8F, 0.85F), color);
            break;
        case Icon::Fit:
            for (const auto &[x, y] : std::to_array<std::pair<float, float>>(
                     {{0.1F, 0.1F}, {0.9F, 0.1F}, {0.1F, 0.9F}, {0.9F, 0.9F}})) {
                const float inX = x < 0.5F ? 0.25F : -0.25F;
                const float inY = y < 0.5F ? 0.25F : -0.25F;
                canvas.AddLine(at(x, y), at(x + inX, y), color, line);
                canvas.AddLine(at(x, y), at(x, y + inY), color, line);
            }
            canvas.AddRectFilled(at(0.36F, 0.36F), at(0.64F, 0.64F), color);
            break;
        case Icon::Locate:
            canvas.AddCircle(at(0.42F, 0.42F), 0.3F * size, color, 0, line);
            canvas.AddLine(at(0.64F, 0.64F), at(0.92F, 0.92F), color, 1.4F * line);
            break;
        case Icon::Nets:
            canvas.AddLine(at(0.2F, 0.25F), at(0.5F, 0.55F), color, line);
            canvas.AddLine(at(0.82F, 0.2F), at(0.5F, 0.55F), color, line);
            canvas.AddLine(at(0.5F, 0.88F), at(0.5F, 0.55F), color, line);
            canvas.AddCircleFilled(at(0.18F, 0.22F), 0.13F * size, color);
            canvas.AddCircleFilled(at(0.84F, 0.18F), 0.13F * size, color);
            canvas.AddCircleFilled(at(0.5F, 0.86F), 0.13F * size, color);
            break;
        case Icon::Demand:
            for (int cell = 0; cell < 9; ++cell) {
                const auto x = static_cast<float>(cell % 3);
                const auto y = static_cast<float>(cell / 3);
                const float heat = 1.0F - 0.3F * std::abs(x - 1.0F) - 0.3F * std::abs(y - 1.0F);
                canvas.AddRectFilled(at(0.1F + 0.28F * x, 0.1F + 0.28F * y),
                                     at(0.34F + 0.28F * x, 0.34F + 0.28F * y),
                                     ImGui::GetColorU32(color, heat));
            }
            break;
    }
}

bool drawIconButton(Icon icon, std::string_view label, const char *hint, bool isEnabled,
                    bool isOn) {
    const ImGuiStyle &style = ImGui::GetStyle();
    const float side = 0.95F * ImGui::GetFontSize();
    const bool hasWords = !label.empty();
    const ImVec2 words = ImGui::CalcTextSize(label.data(), label.data() + label.size());
    const ImVec2 size(2.0F * style.FramePadding.x + side +
                          (hasWords ? words.x + 0.7F * style.ItemSpacing.x : 0.0F),
                      ImGui::GetFrameHeight());
    ImGui::BeginDisabled(!isEnabled);
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::PushID(hint);
    const bool isPressed = ImGui::InvisibleButton("button", size);
    ImGui::PopID();
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    const auto getBackground = [isOn] {
        if (ImGui::IsItemActive()) {
            return ImGui::GetColorU32(ImGuiCol_ButtonActive);
        }
        if (ImGui::IsItemHovered()) {
            return ImGui::GetColorU32(ImGuiCol_ButtonHovered);
        }
        return isOn ? ImGui::GetColorU32(ImGuiCol_Header) : ImU32{0};
    };
    if (const ImU32 background = getBackground(); background != 0) {
        canvas.AddRectFilled(corner, ImVec2(corner.x + size.x, corner.y + size.y), background,
                             style.FrameRounding);
    }
    const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    drawIcon(canvas, icon,
             ImVec2(corner.x + style.FramePadding.x, corner.y + 0.5F * (size.y - side)), side,
             isOn ? ImGui::GetColorU32(Theme::accent) : color);
    if (hasWords) {
        canvas.AddText(ImVec2(corner.x + style.FramePadding.x + side + 0.7F * style.ItemSpacing.x,
                              corner.y + 0.5F * (size.y - words.y)),
                       color, label.data(), label.data() + label.size());
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::SetTooltip("%s", hint);
    }
    return isPressed;
}

void drawHeading(std::string_view text) {
    ImGui::PushStyleColor(ImGuiCol_Text, Theme::muted);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopStyleColor();
}

void drawHint(std::string_view text) {
    ImGui::PushStyleColor(ImGuiCol_Text, Theme::muted);
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

std::string getGrouped(std::uint64_t value) {
    std::string digits = std::to_string(value);
    for (std::size_t at = digits.size(); at > 3; at -= 3) {
        digits.insert(at - 3, ",");
    }
    return digits;
}

}  // namespace ktplace::gui
