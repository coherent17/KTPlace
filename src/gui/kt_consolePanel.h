#pragma once

#include "gui/kt_textView.h"
#include "util/kt_commandHistory.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

struct ImGuiInputTextCallbackData;

namespace ktplace::gui {

class ConsolePanel {
public:
    enum class Kind : std::uint8_t { Command, Result, Error };

    explicit ConsolePanel(std::function<void(const std::string &)> commandHandler);

    void submit(const std::string &command);
    void append(std::string_view text, Kind kind);
    void focusInput();
    void draw(bool isBusy);
    [[nodiscard]] std::string getText() const {
        return view.getText();
    }

private:
    int edit(ImGuiInputTextCallbackData &data);

    std::function<void(const std::string &)> handler;
    TextView view;
    CommandHistory history;
    std::size_t recall = 0;
    std::string input;
    bool wantsFocus = false;
};

}  // namespace ktplace::gui
