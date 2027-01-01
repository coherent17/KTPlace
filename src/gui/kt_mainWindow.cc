#include "gui/kt_mainWindow.h"

#include "kt_option.h"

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
#include "gui/kt_taskQueue.h"
#include "gui/kt_theme.h"
#include "gui/kt_windowSettings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <functional>
#include <imgui_internal.h>
#include <memory>
#include <oneapi/tbb/task_arena.h>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

struct Action {
    std::string title;
    ImGuiKeyChord keys = 0;
    std::function<void()> run = {};
    std::function<bool()> isEnabled = [] {
        return true;
    };
    std::function<void()> drawSubmenu = {};
};

struct Menu {
    std::string title;
    std::vector<Action> actions;
};

struct Panel {
    const char *title;
    std::function<void()> draw;
    bool isShown = true;
};

struct Step {
    const char *label;
    const char *title;
    const char *command;
};

constexpr int threadsBesideRun = 4;
constexpr double zoomStep = 1.5;
constexpr ImGuiWindowFlags barFlags =
    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;

constexpr std::array steps{
    Step{"Global", "Global placement", "gplace_design"},
    Step{"Legalize", "Legalization", "legalize_placement"},
    Step{"Detailed", "Detailed placement", "detail_place"},
};

constexpr std::array<std::pair<const char *, const char *>, 7> mouseHelp{{
    {"Click", "select a cell"},
    {"Ctrl+click", "add or remove a cell"},
    {"Drag", "move the view"},
    {"Shift+drag", "zoom to the box"},
    {"Wheel", "zoom at the cursor"},
    {"Right-click", "connectivity, nets and routing demand"},
    {"Double-click a net", "zoom to it"},
}};

std::string getDefaultWorkDir(const std::string &design) {
    const std::filesystem::path path(design);
    const std::string name =
        design.empty() ? "session"
                       : (path.has_filename() ? path : path.parent_path()).filename().string();
    return (std::filesystem::current_path() / "output" / name).string();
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
    LayoutCommandBinding commands;
    std::string status;
    bool isClosing = false;
    Runner runner;

private:
    void buildMenus();
    void buildPanels();
    void arrangePanels(ImGuiID space);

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
    [[nodiscard]] RunRequest getRequest() const;

    void chooseDesign();
    void chooseScript();
    void chooseImage();
    void toggleNets();
    void toggleDemand();
    void showPanel(const char *title);
    void showConsole();
    void finish(const RunResult &result);

    void runShortcuts();
    void drawMenuBar();
    void drawAction(const Action &action);
    void drawRecentDesigns();
    void drawPanelList();
    void drawToolBar();
    void drawStatusBar();
    void drawLayout();
    void drawPanels();
    void drawHelp();

    std::vector<Menu> menus;
    std::vector<Panel> panels;
    tbb::task_arena coresBesideRun{threadsBesideRun};
    bool wantsArrangement = false;
    bool wantsHelp = false;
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
      commands(view, tasks),
      status("Open a design to place it"),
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
    buildMenus();
    buildPanels();
}

