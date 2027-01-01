#include "gui/kt_mainWindow.h"

#include "gui/kt_commandMenu.h"
#include "gui/kt_consolePanel.h"
#include "gui/kt_designPanel.h"
#include "gui/kt_fileDialog.h"
#include "gui/kt_flowPanel.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutCommands.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_locatePanel.h"
#include "gui/kt_logPanel.h"
#include "gui/kt_runner.h"
#include "gui/kt_selectionPanel.h"
#include "gui/kt_settingsDialog.h"
#include "gui/kt_taskQueue.h"
#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"
#include "gui/kt_windowSettings.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <imgui_internal.h>
#include <memory>
#include <oneapi/tbb/task_arena.h>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

struct Status {
    std::string words;
    Icon icon = Icon::None;
    ImVec4 color = Theme::muted;
};

constexpr int threadsBesideRun = 4;
constexpr double zoomStep = 1.5;
constexpr float leastPanel = 150.0F;
constexpr float mostOfWidth = 0.32F;
constexpr float mostOfHeight = 0.6F;
constexpr float widestPlayer = 680.0F;
constexpr float besidePlayer = 185.0F;
constexpr std::array textTabs{"Log", "Console"};

constexpr auto stepButtons = std::to_array<std::pair<const char *, const char *>>({
    {"Global placement", "Global"},
    {"Legalization", "Legalize"},
    {"Detailed placement", "Detailed"},
});

constexpr std::array canvasTools{"Zoom to the whole chip",
                                 "Zoom in",
                                 "Zoom out",
                                 "Locate cells and nets",
                                 "Measure distances",
                                 "Show or hide the nets",
                                 "Show or hide the connectivity",
                                 "Show the next heat map"};

constexpr std::array canvasMenu{
    "Show or hide the connectivity", "Zoom to the selection", "Select none",
    "Zoom to the whole chip",        "Show or hide the nets", "Show the next heat map",
    "Save the view as an image"};

std::string getName(const std::string &design) {
    const std::filesystem::path path(design);
    return (path.has_filename() ? path : path.parent_path()).filename().string();
}

std::string getShortPath(const std::filesystem::path &path) {
    const std::string fromHere = std::filesystem::proximate(path).string();
    return fromHere.size() < path.string().size() ? fromHere : path.string();
}

std::string getDefaultWorkDir(const std::string &design) {
    return (std::filesystem::current_path() / "output" /
            (design.empty() ? "session" : getName(design)))
        .string();
}

void closePopupOnEscape() {
    const int count = ImGui::GetCurrentContext()->OpenPopupStack.Size;
    if (count > 0 && takeEscape()) {
        ImGui::ClosePopupToLevel(count - 1, true);
    }
}

void drawLogo(float size) {
    const float side = getPixels(size);
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(side, side));
    ImDrawList &canvas = *ImGui::GetWindowDrawList();
    const auto fill = [&](const ImVec4 &box, ImU32 color, float rounding) {
        canvas.AddRectFilled(ImVec2(corner.x + box.x * side, corner.y + box.y * side),
                             ImVec2(corner.x + box.z * side, corner.y + box.w * side), color,
                             rounding * side);
    };
    const ImU32 white = getPaint(getColor(0xffffff));
    fill(ImVec4(0.0F, 0.0F, 1.0F, 1.0F), getPaint(Theme::accent), 0.28F);
    fill(ImVec4(0.22F, 0.42F, 0.56F, 0.78F), white, 0.06F);
    fill(ImVec4(0.22F, 0.22F, 0.40F, 0.35F), white, 0.04F);
    fill(ImVec4(0.47F, 0.22F, 0.78F, 0.35F), white, 0.04F);
    fill(ImVec4(0.63F, 0.42F, 0.78F, 0.56F), white, 0.04F);
    fill(ImVec4(0.63F, 0.63F, 0.78F, 0.78F), white, 0.04F);
}

}  // namespace

