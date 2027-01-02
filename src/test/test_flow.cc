#define BOOST_TEST_MODULE ktplace_flow
#define BOOST_TEST_DYN_LINK
#include "kt_batch.h"
#include "kt_flowMgr.h"
#include "kt_option.h"
#include "kt_shell.h"

#include "datamodel/kt_dm.h"
#include "tcl/kt_tclValue.h"
#include "util/kt_commandHistory.h"
#include "util/kt_configMgr.h"
#include "util/kt_log.h"

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <oneapi/tbb/global_control.h>
#include <oneapi/tbb/info.h>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace ktplace;
namespace fs = std::filesystem;

struct IsolatedHome {
    fs::path home =
        fs::temp_directory_path() / ("ktplace_home_" + std::to_string(std::random_device()()));
    std::string variable = "HOME=" + home.string();

    IsolatedHome() {
        fs::create_directories(home);
        putenv(variable.data());
    }
    ~IsolatedHome() {
        std::error_code ec;
        fs::remove_all(home, ec);
    }
};
BOOST_TEST_GLOBAL_FIXTURE(IsolatedHome);

namespace {

class ScratchDir {
public:
    explicit ScratchDir(const std::string &tag) {
        static int counter = 0;
        path =
            fs::temp_directory_path() / ("ktplace_flow_" + tag + "_" + std::to_string(++counter));
        fs::create_directories(path);
    }
    ~ScratchDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    ScratchDir(const ScratchDir &) = delete;
    ScratchDir &operator=(const ScratchDir &) = delete;

    [[nodiscard]] std::string getStr() const {
        return path.string();
    }
    [[nodiscard]] fs::path getFile(const std::string &name) const {
        return path / name;
    }

    void write(const std::string &name, const std::string &content) const {
        std::filesystem::create_directories(getFile(name).parent_path());
        std::ofstream out(getFile(name));
        BOOST_REQUIRE(out.is_open());
        out << content;
    }

private:
    fs::path path;
};

std::filesystem::path getDesignDir(const ScratchDir &dir) {
    return dir.getFile("tiny");
}

kt_option getOptionsFor(const ScratchDir &dir, const std::string &inputPath) {
    kt_option opt;
    opt.inputPath = inputPath;
    opt.workDir = dir.getStr();
    return opt;
}

void writeBookshelfDesign(const ScratchDir &dir) {
    std::string nodes = "UCLA nodes 1.0\n\nNumNodes : 6\nNumTerminals : 2\n\n";
    for (int i = 0; i < 4; ++i) {
        nodes += "\tc" + std::to_string(i) + "\t1.0\t2.0\n";
    }
    nodes += "\tpadA\t1.0\t2.0\tterminal\n";
    nodes += "\tpadB\t1.0\t2.0\tterminal\n";
    dir.write("tiny/tiny.nodes", nodes);

    std::string nets = "UCLA nets 1.0\n\nNumNets : 2\nNumPins : 8\n\n";
    nets += "NetDegree : 4\tn0\n";
    nets += "\tpadA I\t: 0.0\t0.0\n";
    for (int i = 0; i < 3; ++i) {
        nets += "\tc" + std::to_string(i) + " O\t: 0.0\t0.0\n";
    }
    nets += "NetDegree : 4\tn1\n";
    nets += "\tc3 I\t: 0.0\t0.0\n";
    nets += "\tpadB O\t: 0.0\t0.0\n";
    nets += "\tc0 I\t: 0.0\t0.0\n";
    nets += "\tc1 O\t: 0.0\t0.0\n";
    dir.write("tiny/tiny.nets", nets);

    std::string pl = "UCLA pl 1.0\n\n";
    for (int i = 0; i < 4; ++i) {
        pl += "c" + std::to_string(i) + "\t" + std::to_string(i * 2) + "\t0 : N\n";
    }
    pl += "padA\t0\t0 : N /FIXED\n";
    pl += "padB\t8\t0 : N /FIXED\n";
    dir.write("tiny/tiny.pl", pl);

    dir.write("tiny/tiny.scl", R"(UCLA scl 1.0

NumRows : 1

CoreRow Horizontal
  Coordinate   :  0
  Height       :  2
  Sitewidth    :  1
  Sitespacing  :  1
  SubrowOrigin :  0 NumSites :  20
End
)");
}

void expectFatal(const std::function<void()> &run, const std::string &message) {
    ktlog.throwOnFatal(true);
    BOOST_CHECK_EXCEPTION(run(), FatalError, [&message](const FatalError &error) {
        return std::string_view(error.what()).contains(message);
    });
    ktlog.throwOnFatal(false);
}

std::size_t countNonEmptyLines(const fs::path &file) {
    std::ifstream in(file);
    std::size_t count = 0;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty()) {
            ++count;
        }
    }
    return count;
}