void MainWindow::Impl::buildMenus() {
    const auto call = [this](auto member, auto... arguments) {
        return std::bind_front(member, this, arguments...);
    };
    const auto onView = [this](auto member, auto... arguments) {
        return std::bind_front(member, &view, arguments...);
    };
    const auto raise = [](bool &flag) {
        return [&flag] {
            flag = true;
        };
    };
    const auto whenIdle = call(&Impl::isIdle);
    const auto whenPlaceable = call(&Impl::canPlace);
    const auto whenShown = call(&Impl::hasLayout);
    const auto whenSelected = call(&Impl::hasSelection);

    Menu place{"Place",
               {{"Run everything", ImGuiMod_Ctrl | ImGuiKey_R, call(&Impl::run), whenPlaceable},
                {"Stop", ImGuiKey_Escape, std::bind_front(&Runner::stop, &runner),
                 std::bind_front(&Runner::isRunning, &runner)},
                {}}};
    for (const Step &step : steps) {
        place.actions.push_back(
            {step.title, 0,
             std::bind_front(&ConsolePanel::submit, &console, std::string(step.command)),
             whenPlaceable});
    }
    menus = {
        {"File",
         {{"Open design...", ImGuiMod_Ctrl | ImGuiKey_O, call(&Impl::chooseDesign), whenIdle},
          {"Recent designs", 0, {}, whenIdle, call(&Impl::drawRecentDesigns)},
          {"Tcl script...", 0, call(&Impl::chooseScript), whenIdle},
          {},
          {"Save view as image...", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S,
           call(&Impl::chooseImage), whenShown},
          {},
          {"Quit", ImGuiMod_Ctrl | ImGuiKey_Q, raise(isClosing)}}},
        {"Edit",
         {{"Locate...", ImGuiMod_Ctrl | ImGuiKey_F, std::bind_front(&LocatePanel::open, &locate)},
          {"Select none", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_A,
           std::bind_front(&SelectionSet::clear, &view.getSelection()), whenSelected},
          {},
          {"Show connectivity", ImGuiMod_Ctrl | ImGuiKey_E, onView(&LayoutView::showConnectivity),
           whenSelected},
          {"Hide connectivity", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_E,
           onView(&LayoutView::hideConnectivity), whenSelected}}},
        {"View",
         {{"Zoom to fit", ImGuiKey_F, onView(&LayoutView::zoomFit), whenShown},
          {"Zoom to selection", ImGuiKey_Z, onView(&LayoutView::zoomToSelection), whenSelected},
          {"Zoom in", ImGuiKey_Equal, onView(&LayoutView::zoomBy, zoomStep), whenShown},
          {"Zoom out", ImGuiKey_Minus, onView(&LayoutView::zoomBy, 1.0 / zoomStep), whenShown},
          {},
          {"Show or hide the nets", ImGuiKey_N, call(&Impl::toggleNets), whenShown},
          {"Show or hide the routing demand", ImGuiKey_D, call(&Impl::toggleDemand), whenShown},
          {},
          {"Replay or pause", ImGuiKey_Space, std::bind_front(&FlowPanel::togglePlaying, &flow),
           whenShown},
          {"Step back", ImGuiKey_LeftArrow, std::bind_front(&FlowPanel::step, &flow, -1),
           whenShown},
          {"Step forward", ImGuiKey_RightArrow, std::bind_front(&FlowPanel::step, &flow, 1),
           whenShown},
          {},
          {.title = "Panels", .drawSubmenu = call(&Impl::drawPanelList)},
          {"Arrange the panels again", 0, raise(wantsArrangement)},
          {"Go to the log", ImGuiMod_Ctrl | ImGuiKey_L, call(&Impl::showPanel, "Log")},
          {"Go to the Tcl console", ImGuiMod_Ctrl | ImGuiKey_T, call(&Impl::showConsole)}}},
        std::move(place),
        {"Help", {{"Mouse and keys", ImGuiKey_F1, raise(wantsHelp)}}},
    };
}

void MainWindow::Impl::buildPanels() {
    panels = {
        {"Design", std::bind_front(drawDesign, std::cref(view))},
        {"Layers", std::bind_front(drawLayers, std::ref(view))},
        {"Flow", std::bind_front(&FlowPanel::drawStages, &flow)},
        {"Selection", std::bind_front(&SelectionPanel::draw, &selectionPanel)},
        {"Log", std::bind_front(&LogPanel::draw, &log)},
        {"Tcl console",
         [this] {
             console.draw(runner.isRunning());
         }},
    };
}

