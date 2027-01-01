#define BOOST_TEST_MODULE ktplace_gui
#define BOOST_TEST_DYN_LINK
#include "datamodel/kt_dm.h"
#include "datamodel/kt_rows.h"
#include "gui/kt_consolePanel.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutRenderer.h"
#include "gui/kt_layoutStyle.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_locatePanel.h"
#include "gui/kt_logPanel.h"
#include "gui/kt_mainWindow.h"
#include "gui/kt_runner.h"
#include "gui/kt_selectionSet.h"
#include "gui/kt_taskQueue.h"
#include "gui/kt_theme.h"
#include "gui/kt_windowSettings.h"
#include "io/kt_inputReader.h"
#include "util/kt_configMgr.h"
#include "util/kt_log.h"

#include <boost/test/unit_test.hpp>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <imgui_internal.h>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace ktplace;
using namespace ktplace::gui;
namespace fs = std::filesystem;
namespace utf = boost::unit_test;

using Ids = std::vector<std::uint32_t>;

namespace {

constexpr std::uint32_t big = 6;
constexpr std::uint32_t block = 9;

class ScratchDir {
public:
    explicit ScratchDir(const std::string &tag)
        : path(fs::temp_directory_path() /
               std::format("ktplace_gui_{}_{}", tag, std::random_device()())) {
        fs::create_directories(path);
    }
    ~ScratchDir() {
        std::error_code failure;
        fs::remove_all(path, failure);
    }
    ScratchDir(const ScratchDir &) = delete;
    ScratchDir &operator=(const ScratchDir &) = delete;

    [[nodiscard]] fs::path getFile(const std::string &name) const {
        return path / name;
    }

    [[nodiscard]] std::string writeDesign() const {
        const fs::path design = getFile("tiny");
        fs::create_directories(design);
        std::ofstream(design / "tiny.aux")
            << "RowBasedPlacement : tiny.nodes tiny.nets tiny.pl tiny.scl\n";
        std::ofstream(design / "tiny.nodes") << R"(UCLA nodes 1.0
NumNodes : 10
NumTerminals : 3
 c0 1 2
 c1 1 2
 c2 1 2
 c3 1 2
 c4 1 2
 c5 1 2
 big 8 6
 padA 1 2 terminal
 padB 1 2 terminal
 block 8 6 terminal
)";
        std::ofstream(design / "tiny.nets") << R"(UCLA nets 1.0
NumNets : 3
NumPins : 10
NetDegree : 4 n0
 padA I : 0.0 0.0
 c0 O : 0.0 0.0
 c1 O : 0.0 0.0
 big O : 0.0 0.0
NetDegree : 4 n1
 big I : 0.0 0.0
 c2 O : 0.0 0.0
 c3 O : 0.0 0.0
 padB O : 0.0 0.0
NetDegree : 2 n2
 c0 I : 0.0 0.0
 c5 O : 0.0 0.0
)";
        std::ofstream(design / "tiny.pl") << R"(UCLA pl 1.0
c0 0 0 : N
c1 2 0 : N
c2 4 0 : N
c3 6 0 : N
c4 8 0 : N
c5 20 0 : N
big 10 0 : N
padA 0 6 : N /FIXED
padB 39 6 : N /FIXED
block 30 0 : N /FIXED
)";
        std::ofstream rows(design / "tiny.scl");
        rows << "UCLA scl 1.0\nNumRows : 4\n";
        for (const int y : {0, 2, 4, 6}) {
            rows << std::format(R"(CoreRow Horizontal
 Coordinate : {}
 Height : 2
 Sitewidth : 1
 Sitespacing : 1
 SubrowOrigin : 0 NumSites : 40
End
)",
                                y);
        }
        return design.string();
    }

    [[nodiscard]] LayoutFrame readFrame() const {
        const std::string design = writeDesign();
        const std::unique_ptr<ktDM> db = getInputFormat(design)->read(design);
        return LayoutFrame::getCommitted(LayoutGeometry::of(*db), LayoutFences::of(*db), *db,
                                         "load");
    }

private:
    fs::path path;
};

struct IsolatedHome {
    IsolatedHome() {
        ktlog.throwOnFatal(true);
        putenv(variable.data());
    }
    ScratchDir home{"home"};
    std::string variable = "HOME=" + home.getFile("").string();
};
BOOST_TEST_GLOBAL_FIXTURE(IsolatedHome);

