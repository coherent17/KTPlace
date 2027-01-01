#include "gui/kt_textView.h"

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

bool isMatching(std::string_view text, std::string_view wanted) {
    return !std::ranges::search(text, wanted, [](unsigned char a, unsigned char b) {
                return std::tolower(a) == std::tolower(b);
            }).empty();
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
    ImGui::PushStyleColor(ImGuiCol_Text, line.color);
    ImGui::TextUnformatted(line.text.data(), line.text.data() + line.text.size());
    ImGui::PopStyleColor();
}

void TextView::draw(float height, std::string_view filter) {
    if (!ImGui::BeginChild("lines", ImVec2(0.0F, height), ImGuiChildFlags_None,
                           ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGui::EndChild();
        return;
    }
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 2.0F);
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
    if (ImGui::BeginPopupContextWindow()) {
        if (ImGui::MenuItem("Copy the selected lines", "Ctrl+C", false, marked.has_value())) {
            ImGui::SetClipboardText(getSelectedText().c_str());
        }
        if (ImGui::MenuItem("Copy everything")) {
            ImGui::SetClipboardText(getText().c_str());
        }
        if (ImGui::MenuItem("Clear")) {
            clear();
        }
        ImGui::EndPopup();
    }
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
}

}  // namespace ktplace::gui