void MainWindow::Impl::arrangePanels(ImGuiID space) {
    ImGui::DockBuilderRemoveNode(space);
    ImGui::DockBuilderAddNode(space, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(space, ImGui::GetMainViewport()->WorkSize);
    ImGuiID center = space;
    ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.17F, nullptr, &center);
    ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.28F, nullptr, &center);
    const ImGuiID bottom =
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.24F, nullptr, &center);
    const ImGuiID design = ImGui::DockBuilderSplitNode(left, ImGuiDir_Up, 0.26F, nullptr, &left);
    const ImGuiID stages = ImGui::DockBuilderSplitNode(right, ImGuiDir_Up, 0.48F, nullptr, &right);
    ImGui::DockBuilderGetNode(center)->SetLocalFlags(ImGuiDockNodeFlags_NoTabBar |
                                                     ImGuiDockNodeFlags_CentralNode);
    for (const ImGuiID node : {left, design, stages, right, bottom}) {
        ImGui::DockBuilderGetNode(node)->SetLocalFlags(ImGuiDockNodeFlags_NoCloseButton);
    }
    for (const auto &[title, node] : std::to_array<std::pair<const char *, ImGuiID>>({
             {"Layout", center},
             {"Design", design},
             {"Layers", left},
             {"Flow", stages},
             {"Selection", right},
             {"Log", bottom},
             {"Tcl console", bottom},
         })) {
        ImGui::DockBuilderDockWindow(title, node);
    }
    ImGui::DockBuilderFinish(space);
    ImGui::DockBuilderGetNode(bottom)->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr("Log"));
    for (Panel &panel : panels) {
        panel.isShown = true;
    }
}

void MainWindow::Impl::showPanel(const char *title) {
    std::ranges::find(panels, std::string_view(title), &Panel::title)->isShown = true;
    ImGui::SetWindowFocus(title);
}

void MainWindow::Impl::showConsole() {
    showPanel("Tcl console");
    console.focusInput();
}

void MainWindow::Impl::toggleNets() {
    LayoutStyle &style = view.getStyle();
    style[Layer::ShortNets].isShown = style[Layer::LongNets].isShown = !style.showsNets();
}

void MainWindow::Impl::toggleDemand() {
    bool &isShown = view.getStyle()[Layer::RoutingDemand].isShown;
    isShown = !isShown;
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
    status = std::format("Reading {}", design);
    runner.open(getRequest());
}

void MainWindow::Impl::run() {
    if (!canPlace()) {
        return;
    }
    settings.addRecentDesign(request.design);
    log.clear();
    started = ImGui::GetTime();
    status = std::format("Placing {}", request.design);
    runner.start(getRequest());
}

void MainWindow::Impl::execute(const std::string &command) {
    if (!runner.execute(command, getRequest())) {
        console.append("busy: wait for the current run, or press Stop", ConsolePanel::Kind::Error);
        return;
    }
    started = ImGui::GetTime();
    status = std::format("Running {}", command);
}

void MainWindow::Impl::finish(const RunResult &result) {
    const double seconds = ImGui::GetTime() - started;
    switch (result.outcome) {
        case RunResult::Outcome::Placed:
            status = std::format("Placed in {:.1f} s: {}", seconds, result.message);
            break;
        case RunResult::Outcome::Loaded:
            status = std::format("Read {}: press Run, or step through it", result.message);
            break;
        case RunResult::Outcome::Evaluated:
            status = std::format("Done in {:.1f} s", seconds);
            break;
        case RunResult::Outcome::Stopped:
            status = "Stopped";
            break;
        case RunResult::Outcome::Failed:
            status = std::format("Failed: {}", result.message);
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
        status = std::format("Run uses the script {}", script);
    });
}

void MainWindow::Impl::chooseImage() {
    files.open(FileDialog::Kind::Image, "", [this](const std::string &file) {
        status = view.saveImage(file) ? std::format("Saved {}", file)
                                      : std::format("Cannot write {}", file);
    });
}

void MainWindow::Impl::drawRecentDesigns() {
    const std::vector<std::string> recent = settings.getRecentDesigns();
    for (const std::string &design : recent) {
        if (ImGui::MenuItem(design.c_str())) {
            openDesign(design);
        }
    }
    if (recent.empty()) {
        ImGui::MenuItem("No recent designs", nullptr, false, false);
        return;
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Clear the list")) {
        settings.clearRecentDesigns();
    }
}

void MainWindow::Impl::drawPanelList() {
    for (Panel &panel : panels) {
        ImGui::MenuItem(panel.title, nullptr, &panel.isShown);
    }
}