class Screen {
public:
    Screen() {
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        io.DisplaySize = ImVec2(1600.0F, 1000.0F);
        io.DeltaTime = 0.05F;
        loadTheme(1.0F);
    }
    ~Screen() {
        for (ImTextureData *texture : ImGui::GetPlatformIO().Textures) {
            texture->SetStatus(ImTextureStatus_Destroyed);
        }
        ImGui::DestroyContext();
    }
    Screen(const Screen &) = delete;
    Screen &operator=(const Screen &) = delete;

    static void draw(MainWindow &window) {
        ImGui::NewFrame();
        window.draw();
        ImGui::Render();
        for (ImTextureData *texture : ImGui::GetPlatformIO().Textures) {
            texture->SetStatus(texture->Status == ImTextureStatus_WantDestroy
                                   ? ImTextureStatus_Destroyed
                                   : ImTextureStatus_OK);
        }
    }
};

class Session {
public:
    explicit Session(const std::string &tag)
        : dir(tag),
          window(std::in_place,
                 RunRequest{.design = {}, .workDir = getWorkFile("").string(), .script = {}},
                 settings, [] {}) {
        draw(3);
    }

    void draw(int frames = 2) {
        for (int k = 0; k < frames; ++k) {
            Screen::draw(*window);
        }
    }
    void wait() {
        do {
            draw(1);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (window->isRunning());
        draw();
    }
    void open() {
        window->openDesign(dir.writeDesign());
        wait();
    }
    std::string evaluate(const std::string &command) {
        const std::size_t before = window->getConsole().getText().size();
        window->execute(command);
        wait();
        return window->getConsole().getText().substr(before + command.size() + 3);
    }

    void press(ImGuiKeyChord chord) {
        ImGuiIO &io = ImGui::GetIO();
        const int modifiers = chord & ImGuiMod_Mask_;
        for (const bool isDown : {true, false}) {
            for (const ImGuiKey modifier : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt}) {
                if ((modifiers & modifier) != 0) {
                    io.AddKeyEvent(modifier, isDown);
                }
            }
            io.AddKeyEvent(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_), isDown);
            draw();
        }
    }
    void type(const std::string &text) {
        ImGui::GetIO().AddInputCharactersUTF8(text.c_str());
        draw();
    }
    void moveTo(const ImVec2 &at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        draw();
    }
    void pressMouse(ImGuiMouseButton button) {
        for (const bool isDown : {true, false}) {
            ImGui::GetIO().AddMouseButtonEvent(button, isDown);
            draw();
        }
    }
    void drag(const ImVec2 &from, const ImVec2 &to, ImGuiKey modifier = ImGuiKey_None) {
        ImGuiIO &io = ImGui::GetIO();
        moveTo(from);
        const auto hold = [&](bool isDown) {
            if (modifier != ImGuiKey_None) {
                io.AddKeyEvent(modifier, isDown);
            }
        };
        hold(true);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        draw();
        moveTo(to);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        draw();
        hold(false);
        draw();
    }
    void click(const Point &place, ImGuiKey modifier = ImGuiKey_None) {
        const ImVec2 at = getView().getOnWindow(place);
        drag(at, at, modifier);
    }

    [[nodiscard]] LayoutView &getView() {
        return window->getLayoutView();
    }
    [[nodiscard]] const Ids &getSelected() {
        return getView().getSelection().getCells();
    }
    [[nodiscard]] fs::path getWorkFile(const std::string &name) const {
        return dir.getFile("work") / name;
    }

    ScratchDir dir;
    Screen screen;
    WindowSettings settings{""};
    std::optional<MainWindow> window;
};

struct Recorded {
    explicit Recorded(const std::string &tag) : dir(tag) {}

    RunResult wait() {
        while (!result) {
            tasks.runAll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return *std::exchange(result, std::nullopt);
    }

    ScratchDir dir;
    RunRequest request{dir.writeDesign(), dir.getFile("work").string(), {}};
    std::vector<std::shared_ptr<const LayoutFrame>> frames;
    std::optional<RunResult> result;
    TaskQueue tasks{[] {}};
    Runner runner{tasks,
                  {.frame =
                       [this](std::shared_ptr<const LayoutFrame> frame) {
                           frames.push_back(std::move(frame));
                       },
                   .finished =
                       [this](const RunResult &given) {
                           result = given;
                       }}};
};

class Picture {
public:
    explicit Picture(const LayoutFrame &layout) : frame(layout), renderer(layout.geometry) {}