class MainWindow::Impl {
public:
    Impl(RunRequest initialRequest, WindowSettings &windowSettings, std::function<void()> wakeUp);
    ~Impl() {
        tasks.close();
    }

    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;

    void openDesign(const std::string &design);
    void run();
    void execute(const std::string &command);
    void draw();

    RunRequest request;
    bool keepWorkDir;
    WindowSettings &settings;
    TaskQueue tasks;
    LayoutView view;
    LogPanel log;
    ConsolePanel console;
    FlowPanel flow;
    SelectionPanel selectionPanel;
    LocatePanel locate;
    FileDialog files;
    SettingsDialog options;
    LayoutCommandBinding commands;
    Status status;
    bool isClosing = false;
    Runner runner;

private:
    [[nodiscard]] std::vector<Command> getCommands();
    [[nodiscard]] RunRequest getRequest() const;
    [[nodiscard]] bool isIdle() const {
        return !runner.isRunning();
    }
    [[nodiscard]] bool canPlace() const {
        return isIdle() && !request.design.empty();
    }
    [[nodiscard]] bool hasLayout() const {
        return view.getFrame().isDrawable();
    }
    [[nodiscard]] bool hasSelection() {
        return !view.getSelection().empty();
    }
    [[nodiscard]] bool showsConnectivity() {
        return view.getStyle()[Layer::Connectivity].isShown;
    }
    [[nodiscard]] bool showsNets() {
        return view.getStyle().showsNets();
    }
    [[nodiscard]] bool showsHeat() {
        return view.getStyle().heat != Heat::None;
    }

    void chooseDesign();
    void chooseScript();
    void chooseImage();
    void toggleNets();
    void toggleConnectivity();
    void showNextHeat();
    void showLog();
    void showConsole();
    void finish(const RunResult &result);

    void drawTopBar();
    void drawDesignMenu();
    void drawSteps();
    void drawWindowButtons();
    void drawStatus(float left, float right);
    void drawCards();
    std::optional<ImRect> cutPanel(ImRect &space, ImGuiDir side, SidePanel &panel);
    void drawCanvas(const ImRect &area);
    void drawCanvasMenu() const;
    void drawCanvasTools(const ImRect &area) const;
    void drawPlayer(const ImRect &area);
    void drawWelcome();
    void drawRecentDesigns();
    void drawTexts();

    CommandMenu menu;
    tbb::task_arena coresBesideRun{threadsBesideRun};
    std::size_t shownText = 0;
    double started = 0.0;
};

MainWindow::Impl::Impl(RunRequest initialRequest, WindowSettings &windowSettings,
                       std::function<void()> wakeUp)
    : request(std::move(initialRequest)),
      keepWorkDir(request.design.empty() && !request.workDir.empty()),
      settings(windowSettings),
      tasks(std::move(wakeUp)),
      log(tasks),
      console([this](const std::string &command) {
          execute(command);
      }),
      flow(view),
      selectionPanel(view),
      locate(view),
      options([this](const std::string &command) {
          console.submit(command);
      }),
      commands(view, tasks),
      runner(tasks, {.frame =
                         [this](std::shared_ptr<const LayoutFrame> frame) {
                             if (frame->geometry != view.getFrame().geometry) {
                                 flow.clear();
                             }
                             flow.add(std::move(frame));
                         },
                     .finished =
                         [this](const RunResult &result) {
                             finish(result);
                         }}) {
    menu.setCommands(getCommands());
}