struct WithoutPlots {
    WithoutPlots() {
        ConfigMgr::getInstance().set(Component::Visualizer, "plot", OptionValue{0});
    }
    ~WithoutPlots() {
        ConfigMgr::getInstance().clear();
    }
    WithoutPlots(const WithoutPlots &) = delete;
    WithoutPlots &operator=(const WithoutPlots &) = delete;
};

}  // namespace

BOOST_FIXTURE_TEST_SUITE(ktplace_flow, WithoutPlots)

BOOST_AUTO_TEST_CASE(flow_places_a_bookshelf_design_and_writes_pl) {
    const ScratchDir dir("place");
    writeBookshelfDesign(dir);
    const kt_option opt = getOptionsFor(dir, getDesignDir(dir).string());

    FlowMgr flow;
    flow.run(opt);

    BOOST_REQUIRE(fs::exists(opt.getOutputPath()));
    BOOST_TEST(countNonEmptyLines(opt.getOutputPath()) == 6);

    std::vector<std::string> lines;
    double c0x = 0.0;
    double c0y = 0.0;
    std::ifstream placed(opt.getOutputPath());
    for (std::string line; std::getline(placed, line);) {
        lines.push_back(line);
        std::istringstream fields(line);
        std::string name;
        double x = 0.0;
        double y = 0.0;
        fields >> name >> x >> y;
        if (name == "c0") {
            c0x = x;
            c0y = y;
        }
    }

    int fixedPads = 0;
    int fixedCells = 0;
    for (const std::string &line : lines) {
        const bool isFixed = line.find("/FIXED") != std::string::npos;
        if (line.starts_with("padA\t") || line.starts_with("padB\t")) {
            fixedPads += isFixed;
        } else if (isFixed) {
            ++fixedCells;
        }
    }
    BOOST_TEST(fixedPads == 2);
    BOOST_TEST(fixedCells == 0);

    const bool movedFromSeed = c0x != 0.0 || c0y != 0.0;
    BOOST_TEST(movedFromSeed);
    BOOST_TEST(c0x >= 1.0);
}

BOOST_AUTO_TEST_CASE(the_timer_file_has_every_stage_and_every_step) {
    const ScratchDir dir("timer");
    writeBookshelfDesign(dir);
    const kt_option options = getOptionsFor(dir, getDesignDir(dir).string());
    FlowMgr flow;
    flow.run(options);

    std::ostringstream times;
    times << std::ifstream(options.getTimerFile()).rdbuf();
    for (const char *part :
         {R"("design":"tiny")", R"({"stage":"load","algorithm":"load","hpwl":)",
          R"({"stage":"detailed placement","algorithm":"fastdp","hpwl":)",
          R"({"step":"global placement","depth":0,"start":)", R"({"step":"eplace","depth":1,)"}) {
        BOOST_TEST(times.view().contains(part), part);
    }
}

BOOST_AUTO_TEST_CASE(the_number_of_threads_on_the_command_line_goes_before_the_option) {
    const ScratchDir dir("threads");
    writeBookshelfDesign(dir);
    kt_option options = getOptionsFor(dir, getDesignDir(dir).string());
    const auto getThreadsOfRun = [&options] {
        std::size_t threads = 0;
        FlowMgr flow;
        flow.setCommitHook([&threads](std::string_view, const ktDM &) {
            threads =
                tbb::global_control::active_value(tbb::global_control::max_allowed_parallelism);
        });
        flow.run(options);
        return threads;
    };
    const auto usable = static_cast<std::size_t>(tbb::info::default_concurrency());
    BOOST_TEST(getThreadsOfRun() == usable);
    ConfigMgr::getInstance().set(Component::Flow, "threads", 1);
    BOOST_TEST(getThreadsOfRun() == 1U);
    options.threads = 2;
    BOOST_TEST(getThreadsOfRun() == std::min<std::size_t>(2, usable));
}