    [[nodiscard]] Color getColorAt(const Point &place) {
        const Camera camera{.center = frame.geometry->die.getCenter(), .scale = scale};
        renderer.draw({.fromX = frame.x, .fromY = frame.y, .toX = frame.x, .toY = frame.y}, camera,
                      style, {.pixels = pixels, .width = width, .height = height});
        const Point pixel = camera.getPixel(place, Point(0.5 * width, 0.5 * height));
        const std::uint32_t packed =
            pixels[static_cast<std::size_t>(pixel.y) * width + static_cast<std::size_t>(pixel.x)];
        return Color::of((packed & 0xffU) << 16U | (packed & 0xff00U) | (packed >> 16U & 0xffU));
    }

    static constexpr std::size_t width = 900;
    static constexpr std::size_t height = 200;
    static constexpr double scale = 20.0;

    LayoutStyle style;
    LayoutFrame frame;
    LayoutRenderer renderer;
    std::vector<std::uint32_t> pixels = std::vector<std::uint32_t>(width * height);
};

}  // namespace

BOOST_AUTO_TEST_CASE(the_layout_knows_its_cells_nets_and_rows) {
    const LayoutFrame frame = ScratchDir("layout").readFrame();
    const LayoutGeometry &geometry = *frame.geometry;
    BOOST_TEST(geometry.netName == (std::vector<std::string>{"n0", "n1", "n2"}),
               boost::test_tools::per_element());
    BOOST_REQUIRE_EQUAL(geometry.name.size(), 10U);
    BOOST_TEST(geometry.name[big] == "big");
    BOOST_TEST((geometry.kind[0] == CellKind::Movable));
    BOOST_TEST((geometry.kind[big] == CellKind::MovableMacro));
    BOOST_TEST((geometry.kind[7] == CellKind::Pad));
    BOOST_TEST((geometry.kind[block] == CellKind::Macro));
    BOOST_TEST(geometry.rows.size() == 4U);
    BOOST_TEST(geometry.rows.back().upperRight.x == 40.0);
    BOOST_TEST(geometry.getNetsOf(Ids{1, 5}) == (Ids{0, 2}));
    BOOST_TEST(frame.getNetBounds(2).getHalfPerimeter() == 20.0);
    BOOST_TEST(frame.getCellsBounds(Ids{0, block}).upperRight.x == 38.0);
}

BOOST_AUTO_TEST_CASE(heat_maps_show_the_room_cells_take_and_where_the_pins_are) {
    const LayoutFrame frame = ScratchDir("heat").readFrame();
    const HeatMap cells = frame.getHeatMap(Heat::CellDensity);
    BOOST_TEST(cells.binSize == 2.5);
    BOOST_TEST(std::abs(cells.at(0, 0) - 0.48F) < 1e-5F);
    BOOST_TEST(std::abs(cells.at(5, 1) - 1.0F) < 1e-5F);
    BOOST_TEST(cells.at(12, 0) == 0.0F);
    const HeatMap pins = frame.getHeatMap(Heat::PinDensity);
    BOOST_TEST(std::accumulate(pins.values.begin(), pins.values.end(), 0.0F) == 10.0F);
    BOOST_TEST(pins.at(0, 0) == 2.0F);
}

BOOST_AUTO_TEST_CASE(a_selection_stays_sorted_and_counts_its_changes) {
    SelectionSet selection;
    selection.selectCells({5, 1, 5});
    BOOST_TEST(selection.getCells() == (Ids{1, 5}));
    selection.toggleCell(3);
    selection.toggleCell(1);
    BOOST_TEST(selection.getCells() == (Ids{3, 5}));
    selection.addCells(Ids{9, 5, 0});
    BOOST_TEST(selection.getCells() == (Ids{0, 3, 5, 9}));
    selection.markNets({2, 2, 0});
    BOOST_TEST(selection.getNets() == (Ids{0, 2}));
    const std::size_t version = selection.getVersion();
    selection.clear();
    BOOST_TEST(selection.empty());
    BOOST_TEST(selection.getVersion() != version);
}

