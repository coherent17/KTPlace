#include "gui/kt_flowPanel.h"

#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <imgui.h>
#include <implot.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr std::size_t maxHistoryBytes = std::size_t{768} << 20U;
constexpr double secondsPerStep = 0.45;
constexpr double highestInChart = 2.5;
constexpr float lowestChart = 110.0F;
constexpr std::array stageHues{0x8ea0b5U, 0x3d8bd4U, 0xe0a13cU, 0x45b97cU, 0xb57edcU, 0xe05d8aU};

ImVec4 getStageColor(std::size_t stage) {
    const Color color = Color::of(stageHues[stage % stageHues.size()]);
    return {color.red, color.green, color.blue, 1.0F};
}

std::size_t getBytes(const LayoutFrame &frame) {
    return (frame.x.size() + frame.y.size()) * sizeof(float);
}

Interval getChartRange(const std::vector<std::shared_ptr<const LayoutFrame>> &frames) {
    std::vector<double> values;
    for (const std::shared_ptr<const LayoutFrame> &frame : frames) {
        values.push_back(frame->hpwl / 1e6);
    }
    std::ranges::stable_sort(values);
    const double typical = values[values.size() / 2];
    const double low = values.front();
    const double high =
        std::max(frames.back()->hpwl / 1e6,
                 *std::ranges::prev(std::ranges::upper_bound(values, highestInChart * typical)));
    const double margin = std::max(0.08 * (high - low), 0.02 * typical);
    return Interval(low - margin, high + margin);
}

}  // namespace

void FlowPanel::clear() {
    frames.clear();
    position = 0;
    playing = false;
}

void FlowPanel::add(std::shared_ptr<const LayoutFrame> frame) {
    const bool isFollowing = frames.empty() || position + 1 == frames.size();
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

void FlowPanel::drawStages() {
    if (frames.empty()) {
        drawHint(
            "The stages of a run appear here: wirelength and time of each, and a chart to "
            "step through.");
        return;
    }
    constexpr std::array headings{"Stage", "HPWL", "Change", "Time"};
    if (ImGui::BeginTable("stages", static_cast<int>(headings.size()),
                          ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn(headings.front(), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow();
        for (const char *heading : headings) {
            ImGui::TableNextColumn();
            drawHeading(heading);
        }
        const LayoutFrame *before = nullptr;
        for (const Section &section : getSections()) {
            if (const LayoutFrame &last = *frames[section.end - 1]; last.isCommitted) {
                drawStage(last, section, before);
                before = &last;
            }
        }
        ImGui::EndTable();
    }
    if (frames.size() > 1) {
        drawChart();
    }
}

void FlowPanel::drawStage(const LayoutFrame &frame, const Section &section,
                          const LayoutFrame *before) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    const float side = 0.55F * ImGui::GetFontSize();
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const float top = corner.y + 0.5F * (ImGui::GetTextLineHeight() - side);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(corner.x, top),
                                              ImVec2(corner.x + side, top + side),
                                              ImGui::GetColorU32(section.color), 2.0F);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 1.6F * side);
    if (ImGui::Selectable(frame.stage.c_str(), position == section.end - 1,
                          ImGuiSelectableFlags_SpanAllColumns)) {
        playing = false;
        goTo(section.end - 1, true);
    }
    ImGui::TableNextColumn();
    drawText("{:.4g} M", frame.hpwl / 1e6);
    ImGui::TableNextColumn();
    if (before != nullptr && before->hpwl > 0.0) {
        const double change = 100.0 * (frame.hpwl / before->hpwl - 1.0);
        ImGui::PushStyleColor(ImGuiCol_Text, change <= 0.0 ? Theme::good : Theme::warning);
        drawText("{:+.1f}%", change);
        ImGui::PopStyleColor();
    }
    ImGui::TableNextColumn();
    drawText("{:.1f} s", frame.stageSeconds);
}

