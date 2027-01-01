#include "gui/kt_textView.h"

#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr std::size_t maxLines = 50000;
constexpr float codeSize = 15.0F;

bool isMatching(std::string_view text, std::string_view wanted) {
    return !std::ranges::search(text, wanted, [](unsigned char a, unsigned char b) {
                return std::tolower(a) == std::tolower(b);
            }).empty();
}

bool isRule(std::string_view text) {
    return !text.empty() && (text.find_first_not_of("+-") == std::string_view::npos ||
                             text.find_first_not_of('#') == std::string_view::npos);
}

std::string getWithoutBars(std::string_view text) {
    std::string cleared(text);
    if (text.starts_with('|') || text.starts_with('#')) {
        std::ranges::replace(cleared, text.front(), ' ');
    }
    return cleared;
}

void drawWords(const ImVec2 &corner, std::string_view text, const ImVec4 &color) {
    ImGui::GetWindowDrawList()->AddText(corner, getPaint(color), text.data(),
                                        text.data() + text.size());
}

}  // namespace

void TextView::append(std::string_view text, const ImVec4 &color) {
    for (const auto part : std::views::split(text, '\n')) {
        lines.push_back({.text = std::string(std::string_view(part)), .color = color});
    }
    if (lines.size() > maxLines) {
        lines.erase(lines.begin(),
                    lines.begin() + static_cast<std::ptrdiff_t>(lines.size() - maxLines));
        marked.reset();
    }
}

void TextView::clear() {
    lines.clear();
    marked.reset();
    isFollowing = true;
}

std::string TextView::getText() const {
    std::string text;
    for (const Line &line : lines) {
        text += line.text + '\n';
    }
    return text;
}

std::string TextView::getSelectedText() const {
    std::string text;
    if (marked) {
        const auto [first, last] = std::minmax(marked->start, marked->end);
        for (std::size_t k = first; k <= last; ++k) {
            text += lines[k].text + '\n';
        }
    }
    return text;
}

void TextView::drawLine(std::size_t index) {
    const Line &line = lines[index];
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const ImVec2 end(corner.x + ImGui::GetContentRegionAvail().x + ImGui::GetScrollX(),
                     corner.y + ImGui::GetTextLineHeightWithSpacing());
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        ImGui::IsMouseHoveringRect(corner, end, false)) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            marked = {.start = index, .end = index};
        } else if (marked && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            marked->end = index;
        }
    }
    if (marked && index >= std::min(marked->start, marked->end) &&
        index <= std::max(marked->start, marked->end)) {
        ImGui::GetWindowDrawList()->AddRectFilled(corner, end, ImGui::GetColorU32(ImGuiCol_Header));
    }
    const ImVec2 words = ImGui::CalcTextSize(line.text.c_str());
    ImGui::Dummy(words);
    if (isRule(line.text)) {
        const float middle = corner.y + 0.5F * words.y;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(corner.x, middle),
                                            ImVec2(corner.x + words.x, middle),
                                            getPaint(Theme::text, 0.13F));
        return;
    }
    const std::string shown = getWithoutBars(line.text);
    const std::size_t tag = shown.starts_with('[') ? shown.find(']') + 1 : 0;
    drawWords(corner, std::string_view(shown).substr(0, tag), Theme::faint);
    drawWords(ImVec2(corner.x + ImGui::CalcTextSize(shown.data(), shown.data() + tag).x, corner.y),
              std::string_view(shown).substr(tag), line.color);
}

void TextView::drawMenu() {
    ImGui::SetNextWindowSize(ImVec2(getPixels(300.0F), 0.0F));
    if (!ImGui::BeginPopupContextWindow()) {
        return;
    }
    pushFont(Font::Text, Theme::textSize);
    ImGui::BeginDisabled(!marked);
    if (drawRow({.icon = Icon::Copy, .text = "Copy the selected lines", .note = "Ctrl+C"})) {
        ImGui::SetClipboardText(getSelectedText().c_str());
    }
    ImGui::EndDisabled();
    if (drawRow({.icon = Icon::Copy, .text = "Copy everything"})) {
        ImGui::SetClipboardText(getText().c_str());
    }
    if (drawRow({.icon = Icon::Erase, .text = "Clear"})) {
        clear();
    }
    ImGui::PopFont();
    ImGui::EndPopup();
}

void TextView::draw(float height, std::string_view filter) {
    pushFont(Font::Code, codeSize);
    if (!ImGui::BeginChild("lines", ImVec2(0.0F, height), ImGuiChildFlags_None,
                           ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGui::EndChild();
        ImGui::PopFont();
        return;
    }
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, getPixels(3.0F));
    std::vector<std::size_t> matches;
    if (!filter.empty()) {
        for (std::size_t k = 0; k < lines.size(); ++k) {
            if (isMatching(lines[k].text, filter)) {
                matches.push_back(k);
            }
        }
    }
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(filter.empty() ? lines.size() : matches.size()));
    while (clipper.Step()) {
        for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
            const auto row = static_cast<std::size_t>(k);
            drawLine(filter.empty() ? row : matches[row]);
        }
    }
    ImGui::PopStyleVar();
    if (ImGui::IsWindowFocused() && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C)) {
        ImGui::SetClipboardText(getSelectedText().c_str());
    }
    drawMenu();
    if (ImGui::GetIO().MouseWheel != 0.0F && ImGui::IsWindowHovered()) {
        isFollowing = false;
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0F) {
        isFollowing = true;
    }
    if (isFollowing) {
        ImGui::SetScrollHereY(1.0F);
    }
    ImGui::EndChild();
    ImGui::PopFont();
}

}  // namespace ktplace::gui
