#include "gui/kt_theme.h"

#include <array>
#include <span>
#include <utility>

extern const unsigned char textStart[] asm("_binary_Inter_Medium_ttf_start");
extern const unsigned char textEnd[] asm("_binary_Inter_Medium_ttf_end");
extern const unsigned char strongStart[] asm("_binary_Inter_SemiBold_ttf_start");
extern const unsigned char strongEnd[] asm("_binary_Inter_SemiBold_ttf_end");
extern const unsigned char codeStart[] asm("_binary_JetBrainsMono_Regular_ttf_start");
extern const unsigned char codeEnd[] asm("_binary_JetBrainsMono_Regular_ttf_end");
extern const unsigned char iconsStart[] asm("_binary_Lucide_ttf_start");
extern const unsigned char iconsEnd[] asm("_binary_Lucide_ttf_end");

namespace ktplace::gui {

namespace {

constexpr ImVec4 getFaded(ImVec4 color, float alpha) {
    color.w = alpha;
    return color;
}

void loadFont(std::span<const unsigned char> bytes) {
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false;
    ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(bytes.data()),
                                               static_cast<int>(bytes.size()), 0.0F, &config);
}

void setColors(ImVec4 *colors) {
    constexpr ImVec4 clear(0.0F, 0.0F, 0.0F, 0.0F);
    constexpr ImVec4 hover = getColor(0xffffff, 0.06F);
    for (const auto &[index, color] : std::to_array<std::pair<ImGuiCol, ImVec4>>({
             {ImGuiCol_Text, Theme::text},
             {ImGuiCol_TextDisabled, Theme::faint},
             {ImGuiCol_WindowBg, Theme::ground},
             {ImGuiCol_ChildBg, clear},
             {ImGuiCol_PopupBg, getColor(0x1a1c25)},
             {ImGuiCol_Border, Theme::line},
             {ImGuiCol_FrameBg, getColor(0xffffff, 0.05F)},
             {ImGuiCol_FrameBgHovered, getColor(0xffffff, 0.08F)},
             {ImGuiCol_FrameBgActive, getColor(0xffffff, 0.08F)},
             {ImGuiCol_ScrollbarBg, clear},
             {ImGuiCol_ScrollbarGrab, getColor(0xffffff, 0.12F)},
             {ImGuiCol_ScrollbarGrabHovered, getColor(0xffffff, 0.22F)},
             {ImGuiCol_ScrollbarGrabActive, getColor(0xffffff, 0.30F)},
             {ImGuiCol_Header, getFaded(Theme::accent, 0.20F)},
             {ImGuiCol_HeaderHovered, hover},
             {ImGuiCol_HeaderActive, getFaded(Theme::accent, 0.28F)},
             {ImGuiCol_Separator, Theme::line},
             {ImGuiCol_ResizeGrip, clear},
             {ImGuiCol_ResizeGripHovered, hover},
             {ImGuiCol_ResizeGripActive, hover},
             {ImGuiCol_TableHeaderBg, clear},
             {ImGuiCol_TableBorderLight, Theme::line},
             {ImGuiCol_TableRowBgAlt, clear},
             {ImGuiCol_TextSelectedBg, getFaded(Theme::accent, 0.45F)},
             {ImGuiCol_NavCursor, clear},
             {ImGuiCol_ModalWindowDimBg, getColor(0x05060a, 0.60F)},
         })) {
        colors[index] = color;
    }
}

}  // namespace

void loadTheme(float scale) {
    ImGuiStyle &style = ImGui::GetStyle();
    style.FontSizeBase = Theme::textSize;
    style.FontScaleDpi = scale;
    style.WindowPadding = ImVec2(16.0F, 14.0F);
    style.FramePadding = ImVec2(10.0F, 8.0F);
    style.ItemSpacing = ImVec2(8.0F, 7.0F);
    style.CellPadding = ImVec2(6.0F, 4.0F);
    style.ScrollbarSize = 12.0F;
    style.ScrollbarPadding = 3.0F;
    style.ScrollbarRounding = 6.0F;
    style.WindowRounding = 12.0F;
    style.ChildRounding = Theme::cardRounding;
    style.PopupRounding = 12.0F;
    style.FrameRounding = 9.0F;
    style.SelectableRounding = 7.0F;
    style.MenuItemRounding = 7.0F;
    setColors(style.Colors);
    style.ScaleAllSizes(scale);

    loadFont({textStart, textEnd});
    loadFont({strongStart, strongEnd});
    loadFont({codeStart, codeEnd});
    loadFont({iconsStart, iconsEnd});
}

void pushFont(Font font, float size) {
    ImGui::PushFont(ImGui::GetIO().Fonts->Fonts[static_cast<int>(font)], size);
}

float getPixels(float length) {
    return length * ImGui::GetStyle().FontScaleDpi;
}

ImU32 getPaint(const ImVec4 &color, float alpha) {
    return ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, color.w * alpha));
}

}  // namespace ktplace::gui
