#include "gui/kt_gui.h"

#include "kt_option.h"

#include "gui/kt_desktopWindow.h"
#include "gui/kt_mainWindow.h"
#include "gui/kt_windowSettings.h"
#include "util/kt_log.h"

#include <filesystem>
#include <imgui.h>
#include <implot.h>
#include <string>

namespace ktplace {

namespace {

constexpr double smoothFrame = 1.0 / 60.0;
constexpr double frameDuringRun = 1.0 / 24.0;
constexpr double tickDuringRun = 0.2;
constexpr double tickWhileTyping = 0.5;
constexpr double untilSomethingHappens = 3600.0;

double getLongestWait(const gui::MainWindow &main, const gui::DesktopWindow &window) {
    if (window.isTouched() || main.isMoving()) {
        return 0.0;
    }
    if (main.isRunning()) {
        return tickDuringRun;
    }
    return ImGui::GetIO().WantTextInput ? tickWhileTyping : untilSomethingHappens;
}

void showWindow(const gui::RunRequest &request) {
    gui::WindowSettings settings(gui::WindowSettings::getDefaultFile());
    gui::DesktopWindow window(settings);
    gui::MainWindow main(request, settings, gui::DesktopWindow::wakeUp);
    main.run();
    while (!window.isClosing() && !main.isClosing()) {
        window.setTitle(main.getTitle());
        window.beginFrame();
        main.draw();
        window.endFrame();
        const bool sharesCores = main.isRunning() && !window.isTouched();
        window.waitForEvents(sharesCores ? frameDuringRun : smoothFrame,
                             getLongestWait(main, window));
    }
}

}  // namespace

int runGui(const kt_option &options) {
    ktlog.throwOnFatal(true);
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    const bool workDirGiven = options.workDir != std::filesystem::current_path().string();
    showWindow(
        {.design = options.inputPath,
         .workDir = options.inputPath.empty() && !workDirGiven ? std::string() : options.workDir,
         .script = options.tclFile});
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    return 0;
}

}  // namespace ktplace
