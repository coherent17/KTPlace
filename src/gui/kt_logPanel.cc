#include "gui/kt_logPanel.h"

#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"
#include "util/kt_log.h"

#include <algorithm>
#include <format>
#include <misc/cpp/imgui_stdlib.h>
#include <string>
#include <string_view>

namespace ktplace::gui {

namespace {

ImVec4 getColorOf(Logger::Level level) {
    switch (level) {
        case Logger::Level::Warning:
            return Theme::warning;
        case Logger::Level::Fatal:
            return Theme::error;
        case Logger::Level::Echo:
        case Logger::Level::Trace:
            break;
    }
    return Theme::text;
}

}  // namespace

LogPanel::LogPanel(TaskQueue &tasks) {
    ktlog.setSink([this, &tasks](Logger::Level level, std::string_view text) {
        if (level == Logger::Level::Trace) {
            return;
        }
        tasks.post([this, level, line = std::string(text)] {
            view.append(line, getColorOf(level));
            warnings += level == Logger::Level::Echo ? 0 : 1;
        });
    });
}

LogPanel::~LogPanel() {
    ktlog.setSink(nullptr);
}

void LogPanel::clear() {
    view.clear();
    warnings = 0;
}

void LogPanel::draw() {
    if (view.isEmpty()) {
        warnings = 0;
    }
    ImGui::SameLine();
    if (warnings > 0) {
        drawChip(std::format("{} warning{}", warnings, warnings == 1 ? "" : "s"), Theme::warning);
        ImGui::SameLine();
    }
    const float width = std::min(getPixels(220.0F), ImGui::GetContentRegionAvail().x);
    alignRight(width);
    ImGui::SetNextItemWidth(width);
    ImGui::InputTextWithHint("##filter", "Filter the lines", &filter);
    view.draw(0.0F, filter);
}

}  // namespace ktplace::gui