std::vector<Command> MainWindow::Impl::getCommands() {
    const auto call = [this](auto member) {
        return std::bind_front(member, this);
    };
    const auto onView = [this](auto member, auto... arguments) {
        return std::bind_front(member, &view, arguments...);
    };
    const auto onFlow = [this](auto member, auto... arguments) {
        return std::bind_front(member, &flow, arguments...);
    };
    const auto submit = [this](const char *command) {
        return std::bind_front(&ConsolePanel::submit, &console, std::string(command));
    };
    const auto toggle = [](SidePanel &panel) {
        return [&panel] {
            panel.isShown = !panel.isShown;
            ImGui::MarkIniSettingsDirty();
        };
    };
    const auto whenIdle = call(&Impl::isIdle);
    const auto whenPlaceable = call(&Impl::canPlace);
    const auto whenShown = call(&Impl::hasLayout);
    const auto whenSelected = call(&Impl::hasSelection);
    constexpr auto ctrl = ImGuiMod_Ctrl;
    constexpr auto shift = ImGuiMod_Shift;
    return {
        {"Open a design", ctrl | ImGuiKey_O, Icon::Folder, call(&Impl::chooseDesign), whenIdle},
        {"Use a Tcl script", 0, Icon::File, call(&Impl::chooseScript), whenIdle},
        {"Settings", ctrl | ImGuiKey_Comma, Icon::Settings,
         std::bind_front(&SettingsDialog::open, &options)},
        {"Run the whole flow", ctrl | ImGuiKey_R, Icon::Play, call(&Impl::run), whenPlaceable},
        {"Stop the run", ImGuiKey_Escape, Icon::Stop, std::bind_front(&Runner::stop, &runner),
         std::bind_front(&Runner::isRunning, &runner)},
        {"Global placement", 0, Icon::Spread, submit("gplace_design"), whenPlaceable},
        {"Legalization", 0, Icon::Rows, submit("legalize_placement"), whenPlaceable},
        {"Detailed placement", 0, Icon::Order, submit("detail_place"), whenPlaceable},
        {"Zoom to the whole chip", ImGuiKey_F, Icon::Fit, onView(&LayoutView::zoomFit), whenShown},
        {"Zoom to the selection", ImGuiKey_Z, Icon::Focus, onView(&LayoutView::zoomToSelection),
         whenSelected},
        {"Zoom in", ImGuiKey_Equal, Icon::Plus, onView(&LayoutView::zoomBy, zoomStep), whenShown},
        {"Zoom out", ImGuiKey_Minus, Icon::Minus, onView(&LayoutView::zoomBy, 1.0 / zoomStep),
         whenShown},
        {"Previous view", ImGuiMod_Alt | ImGuiKey_LeftArrow, Icon::EarlierView,
         onView(&LayoutView::stepView, -1), whenShown},
        {"Next view", ImGuiMod_Alt | ImGuiKey_RightArrow, Icon::LaterView,
         onView(&LayoutView::stepView, 1), whenShown},
        {"Measure distances", ImGuiKey_M, Icon::Ruler, onView(&LayoutView::toggleMeasuring),
         whenShown, onView(&LayoutView::isMeasuring)},
        {"Clear the rulers", shift | ImGuiKey_M, Icon::Erase, onView(&LayoutView::clearRulers),
         onView(&LayoutView::getNumRulers)},
        {"Show or hide the nets", ImGuiKey_N, Icon::Nets, call(&Impl::toggleNets), whenShown,
         call(&Impl::showsNets)},
        {"Show or hide the connectivity", ctrl | ImGuiKey_E, Icon::Connectivity,
         call(&Impl::toggleConnectivity), whenShown, call(&Impl::showsConnectivity)},
        {"Show the next heat map", ImGuiKey_D, Icon::Demand, call(&Impl::showNextHeat), whenShown,
         call(&Impl::showsHeat)},
        {"Replay or pause", ImGuiKey_Space, Icon::Play, onFlow(&FlowPanel::togglePlaying),
         whenShown},
        {"Step back", ImGuiKey_LeftArrow, Icon::StepBack, onFlow(&FlowPanel::step, -1), whenShown},
        {"Step forward", ImGuiKey_RightArrow, Icon::StepForward, onFlow(&FlowPanel::step, 1),
         whenShown},
        {"Locate cells and nets", ctrl | ImGuiKey_F, Icon::Search,
         std::bind_front(&LocatePanel::open, &locate), whenShown},
        {"Select none", ctrl | shift | ImGuiKey_A, Icon::SelectNone,
         std::bind_front(&SelectionSet::clear, &view.getSelection()), whenSelected},
        {"Save the view as an image", ctrl | shift | ImGuiKey_S, Icon::Image,
         call(&Impl::chooseImage), whenShown},
        {"Go to the log", ctrl | ImGuiKey_L, Icon::Log, call(&Impl::showLog)},
        {"Go to the Tcl console", ctrl | ImGuiKey_T, Icon::Console, call(&Impl::showConsole)},
        {"Show or hide the left panel", ctrl | ImGuiKey_B, Icon::PanelLeft, toggle(settings.left)},
        {"Show or hide the lower panel", ctrl | ImGuiKey_J, Icon::PanelBelow,
         toggle(settings.bottom)},
        {"Show or hide the right panel", ctrl | ImGuiMod_Alt | ImGuiKey_B, Icon::PanelRight,
         toggle(settings.right)},
        {"Search all commands", ctrl | ImGuiKey_K, Icon::Search,
         std::bind_front(&CommandMenu::openSearch, &menu)},
        {"Mouse and keys", ImGuiKey_F1, Icon::Keyboard,
         std::bind_front(&CommandMenu::openHelp, &menu)},
        {"Quit", ctrl | ImGuiKey_Q, Icon::Quit,
         [this] {
             isClosing = true;
         }},
    };
}

