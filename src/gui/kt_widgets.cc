#include "gui/kt_widgets.h"

#include "gui/kt_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <imgui_internal.h>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace ktplace::gui {

namespace {

constexpr ImVec4 white = getColor(0xffffff);
constexpr float easingTime = 0.14F;
constexpr float iconSize = 17.0F;
constexpr float rowHeight = 32.0F;

int lastEasingFrame = -1;

ImVec2 getEnd(const ImVec2 &corner, const ImVec2 &size) {
    return {corner.x + size.x, corner.y + size.y};
}

ImVec2 getTextSize(std::string_view text) {
    return ImGui::CalcTextSize(text.data(), text.data() + text.size());
}

void addText(const ImVec2 &corner, ImU32 color, std::string_view text) {
    ImGui::GetWindowDrawList()->AddText(corner, color, text.data(), text.data() + text.size());
}

ImVec2 takePlaceInLine(float width) {
    const float offset = ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, ImGui::GetTextLineHeight() + offset));
    return {corner.x, corner.y + offset};
}

void drawShadow(ImDrawList &canvas, const ImVec2 &corner, const ImVec2 &size, float rounding) {
    constexpr int rings = 14;
    const ImVec2 end = getEnd(corner, size);
    canvas.PushClipRectFullScreen();
    for (int ring = 0; ring < rings; ++ring) {
        const auto by = static_cast<float>(ring) + 0.5F;
        const float left = 1.0F - static_cast<float>(ring) / rings;
        canvas.AddRect(ImVec2(corner.x - by, corner.y - by), ImVec2(end.x + by, end.y + by),
                       getPaint(getColor(0x000000), 0.30F * left * left), rounding + by, 1.2F);
    }
    canvas.PopClipRect();
}

void drawCapsule(std::string_view text, float textSize, const ImVec4 &fill, const ImVec4 &color,
                 float rounding) {
    const float line = ImGui::GetTextLineHeight();
    const ImVec2 padding(getPixels(6.0F), getPixels(2.0F));
    pushFont(Font::Text, textSize);
    const ImVec2 words = getTextSize(text);
    const ImVec2 size(words.x + 2.0F * padding.x, words.y + 2.0F * padding.y);
    ImGui::PopFont();
    const ImVec2 corner = takePlaceInLine(size.x);
    const ImVec2 start(corner.x, corner.y + 0.5F * (line - size.y));
    ImGui::GetWindowDrawList()->AddRectFilled(start, getEnd(start, size), getPaint(fill),
                                              getPixels(rounding));
    pushFont(Font::Text, textSize);
    addText(ImVec2(start.x + padding.x, start.y + padding.y), getPaint(color), text);
    ImGui::PopFont();
}

struct ButtonColors {
    ImVec4 fill;
    ImVec4 content;
    float fillAtRest = 0.0F;
    float fillHovered = 1.0F;
};

ButtonColors getColorsOf(const Button &button) {
    switch (button.look) {
        case ButtonLook::Primary:
            return {.fill = Theme::accent, .content = white, .fillAtRest = 0.88F};
        case ButtonLook::Danger:
            return {.fill = Theme::error,
                    .content = Theme::error,
                    .fillAtRest = 0.16F,
                    .fillHovered = 0.26F};
        case ButtonLook::Soft:
            return {
                .fill = white, .content = Theme::text, .fillAtRest = 0.07F, .fillHovered = 0.13F};
        case ButtonLook::Plain:
            break;
    }
    if (button.isOn) {
        return {.fill = Theme::accent,
                .content = Theme::accent,
                .fillAtRest = 0.18F,
                .fillHovered = 0.28F};
    }
    return {.fill = white,
            .content = button.label[0] == '\0' ? Theme::muted : Theme::text,
            .fillHovered = 0.08F};
}

}  // namespace

bool takeEscape() {
    return ImGui::Shortcut(ImGuiKey_Escape,
                           ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_RouteOverActive);
}

bool isEasing() {
    return lastEasingFrame >= ImGui::GetFrameCount() - 1;
}

float getEased(ImGuiID id, bool isOn) {
    const float wanted = isOn ? 1.0F : 0.0F;
    float &value = *ImGui::GetStateStorage()->GetFloatRef(id, wanted);
    if (value != wanted) {
        const float step = ImGui::GetIO().DeltaTime / easingTime;
        value = std::clamp(isOn ? value + step : value - step, 0.0F, 1.0F);
        lastEasingFrame = ImGui::GetFrameCount();
    }
    return value * value * (3.0F - 2.0F * value);
}