BOOST_AUTO_TEST_CASE(the_picture_shows_each_layer_until_it_is_hidden) {
    Picture picture(ScratchDir("picture").readFrame());
    const Color die = picture.getColorAt(Point(25.1, 4.9));
    for (const auto &[place, layer] : std::to_array<std::pair<Point, Layer>>({
             {Point(13.9, 3.3), Layer::MovableMacros},
             {Point(0.5, 1.1), Layer::StandardCells},
             {Point(39.5, 7.1), Layer::Pads},
         })) {
        BOOST_TEST((picture.getColorAt(place) != die));
        picture.style[layer].isShown = false;
        BOOST_TEST((picture.getColorAt(place) == die));
    }
}

BOOST_AUTO_TEST_CASE(nets_heat_and_the_selection_are_drawn_on_top) {
    Picture picture(ScratchDir("overlays").readFrame());
    const Point onNet(19.0, 1.01);
    const Color plain = picture.getColorAt(onNet);
    picture.style[Layer::ShortNets].isShown = picture.style[Layer::LongNets].isShown = true;
    BOOST_TEST((picture.getColorAt(onNet) != plain));
    picture.style = {};

    const Ids nets{2};
    picture.renderer.setMarked({}, nets);
    BOOST_TEST(picture.getColorAt(onNet).red > plain.red + 0.3F);
    const Ids cells{block};
    picture.renderer.setMarked(cells, {});
    const Color edge = picture.getColorAt(Point(30.01, 3.0));
    BOOST_TEST(std::abs(edge.red - picture.style[Layer::Selection].color.red) < 0.02F);

    const Point full(13.9, 3.3);
    const Color before = picture.getColorAt(full);
    picture.renderer.setHeatMap(
        std::make_shared<HeatMap>(picture.frame.getHeatMap(Heat::CellDensity)), 1.0);
    BOOST_TEST((picture.getColorAt(full) == before));
    picture.style.heat = Heat::CellDensity;
    BOOST_TEST(picture.getColorAt(full).red > before.red + 0.2F);
}

BOOST_AUTO_TEST_CASE(connectivity_joins_the_selected_cells_to_the_cells_on_their_nets) {
    Picture picture(ScratchDir("connectivity").readFrame());
    const Point onNet(19.0, 1.01);
    const Point onConnected(0.02, 1.8);
    const Point onOther(8.02, 1.8);
    const auto isMarked = [&](const Point &place) {
        picture.style[Layer::Connectivity].isShown = false;
        const Color plain = picture.getColorAt(place);
        picture.style[Layer::Connectivity].isShown = true;
        return picture.getColorAt(place) != plain;
    };
    picture.renderer.setMarked(Ids{5}, {});
    BOOST_TEST(isMarked(onNet));
    BOOST_TEST(isMarked(onConnected));
    BOOST_TEST(!isMarked(onOther));
    picture.renderer.setMarked(Ids{0, 5}, {});
    BOOST_TEST(isMarked(onNet));
    picture.renderer.setMarked(Ids{4}, {});
    BOOST_TEST(!isMarked(onNet));
}

BOOST_AUTO_TEST_CASE(a_run_streams_frames_and_writes_the_placement) {
    Recorded run("run");
    BOOST_TEST(run.runner.start(run.request));
    BOOST_TEST(!run.runner.start(run.request));
    const RunResult result = run.wait();
    BOOST_TEST((result.outcome == RunResult::Outcome::Placed));
    BOOST_TEST(result.message == (run.dir.getFile("work") / "placed.pl").string());
    BOOST_TEST(fs::exists(result.message));
    BOOST_TEST(fs::exists(run.dir.getFile("work/plots/placement.gif")));

    std::vector<std::string> committed;
    for (const auto &frame : run.frames) {
        BOOST_TEST(frame->isDrawable());
        if (frame->isCommitted) {
            committed.push_back(frame->stage);
        }
    }
    BOOST_TEST(committed.front() == "load");
    BOOST_TEST(committed.back() == "detailed placement");
    BOOST_TEST(run.frames.size() > committed.size());
}