void MainWindow::Impl::showLog() {
    settings.bottom.isShown = true;
    shownText = 0;
}

void MainWindow::Impl::showConsole() {
    settings.bottom.isShown = true;
    shownText = 1;
    console.focusInput();
}

void MainWindow::Impl::toggleNets() {
    LayoutStyle &style = view.getStyle();
    style[Layer::ShortNets].isShown = style[Layer::LongNets].isShown = !style.showsNets();
}

void MainWindow::Impl::toggleConnectivity() {
    bool &isShown = view.getStyle()[Layer::Connectivity].isShown;
    isShown = !isShown;
}

void MainWindow::Impl::showNextHeat() {
    Heat &heat = view.getStyle().heat;
    heat = heats[(static_cast<std::size_t>(heat) + 1) % heats.size()];
}

RunRequest MainWindow::Impl::getRequest() const {
    RunRequest full = request;
    if (full.workDir.empty()) {
        full.workDir = getDefaultWorkDir(full.design);
    }
    return full;
}

void MainWindow::Impl::openDesign(const std::string &design) {
    if (!isIdle()) {
        return;
    }
    request.design = design;
    if (!keepWorkDir) {
        request.workDir = getDefaultWorkDir(design);
    }
    settings.addRecentDesign(design);
    log.clear();
    flow.clear();
    view.show(std::make_shared<LayoutFrame>(), false);
    started = ImGui::GetTime();
    status = {.words = std::format("Reading {}", getName(design))};
    runner.open(getRequest());
}

void MainWindow::Impl::run() {
    if (!canPlace()) {
        return;
    }
    settings.addRecentDesign(request.design);
    log.clear();
    started = ImGui::GetTime();
    status = {.words = std::format("Placing {}", getName(request.design))};
    runner.start(getRequest());
}

void MainWindow::Impl::execute(const std::string &command) {
    if (!runner.execute(command, getRequest())) {
        console.append("busy: wait for the current run, or press Stop", ConsolePanel::Kind::Error);
        return;
    }
    started = ImGui::GetTime();
    status = {.words = std::format("Running {}", command)};
}