BOOST_AUTO_TEST_CASE(a_run_draws_every_stage_and_removes_its_snapshots) {
    const ScratchDir dir("plots");
    writeBookshelfDesign(dir);
    for (const char *option : {"plot", "svg_frames", "anim_zoom", "anim_blend", "final_zoom"}) {
        ConfigMgr::getInstance().set(Component::Visualizer, option, OptionValue{1});
    }
    const kt_option options = getOptionsFor(dir, getDesignDir(dir).string());
    {
        FlowMgr flow;
        flow.run(options);
    }

    const fs::path plots = options.getPlotDir();
    for (const char *picture : {"placement.png", "placement.gif", "routing_demand.gif"}) {
        BOOST_TEST(fs::exists(plots / picture), picture);
    }
    std::set<std::string> stages;
    for (const auto &frame : fs::directory_iterator(plots / "frames")) {
        const std::string name = frame.path().stem().string();
        stages.insert(name.substr(name.find('_') + 1));
    }
    const std::set<std::string> expected{"eplace", "abacus", "fastdp", "final"};
    BOOST_TEST(stages == expected, boost::test_tools::per_element());
    BOOST_TEST(!fs::exists(plots / "snapshots.ktsnap"));
}

BOOST_AUTO_TEST_CASE(flow_handles_a_lefdef_design) {
    const ScratchDir dir("lefdef");
    dir.write("tech.lef", R"(VERSION 5.8 ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
SITE core
  CLASS CORE ;
  SIZE 0.100 BY 0.900 ;
END core
END LIBRARY
)");
    dir.write("cells.lef", R"(VERSION 5.8 ;
MACRO NSTD
  CLASS CORE ;
  SIZE 0.200 BY 0.900 ;
  PIN A
    DIRECTION INPUT ;
    PORT
      RECT 0.000 0.000 0.050 0.100 ;
    END
  END A
END NSTD
MACRO MACRO1
  CLASS BLOCK ;
  SIZE 10.000 BY 20.000 ;
  PIN A
    DIRECTION INPUT ;
    PORT
      RECT 0.000 0.000 0.100 0.100 ;
    END
  END A
END MACRO1
END LIBRARY
)");
    dir.write("floorplan.def", R"(VERSION 5.8 ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 100000 100000 ) ;
ROW row0 core 0 0 N DO 100 BY 100 STEP 100 900 ;
COMPONENTS 3 ;
	- u1 NSTD + PLACED ( 10000 20000 ) N ;
	- u2 NSTD + PLACED ( 12000 20000 ) N ;
	- m1 MACRO1 + FIXED ( 50000 50000 ) N ;
END COMPONENTS
PINS 1 ;
	- p1 + NET n0 + PLACED ( 0 0 ) N ;
END PINS
NETS 2 ;
	- n0 ( u1 A ) ( u2 A ) ( PIN p1 ) ;
	- n1 ( u1 A ) ( m1 A ) ;
END NETS
END DESIGN
)");
    const kt_option opt = getOptionsFor(dir, dir.getStr());

    FlowMgr flow;
    flow.run(opt);

    BOOST_REQUIRE(fs::exists(opt.getOutputPath()));
    BOOST_TEST(countNonEmptyLines(opt.getOutputPath()) == 4);
}

BOOST_AUTO_TEST_CASE(flow_exits_on_an_unknown_algorithm) {
    const ScratchDir dir("badalgo");
    writeBookshelfDesign(dir);
    expectFatal(
        [&] {
            FlowMgr flow;
            ConfigMgr::getInstance().set(Component::GlobalPlacer, "algorithm",
                                         std::string("no_such_algo"));
            const kt_option opt = getOptionsFor(dir, getDesignDir(dir).string());
            flow.run(opt);
        },
        "unknown placer");
}