void drawIcon(ImDrawList &canvas, Icon icon, const ImVec2 &center, float size, ImU32 color) {
    const float side = getPixels(size);
    ImGui::GetIO().Fonts->Fonts[static_cast<int>(Font::Icons)]->RenderChar(
        &canvas, side, ImVec2(center.x - 0.5F * side, center.y - 0.5F * side), color,
        static_cast<ImWchar>(icon));
}

void drawIcon(Icon icon, float size, const ImVec4 &color) {
    const ImVec2 corner = takePlaceInLine(getPixels(size));
    drawIcon(
        *ImGui::GetWindowDrawList(), icon,
        ImVec2(corner.x + 0.5F * getPixels(size), corner.y + 0.5F * ImGui::GetTextLineHeight()),
        size, getPaint(color));
}

void drawSpinner(float size) {
    constexpr double turnsPerSecond = 1.1;
    constexpr float length = 4.4F;
    const float side = getPixels(size);
    const ImVec2 corner = takePlaceInLine(side);
    const auto start =
        static_cast<float>(2.0 * IM_PI * std::fmod(ImGui::GetTime() * turnsPerSecond, 1.0));
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    canvas.PathArcTo(ImVec2(corner.x + 0.5F * side, corner.y + 0.5F * ImGui::GetTextLineHeight()),
                     0.42F * side, start, start + length);
    canvas.PathStroke(getPaint(Theme::accent), getPixels(2.0F));
}

void drawWindowShadows() {
    constexpr ImGuiWindowFlags popup = ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip;
    for (const ImGuiWindow *window : ImGui::GetCurrentContext()->Windows) {
        const bool isFloating = (window->Flags & popup) != 0 ||
                                (window->RootWindow == window &&
                                 (window->Flags & ImGuiWindowFlags_NoBringToFrontOnFocus) == 0);
        if (isFloating && window->Active && !window->Hidden) {
            drawShadow(*window->DrawList, window->Pos, window->Size, window->WindowRounding);
        }
    }
}

std::string getKeysText(ImGuiKeyChord keys) {
    if (keys == 0) {
        return {};
    }
    constexpr auto names =
        std::to_array<std::pair<std::string_view, std::string_view>>({{"Escape", "Esc"},
                                                                      {"Equal", "="},
                                                                      {"Minus", "-"},
                                                                      {"LeftArrow", "\u2190"},
                                                                      {"RightArrow", "\u2192"}});
    std::string text = ImGui::GetKeyChordName(keys);
    for (const auto &[name, symbol] : names) {
        if (const std::size_t at = text.find(name); at != std::string::npos) {
            text.replace(at, name.size(), symbol);
        }
    }
    return text;
}

void drawKeys(ImGuiKeyChord keys) {
    drawCapsule(getKeysText(keys), 12.5F, getColor(0xffffff, 0.09F), Theme::muted, 5.0F);
}

void drawChip(const std::string &text, const ImVec4 &color) {
    drawCapsule(text, 13.0F, ImVec4(color.x, color.y, color.z, 0.15F), color, 9.0F);
}

void drawHintOf(const Hint &hint) {
    if (hint.words[0] == '\0' ||
        !ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) ||
        !ImGui::BeginTooltip()) {
        return;
    }
    ImGui::TextUnformatted(hint.words);
    if (hint.keys != 0) {
        ImGui::SameLine(0.0F, getPixels(10.0F));
        drawKeys(hint.keys);
    }
    ImGui::EndTooltip();
}

bool drawButton(const Button &button) {
    const bool hasIcon = button.icon != Icon::None;
    const std::string_view label = button.label;
    const ImVec2 words = getTextSize(label);
    const float height = ImGui::GetFrameHeight();
    const float side = hasIcon ? getPixels(iconSize) : 0.0F;
    const float gap = hasIcon && !label.empty() ? getPixels(7.0F) : 0.0F;
    const float padding = label.empty() ? 0.5F * (height - side) : getPixels(13.0F);
    const ImVec2 size(2.0F * padding + side + gap + words.x, height);
    const ImVec2 corner = ImGui::GetCursorScreenPos();

    ImGui::BeginDisabled(!button.isEnabled);
    ImGui::PushID(button.hint.words);
    const bool isPressed = ImGui::InvisibleButton(label.empty() ? "icon" : button.label, size);
    ImGui::PopID();
    const ButtonColors colors = getColorsOf(button);
    const float hover = getEased(ImGui::GetItemID(), ImGui::IsItemHovered());
    const float fill = ImGui::IsItemActive()
                           ? 1.25F * colors.fillHovered
                           : std::lerp(colors.fillAtRest, colors.fillHovered, hover);
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    canvas.AddRectFilled(corner, getEnd(corner, size), getPaint(colors.fill, std::min(fill, 1.0F)),
                         ImGui::GetStyle().FrameRounding);
    if (hasIcon) {
        drawIcon(canvas, button.icon,
                 ImVec2(corner.x + padding + 0.5F * side, corner.y + 0.5F * height), iconSize,
                 getPaint(colors.content));
    }
    addText(ImVec2(corner.x + padding + side + gap, corner.y + 0.5F * (height - words.y)),
            getPaint(colors.content), label);
    ImGui::EndDisabled();
    drawHintOf(button.hint);
    return isPressed;
}