std::vector<FlowPanel::Section> FlowPanel::getSections() const {
    std::vector<Section> sections;
    std::size_t start = 0;
    for (std::size_t k = 0; k < frames.size(); ++k) {
        if (frames[k]->isCommitted || k + 1 == frames.size()) {
            sections.push_back(
                {.start = start, .end = k + 1, .color = getStageColor(sections.size())});
            start = k + 1;
        }
    }
    return sections;
}

void FlowPanel::drawChart() {
    const float height = std::max(ImGui::GetContentRegionAvail().y, lowestChart);
    if (!ImPlot::BeginPlot("##wirelength", ImVec2(-1.0F, height),
                           ImPlotFlags_NoLegend | ImPlotFlags_NoMenus | ImPlotFlags_NoMouseText |
                               ImPlotFlags_NoBoxSelect)) {
        return;
    }
    ImPlot::SetupAxes(nullptr, nullptr,
                      ImPlotAxisFlags_AutoFit | ImPlotAxisFlags_NoTickLabels |
                          ImPlotAxisFlags_NoGridLines | ImPlotAxisFlags_NoTickMarks,
                      ImPlotAxisFlags_Lock);
    const Interval range = getChartRange(frames);
    ImPlot::SetupAxisLimits(ImAxis_Y1, range.start, range.end, ImPlotCond_Always);
    ImPlot::SetupAxisFormat(ImAxis_Y1, "%.4g M");
    for (const Section &section : getSections()) {
        std::vector<double> x;
        std::vector<double> y;
        for (std::size_t k = section.start == 0 ? 0 : section.start - 1; k < section.end; ++k) {
            x.push_back(static_cast<double>(k));
            y.push_back(frames[k]->hpwl / 1e6);
        }
        ImPlotSpec spec;
        spec.LineColor = section.color;
        spec.LineWeight = 2.0F;
        ImPlot::PlotLine(std::format("##{}", section.start).c_str(), x.data(), y.data(),
                         static_cast<int>(x.size()), spec);
        spec.Marker = ImPlotMarker_Circle;
        ImPlot::PlotLine(std::format("##end{}", section.start).c_str(), &x.back(), &y.back(), 1,
                         spec);
    }
    const auto marked = static_cast<double>(position);
    ImPlotSpec spec;
    spec.LineColor = ImVec4(1.0F, 1.0F, 1.0F, 0.35F);
    ImPlot::PlotInfLines("##position", &marked, 1, spec);
    if (ImPlot::IsPlotHovered()) {
        const double at = ImPlot::GetPlotMousePos().x;
        const auto nearest = static_cast<std::size_t>(
            std::clamp(std::round(at), 0.0, static_cast<double>(frames.size() - 1)));
        ImGui::SetTooltip("%s\nHPWL %.4g M", frames[nearest]->stage.c_str(),
                          frames[nearest]->hpwl / 1e6);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            playing = false;
            goTo(nearest, true);
        }
    }
    ImPlot::EndPlot();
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

void FlowPanel::drawTimeline() {
    if (playing && ImGui::GetTime() >= nextStep) {
        if (position + 1 < frames.size()) {
            goTo(position + 1, true);
            nextStep = ImGui::GetTime() + secondsPerStep;
        } else {
            playing = false;
        }
    }
    const bool canPlay = frames.size() > 1;
    if (drawIconButton(playing ? Icon::Pause : Icon::Run, "",
                       playing ? "Pause the replay (Space)" : "Replay the run (Space)", canPlay)) {
        togglePlaying();
    }
    ImGui::SameLine();
    if (!canPlay) {
        ImGui::AlignTextToFramePadding();
        drawHeading(frames.empty() ? "" : "A run can be replayed here, step by step");
        return;
    }
    int shown = static_cast<int>(position);
    const std::string caption =
        std::format("{}   HPWL {:.5g} M   {} of {}", frames[position]->stage,
                    frames[position]->hpwl / 1e6, position + 1, frames.size());
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::SliderInt("##timeline", &shown, 0, static_cast<int>(frames.size()) - 1,
                         caption.c_str(), ImGuiSliderFlags_NoInput)) {
        playing = false;
        goTo(static_cast<std::size_t>(shown), true);
    }
}

}  // namespace ktplace::gui
