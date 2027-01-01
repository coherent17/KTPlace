#pragma once

#include <cstdint>
#include <imgui.h>

namespace ktplace::gui {

enum class Font : std::uint8_t { Text, Strong, Code, Icons };

enum class Icon : ImWchar {
    None = 0,
    Alert = 0xe077,
    ArrowUp = 0xe04a,
    Check = 0xe226,
    Close = 0xe1b2,
    Connectivity = 0xe38b,
    Console = 0xe20a,
    Copy = 0xe09e,
    Demand = 0xe0d2,
    EarlierView = 0xe2a1,
    Erase = 0xe28f,
    File = 0xe0c3,
    Fit = 0xe112,
    Focus = 0xe29e,
    Folder = 0xe247,
    Hidden = 0xe0bb,
    Image = 0xe53c,
    Keyboard = 0xe284,
    LaterView = 0xe2a0,
    Log = 0xe45f,
    Minus = 0xe11c,
    Nets = 0xe542,
    Order = 0xe276,
    PanelBelow = 0xe42c,
    PanelLeft = 0xe12a,
    PanelRight = 0xe431,
    Pause = 0xe12e,
    Play = 0xe13c,
    Plus = 0xe13d,
    Pointer = 0xe120,
    Quit = 0xe140,
    Recent = 0xe1f5,
    Reset = 0xe148,
    Rows = 0xe58a,
    Ruler = 0xe14b,
    Search = 0xe151,
    SelectNone = 0xe1cb,
    Settings = 0xe29a,
    Spread = 0xe4fa,
    StepBack = 0xe3e9,
    StepForward = 0xe3ea,
    Stop = 0xe167,
};

constexpr ImVec4 getColor(std::uint32_t rgb, float alpha = 1.0F) {
    const auto getChannel = [rgb](unsigned shift) {
        return static_cast<float>((rgb >> shift) & 0xffU) / 255.0F;
    };
    return ImVec4(getChannel(16), getChannel(8), getChannel(0), alpha);
}

struct Theme {
    static constexpr ImVec4 ground = getColor(0x0b0c10);
    static constexpr ImVec4 card = getColor(0x15171e);
    static constexpr ImVec4 line = getColor(0xffffff, 0.07F);
    static constexpr ImVec4 text = getColor(0xeceef4);
    static constexpr ImVec4 muted = getColor(0x9aa1b2);
    static constexpr ImVec4 faint = getColor(0x626a7c);
    static constexpr ImVec4 accent = getColor(0x7c83ff);
    static constexpr ImVec4 good = getColor(0x4fd196);
    static constexpr ImVec4 warning = getColor(0xf7b955);
    static constexpr ImVec4 error = getColor(0xff7070);

    static constexpr float textSize = 16.0F;
    static constexpr float smallSize = 14.0F;
    static constexpr float cardRounding = 14.0F;
    static constexpr float gap = 10.0F;
};

void loadTheme(float scale);
void pushFont(Font font, float size);
[[nodiscard]] float getPixels(float length);
[[nodiscard]] ImU32 getPaint(const ImVec4 &color, float alpha = 1.0F);

}  // namespace ktplace::gui