bool drawMarkable(const char *name, bool isMarked, const ImVec2 &size, ImGuiSelectableFlags flags) {
    const ImGuiCol hovered = isMarked ? ImGuiCol_Header : ImGuiCol_HeaderHovered;
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyleColorVec4(hovered));
    const bool isPressed = ImGui::Selectable(name, isMarked, flags, size);
    ImGui::PopStyleColor();
    return isPressed;
}

bool drawRow(const Row &row) {
    const float height = getPixels(rowHeight);
    const float inset = getPixels(10.0F);
    ImGui::PushID(row.text.data(), row.text.data() + row.text.size());
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0F);
    ImGui::BeginGroup();
    const ImVec2 corner = ImGui::GetCursorPos();
    const bool isPressed = drawMarkable(
        "##row", row.isMarked, ImVec2(0.0F, height),
        ImGuiSelectableFlags_AllowDoubleClick |
            static_cast<ImGuiSelectableFlags>(ImGuiSelectableFlags_NoPadWithHalfSpacing));
    ImGui::SetCursorPos(
        ImVec2(corner.x + inset, corner.y + 0.5F * (height - ImGui::GetTextLineHeight())));
    if (row.icon != Icon::None) {
        drawIcon(row.icon, iconSize, row.iconColor);
        ImGui::SameLine(0.0F, getPixels(9.0F));
    }
    drawFitting(row.text, 0.75F * ImGui::GetContentRegionAvail().x);
    if (!row.note.empty()) {
        ImGui::SameLine(0.0F, 2.0F * inset);
        const float space = ImGui::GetContentRegionAvail().x - inset;
        alignRight(std::min(getTextWidth(row.note), space) + inset);
        drawFitting(row.note, space, Theme::faint);
    }
    ImGui::EndGroup();
    ImGui::PopStyleVar();
    ImGui::PopID();
    return isPressed;
}

bool drawSwitch(const char *name, bool &isOn) {
    const ImVec2 size(getPixels(30.0F), getPixels(18.0F));
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const bool isPressed = ImGui::InvisibleButton(name, size);
    if (isPressed) {
        isOn = !isOn;
    }
    const float on = getEased(ImGui::GetItemID(), isOn);
    const float radius = 0.5F * size.y;
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    canvas.AddRectFilled(corner, getEnd(corner, size),
                         getPaint(ImLerp(getColor(0x343845), Theme::accent, on)), radius);
    canvas.AddCircleFilled(
        ImVec2(corner.x + radius + on * (size.x - 2.0F * radius), corner.y + radius),
        radius - getPixels(3.0F), getPaint(ImLerp(Theme::muted, white, on)));
    return isPressed;
}

bool drawTabs(std::span<const char *const> titles, std::size_t &chosen) {
    const float height = ImGui::GetFrameHeight();
    const float inset = getPixels(3.0F);
    const float padding = getPixels(13.0F);
    const float rounding = ImGui::GetStyle().FrameRounding;
    float width = 2.0F * inset;
    for (const char *title : titles) {
        width += getTextWidth(title) + 2.0F * padding;
    }
    ImGui::BeginGroup();
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, height));
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    canvas.AddRectFilled(corner, getEnd(corner, ImVec2(width, height)),
                         ImGui::GetColorU32(ImGuiCol_FrameBg), rounding);
    const std::size_t before = chosen;
    float x = corner.x + inset;
    for (std::size_t k = 0; k < titles.size(); ++k) {
        const ImVec2 words = getTextSize(titles[k]);
        const ImVec2 start(x, corner.y + inset);
        const ImVec2 size(words.x + 2.0F * padding, height - 2.0F * inset);
        ImGui::SetCursorScreenPos(start);
        if (ImGui::InvisibleButton(titles[k], size)) {
            chosen = k;
        }
        const float on = getEased(ImGui::GetItemID(), chosen == k);
        canvas.AddRectFilled(start, getEnd(start, size), getPaint(white, 0.11F * on),
                             rounding - inset);
        const bool isBright = chosen == k || ImGui::IsItemHovered();
        addText(ImVec2(start.x + padding, start.y + 0.5F * (size.y - words.y)),
                getPaint(isBright ? Theme::text : Theme::muted), titles[k]);
        x += size.x;
    }
    ImGui::EndGroup();
    return chosen != before;
}