BOOST_AUTO_TEST_CASE(a_bad_design_fails_the_run_and_not_the_process) {
    Recorded run("bad");
    run.request.design = run.dir.getFile("missing").string();
    BOOST_TEST(run.runner.start(run.request));
    const RunResult result = run.wait();
    BOOST_TEST((result.outcome == RunResult::Outcome::Failed));
    BOOST_TEST(result.message.contains("cannot read input directory"));
    BOOST_TEST(run.frames.empty());
}

BOOST_AUTO_TEST_CASE(stop_ends_a_run_before_it_writes) {
    Recorded run("stop");
    BOOST_TEST(run.runner.start(run.request));
    run.runner.stop();
    BOOST_TEST((run.wait().outcome == RunResult::Outcome::Stopped));
    BOOST_TEST(!fs::exists(run.dir.getFile("work/placed.pl")));
    BOOST_TEST(run.runner.open(run.request));
    BOOST_TEST((run.wait().outcome == RunResult::Outcome::Loaded));
}

BOOST_AUTO_TEST_CASE(the_window_places_an_open_design_and_replays_the_run) {
    Session session("window");
    session.open();
    BOOST_TEST(session.window->getStatus().starts_with("Read "));
    fs::remove_all(session.dir.getFile("tiny"));
    session.press(ImGuiMod_Ctrl | ImGuiKey_R);
    session.wait();
    BOOST_TEST(session.window->getStatus().starts_with("Placed in "));
    BOOST_TEST(fs::exists(session.getWorkFile("placed.pl")));
    BOOST_TEST(session.window->getLog().getText().contains("Placement completed successfully!"));
    BOOST_TEST(session.getView().getFrame().stage == "detailed placement");

    for (int k = 0; k < 1000 && session.getView().getFrame().stage != "load"; ++k) {
        session.press(ImGuiKey_LeftArrow);
    }
    BOOST_TEST(session.getView().getFrame().stage == "load");
    session.press(ImGuiKey_Space);
    BOOST_TEST(session.window->isMoving());
    while (session.window->isMoving()) {
        session.draw();
    }
    BOOST_TEST(session.getView().getFrame().stage == "detailed placement");
}

BOOST_AUTO_TEST_CASE(the_console_drives_a_session_step_by_step) {
    Session session("console");
    session.evaluate(std::format("read_design {{{}}}", session.dir.writeDesign()));
    session.evaluate("place_design");
    BOOST_TEST(std::stod(session.evaluate("report_hpwl")) > 0.0);
    BOOST_TEST(session.evaluate("no_such_command").contains("no_such_command"));
    session.evaluate("write_placement");
    BOOST_TEST(fs::exists(session.getWorkFile("placed.pl")));

    session.press(ImGuiMod_Ctrl | ImGuiKey_T);
    session.type("report_h");
    session.press(ImGuiKey_Tab);
    session.press(ImGuiKey_Enter);
    session.wait();
    BOOST_TEST(session.window->getConsole().getText().contains("% report_hpwl"));
}

BOOST_AUTO_TEST_CASE(clicks_select_cells_and_ctrl_click_adds_and_removes) {
    Session session("clicks");
    session.open();
    session.click(Point(34.0, 3.0));
    BOOST_TEST(session.getSelected() == Ids{block});
    session.click(Point(13.0, 3.0), ImGuiMod_Ctrl);
    BOOST_TEST(session.getSelected() == (Ids{big, block}));
    session.click(Point(34.0, 3.0), ImGuiMod_Ctrl);
    BOOST_TEST(session.getSelected() == Ids{big});

    session.click(Point(25.0, 7.0));
    BOOST_TEST(session.getSelected().empty());
}

