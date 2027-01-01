#pragma once

#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"

#include <cstddef>
#include <functional>
#include <imgui.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::gui {

struct Command {
    std::string title;
    ImGuiKeyChord keys = 0;
    Icon icon = Icon::None;
    std::function<void()> run = {};
    std::function<bool()> isEnabled = [] {
        return true;
    };
    std::function<bool()> isOn = [] {
        return false;
    };
};

class CommandMenu {
public:
    void setCommands(std::vector<Command> newCommands) {
        commands = std::move(newCommands);
    }

    void runShortcuts() const;
    void drawButton(std::string_view title, const char *label = "",
                    ButtonLook look = ButtonLook::Plain) const;
    void drawRow(std::string_view title) const;

    void openSearch() {
        wantsSearch = true;
    }
    void openHelp() {
        wantsHelp = true;
    }
    void drawDialogs();

private:
    [[nodiscard]] const Command &getCommand(std::string_view title) const;
    [[nodiscard]] std::vector<const Command *> getMatches() const;
    void drawSearch();
    void drawHelp();

    std::vector<Command> commands;
    std::string typed;
    std::size_t marked = 0;
    bool wantsSearch = false;
    bool wantsHelp = false;
};

}  // namespace ktplace::gui