void drawMuted(std::string_view text, float size) {
    pushFont(Font::Text, size);
    ImGui::PushStyleColor(ImGuiCol_Text, Theme::muted);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void drawStrong(std::string_view text, float size) {
    pushFont(Font::Strong, size);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopFont();
}

void drawFitting(std::string_view text, float width, const ImVec4 &color) {
    const ImVec2 words = getTextSize(text);
    const float shown = std::max(0.0F, std::min(words.x, width));
    const ImVec2 corner = takePlaceInLine(shown);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), corner,
                              ImVec2(corner.x + shown, corner.y + words.y), corner.x + shown,
                              text.data(), text.data() + text.size(), &words);
    ImGui::PopStyleColor();
}

void drawNumber(std::string_view text, const ImVec4 &color) {
    const float width = getTextWidth(text);
    float &reached = ImGui::GetCurrentWindow()->DC.CursorMaxPos.x;
    const float needed = std::max(reached, ImGui::GetCursorScreenPos().x + width);
    alignRight(width);
    drawFitting(text, width, color);
    reached = needed;
}

void drawEmptyState(Icon icon, std::string_view title, const std::string &hint) {
    const float radius = getPixels(22.0F);
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = 2.0F * radius + 4.5F * ImGui::GetTextLineHeightWithSpacing();
    const float top =
        ImGui::GetCursorPosY() + std::max(0.0F, 0.5F * (ImGui::GetContentRegionAvail().y - height));
    ImGui::SetCursorPosY(top);
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, 2.0F * radius));
    const ImVec2 middle(corner.x + 0.5F * width, corner.y + radius);
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    canvas.AddCircleFilled(middle, radius, getPaint(white, 0.05F));
    drawIcon(canvas, icon, middle, 20.0F, getPaint(Theme::muted));
    ImGui::Spacing();
    drawAligned("title", 0.5F, [title] {
        drawStrong(title);
    });
    ImGui::PushStyleColor(ImGuiCol_Text, Theme::muted);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0F, getPixels(2.0F)));
    std::size_t from = 0;
    while (from < hint.size()) {
        const char *start = hint.c_str() + from;
        const char *end = ImGui::GetFont()->CalcWordWrapPosition(
            ImGui::GetFontSize(), start, hint.c_str() + hint.size(), 0.86F * width);
        const std::string_view line(start, static_cast<std::size_t>(end - start));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 0.5F * (width - getTextWidth(line)));
        ImGui::TextUnformatted(start, end);
        from += line.size();
        while (from < hint.size() && hint[from] == ' ') {
            ++from;
        }
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

bool beginCard(const char *name, const ImVec2 &size, ImGuiChildFlags flags,
               ImGuiWindowFlags windowFlags) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::card);
    const bool isVisible = ImGui::BeginChild(
        name, size, flags | ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
        windowFlags);
    ImGui::PopStyleColor();
    return isVisible;
}

bool beginFloating(const char *name, const ImVec2 &corner, const ImVec2 &size) {
    const float padding = getPixels(5.0F);
    const float rounding = ImGui::GetStyle().FrameRounding + padding;
    drawShadow(*ImGui::GetWindowDrawList(), corner, size, rounding);
    ImGui::SetCursorScreenPos(corner);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, getColor(0x1a1c25, 0.94F));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padding, padding));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, rounding);
    const bool isVisible = ImGui::BeginChild(
        name, size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    return isVisible;
}

void drawAligned(const char *name, float share, const std::function<void()> &drawItems) {
    const ImGuiID id = ImGui::GetID(name);
    const float width = ImGui::GetStateStorage()->GetFloat(id);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         share * std::max(0.0F, ImGui::GetContentRegionAvail().x - width));
    ImGui::BeginGroup();
    drawItems();
    ImGui::EndGroup();
    ImGui::GetStateStorage()->SetFloat(id, ImGui::GetItemRectSize().x);
}

void alignRight(float width) {
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         std::max(0.0F, ImGui::GetContentRegionAvail().x - width));
}

float getTextWidth(std::string_view text) {
    return getTextSize(text).x;
}

std::string getGrouped(std::uint64_t value) {
    std::string digits = std::to_string(value);
    for (std::size_t at = digits.size(); at > 3; at -= 3) {
        digits.insert(at - 3, ",");
    }
    return digits;
}

}  // namespace ktplace::gui
