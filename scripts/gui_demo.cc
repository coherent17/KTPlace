#include "geometry/kt_geometry.h"
#include "gui/kt_desktopWindow.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_mainWindow.h"
#include "gui/kt_windowSettings.h"
#include "util/kt_log.h"
#include "visualization/kt_png.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <imgui.h>
#include <optional>
#include <string>
#include <utility>

using namespace ktplace;
using namespace ktplace::gui;
namespace fs = std::filesystem;

namespace {

constexpr int frameWidth = 1440;
constexpr int frameHeight = 900;
constexpr double framePeriod = 0.13;
constexpr double clickTime = 0.45;
constexpr ImU32 captionColor = IM_COL32(255, 255, 255, 255);
constexpr ImU32 captionBack = IM_COL32(94, 101, 222, 240);
constexpr ImU32 clickColor = IM_COL32(255, 211, 78, 255);
constexpr ImVec2 recentDesign(600.0F, 429.0F);
constexpr ImVec2 globalButton(652.0F, 26.0F);
constexpr ImVec2 legalizeButton(755.0F, 26.0F);
constexpr ImVec2 detailedButton(863.0F, 26.0F);

class Recorder {
public:
    Recorder(DesktopWindow &desktopWindow, MainWindow &mainWindow, fs::path dir)
        : window(desktopWindow),
          main(mainWindow),
          folder(std::move(dir)),
          list(folder / "frames.txt") {
        ImGui::GetIO().AddFocusEvent(true);
        list << "ffconcat version 1.0\n";
    }

    std::string caption;

    void play(double seconds, double speed = 1.0) {
        playWhile(
            [end = getNow() + seconds] {
                return getNow() < end;
            },
            speed);
    }

    void playUntilIdle(double speed) {
        playWhile(
            [this] {
                return main.isRunning();
            },
            speed);
    }

    void moveTo(const ImVec2 &target) {
        const ImVec2 from = pointer.value_or(ImVec2(0.5F * frameWidth, 0.5F * frameHeight));
        constexpr int steps = 7;
        for (int k = 1; k <= steps; ++k) {
            const float t = static_cast<float>(k) / steps;
            const float eased = t * t * (3.0F - 2.0F * t);
            pointer =
                ImVec2(from.x + (target.x - from.x) * eased, from.y + (target.y - from.y) * eased);
            draw();
            save(0.05);
        }
    }

    void click(const ImVec2 &target) {
        moveTo(target);
        for (const bool isDown : {true, false}) {
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, isDown);
            draw();
        }
        clicked = getNow();
        play(clickTime);
    }

    void drag(const ImVec2 &from, const ImVec2 &to) {
        moveTo(from);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        moveTo(to);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        draw();
    }

    void wheel(int notches) {
        for (int k = 0; k < std::abs(notches); ++k) {
            ImGui::GetIO().AddMouseWheelEvent(0.0F, notches > 0 ? 1.0F : -1.0F);
            draw();
            save(0.08);
        }
    }

    void press(ImGuiKeyChord chord) {
        ImGuiIO &io = ImGui::GetIO();
        for (const bool isDown : {true, false}) {
            for (const ImGuiKey modifier : {ImGuiMod_Ctrl, ImGuiMod_Shift}) {
                if ((chord & modifier) != 0) {
                    io.AddKeyEvent(modifier, isDown);
                }
            }
            io.AddKeyEvent(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_), isDown);
            draw();
        }
    }

    void type(const std::string &text) {
        for (const char letter : text) {
            ImGui::GetIO().AddInputCharacter(static_cast<unsigned char>(letter));
            draw();
            save(0.05);
        }
        play(0.4);
        press(ImGuiKey_Enter);
    }

    void hidePointer() {
        pointer.reset();
        point(ImVec2(0.5F * frameWidth, frameHeight - 4.0F));
    }

private:
    static double getNow() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    void playWhile(const std::function<bool()> &condition, double speed) {
        double last = getNow();
        do {
            draw();
            if (const double now = getNow(); now - last >= framePeriod * speed) {
                save((now - last) / speed);
                last = now;
            }
        } while (condition());
        draw();
        save(framePeriod);
    }

    void point(const ImVec2 &at) {
        window.moveCursor(at.x, at.y);
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
    }

    void draw() {
        if (pointer) {
            point(*pointer);
        }
        drawFrame();
    }

    void drawFrame() {
        window.beginFrame();
        main.draw();
        drawOverlay(*ImGui::GetForegroundDrawList());
        window.endFrame();
        window.waitForEvents(0.0, 0.0);
    }

    void drawOverlay(ImDrawList &canvas) const {
        if (!caption.empty()) {
            constexpr float size = 24.0F;
            const ImVec2 words =
                ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0F, caption.c_str());
            const ImVec2 corner(0.5F * (frameWidth - words.x), 104.0F);
            canvas.AddRectFilled(ImVec2(corner.x - 22.0F, corner.y - 10.0F),
                                 ImVec2(corner.x + words.x + 22.0F, corner.y + words.y + 10.0F),
                                 captionBack, 22.0F);
            canvas.AddText(ImGui::GetFont(), size, corner, captionColor, caption.c_str());
        }
        if (!pointer) {
            return;
        }
        if (const double age = (getNow() - clicked) / clickTime; age < 1.0) {
            canvas.AddCircle(*pointer, 8.0F + 26.0F * static_cast<float>(age), clickColor, 0, 3.5F);
        }
        std::array<ImVec2, 7> arrow{ImVec2(0, 0),   ImVec2(0, 24),  ImVec2(6, 18), ImVec2(11, 29),
                                    ImVec2(16, 27), ImVec2(11, 17), ImVec2(18, 17)};
        for (ImVec2 &corner : arrow) {
            corner = ImVec2(pointer->x + corner.x, pointer->y + corner.y);
        }
        canvas.AddConcavePolyFilled(arrow.data(), static_cast<int>(arrow.size()), IM_COL32_WHITE);
        canvas.AddPolyline(arrow.data(), static_cast<int>(arrow.size()), IM_COL32_BLACK,
                           ImDrawFlags_Closed, 1.8F);
    }

    void save(double seconds) {
        const std::string name = std::format("f{:05}.png", count++);
        if (!writePng(folder / name, window.getImage())) {
            ktlog.fatal("cannot write {}", (folder / name).string());
        }
        list << std::format("file {}\nduration {:.3f}\n", name, seconds) << std::flush;
    }

    DesktopWindow &window;
    MainWindow &main;
    fs::path folder;
    std::ofstream list;
    std::optional<ImVec2> pointer;
    double clicked = 0.0;
    int count = 0;
};