void MainWindow::Impl::finish(const RunResult &result) {
    options.refresh();
    const double seconds = ImGui::GetTime() - started;
    status = {.words = {}, .icon = Icon::Check, .color = Theme::good};
    switch (result.outcome) {
        case RunResult::Outcome::Placed:
            status.words =
                std::format("Placed in {:.1f} s: {}", seconds, getShortPath(result.message));
            break;
        case RunResult::Outcome::Loaded:
            status.words = std::format("Read {}", getName(result.message));
            break;
        case RunResult::Outcome::Evaluated:
            status.words = std::format("Done in {:.1f} s", seconds);
            break;
        case RunResult::Outcome::Stopped:
            status = {.words = "Stopped", .icon = Icon::Stop};
            break;
        case RunResult::Outcome::Failed:
            status = {.words = result.message, .icon = Icon::Alert, .color = Theme::error};
            break;
    }
    if (result.fromConsole && !result.message.empty()) {
        console.append(result.message, result.outcome == RunResult::Outcome::Evaluated
                                           ? ConsolePanel::Kind::Result
                                           : ConsolePanel::Kind::Error);
    }
}

void MainWindow::Impl::chooseDesign() {
    const std::vector<std::string> &recent = settings.getRecentDesigns();
    files.open(FileDialog::Kind::Design,
               !request.design.empty() ? request.design
               : recent.empty()        ? ""
                                       : recent.front(),
               [this](const std::string &design) {
                   openDesign(design);
               });
}

void MainWindow::Impl::chooseScript() {
    files.open(FileDialog::Kind::Script, request.script, [this](const std::string &script) {
        request.script = script;
        status = {.words = std::format("Run uses the script {}", script), .icon = Icon::File};
    });
}

void MainWindow::Impl::chooseImage() {
    files.open(FileDialog::Kind::Image, "", [this](const std::string &file) {
        status = view.saveImage(file) ? Status{.words = std::format("Saved {}", file),
                                               .icon = Icon::Check,
                                               .color = Theme::good}
                                      : Status{.words = std::format("Cannot write {}", file),
                                               .icon = Icon::Alert,
                                               .color = Theme::error};
    });
}

void MainWindow::Impl::drawRecentDesigns() {
    drawMuted("Recent", Theme::smallSize);
    const std::vector<std::string> recent = settings.getRecentDesigns();
    for (const std::string &design : recent) {
        ImGui::PushID(design.c_str());
        if (drawRow({.icon = Icon::Recent,
                     .text = getName(design),
                     .note = getShortPath(std::filesystem::path(design).parent_path())})) {
            openDesign(design);
        }
        ImGui::PopID();
    }
}

void MainWindow::Impl::drawDesignMenu() {
    if (drawButton(
            {.icon = Icon::Folder,
             .label = request.design.empty() ? "Open a design" : getName(request.design).c_str(),
             .look = ButtonLook::Soft,
             .isEnabled = isIdle()})) {
        ImGui::OpenPopup("designs");
    }
    const ImVec2 corner(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + getPixels(6.0F));
    ImGui::SetNextWindowPos(corner);
    ImGui::SetNextWindowSize(ImVec2(getPixels(380.0F), 0.0F));
    if (ImGui::BeginPopup("designs")) {
        menu.drawRow("Open a design");
        if (drawRow({.icon = Icon::File,
                     .text = "Use a Tcl script",
                     .note = getName(request.script)})) {
            chooseScript();
        }
        if (!settings.getRecentDesigns().empty()) {
            ImGui::Spacing();
            ImGui::Separator();
            drawRecentDesigns();
        }
        ImGui::EndPopup();
    }
}

void MainWindow::Impl::drawSteps() {
    if (isIdle()) {
        menu.drawButton("Run the whole flow", "Run", ButtonLook::Primary);
    } else {
        menu.drawButton("Stop the run", "Stop", ButtonLook::Danger);
    }
    for (const auto &[title, label] : stepButtons) {
        ImGui::SameLine(0.0F, getPixels(6.0F));
        menu.drawButton(title, label, ButtonLook::Soft);
    }
}

