#include "gui/kt_logPanel.h"

#include "gui/kt_theme.h"
#include "util/kt_log.h"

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
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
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
    ImGui::SetNextItemWidth(18.0F * ImGui::GetFontSize());
    ImGui::InputTextWithHint("##filter", "Show only lines with ...", &filter);
    ImGui::SameLine();
    if (warnings > 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, Theme::warning);
        drawText("{} warning{}", warnings, warnings == 1 ? "" : "s");
        ImGui::PopStyleColor();
    } else {
        drawHeading("no warnings");
    }
    pushFixedFont();
    view.draw(0.0F, filter);
    ImGui::PopFont();
}

}  // namespace ktplace::gui
