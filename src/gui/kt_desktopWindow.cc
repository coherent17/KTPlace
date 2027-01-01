#include "gui/kt_desktopWindow.h"

#include "gui/kt_theme.h"
#include "gui/kt_windowSettings.h"
#include "util/kt_log.h"
#include "visualization/kt_frame.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>
#include <string>
#include <thread>

namespace ktplace::gui {

namespace {

constexpr double restAfterInput = 0.6;
constexpr float leastWidth = 960.0F;
constexpr float leastHeight = 600.0F;
constexpr unsigned rgbFormat = 0x1907;
constexpr unsigned packAlignment = 0x0D05;
constexpr unsigned unsignedByte = 0x1401;

using Seconds = std::chrono::duration<double>;
using PixelStore = void (*)(unsigned, int);
using ReadPixels = void (*)(int, int, int, int, unsigned, unsigned, void *);

[[noreturn]] void failToOpen() {
    const char *reason = nullptr;
    glfwGetError(&reason);
    ktlog.fatal("cannot open a window: {}", reason == nullptr ? "unknown reason" : reason);
}

}  // namespace

DesktopWindow::DesktopWindow(WindowSettings &windowSettings, Surface surface)
    : settings(windowSettings) {
    if (surface == Surface::Memory) {
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    }
    if (glfwInit() == GLFW_FALSE) {
        failToOpen();
    }
    if (surface == Surface::Memory) {
        glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    window = glfwCreateWindow(settings.width, settings.height, "KTPlace", nullptr, nullptr);
    if (window == nullptr) {
        failToOpen();
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(0);
    const float scale = ImGui_ImplGlfw_GetContentScaleForWindow(window);
    loadTheme(scale);
    if (surface == Surface::Screen) {
        glfwSetWindowSizeLimits(window, static_cast<int>(leastWidth * scale),
                                static_cast<int>(leastHeight * scale), GLFW_DONT_CARE,
                                GLFW_DONT_CARE);
    }
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");
}

DesktopWindow::~DesktopWindow() {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    glfwDestroyWindow(window);
    glfwTerminate();
}

void DesktopWindow::setTitle(const std::string &newTitle) {
    if (newTitle != title) {
        title = newTitle;
        glfwSetWindowTitle(window, title.c_str());
    }
}

bool DesktopWindow::isClosing() const {
    return glfwWindowShouldClose(window) == GLFW_TRUE;
}

bool DesktopWindow::isTouched() const {
    return Seconds(Clock::now() - lastInput).count() < restAfterInput;
}

void DesktopWindow::moveCursor(double x, double y) {
    glfwSetCursorPos(window, x, y);
}

void DesktopWindow::waitForEvents(double shortestFrame, double longestWait) {
    std::this_thread::sleep_until(
        frameStart + std::chrono::duration_cast<Clock::duration>(Seconds(shortestFrame)));
    if (longestWait > 0.0) {
        glfwWaitEventsTimeout(longestWait);
    } else {
        glfwPollEvents();
    }
    frameStart = Clock::now();
    if (!ImGui::GetCurrentContext()->InputEventsQueue.empty()) {
        lastInput = frameStart;
    }
}

void DesktopWindow::beginFrame() {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void DesktopWindow::endFrame() {
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(window);
    glfwGetWindowSize(window, &settings.width, &settings.height);
}

Image DesktopWindow::getImage() const {
    Image image;
    glfwGetFramebufferSize(window, &image.width, &image.height);
    const auto width = static_cast<std::ptrdiff_t>(image.width);
    image.pixels.resize(static_cast<std::size_t>(width * image.height));
    reinterpret_cast<PixelStore>(glfwGetProcAddress("glPixelStorei"))(packAlignment, 1);
    reinterpret_cast<ReadPixels>(glfwGetProcAddress("glReadPixels"))(
        0, 0, image.width, image.height, rgbFormat, unsignedByte, image.pixels.data());
    for (std::ptrdiff_t row = 0; row < image.height / 2; ++row) {
        const auto upper = image.pixels.begin() + row * width;
        const auto lower = image.pixels.begin() + (image.height - 1 - row) * width;
        std::swap_ranges(upper, upper + width, lower);
    }
    return image;
}

void DesktopWindow::wakeUp() {
    glfwPostEmptyEvent();
}

}  // namespace ktplace::gui