void MainWindow::Impl::drawWindowButtons() {
    const auto drawToggle = [this](std::string_view title, const SidePanel &panel) {
        ImGui::SameLine(0.0F, getPixels(4.0F));
        menu.drawButton(title, "", panel.isShown ? ButtonLook::Soft : ButtonLook::Plain);
    };
    menu.drawButton("Settings", "", ButtonLook::Plain);
    ImGui::SameLine(0.0F, getPixels(4.0F));
    menu.drawButton("Search all commands", "Commands", ButtonLook::Soft);
    drawToggle("Show or hide the left panel", settings.left);
    drawToggle("Show or hide the lower panel", settings.bottom);
    drawToggle("Show or hide the right panel", settings.right);
}

void MainWindow::Impl::drawStatus(float left, float right) {
    ImGui::SetCursorScreenPos(ImVec2(left + getPixels(14.0F), ImGui::GetItemRectMin().y));
    ImGui::AlignTextToFramePadding();
    std::string words = status.words;
    if (runner.isRunning()) {
        drawSpinner(15.0F);
        words += std::format("   {:.1f} s", ImGui::GetTime() - started);
    } else if (status.icon != Icon::None) {
        drawIcon(status.icon, 16.0F, status.color);
    }
    ImGui::SameLine();
    drawFitting(words, right - ImGui::GetCursorScreenPos().x - getPixels(14.0F), Theme::muted);
    drawHintOf({.words = words.c_str()});
}

void MainWindow::Impl::drawTopBar() {
    const ImVec2 corner = ImGui::GetCursorPos();
    drawLogo(32.0F);
    ImGui::SameLine();
    drawDesignMenu();
    const float left = ImGui::GetItemRectMax().x;
    ImGui::SetCursorPos(corner);
    drawAligned("steps", 0.5F, [this] {
        drawSteps();
    });
    const float right = ImGui::GetItemRectMin().x;
    ImGui::SetCursorPos(corner);
    drawAligned("window", 1.0F, [this] {
        drawWindowButtons();
    });
    drawStatus(left, right);
    ImGui::SetCursorPos(
        ImVec2(corner.x, corner.y + ImGui::GetFrameHeight() + getPixels(Theme::gap)));
}

std::optional<ImRect> MainWindow::Impl::cutPanel(ImRect &space, ImGuiDir side, SidePanel &panel) {
    ImGui::PushID(&panel);
    const ImGuiID id = ImGui::GetID("grip");
    const float shown = getEased(id, panel.isShown);
    const ImGuiAxis axis = side == ImGuiDir_Down ? ImGuiAxis_Y : ImGuiAxis_X;
    const float inwards = side == ImGuiDir_Left ? 1.0F : -1.0F;
    const float gap = getPixels(Theme::gap);
    const float most =
        (axis == ImGuiAxis_X ? mostOfWidth : mostOfHeight) * ImGui::GetWindowSize()[axis];
    const float size = std::min(getPixels(panel.size), most);
    float &edge = side == ImGuiDir_Left ? space.Min[axis] : space.Max[axis];
    ImRect grip = space;
    ImRect card = space;
    const float outer = edge + inwards * (shown * (size + gap) - size - gap);
    const float inner = outer + inwards * size;
    edge = inner + inwards * gap;
    std::tie(card.Min[axis], card.Max[axis]) = std::minmax(outer, inner);
    std::tie(grip.Min[axis], grip.Max[axis]) = std::minmax(inner, edge);

    if (shown > 0.0F) {
        ImGui::SetCursorScreenPos(grip.Min);
        ImGui::InvisibleButton("grip", grip.GetSize());
        if (ImGui::IsItemActive()) {
            panel.size = std::clamp(size + inwards * ImGui::GetIO().MouseDelta[axis],
                                    getPixels(leastPanel), most) /
                         getPixels(1.0F);
            ImGui::MarkIniSettingsDirty();
        }
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
            ImGui::SetMouseCursor(axis == ImGuiAxis_X ? ImGuiMouseCursor_ResizeEW
                                                      : ImGuiMouseCursor_ResizeNS);
        }
    }
    ImGui::PopID();
    return shown > 0.0F ? std::optional(card) : std::nullopt;
}