BOOST_AUTO_TEST_CASE(an_unknown_legalizer_stops_the_run_before_global_placement) {
    const ScratchDir dir("badlegalizer");
    writeBookshelfDesign(dir);
    std::vector<std::string> stages;
    expectFatal(
        [&] {
            FlowMgr flow;
            flow.setCommitHook([&](std::string_view stage, const ktDM &) {
                stages.emplace_back(stage);
            });
            ConfigMgr::getInstance().set(Component::Legalizer, "algorithm",
                                         std::string("no_such_algo"));
            flow.run(getOptionsFor(dir, getDesignDir(dir).string()));
        },
        "unknown legalizer 'no_such_algo'");
    BOOST_TEST(stages == std::vector<std::string>{"load"}, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(flow_reads_the_placer_from_its_tcl_script) {
    const ScratchDir dir("tclalgo");
    writeBookshelfDesign(dir);
    const fs::path script = fs::path(dir.getStr()) / "run.tcl";
    std::ofstream(script) << "add_option global_placer algorithm no_such_algo\n";
    expectFatal(
        [&] {
            FlowMgr flow;
            kt_option opt = getOptionsFor(dir, getDesignDir(dir).string());
            opt.tclFile = script.string();
            flow.run(opt);
        },
        "unknown placer 'no_such_algo'");
}

BOOST_AUTO_TEST_CASE(a_script_with_steps_is_the_flow) {
    const ScratchDir dir("stepscript");
    writeBookshelfDesign(dir);
    const fs::path script = fs::path(dir.getStr()) / "flow.tcl";
    std::ofstream(script) << "add_option visualizer plot 0\n"
                          << "read_design {" << getDesignDir(dir).string() << "}\n"
                          << "gplace_design\n"
                          << "set gp [report_hpwl]\n"
                          << "legalize_placement\n"
                          << "detail_place\n"
                          << "detail_place abcdplace\n"
                          << "write_placement {" << dir.getStr() << "/mine.pl}\n";
    kt_option opt = getOptionsFor(dir, "");
    opt.tclFile = script.string();
    {
        FlowMgr flow;
        flow.run(opt);
    }
    BOOST_TEST(fs::exists(fs::path(dir.getStr()) / "mine.pl"));
    BOOST_TEST(!fs::exists(opt.getOutputPath()));
    BOOST_TEST(countNonEmptyLines(fs::path(dir.getStr()) / "mine.pl") == 6);
}

BOOST_AUTO_TEST_CASE(clusters_are_placed_before_the_cells) {
    const ScratchDir dir("clusters");
    writeBookshelfDesign(dir);
    std::vector<std::string> stages;
    FlowMgr flow;
    flow.setCommitHook([&](std::string_view stage, const ktDM &) {
        stages.emplace_back(stage);
    });
    ConfigMgr::getInstance().set(Component::Cluster, "algorithm", std::string("leiden"));
    ConfigMgr::getInstance().set(Component::Cluster, "cells_per_cluster", 2.0);
    const kt_option opt = getOptionsFor(dir, getDesignDir(dir).string());
    flow.run(opt);
    const std::vector<std::string> expected{"load", "placement of clusters", "global placement",
                                            "legalization", "detailed placement"};
    BOOST_TEST(stages == expected, boost::test_tools::per_element());
    BOOST_TEST(countNonEmptyLines(opt.getOutputPath()) == 6);
}

BOOST_AUTO_TEST_CASE(clusters_need_a_placer_that_can_go_on_from_them) {
    const ScratchDir dir("noclusters");
    writeBookshelfDesign(dir);
    for (const std::string placer : {"kraftwerk2", "ntuplace1"}) {
        expectFatal(
            [&] {
                FlowMgr flow;
                ConfigMgr::getInstance().set(Component::Cluster, "algorithm",
                                             std::string("louvain"));
                ConfigMgr::getInstance().set(Component::GlobalPlacer, "algorithm", placer);
                flow.run(getOptionsFor(dir, getDesignDir(dir).string()));
            },
            "use eplace or simpl");
    }
}

BOOST_AUTO_TEST_CASE(a_step_before_read_design_is_a_tcl_error) {
    const ScratchDir dir("nodesign");
    FlowMgr flow;
    flow.begin(getOptionsFor(dir, ""));
    BOOST_CHECK_THROW((void)flow.evaluate("gplace_design"), tcl::Error);
    BOOST_CHECK_THROW((void)flow.evaluate("write_placement"), tcl::Error);
    BOOST_CHECK_THROW((void)flow.evaluate("read_design"), tcl::Error);
    BOOST_TEST(!flow.hasDesign());
}

BOOST_AUTO_TEST_CASE(report_hpwl_returns_the_hpwl_to_the_script) {
    const ScratchDir dir("hpwl");
    writeBookshelfDesign(dir);
    FlowMgr flow;
    flow.begin(getOptionsFor(dir, ""));
    (void)flow.evaluate("read_design {" + getDesignDir(dir).string() + "}");
    BOOST_TEST(flow.hasDesign());
    BOOST_TEST(flow.evaluate("read_design") == getDesignDir(dir).string());
    BOOST_TEST(std::stod(flow.evaluate("report_hpwl")) > 0.0);
}

BOOST_AUTO_TEST_CASE(cells_and_nets_are_listed_by_name_and_by_connection) {
    const ScratchDir dir("queries");
    writeBookshelfDesign(dir);
    FlowMgr flow;
    flow.begin(getOptionsFor(dir, ""));
    (void)flow.evaluate("read_design {" + getDesignDir(dir).string() + "}");
    BOOST_TEST(flow.evaluate("get_cells c? padA") == "c0 c1 c2 c3 padA");
    BOOST_TEST(flow.evaluate("get_nets n*") == "n0 n1");
    BOOST_TEST(flow.evaluate("get_cells -of_objects [get_nets n1]") == "c0 c1 c3 padB");
    BOOST_TEST(flow.evaluate("get_nets -of_objects {c3 padB}") == "n1");
    BOOST_TEST(flow.evaluate("llength [get_cells nothing*]") == "0");
}

BOOST_AUTO_TEST_CASE(a_script_keeps_cells_in_a_fence) {
    const ScratchDir dir("fence");
    writeBookshelfDesign(dir);
    const fs::path script = dir.getFile("fence.tcl");
    std::ofstream(script) << "create_fence right {10 0 14 2}\n"
                             "add_cells_to_fence right c2 [get_cells *3]\n";
    kt_option options = getOptionsFor(dir, getDesignDir(dir).string());
    options.tclFile = script.string();
    std::vector<std::string> stages;
    FlowMgr flow;
    flow.setCommitHook([&stages](std::string_view stage, const ktDM &) {
        stages.emplace_back(stage);
    });
    flow.run(options);
    BOOST_TEST(stages.at(1) == "fences");
    BOOST_TEST(flow.isPlacementLegal());
    for (const char *name : {"c2", "c3"}) {
        const double x = flow.getDesign().getCellPosition(name).x;
        BOOST_TEST((x >= 10.0 && x <= 13.0), name);
    }
}

BOOST_AUTO_TEST_CASE(a_fence_command_that_cannot_work_is_an_error) {
    const ScratchDir dir("badfence");
    writeBookshelfDesign(dir);
    FlowMgr flow;
    flow.begin(getOptionsFor(dir, ""));
    (void)flow.evaluate("read_design {" + getDesignDir(dir).string() + "}");
    (void)flow.evaluate("create_fence taken {0 0 4 2} {6 0 100 2}");
    BOOST_TEST(flow.getDesign().getConstraints().getRegion(0)->bounds.upperRight.x == 20.0);
    for (const char *command :
         {"create_fence taken {0 0 4 2}", "create_fence odd {0 0 4}",
          "create_fence outside {50 50 60 60}", "add_cells_to_fence missing c0",
          "add_cells_to_fence taken nothing*"}) {
        BOOST_CHECK_THROW((void)flow.evaluate(command), tcl::Error);
    }
}

BOOST_AUTO_TEST_CASE(help_lists_every_command_and_explains_one) {
    const ScratchDir dir("help");
    FlowMgr flow;
    flow.begin(getOptionsFor(dir, ""));
    const std::string all = flow.evaluate("help");
    for (const char *command : {"read_design", "gplace_design", "legalize_placement",
                                "detail_place", "place_design", "write_placement", "report_hpwl"}) {
        BOOST_TEST(all.find(command) != std::string::npos, command);
    }
    BOOST_TEST(flow.evaluate("help write_placement").find("write_placement") != std::string::npos);
    BOOST_CHECK_THROW((void)flow.evaluate("help no_such_command"), tcl::Error);
    BOOST_TEST(all.find("foreach") > all.find("Tcl builtins:"));
    BOOST_TEST(flow.evaluate("place_design -h") == flow.evaluate("help place_design"));
    BOOST_TEST(flow.evaluate("gplace_design -h")
                   .starts_with("gplace_design [eplace|simpl|ntuplace1|kraftwerk2]"));
    BOOST_CHECK_THROW((void)flow.evaluate("read_design a b c"), tcl::Error);
}

BOOST_AUTO_TEST_CASE(the_shell_remembers_its_commands) {
    const ScratchDir dir("shellhistory");
    std::istringstream input("help\nreport_design\nexit\n");
    BOOST_TEST(runShell(getOptionsFor(dir, ""), input) == 0);
    const CommandHistory history;
    BOOST_TEST(std::ranges::count(history.getEntries(), "help") == 1);
}

BOOST_AUTO_TEST_CASE(running_a_freshly_loaded_design_does_not_read_it_again) {
    const ScratchDir dir("freshrun");
    writeBookshelfDesign(dir);
    const kt_option opt = getOptionsFor(dir, getDesignDir(dir).string());
    const auto reads = [&opt] {
        std::ifstream log(opt.getLogFile());
        std::size_t count = 0;
        for (std::string line; std::getline(log, line);) {
            count += line.find("Reading bookshelf input") != std::string::npos ? 1 : 0;
        }
        return count;
    };
    FlowMgr flow;
    flow.begin(opt);
    flow.readDesign(opt.inputPath);
    BOOST_TEST(flow.isFreshlyLoaded(opt.inputPath));
    flow.run(opt);
    BOOST_TEST(reads() == 1U);
    BOOST_TEST(!flow.isFreshlyLoaded(opt.inputPath));
    BOOST_TEST(fs::exists(opt.getOutputPath()));
    flow.run(opt);
    BOOST_TEST(reads() == 2U);
}

BOOST_AUTO_TEST_CASE(a_batch_run_places_the_design_and_succeeds) {
    const ScratchDir dir("batch");
    writeBookshelfDesign(dir);
    const kt_option opt = getOptionsFor(dir, getDesignDir(dir).string());
    BOOST_TEST(runBatch(opt) == 0);
    BOOST_TEST(fs::exists(opt.getOutputPath()));
}

BOOST_AUTO_TEST_CASE(the_shell_exits_with_the_status_it_is_given) {
    const ScratchDir dir("shellexit");
    std::istringstream input("help\nexit 3\nhelp\n");
    BOOST_TEST(runShell(getOptionsFor(dir, ""), input) == 3);
}

BOOST_AUTO_TEST_CASE(the_shell_fails_when_its_startup_script_fails) {
    const ScratchDir dir("shellbadscript");
    const fs::path script = dir.getFile("broken.tcl");
    std::ofstream(script) << "no_such_command\n";
    kt_option opt = getOptionsFor(dir, "");
    opt.tclFile = script.string();
    std::istringstream input("");
    BOOST_TEST(runShell(opt, input) == 1);
}

BOOST_AUTO_TEST_CASE(the_shell_runs_commands_and_survives_a_bad_one) {
    const ScratchDir dir("shell");
    writeBookshelfDesign(dir);
    std::istringstream input(
        "add_option visualizer plot 0\n"
        "place_design\n"
        "no_such_command\n"
        "foreach step {1 2} {\n"
        "  set last $step\n"
        "}\n"
        "write_placement\n"
        "exit\n");
    const kt_option opt = getOptionsFor(dir, getDesignDir(dir).string());
    BOOST_TEST(runShell(opt, input) == 0);
    BOOST_TEST(fs::exists(opt.getOutputPath()));
}

BOOST_AUTO_TEST_CASE(flow_exits_on_a_broken_tcl_script) {
    const ScratchDir dir("badtcl");
    writeBookshelfDesign(dir);
    const fs::path script = fs::path(dir.getStr()) / "run.tcl";
    std::ofstream(script) << "add_option nonesuch grid 64\n";
    expectFatal(
        [&] {
            FlowMgr flow;
            kt_option opt = getOptionsFor(dir, getDesignDir(dir).string());
            opt.tclFile = script.string();
            flow.run(opt);
        },
        "is not a known component");
}

BOOST_AUTO_TEST_CASE(flow_exits_when_the_input_directory_is_missing) {
    const ScratchDir dir("badinput");
    expectFatal(
        [&] {
            FlowMgr flow;
            flow.run(getOptionsFor(dir, dir.getStr() + "/no_such_dir"));
        },
        "cannot read input directory");
}

BOOST_AUTO_TEST_CASE(flow_exits_when_the_design_files_are_missing) {
    const ScratchDir dir("nofiles");
    expectFatal(
        [&] {
            FlowMgr flow;
            flow.run(getOptionsFor(dir, dir.getStr()));
        },
        "no input format recognises");
}

BOOST_AUTO_TEST_CASE(the_hooks_see_every_commit_and_the_stage_frames_without_plots) {
    const ScratchDir dir("observed");
    writeBookshelfDesign(dir);
    const kt_option options = getOptionsFor(dir, getDesignDir(dir).string());

    std::vector<std::string> stages;
    std::size_t cells = 0;
    std::vector<std::string> stagesOfFrames;
    std::size_t frameSize = 0;
    FlowMgr flow;
    flow.setCommitHook([&](std::string_view stage, const ktDM &db) {
        stages.emplace_back(stage);
        cells = db.getNumCells();
    });
    flow.setFrameHook([&](std::string_view stage, const std::vector<float> &x,
                          const std::vector<float> &y, double) {
        stagesOfFrames.emplace_back(stage);
        frameSize = std::min(x.size(), y.size());
    });
    flow.run(options);

    const std::vector<std::string> expected{"load", "global placement", "legalization",
                                            "detailed placement"};
    BOOST_TEST(stages == expected, boost::test_tools::per_element());
    BOOST_TEST(cells == 6U);
    BOOST_TEST(stagesOfFrames.front() == "global placement");
    BOOST_TEST(stagesOfFrames.back() == "detailed placement");
    BOOST_TEST(frameSize == 6U);
    BOOST_TEST(fs::exists(options.getOutputPath()));
    BOOST_TEST(!fs::exists(dir.getFile("plots")));
}

BOOST_AUTO_TEST_CASE(small_cells_are_placed_again_around_the_legal_macros) {
    const ScratchDir dir("macros");
    writeBookshelfDesign(dir);
    dir.write("tiny/tiny.nodes", R"(UCLA nodes 1.0

NumNodes : 6
NumTerminals : 2

c0 4.0 8.0
c1 1.0 2.0
c2 1.0 2.0
c3 1.0 2.0
padA 1.0 2.0 terminal
padB 1.0 2.0 terminal
)");
    std::string rows = "UCLA scl 1.0\n\nNumRows : 6\n\n";
    for (int r = 0; r < 6; ++r) {
        rows += "CoreRow Horizontal\n  Coordinate : " + std::to_string(2 * r) +
                "\n  Height : 2\n  Sitewidth : 1\n  Sitespacing : 1\n"
                "  SubrowOrigin : 0 NumSites : 20\nEnd\n";
    }
    dir.write("tiny/tiny.scl", rows);

    std::vector<std::string> stages;
    std::vector<Point> macroPositions;
    bool isMovable = true;
    FlowMgr flow;
    flow.setCommitHook([&](std::string_view stage, const ktDM &db) {
        const std::size_t macro = db.getCellId("c0");
        stages.emplace_back(stage);
        macroPositions.push_back(db.getCellPosition(macro));
        isMovable = isMovable && db.getGraph().getCell(macro).isMovable();
    });
    flow.run(getOptionsFor(dir, getDesignDir(dir).string()));

    const std::vector<std::string> expected{
        "load",         "global placement",  "macro legalization", "placement around macros",
        "legalization", "detailed placement"};
    BOOST_TEST(stages == expected, boost::test_tools::per_element());
    BOOST_TEST(isMovable);
    BOOST_TEST((macroPositions.at(3) == macroPositions.at(2)));
    BOOST_TEST((macroPositions.at(4) == macroPositions.at(2)));
    BOOST_TEST(flow.isPlacementLegal());
}

BOOST_AUTO_TEST_CASE(a_frame_hook_that_throws_stops_the_run_before_it_writes) {
    const ScratchDir dir("stopped");
    writeBookshelfDesign(dir);
    const kt_option options = getOptionsFor(dir, getDesignDir(dir).string());

    struct Stop {};
    FlowMgr flow;
    flow.setFrameHook(
        [](std::string_view, const std::vector<float> &, const std::vector<float> &, double) {
            throw Stop{};
        });
    BOOST_CHECK_THROW(flow.run(options), Stop);
    BOOST_TEST(!fs::exists(options.getOutputPath()));
}

BOOST_AUTO_TEST_SUITE_END()
