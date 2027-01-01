#include "gui/kt_flowPanel.h"

#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <imgui.h>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr std::size_t maxHistoryBytes = std::size_t{768} << 20U;
constexpr double secondsPerStep = 0.45;
constexpr double highestInChart = 2.5;
constexpr float chartHeight = 132.0F;
constexpr float rowHeight = 30.0F;
constexpr std::array stageColors{getColor(0x8b93a7), getColor(0x5b9dff), getColor(0xf7b955),
                                 getColor(0x4fd196), getColor(0xb78cff), getColor(0xff7eb0)};

std::size_t getBytes(const LayoutFrame &frame) {
    return (frame.x.size() + frame.y.size()) * sizeof(float);
}

std::string getLength(double hpwl) {
    return hpwl >= 1e9   ? std::format("{:#.4g} G", hpwl / 1e9)
           : hpwl >= 1e6 ? std::format("{:#.4g} M", hpwl / 1e6)
           : hpwl >= 1e3 ? std::format("{:#.4g} k", hpwl / 1e3)
                         : std::format("{:.4g}", hpwl);
}

bool isSameStepAgain(const LayoutFrame &last, const LayoutFrame &next) {
    return last.isCommitted && next.isCommitted && last.stage == next.stage &&
           last.hpwl == next.hpwl;
}

Interval getChartRange(const std::vector<std::shared_ptr<const LayoutFrame>> &frames) {
    std::vector<double> values;
    for (const std::shared_ptr<const LayoutFrame> &frame : frames) {
        values.push_back(frame->hpwl);
    }
    std::ranges::stable_sort(values);
    const double typical = values[values.size() / 2];
    const double low = values.front();
    const double high =
        std::max(frames.back()->hpwl,
                 *std::ranges::prev(std::ranges::upper_bound(values, highestInChart * typical)));
    const double margin = std::max(0.12 * (high - low), 0.02 * typical);
    return Interval(low - margin, high + margin);
}

void fillBelow(ImDrawList &canvas, std::span<const ImVec2> line, float bottom,
               const ImVec4 &color) {
    const ImU32 top = getPaint(color, 0.20F);
    const ImU32 clear = getPaint(color, 0.0F);
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    for (const auto &[from, to] : line | std::views::adjacent<2>) {
        canvas.PrimReserve(6, 4);
        const unsigned first = canvas._VtxCurrentIdx;
        for (const unsigned corner : {0U, 1U, 2U, 0U, 2U, 3U}) {
            canvas.PrimWriteIdx(static_cast<ImDrawIdx>(first + corner));
        }
        canvas.PrimWriteVtx(from, white, top);
        canvas.PrimWriteVtx(to, white, top);
        canvas.PrimWriteVtx(ImVec2(to.x, bottom), white, clear);
        canvas.PrimWriteVtx(ImVec2(from.x, bottom), white, clear);
    }
}

}  // namespace

void FlowPanel::clear() {
    frames.clear();
    position = 0;
    playing = false;
}

void FlowPanel::add(std::shared_ptr<const LayoutFrame> frame) {
    const bool isFollowing = frames.empty() || position + 1 == frames.size();
    if (!frames.empty() && isSameStepAgain(*frames.back(), *frame)) {
        frames.pop_back();
    }
    frames.push_back(std::move(frame));
    thinOut();
    if (isFollowing && !playing) {
        goTo(frames.size() - 1, true);
    }
}

void FlowPanel::thinOut() {
    if (frames.size() * getBytes(*frames.back()) <= maxHistoryBytes) {
        return;
    }
    std::size_t count = 0;
    std::size_t index = 0;
    const std::shared_ptr<const LayoutFrame> shown = frames[position];
    std::erase_if(frames, [&](const std::shared_ptr<const LayoutFrame> &frame) {
        const bool isLast = ++index == frames.size();
        return !frame->isCommitted && !isLast && frame != shown && ++count % 2 == 0;
    });
    position = static_cast<std::size_t>(std::ranges::find(frames, shown) - frames.begin());
}

void FlowPanel::goTo(std::size_t index, bool isSmooth) {
    position = std::min(index, frames.size() - 1);
    view.show(frames[position], isSmooth);
}

double FlowPanel::getChangeAt(std::size_t index) const {
    for (std::size_t k = index; k-- > 0;) {
        if (frames[k]->isCommitted) {
            return frames[k]->hpwl > 0.0 ? 100.0 * (frames[index]->hpwl / frames[k]->hpwl - 1.0)
                                         : 0.0;
        }
    }
    return 0.0;
}

