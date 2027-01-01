#pragma once

#include "gui/kt_taskQueue.h"
#include "gui/kt_textView.h"

#include <cstddef>
#include <string>

namespace ktplace::gui {

class LogPanel {
public:
    explicit LogPanel(TaskQueue &tasks);
    ~LogPanel();

    LogPanel(const LogPanel &) = delete;
    LogPanel &operator=(const LogPanel &) = delete;

    void clear();
    void draw();
    [[nodiscard]] std::string getText() const {
        return view.getText();
    }

private:
    TextView view;
    std::string filter;
    std::size_t warnings = 0;
};

}  // namespace ktplace::gui