void MainWindow::Impl::drawCards() {
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    ImRect space(corner, ImVec2(corner.x + size.x, corner.y + size.y));
    const auto drawColumn = [](const ImRect &area, const char *upper, const auto &drawUpper,
                               const char *lower, const auto &drawLower) {
        ImGui::SetCursorScreenPos(area.Min);
        ImGui::SetNextWindowSizeConstraints(ImVec2(area.GetWidth(), 0.0F),
                                            ImVec2(area.GetWidth(), 0.62F * area.GetHeight()));
        if (beginCard(upper, ImVec2(area.GetWidth(), 0.0F), ImGuiChildFlags_AutoResizeY)) {
            drawUpper();
        }
        ImGui::EndChild();
        const float top = ImGui::GetItemRectMax().y + getPixels(Theme::gap);
        ImGui::SetCursorScreenPos(ImVec2(area.Min.x, top));
        if (beginCard(lower, ImVec2(area.GetWidth(), area.Max.y - top))) {
            drawLower();
        }
        ImGui::EndChild();
    };
    if (const std::optional<ImRect> area = cutPanel(space, ImGuiDir_Left, settings.left)) {
        drawColumn(
            *area, "Design",
            [this] {
                drawDesign(view);
            },
            "Layers",
            [this] {
                drawLayers(view);
            });
    }
    if (const std::optional<ImRect> area = cutPanel(space, ImGuiDir_Right, settings.right)) {
        drawColumn(
            *area, "Flow",
            [this] {
                flow.drawStages();
            },
            "Selection",
            [this] {
                selectionPanel.draw();
            });
    }
    if (const std::optional<ImRect> area = cutPanel(space, ImGuiDir_Down, settings.bottom)) {
        ImGui::SetCursorScreenPos(area->Min);
        if (beginCard("Texts", area->GetSize())) {
            drawTexts();
        }
        ImGui::EndChild();
    }
    drawCanvas(space);
}

void MainWindow::Impl::drawTexts() {
    ImGui::AlignTextToFramePadding();
    drawTabs(textTabs, shownText);
    if (shownText == 0) {
        log.draw();
    } else {
        console.draw(runner.isRunning());
    }
}

void MainWindow::Impl::drawCanvasMenu() const {
    ImGui::SetNextWindowSize(ImVec2(getPixels(360.0F), 0.0F));
    if (ImGui::BeginPopupContextItem("canvas", ImGuiPopupFlags_MouseButtonRight)) {
        for (const char *title : canvasMenu) {
            menu.drawRow(title);
        }
        ImGui::EndPopup();
    }
}

void MainWindow::Impl::drawCanvasTools(const ImRect &area) const {
    const float margin = getPixels(12.0F);
    const float inset = getPixels(5.0F);
    const float gap = getPixels(4.0F);
    const float side = ImGui::GetFrameHeight();
    const ImVec2 size(side + 2.0F * inset,
                      static_cast<float>(canvasTools.size()) * (side + gap) - gap + 2.0F * inset);
    if (beginFloating("tools", ImVec2(area.Max.x - size.x - margin, area.Min.y + margin), size)) {
        ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, gap);
        for (const char *title : canvasTools) {
            menu.drawButton(title);
        }
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
}

void MainWindow::Impl::drawPlayer(const ImRect &area) {
    const float width =
        std::min(getPixels(widestPlayer), area.GetWidth() - 2.0F * getPixels(besidePlayer));
    const ImVec2 size(std::max(width, getPixels(320.0F)), getPixels(42.0F));
    const ImVec2 corner(area.GetCenter().x - 0.5F * size.x, area.Max.y - size.y - getPixels(12.0F));
    if (beginFloating("player", corner, size)) {
        flow.drawPlayer();
    }
    ImGui::EndChild();
}