std::vector<FlowPanel::Section> FlowPanel::getSections() const {
    std::vector<Section> sections;
    std::size_t start = 0;
    for (std::size_t k = 0; k < frames.size(); ++k) {
        if (frames[k]->isCommitted || k + 1 == frames.size()) {
            sections.push_back({.start = start,
                                .end = k + 1,
                                .color = stageColors[sections.size() % stageColors.size()]});
            start = k + 1;
        }
    }
    return sections;
}

void FlowPanel::seek(float share) {
    const auto last = static_cast<float>(frames.size() - 1);
    playing = false;
    if (const auto index =
            static_cast<std::size_t>(std::lround(std::clamp(share, 0.0F, 1.0F) * last));
        index != position) {
        goTo(index, true);
    }
}

void FlowPanel::drawStages() {
    if (frames.empty()) {
        drawEmptyState(Icon::Play, "Nothing placed yet",
                       "Each stage of a run appears here with its wirelength and time.");
        return;
    }
    drawSummary();
    if (hasHistory()) {
        drawChart();
    }
    const std::vector<Section> sections = getSections();
    const float padding = ImGui::GetStyle().CellPadding.x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() - padding);
    if (ImGui::BeginTable("stages", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX,
                          ImVec2(ImGui::GetContentRegionAvail().x + padding, 0.0F))) {
        ImGui::TableSetupColumn("stage", ImGuiTableColumnFlags_WidthStretch);
        for (const Section &section : sections) {
            drawStage(section, &section == &sections.front(), &section == &sections.back());
        }
        ImGui::EndTable();
    }
}

void FlowPanel::drawSummary() const {
    const LayoutFrame &shown = *frames[position];
    drawMuted("Wirelength", Theme::smallSize);
    drawStrong(getLength(shown.hpwl), 34.0F);
    if (const double change = getChangeAt(position); change != 0.0) {
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + getPixels(12.0F));
        drawChip(std::format("{:+.1f}%", change), change < 0.0 ? Theme::good : Theme::warning);
    }
}

void FlowPanel::drawChart() {
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, getPixels(chartHeight));
    ImGui::InvisibleButton("chart", size);
    const Interval range = getChartRange(frames);
    const float bottom = corner.y + size.y;
    const auto getPlace = [&](std::size_t frame) {
        const auto across = static_cast<float>(frame) / static_cast<float>(frames.size() - 1);
        const auto up = static_cast<float>((frames[frame]->hpwl - range.start) / range.getLength());
        return ImVec2(corner.x + across * size.x, bottom - std::clamp(up, 0.0F, 1.0F) * size.y);
    };

    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    canvas.AddLine(ImVec2(corner.x, bottom), ImVec2(corner.x + size.x, bottom),
                   getPaint(Theme::line));
    for (const Section &section : getSections()) {
        std::vector<ImVec2> line;
        for (std::size_t k = std::max<std::size_t>(section.start, 1) - 1; k < section.end; ++k) {
            line.push_back(getPlace(k));
        }
        fillBelow(canvas, line, bottom, section.color);
        canvas.AddPolyline(line.data(), static_cast<int>(line.size()), getPaint(section.color),
                           getPixels(2.0F));
    }
    const ImVec2 marked = getPlace(position);
    canvas.AddLine(ImVec2(marked.x, corner.y), ImVec2(marked.x, bottom),
                   getPaint(Theme::text, 0.22F));
    canvas.AddCircleFilled(marked, getPixels(6.0F), getPaint(Theme::card));
    canvas.AddCircleFilled(marked, getPixels(4.0F), getPaint(Theme::text));

    const float share = (ImGui::GetMousePos().x - corner.x) / size.x;
    if (ImGui::IsItemActive()) {
        seek(share);
    } else if (ImGui::IsItemHovered()) {
        const LayoutFrame &pointed = *frames[static_cast<std::size_t>(
            std::lround(std::clamp(share, 0.0F, 1.0F) * static_cast<float>(frames.size() - 1)))];
        ImGui::SetTooltip("%s\n%s", pointed.stage.c_str(), getLength(pointed.hpwl).c_str());
    }
}