void MainWindow::Impl::drawAction(const Action &action) {
    if (action.title.empty()) {
        ImGui::Separator();
    } else if (action.drawSubmenu) {
        if (ImGui::BeginMenu(action.title.c_str(), action.isEnabled())) {
            action.drawSubmenu();
            ImGui::EndMenu();
        }
    } else if (const char *keys = action.keys == 0 ? nullptr : ImGui::GetKeyChordName(action.keys);
               ImGui::MenuItem(action.title.c_str(), keys, false, action.isEnabled())) {
        action.run();
    }
}

void MainWindow::Impl::drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    for (const Menu &menu : menus) {
        if (ImGui::BeginMenu(menu.title.c_str())) {
            for (const Action &action : menu.actions) {
                drawAction(action);
            }
            ImGui::EndMenu();
        }
    }
    ImGui::EndMainMenuBar();
}

void MainWindow::Impl::runShortcuts() {
    for (const Menu &menu : menus) {
        for (const Action &action : menu.actions) {
            if (action.keys != 0 && action.isEnabled() &&
                ImGui::Shortcut(action.keys, ImGuiInputFlags_RouteGlobal)) {
                action.run();
            }
        }
    }
}

void MainWindow::Impl::drawToolBar() {
    const ImGuiStyle &style = ImGui::GetStyle();
    const float height = ImGui::GetFrameHeight() + 2.0F * style.WindowPadding.y;
    const float gap = 2.0F * style.ItemSpacing.x;
    if (ImGui::BeginViewportSideBar("##tools", ImGui::GetMainViewport(), ImGuiDir_Up, height,
                                    barFlags)) {
        const auto separate = [gap] {
            ImGui::SameLine(0.0F, gap);
            ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
            ImGui::SameLine(0.0F, gap);
        };
        if (drawIconButton(Icon::Open, "Open", "Open a design (Ctrl+O)", isIdle())) {
            chooseDesign();
        }
        separate();
        if (!isIdle()) {
            if (drawIconButton(Icon::Stop, "Stop", "Stop the run (Esc)")) {
                runner.stop();
            }
        } else if (drawIconButton(Icon::Run, "Run", "Run the whole flow (Ctrl+R)", canPlace())) {
            run();
        }
        for (const Step &step : steps) {
            ImGui::SameLine();
            ImGui::BeginDisabled(!canPlace());
            if (ImGui::Button(step.label)) {
                console.submit(step.command);
            }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("%s (%s)", step.title, step.command);
        }
        separate();
        if (drawIconButton(Icon::Fit, "Fit", "Zoom to the whole chip (F)", hasLayout())) {
            view.zoomFit();
        }
        ImGui::SameLine();
        if (drawIconButton(Icon::Locate, "Locate", "Find cells and nets by name (Ctrl+F)",
                           hasLayout())) {
            locate.open();
        }
        separate();
        const LayoutStyle &look = view.getStyle();
        if (drawIconButton(Icon::Nets, "Nets", "Draw every net (N)", hasLayout(),
                           look.showsNets())) {
            toggleNets();
        }
        ImGui::SameLine();
        if (drawIconButton(Icon::Demand, "Demand", "Draw the estimated routing demand (D)",
                           hasLayout(), look[Layer::RoutingDemand].isShown)) {
            toggleDemand();
        }
    }
    ImGui::End();
}

