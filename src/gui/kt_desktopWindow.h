#pragma once

#include "visualization/kt_frame.h"

#include <chrono>
#include <cstdint>
#include <string>

struct GLFWwindow;

namespace ktplace::gui {

class WindowSettings;

class DesktopWindow {
public:
    enum class Surface : std::uint8_t { Screen, Memory };

    explicit DesktopWindow(WindowSettings &windowSettings, Surface surface = Surface::Screen);
    ~DesktopWindow();

    DesktopWindow(const DesktopWindow &) = delete;
    DesktopWindow &operator=(const DesktopWindow &) = delete;

    void setTitle(const std::string &newTitle);
    [[nodiscard]] bool isClosing() const;
    [[nodiscard]] bool isTouched() const;

    void moveCursor(double x, double y);
    void waitForEvents(double shortestFrame, double longestWait);
    void beginFrame();
    void endFrame();
    [[nodiscard]] Image getImage() const;

    static void wakeUp();

private:
    using Clock = std::chrono::steady_clock;

    WindowSettings &settings;
    GLFWwindow *window = nullptr;
    std::string title;
    Clock::time_point frameStart = Clock::now();
    Clock::time_point lastInput = Clock::now();
};

}  // namespace ktplace::gui
