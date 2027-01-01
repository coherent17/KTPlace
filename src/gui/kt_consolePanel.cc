#include "gui/kt_consolePanel.h"

#include "kt_tclCmd.h"

#include "gui/kt_theme.h"
#include "tcl/kt_tcl.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <misc/cpp/imgui_stdlib.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

std::vector<std::string> getCompletions(std::string_view typed) {
    std::vector<std::string> names;
    for (const tcl::Value &name : getTclInterpreter().getCommandNames()) {
        if (name.asString().starts_with(typed)) {
            names.push_back(name.asString());
        }
    }
    return names;
}

std::string getCommonStart(const std::vector<std::string> &names) {
    std::string common = names.front();
    for (const std::string &name : names) {
        common.erase(std::ranges::mismatch(common, name).in1, common.end());
    }
    return common;
}

}  // namespace

ConsolePanel::ConsolePanel(std::function<void(const std::string &)> commandHandler)
    : handler(std::move(commandHandler)), recall(history.getEntries().size()) {}

void ConsolePanel::submit(const std::string &command) {
    if (command.empty()) {
        return;
    }
    history.add(command);
    recall = history.getEntries().size();
    append("% " + command, Kind::Command);
    handler(command);
}

void ConsolePanel::append(std::string_view text, Kind kind) {
    const auto getColor = [kind] {
        switch (kind) {
            case Kind::Command:
                return Theme::accent;
            case Kind::Error:
                return Theme::error;
            case Kind::Result:
                break;
        }
        return ImGui::GetStyleColorVec4(ImGuiCol_Text);
    };
    view.append(text, getColor());
}

void ConsolePanel::focusInput() {
    wantsFocus = true;
}

int ConsolePanel::edit(ImGuiInputTextCallbackData &data) {
    const auto replace = [&data](std::string_view text) {
        data.DeleteChars(0, data.BufTextLen);
        data.InsertChars(0, text.data(), text.data() + text.size());
    };
    if (data.EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        const std::string typed(data.Buf, static_cast<std::size_t>(data.CursorPos));
        const std::vector<std::string> names =
            typed.contains(' ') ? std::vector<std::string>() : getCompletions(typed);
        if (names.size() == 1) {
            replace(names.front() + ' ');
        } else if (!names.empty()) {
            replace(getCommonStart(names));
            std::string choices;
            for (const std::string &name : names) {
                choices += name + "  ";
            }
            append(choices, Kind::Result);
        }
        return 0;
    }
    const std::vector<std::string> &entries = history.getEntries();
    if (data.EventKey == ImGuiKey_UpArrow && recall > 0) {
        --recall;
    } else if (data.EventKey == ImGuiKey_DownArrow && recall < entries.size()) {
        ++recall;
    }
    replace(recall < entries.size() ? entries[recall] : std::string());
    return 0;
}

void ConsolePanel::draw(bool isBusy) {
    pushFixedFont();
    view.draw(-ImGui::GetFrameHeightWithSpacing());
    ImGui::BeginDisabled(isBusy);
    if (wantsFocus && !isBusy) {
        ImGui::SetKeyboardFocusHere();
        wantsFocus = false;
    }
    ImGui::SetNextItemWidth(-1.0F);
    const bool isEntered = ImGui::InputTextWithHint(
        "##command", "Tcl command; Tab completes, Up recalls, help lists them all", &input,
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory |
            ImGuiInputTextFlags_CallbackCompletion,
        [](ImGuiInputTextCallbackData *data) {
            return static_cast<ConsolePanel *>(data->UserData)->edit(*data);
        },
        this);
    ImGui::EndDisabled();
    ImGui::PopFont();
    if (isEntered) {
        submit(std::exchange(input, {}));
        wantsFocus = true;
    }
}

}  // namespace ktplace::gui