void MainWindow::Impl::drawStatusBar() {
    if (ImGui::BeginViewportSideBar("##status", ImGui::GetMainViewport(), ImGuiDir_Down,
                                    ImGui::GetFrameHeight(), barFlags | ImGuiWindowFlags_MenuBar) &&
        ImGui::BeginMenuBar()) {
        if (runner.isRunning()) {
            const float radius = 0.28F * ImGui::GetFontSize();
            const ImVec2 corner = ImGui::GetCursorScreenPos();
            const auto pulse = static_cast<float>(0.65 + 0.35 * std::sin(6.0 * ImGui::GetTime()));
            ImVec4 color = Theme::good;
            color.w = pulse;
            ImGui::GetWindowDrawList()->AddCircleFilled(
                ImVec2(corner.x + radius, corner.y + 0.5F * ImGui::GetFrameHeight()), radius,
                ImGui::GetColorU32(color));
            ImGui::Dummy(ImVec2(2.0F * radius, 0.0F));
            drawText("{}   {:.1f} s", status, ImGui::GetTime() - started);
        } else {
            ImGui::TextUnformatted(status.c_str());
        }
        const std::optional<Point> cursor = view.getCursorPlace();
        const std::string place =
            (cursor ? std::format("x {:.1f}   y {:.1f}   ", cursor->x, cursor->y) : std::string()) +
            (view.getFrame().isDrawable()
                 ? std::format("layout drawn in {:.1f} ms", view.getDrawMilliseconds())
                 : std::string());
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::CalcTextSize(place.c_str()).x -
                             2.0F * ImGui::GetStyle().WindowPadding.x);
        drawHeading(place);
        ImGui::EndMenuBar();
    }
    ImGui::End();
}

void MainWindow::Impl::drawLayout() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
    const bool isVisible = ImGui::Begin("Layout", nullptr,
                                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse |
                                            ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (isVisible) {
        const ImGuiStyle &style = ImGui::GetStyle();
        const float footer = ImGui::GetFrameHeight() + 2.0F * style.ItemSpacing.y;
        if (ImGui::BeginChild("canvas", ImVec2(0.0F, -footer))) {
            if (runner.isRunning()) {
                coresBesideRun.execute([this] {
                    view.draw();
                });
            } else {
                view.draw();
            }
        }
        ImGui::EndChild();
        ImGui::SetCursorPosX(style.WindowPadding.x);
        if (ImGui::BeginChild("timeline", ImVec2(-style.WindowPadding.x, 0.0F))) {
            flow.drawTimeline();
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void MainWindow::Impl::drawPanels() {
    for (Panel &panel : panels) {
        if (!panel.isShown) {
            continue;
        }
        if (ImGui::Begin(panel.title, &panel.isShown,
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoFocusOnAppearing)) {
            panel.draw();
        }
        ImGui::End();
    }
}

void MainWindow::Impl::drawHelp() {
    if (wantsHelp) {
        ImGui::OpenPopup("Mouse and keys");
        wantsHelp = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));
    bool isOpen = true;
    if (!ImGui::BeginPopupModal("Mouse and keys", &isOpen, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const auto drawRow = [](const char *keys, const std::string &meaning) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(keys);
        ImGui::TableNextColumn();
        drawHeading(meaning);
    };
    if (ImGui::BeginTable("keys", 2, ImGuiTableFlags_SizingFixedFit)) {
        for (const auto &[keys, meaning] : mouseHelp) {
            drawRow(keys, meaning);
        }
        for (const Menu &menu : menus) {
            for (const Action &action : menu.actions) {
                if (action.keys != 0) {
                    drawRow(ImGui::GetKeyChordName(action.keys), action.title);
                }
            }
        }
        ImGui::EndTable();
    }
    drawHint(std::format("KTPlace {}", version));
    if (ImGui::Shortcut(ImGuiKey_Escape)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void MainWindow::Impl::draw() {
    tasks.runAll();
    drawMenuBar();
    runShortcuts();
    drawToolBar();
    drawStatusBar();
    const ImGuiID space = ImGui::GetID("panels");
    if (wantsArrangement || ImGui::DockBuilderGetNode(space) == nullptr) {
        arrangePanels(space);
        wantsArrangement = false;
    }
    ImGui::DockSpaceOverViewport(space);
    drawLayout();
    drawPanels();
    locate.draw();
    files.draw();
    drawHelp();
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
    return pImpl->view.isMoving() || pImpl->flow.isPlaying();
}

bool MainWindow::isRunning() const {
    return pImpl->runner.isRunning();
}

bool MainWindow::isClosing() const {
    return pImpl->isClosing;
}

std::string MainWindow::getTitle() const {
    return pImpl->request.design.empty() ? "KTPlace"
                                         : std::format("{} - KTPlace", pImpl->request.design);
}

const std::string &MainWindow::getStatus() const {
    return pImpl->status;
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
