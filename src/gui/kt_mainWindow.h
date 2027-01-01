#pragma once

#include "gui/kt_runner.h"

#include <functional>
#include <memory>
#include <string>

namespace ktplace::gui {

class ConsolePanel;
class LayoutView;
class LogPanel;
class WindowSettings;

class MainWindow {
public:
    MainWindow(RunRequest request, WindowSettings &settings, std::function<void()> wakeUp);
    ~MainWindow();

    MainWindow(const MainWindow &) = delete;
    MainWindow &operator=(const MainWindow &) = delete;

    void openDesign(const std::string &design);
    void run();
    void execute(const std::string &command);

    void draw();
    [[nodiscard]] bool isMoving() const;
    [[nodiscard]] bool isRunning() const;
    [[nodiscard]] bool isClosing() const;
    [[nodiscard]] std::string getTitle() const;
    [[nodiscard]] const std::string &getStatus() const;
    [[nodiscard]] LayoutView &getLayoutView();
    [[nodiscard]] const LogPanel &getLog() const;
    [[nodiscard]] const ConsolePanel &getConsole() const;

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};

}  // namespace ktplace::gui