void MainWindow::Impl::drawWelcome() {
    const ImVec2 space = ImGui::GetContentRegionAvail();
    const float width = std::min(getPixels(460.0F), space.x);
    ImGui::SetCursorPos(ImVec2(0.5F * (space.x - width), 0.24F * space.y));
    if (ImGui::BeginChild("welcome", ImVec2(width, 0.0F))) {
        drawAligned("logo", 0.5F, [] {
            drawLogo(56.0F);
        });
        ImGui::Spacing();
        drawAligned("title", 0.5F, [] {
            drawStrong("Open a design to place it", 27.0F);
        });
        drawAligned("formats", 0.5F, [] {
            drawMuted("A folder with a Bookshelf or a LEF/DEF design");
        });
        ImGui::Spacing();
        drawAligned("open", 0.5F, [this] {
            menu.drawButton("Open a design", "Open", ButtonLook::Primary);
        });
        if (!settings.getRecentDesigns().empty()) {
            ImGui::Dummy(ImVec2(0.0F, getPixels(18.0F)));
            drawRecentDesigns();
        }
    }
    ImGui::EndChild();
}

void MainWindow::Impl::drawCanvas(const ImRect &area) {
    ImGui::SetCursorScreenPos(area.Min);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2());
    const bool isVisible =
        beginCard("Layout", area.GetSize(), ImGuiChildFlags_None,
                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (isVisible) {
        if (!hasLayout()) {
            if (isIdle()) {
                drawWelcome();
            }
        } else if (isIdle()) {
            view.draw();
        } else {
            coresBesideRun.execute([this] {
                view.draw();
            });
        }
        if (hasLayout()) {
            drawCanvasMenu();
            drawCanvasTools(area);
            if (flow.hasHistory()) {
                drawPlayer(area);
            }
        }
    }
    ImGui::EndChild();
}

void MainWindow::Impl::draw() {
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoBringToFrontOnFocus;
    tasks.runAll();
    menu.runShortcuts();
    const ImGuiViewport &screen = *ImGui::GetMainViewport();
    const float margin = getPixels(Theme::gap);
    ImGui::SetNextWindowPos(screen.Pos);
    ImGui::SetNextWindowSize(screen.Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(margin, margin));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::Begin("KTPlace", nullptr, flags);
    ImGui::PopStyleVar(3);
    drawTopBar();
    drawCards();
    locate.draw();
    files.draw();
    options.draw(runner.isRunning());
    menu.drawDialogs();
    closePopupOnEscape();
    ImGui::End();
    drawWindowShadows();
}

MainWindow::MainWindow(RunRequest request, WindowSettings &settings, std::function<void()> wakeUp)
    : pImpl(std::make_unique<Impl>(std::move(request), settings, std::move(wakeUp))) {}

MainWindow::~MainWindow() = default;

void MainWindow::openDesign(const std::string &design) {
    pImpl->openDesign(design);
}

void MainWindow::run() {
    pImpl->run();
}

void MainWindow::execute(const std::string &command) {
    pImpl->console.submit(command);
}

void MainWindow::draw() {
    pImpl->draw();
}

bool MainWindow::isMoving() const {
    return pImpl->view.isMoving() || pImpl->flow.isPlaying() || isEasing();
}

bool MainWindow::isRunning() const {
    return pImpl->runner.isRunning();
}

bool MainWindow::isClosing() const {
    return pImpl->isClosing;
}

std::string MainWindow::getTitle() const {
    return pImpl->request.design.empty()
               ? "KTPlace"
               : std::format("{} - KTPlace", getName(pImpl->request.design));
}

const std::string &MainWindow::getStatus() const {
    return pImpl->status.words;
}

LayoutView &MainWindow::getLayoutView() {
    return pImpl->view;
}

const LogPanel &MainWindow::getLog() const {
    return pImpl->log;
}

const ConsolePanel &MainWindow::getConsole() const {
    return pImpl->console;
}

}  // namespace ktplace::gui