Point getBusiestCell(const LayoutFrame &frame) {
    const LayoutGeometry &geometry = *frame.geometry;
    std::uint32_t best = 0;
    std::size_t most = 0;
    for (std::uint32_t cell = 0; cell < geometry.kind.size(); ++cell) {
        const std::size_t nets = geometry.getNetsOf(cell).size();
        if (geometry.kind[cell] == CellKind::Movable && nets > most) {
            best = cell;
            most = nets;
        }
    }
    return frame.getCellBounds(best).getCenter();
}

void play(MainWindow &main, Recorder &recorder) {
    LayoutView &view = main.getLayoutView();
    recorder.caption = "ktplace --gui";
    recorder.play(1.2);

    recorder.caption = "Open a Bookshelf or LEF/DEF design";
    recorder.click(recentDesign);
    recorder.playUntilIdle(1.0);
    recorder.play(1.2);

    recorder.caption = "Global placement, live, with its wirelength on the right";
    recorder.click(globalButton);
    recorder.hidePointer();
    recorder.play(4.5, 1.6);
    recorder.caption = "N draws every net while the cells move";
    recorder.press(ImGuiKey_N);
    recorder.playUntilIdle(2.2);
    recorder.play(1.6);
    recorder.press(ImGuiKey_N);

    recorder.caption = "Legalization and detailed placement";
    recorder.click(legalizeButton);
    recorder.playUntilIdle(1.2);
    recorder.click(detailedButton);
    recorder.hidePointer();
    recorder.playUntilIdle(3.0);
    recorder.play(1.0);

    recorder.caption = "Zoom to a cell, click it, and Ctrl+E shows what it connects to";
    const Point cell = getBusiestCell(view.getFrame());
    recorder.moveTo(view.getOnWindow(cell));
    recorder.wheel(15);
    recorder.click(view.getOnWindow(cell));
    recorder.press(ImGuiMod_Ctrl | ImGuiKey_E);
    recorder.play(1.5);
    recorder.wheel(-9);
    recorder.play(1.5);
    recorder.press(ImGuiMod_Ctrl | ImGuiKey_E);
    recorder.press(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_A);
    recorder.press(ImGuiKey_F);
    recorder.hidePointer();

    recorder.caption = "Ctrl+K finds every command: cell density, pin density, routing demand";
    recorder.press(ImGuiMod_Ctrl | ImGuiKey_K);
    recorder.play(1.0);
    recorder.type("heat");
    while (view.getStyle().heat != Heat::None) {
        recorder.play(1.4);
        recorder.press(ImGuiKey_D);
    }

    recorder.caption = "M measures distances";
    recorder.press(ImGuiKey_M);
    const BBox &die = view.getFrame().geometry->die;
    recorder.drag(view.getOnWindow(die.lowerLeft), view.getOnWindow(die.getCenter()));
    recorder.play(1.4);
    recorder.press(ImGuiKey_M);
    recorder.press(ImGuiMod_Shift | ImGuiKey_M);

    recorder.caption = "Every step is a Tcl command; Tab completes it";
    recorder.press(ImGuiMod_Ctrl | ImGuiKey_T);
    for (const char *command : {"report_hpwl", "check_placement", "layout_select o12*"}) {
        recorder.type(command);
        recorder.playUntilIdle(1.0);
        recorder.play(0.8);
    }
    recorder.press(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_A);

    recorder.caption = "Space replays the whole run";
    recorder.press(ImGuiMod_Ctrl | ImGuiKey_L);
    recorder.press(ImGuiKey_Space);
    recorder.playUntilIdle(1.0);
    while (main.isMoving()) {
        recorder.play(1.0, 4.0);
    }
    recorder.play(1.5);
}

}  // namespace

int main(int argc, char *argv[]) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: gui_demo <work-dir> <design-dir> <frame-dir>\n");
        return 2;
    }
    const fs::path design(argv[2]);
    ktlog.throwOnFatal(true);
    ImGui::CreateContext();
    {
        WindowSettings settings("");
        settings.width = frameWidth;
        settings.height = frameHeight;
        settings.addRecentDesign(design.string());
        DesktopWindow window(settings, DesktopWindow::Surface::Memory);
        MainWindow main({.design = {}, .workDir = argv[1], .script = {}}, settings, [] {});
        Recorder recorder(window, main, argv[3]);
        play(main, recorder);
    }
    ImGui::DestroyContext();
    return 0;
}