BOOST_AUTO_TEST_CASE(a_right_click_selects_the_cell_for_the_menu) {
    Session session("right_click");
    session.open();
    const auto rightClick = [&session](const Point &place) {
        session.moveTo(session.getView().getOnWindow(place));
        session.pressMouse(ImGuiMouseButton_Right);
        BOOST_TEST(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
        return session.getSelected();
    };
    const Point inBlock(34.0, 3.0);
    const Point inBig(13.0, 3.0);
    BOOST_TEST(rightClick(inBlock) == Ids{block});
    BOOST_TEST(rightClick(inBig) == Ids{big});
    session.press(ImGuiKey_Escape);
    session.click(inBlock, ImGuiMod_Ctrl);
    BOOST_TEST(rightClick(inBig) == (Ids{big, block}));
    BOOST_TEST(rightClick(Point(25.0, 7.0)) == (Ids{big, block}));
}

BOOST_AUTO_TEST_CASE(the_mouse_moves_and_zooms_the_view) {
    Session session("mouse");
    session.open();
    const LayoutView &view = session.getView();
    const auto getUnit = [&view] {
        return view.getOnWindow(Point(1.0, 0.0)).x - view.getOnWindow(Point(0.0, 0.0)).x;
    };
    const ImVec2 cell = view.getOnWindow(Point(0.5, 1.0));
    session.moveTo(cell);
    BOOST_REQUIRE(view.getCursorPlace().has_value());
    BOOST_TEST(std::abs(view.getCursorPlace()->x - 0.5) < 0.05);

    const float unit = getUnit();
    ImGui::GetIO().AddMouseWheelEvent(0.0F, 2.0F);
    session.draw();
    BOOST_TEST(std::abs(view.getOnWindow(Point(0.5, 1.0)).x - cell.x) < 1.0F);
    BOOST_TEST(std::abs(getUnit() / unit - 1.25F * 1.25F) < 0.01F);

    session.drag(cell, ImVec2(cell.x + 200.0F, cell.y));
    BOOST_TEST(std::abs(view.getOnWindow(Point(0.5, 1.0)).x - cell.x - 200.0F) < 1.0F);

    session.press(ImGuiKey_F);
    const ImVec2 corner = view.getOnWindow(Point(10.0, 6.0));
    const ImVec2 middle = view.getOnWindow(Point(20.0, 4.0));
    session.drag(corner, view.getOnWindow(Point(18.0, 0.0)), ImGuiMod_Shift);
    BOOST_TEST(std::abs(view.getOnWindow(Point(14.0, 3.0)).x - middle.x) < 0.1F * getUnit());
    BOOST_TEST(session.getSelected().empty());
}

BOOST_AUTO_TEST_CASE(views_can_be_gone_back_to) {
    Session session("views");
    session.open();
    const LayoutView &view = session.getView();
    const auto getMiddle = [&view] {
        return view.getOnWindow(Point(20.0, 4.0)).x;
    };
    const auto rest = [&session] {
        session.draw(20);
    };
    rest();
    const float whole = getMiddle();
    session.drag(view.getOnWindow(Point(0.0, 6.0)), view.getOnWindow(Point(8.0, 0.0)),
                 ImGuiMod_Shift);
    rest();
    const float left = getMiddle();
    BOOST_TEST(left != whole);
    session.press(ImGuiMod_Alt | ImGuiKey_LeftArrow);
    BOOST_TEST(getMiddle() == whole);
    session.press(ImGuiMod_Alt | ImGuiKey_RightArrow);
    BOOST_TEST(getMiddle() == left);
}

BOOST_AUTO_TEST_CASE(a_box_selects_cells_and_a_ruler_measures) {
    Session session("box");
    session.open();
    const LayoutView &view = session.getView();
    const ImVec2 from = view.getOnWindow(Point(1.5, 3.0));
    const ImVec2 to = view.getOnWindow(Point(18.5, -0.5));
    session.drag(from, to, ImGuiMod_Ctrl);
    BOOST_TEST(session.getSelected() == (Ids{1, 2, 3, 4}));

    session.press(ImGuiKey_M);
    BOOST_TEST(view.isMeasuring());
    session.drag(from, to);
    BOOST_TEST(view.getNumRulers() == 1U);
    BOOST_TEST(view.getOnWindow(Point(1.5, 3.0)).x == from.x);
    session.press(ImGuiKey_Escape);
    BOOST_TEST(!view.isMeasuring());
    session.press(ImGuiMod_Shift | ImGuiKey_M);
    BOOST_TEST(view.getNumRulers() == 0U);
}

BOOST_AUTO_TEST_CASE(single_keys_work_except_while_typing) {
    Session session("keys");
    session.open();
    const LayoutStyle &style = session.getView().getStyle();
    session.press(ImGuiKey_N);
    BOOST_TEST(style.showsNets());
    session.press(ImGuiKey_N);
    BOOST_TEST(!style.showsNets());
    session.press(ImGuiMod_Ctrl | ImGuiKey_E);
    BOOST_TEST(style[Layer::Connectivity].isShown);
    session.press(ImGuiMod_Ctrl | ImGuiKey_F);
    session.press(ImGuiKey_N);
    session.press(ImGuiKey_D);
    BOOST_TEST(!style.showsNets());
    BOOST_TEST((style.heat == Heat::None));
}

BOOST_AUTO_TEST_CASE(the_command_search_runs_what_it_finds) {
    Session session("search");
    session.open();
    session.press(ImGuiMod_Ctrl | ImGuiKey_K);
    session.type("hide nets");
    session.press(ImGuiKey_Enter);
    BOOST_TEST(session.getView().getStyle().showsNets());
    session.press(ImGuiMod_Ctrl | ImGuiKey_K);
    session.type("show left");
    session.press(ImGuiKey_Enter);
    BOOST_TEST(!session.settings.left.isShown);
    BOOST_TEST(!session.window->isClosing());
    session.press(ImGuiMod_Ctrl | ImGuiKey_Q);
    BOOST_TEST(session.window->isClosing());
}

BOOST_AUTO_TEST_CASE(escape_closes_a_menu_and_keeps_the_selection) {
    Session session("menus");
    session.open();
    session.click(Point(34.0, 3.0));
    const int &open = ImGui::GetCurrentContext()->OpenPopupStack.Size;
    const auto isClosedByEscape = [&] {
        const bool isOpen = open == 1;
        session.press(ImGuiKey_Escape);
        return isOpen && open == 0;
    };
    session.pressMouse(ImGuiMouseButton_Right);
    BOOST_TEST(isClosedByEscape());
    session.press(ImGuiKey_F1);
    BOOST_TEST(isClosedByEscape());
    session.press(ImGuiMod_Ctrl | ImGuiKey_O);
    BOOST_TEST(isClosedByEscape());
    BOOST_TEST(session.getSelected() == Ids{block});
}

BOOST_AUTO_TEST_CASE(the_settings_set_options_that_stay_for_the_next_run) {
    Session session("settings");
    session.open();
    session.press(ImGuiMod_Ctrl | ImGuiKey_Comma);
    session.press(ImGuiKey_Tab);
    session.type("7");
    session.press(ImGuiKey_Enter);
    session.wait();
    const auto getMacroRows = [] {
        return loadOptions<FlowOptions>().macroRows;
    };
    BOOST_TEST(getMacroRows() == 7U);
    session.press(ImGuiKey_Escape);
    session.press(ImGuiMod_Ctrl | ImGuiKey_R);
    session.wait();
    BOOST_TEST(session.window->getStatus().starts_with("Placed in "));
    BOOST_TEST(getMacroRows() == 7U);
}

BOOST_AUTO_TEST_CASE(locate_finds_cells_and_nets_by_pattern) {
    const Screen screen;
    LayoutView view;
    view.show(std::make_shared<LayoutFrame>(ScratchDir("locate").readFrame()), false);
    LocatePanel locate(view);
    locate.search("c?", LocatePanel::Target::Cells);
    BOOST_TEST(locate.getFound() == (Ids{0, 1, 2, 3, 4, 5}));
    locate.search("*2", LocatePanel::Target::Nets);
    BOOST_TEST(locate.getFound() == Ids{2});
    locate.search("nothing*", LocatePanel::Target::Nets);
    BOOST_TEST(locate.getFound().empty());
}

BOOST_AUTO_TEST_CASE(layout_commands_drive_the_view_from_the_console) {
    Session session("commands");
    BOOST_TEST(session.evaluate("layout_select c*").contains("no design is shown"));
    session.open();
    LayoutView &view = session.getView();
    BOOST_TEST(session.evaluate("layout_select c*") == "6\n");
    BOOST_TEST(session.evaluate("layout_select -add block") == "1\n");
    BOOST_TEST(session.getSelected().size() == 7U);
    BOOST_TEST(session.evaluate("layout_select c0") == "1\n");
    BOOST_TEST(session.evaluate("layout_connectivity") == "2\n");
    session.evaluate("layout_select c5");
    BOOST_TEST(session.evaluate("layout_connectivity on") == "1\n");
    BOOST_TEST(session.evaluate("layout_connectivity off") == "0\n");
    BOOST_TEST(session.evaluate("layout_layer connectivity") == "0\n");
    BOOST_TEST(session.evaluate("layout_mark_nets n*") == "3\n");
    BOOST_TEST(session.evaluate("layout_view_selection") == "1\n");
    session.evaluate("layout_clear");
    BOOST_TEST(view.getSelection().empty());
    BOOST_TEST(session.evaluate("layout_view_selection") == "0\n");

    BOOST_TEST(session.evaluate("layout_layer macros off") == "0\n");
    BOOST_TEST(!view.getStyle()[Layer::FixedMacros].isShown);
    BOOST_TEST(session.evaluate("layout_layer").contains("macros off"));
    BOOST_TEST(session.evaluate("layout_layer bogus on").contains("unknown name"));
    BOOST_TEST(session.evaluate("layout_heat_map") == "off\n");
    BOOST_TEST(session.evaluate("layout_heat_map pins") == "pins\n");
    session.press(ImGuiKey_D);
    BOOST_TEST((view.getStyle().heat == Heat::RoutingDemand));

    session.evaluate("layout_view_all");
    const ImVec2 middle = view.getOnWindow(Point(20.0, 4.0));
    session.evaluate("layout_view_area 0 0 10 8");
    BOOST_TEST(std::abs(view.getOnWindow(Point(5.0, 4.0)).x - middle.x) < 1.0F);
    const fs::path image = session.dir.getFile("view.png");
    session.evaluate(std::format("layout_capture {{{}}}", image.string()));
    BOOST_TEST(fs::file_size(image) > 1000U);
}

BOOST_AUTO_TEST_CASE(a_new_fence_is_shown_and_leaves_the_view_as_it_was) {
    Session session("fence");
    session.open();
    LayoutView &view = session.getView();
    session.evaluate("layout_view_area 0 0 10 8");
    session.evaluate("layout_select c0");
    BOOST_TEST(view.getFrame().fences->regions.empty());
    const float leftBefore = view.getOnWindow(Point(0.0, 0.0)).x;

    session.evaluate("create_fence left {0 0 12 8}");
    BOOST_TEST(session.evaluate("add_cells_to_fence left c*") == "6\n");
    const LayoutFences &fences = *view.getFrame().fences;
    BOOST_REQUIRE_EQUAL(fences.regions.size(), 1U);
    BOOST_TEST(fences.regions.front().name == "left");
    BOOST_TEST(fences.regionOfCell[0] == 0);
    BOOST_TEST(fences.regionOfCell[big] == noRegion);
    BOOST_TEST(session.getSelected() == Ids{0});
    BOOST_TEST(view.getOnWindow(Point(0.0, 0.0)).x == leftBefore);

    session.press(ImGuiKey_LeftArrow);
    BOOST_TEST(view.getFrame().stage == "load");
    BOOST_TEST(view.getFrame().fences->regions.empty());
}

BOOST_AUTO_TEST_CASE(closing_the_window_ends_a_command_that_waits_for_it, *utf::timeout(60)) {
    Session session("closing");
    session.open();
    session.window->execute("layout_view_all");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    session.window.reset();
    BOOST_TEST(!session.window.has_value());
}

BOOST_AUTO_TEST_CASE(the_settings_file_keeps_the_panels_and_recent_designs) {
    const ScratchDir dir("settings");
    const std::string file = dir.getFile("window.ini").string();
    const fs::path design = dir.writeDesign();
    {
        const Screen screen;
        WindowSettings settings(file);
        settings.width = 1234;
        settings.right = {.size = 300.0F, .isShown = false};
        settings.addRecentDesign("other");
        settings.addRecentDesign((dir.getFile(".") / "tiny").string());
        settings.addRecentDesign("other");
        settings.addRecentDesign(design.string());
        BOOST_TEST(settings.getRecentDesigns() ==
                       (std::vector<std::string>{design.string(), fs::absolute("other").string()}),
                   boost::test_tools::per_element());
    }
    const Screen screen;
    WindowSettings settings(file);
    BOOST_TEST(settings.width == 1234);
    BOOST_TEST(settings.right.size == 300.0F);
    BOOST_TEST(!settings.right.isShown);
    BOOST_TEST(settings.left.isShown);
    BOOST_TEST(settings.getRecentDesigns().front() == design.string());
}
