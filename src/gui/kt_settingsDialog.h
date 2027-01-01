#pragma once

#include "util/kt_configMgr.h"

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::gui {

class SettingsDialog {
public:
    explicit SettingsDialog(std::function<void(const std::string &)> commandHandler)
        : handler(std::move(commandHandler)) {}

    void open() {
        wantsOpen = true;
    }
    void refresh() {
        isOutdated = true;
    }
    void draw(bool isBusy);

private:
    struct Edit {
        std::string_view option;
        OptionValue value;
    };

    void readOptions();
    void drawComponents();
    void drawOptions();
    void drawOption(const OptionRow &row);
    void drawControl(const OptionRow &row);
    void drawFooter();
    void set(const OptionRow &row, const OptionValue &value);
    [[nodiscard]] std::string getCommands(bool wantsDefaults) const;

    std::function<void(const std::string &)> handler;
    std::array<std::vector<OptionRow>, componentNames.size()> options;
    std::size_t shown = std::to_underlying(Component::Flow);
    std::optional<Edit> edit;
    bool wantsOpen = false;
    bool isOutdated = true;
};

}  // namespace ktplace::gui