void FlowPanel::drawStage(const Section &section, bool isFirst, bool isLast) {
    const std::size_t last = section.end - 1;
    const LayoutFrame &frame = *frames[last];
    const float height = getPixels(rowHeight);
    ImGui::TableNextRow(0, height);
    ImGui::TableNextColumn();
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const ImVec2 dot(corner.x + getPixels(9.0F), corner.y + 0.5F * ImGui::GetTextLineHeight());
    ImGui::PushID(static_cast<int>(section.start));
    if (drawMarkable("##stage", position >= section.start && position <= last,
                     ImVec2(0.0F, ImGui::GetTextLineHeight()),
                     ImGuiSelectableFlags_SpanAllColumns)) {
        playing = false;
        goTo(last, true);
    }
    ImGui::PopID();
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    canvas.AddLine(ImVec2(dot.x, isFirst ? dot.y : dot.y - 0.5F * height),
                   ImVec2(dot.x, isLast ? dot.y : dot.y + 0.5F * height),
                   getPaint(Theme::text, 0.16F), getPixels(1.5F));
    canvas.AddCircleFilled(dot, getPixels(7.0F), getPaint(Theme::card));
    canvas.AddCircleFilled(dot, getPixels(4.5F), getPaint(section.color));
    ImGui::SetCursorScreenPos(ImVec2(corner.x + getPixels(25.0F), corner.y));
    drawFitting(frame.stage, ImGui::GetContentRegionAvail().x);
    ImGui::TableNextColumn();
    drawNumber(getLength(frame.hpwl), Theme::text);
    ImGui::TableNextColumn();
    if (const double change = getChangeAt(last); frame.isCommitted && change != 0.0) {
        drawChip(std::format("{:+.1f}%", change), change < 0.0 ? Theme::good : Theme::warning);
    }
    ImGui::TableNextColumn();
    if (frame.isCommitted) {
        drawNumber(std::format("{:.1f} s", frame.stageSeconds), Theme::muted);
    }
}

void FlowPanel::togglePlaying() {
    playing = !playing && frames.size() > 1;
    if (playing && position + 1 >= frames.size()) {
        goTo(0, false);
    }
    nextStep = ImGui::GetTime() + secondsPerStep;
}

void FlowPanel::step(int count) {
    if (frames.size() > 1) {
        playing = false;
        const auto last = static_cast<std::ptrdiff_t>(frames.size()) - 1;
        goTo(static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(
                 static_cast<std::ptrdiff_t>(position) + count, 0, last)),
             true);
    }
}

void FlowPanel::drawTrack(float width) {
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const ImVec2 size(width, ImGui::GetFrameHeight());
    const float radius = getPixels(6.5F);
    const float length = size.x - 2.0F * radius;
    ImGui::InvisibleButton("track", size);
    if (ImGui::IsItemActive()) {
        seek((ImGui::GetMousePos().x - corner.x - radius) / length);
    }
    const float hover = getEased(ImGui::GetItemID(), ImGui::IsItemHovered());
    const auto getX = [&](std::size_t frame) {
        return corner.x + radius +
               length * static_cast<float>(frame) / static_cast<float>(frames.size() - 1);
    };
    const float y = corner.y + 0.5F * size.y;
    const float reached = getX(position);
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    for (const Section &section : getSections()) {
        const float start = getX(std::max<std::size_t>(section.start, 1) - 1);
        const float end = getX(section.end - 1);
        canvas.AddLine(ImVec2(start, y), ImVec2(end, y), getPaint(section.color, 0.28F),
                       getPixels(4.0F));
        if (reached > start) {
            canvas.AddLine(ImVec2(start, y), ImVec2(std::min(end, reached), y),
                           getPaint(section.color), getPixels(4.0F));
        }
    }
    canvas.AddCircleFilled(ImVec2(reached, y), radius + hover * getPixels(1.5F),
                           getPaint(getColor(0xffffff)));
}

void FlowPanel::drawPlayer() {
    if (playing && ImGui::GetTime() >= nextStep) {
        if (position + 1 < frames.size()) {
            goTo(position + 1, true);
            nextStep = ImGui::GetTime() + secondsPerStep;
        } else {
            playing = false;
        }
    }
    if (drawButton({.icon = playing ? Icon::Pause : Icon::Play,
                    .hint = {playing ? "Pause the replay" : "Replay the run", ImGuiKey_Space}})) {
        togglePlaying();
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    const std::string count = std::format("{} / {}", position + 1, frames.size());
    const float countWidth = ImGui::CalcTextSize(count.c_str()).x + getPixels(18.0F);
    float nameWidth = 0.0F;
    for (const Section &section : getSections()) {
        nameWidth = std::max(nameWidth, getTextWidth(frames[section.start]->stage));
    }
    nameWidth = std::min(nameWidth, 0.5F * ImGui::GetContentRegionAvail().x);
    const float left = ImGui::GetCursorPosX();
    drawFitting(frames[position]->stage, nameWidth);
    ImGui::SameLine(left + nameWidth + getPixels(12.0F));
    drawTrack(ImGui::GetContentRegionAvail().x - countWidth);
    ImGui::SameLine();
    drawMuted(count);
}

}  // namespace ktplace::gui
