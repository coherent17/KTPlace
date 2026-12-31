#include "kt_tclCmd.h"

#include "kt_flowMgr.h"

#include "detailPlacer/fastdp/fastdp_options.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"
#include "globalPlacer/ntuplace1/ntuplace1_options.h"
#include "globalPlacer/simpl/simpl_options.h"
#include "legalizer/abacus/abacus_options.h"
#include "legalizer/multirow/multirow_options.h"
#include "legalizer/ripplelg/ripplelg_options.h"
#include "legalizer/tetris/tetris_options.h"
#include "tcl/kt_tcl.h"
#include "util/kt_configMgr.h"
#include "util/kt_log.h"
#include "visualization/visualizer_options.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

using tcl::Arguments;
using tcl::Value;
using Step = std::function<Value(FlowMgr &, Arguments)>;

std::string getList(std::span<const std::string_view> names) {
    std::string out;
    for (const std::string_view name : names) {
        out += out.empty() ? "" : ", ";
        out += name;
    }
    return out;
}

std::vector<std::string_view> getOptionNamesOf(Component component) {
    switch (component) {
        case Component::Simpl:
            return getOptionNames<SimplOptions>();
        case Component::NtuPlace1:
            return getOptionNames<Ntuplace1Options>();
        case Component::Kraftwerk2:
            return getOptionNames<Kraftwerk2Options>();
        case Component::Abacus:
            return getOptionNames<AbacusOptions>();
        case Component::MultiRow:
            return getOptionNames<MultiRowOptions>();
        case Component::Tetris:
            return getOptionNames<TetrisOptions>();
        case Component::RippleLg:
            return getOptionNames<RipplelgOptions>();
        case Component::FastDp:
            return getOptionNames<FastdpOptions>();
        case Component::Visualizer:
            return getOptionNames<VisualizerOptions>();
        case Component::Flow:
            return getOptionNames<FlowOptions>();
    }
    return {};
}

OptionValue toOptionValue(const Value &value) {
    switch (value.getKind()) {
        case Value::Kind::Int:
            if (std::in_range<int>(value.asInt())) {
                return static_cast<int>(value.asInt());
            }
            return value.asDouble();
        case Value::Kind::Bool:
            return value.asBool();
        case Value::Kind::Double:
            return value.asDouble();
        case Value::Kind::String:
        case Value::Kind::List:
            break;
    }
    return value.asString();
}

Value addOption(tcl::Interpreter &, Arguments args) {
    const std::string component = args[0].asString();
    const std::string key = args[1].asString();
    if (component.empty() || key.empty()) {
        throw tcl::Error("add_option: the component and the key must not be empty");
    }
    const std::optional<Component> id = getComponentFromName(component);
    if (!id) {
        throw tcl::Error(std::format("add_option: '{}' is not a known component (try one of: {})",
                                     component, getList(componentNames)));
    }
    const std::vector<std::string_view> names = getOptionNamesOf(*id);
    if (!std::ranges::contains(names, key)) {
        throw tcl::Error(std::format("add_option: '{}' is not an option of {} (try one of: {})",
                                     key, component, getList(names)));
    }
    ConfigMgr::getInstance().set(*id, key, toOptionValue(args[2]));
    return {};
}

enum class Needs { Session, Design };

FlowMgr *bound = nullptr;

Step getAction(auto method) {
    return [method](FlowMgr &flow, Arguments) {
        std::invoke(method, flow);
        return Value();
    };
}

void registerStep(tcl::Interpreter &interpreter, tcl::CommandSpec spec, Needs needs, Step step) {
    interpreter.registerCommand(
        std::move(spec), [needs, step = std::move(step)](tcl::Interpreter &, Arguments args) {
            if (bound == nullptr) {
                throw std::logic_error("no placement session is open");
            }
            if (needs == Needs::Design && !bound->hasDesign()) {
                throw std::logic_error("no design is loaded; call read_design first");
            }
            return step(*bound, args);
        });
}

std::string getFirstOr(Arguments args, std::string fallback) {
    return args.empty() ? std::move(fallback) : args.front().asString();
}

void chooseAlgorithm(const std::string &key, Arguments args) {
    if (!args.empty()) {
        ConfigMgr::getInstance().set(Component::Flow, key, OptionValue{args.front().asString()});
    }
}

void registerCommands(tcl::Interpreter &interpreter) {
    interpreter.registerCommand({.name = "add_option",
                                 .usage = "add_option <component> <key> <value>",
                                 .summary = "set an option, e.g. add_option simpl grid 64",
                                 .arity = {.min = 3, .max = 3}},
                                addOption);
    registerStep(
        interpreter,
        {.name = "read_design",
         .usage = "read_design [dir]",
         .summary = "load a Bookshelf or LEF/DEF design (default: the opened or given design)",
         .arity = {.min = 0, .max = 1}},
        Needs::Session, [](FlowMgr &flow, Arguments args) {
            const std::string dir = getFirstOr(args, flow.getDesignPath());
            if (dir.empty()) {
                throw std::logic_error("no design to read; give a directory or open a design");
            }
            flow.readDesign(dir);
            return Value::string(dir);
        });
    registerStep(interpreter,
                 {.name = "gplace_design",
                  .usage = "gplace_design [simpl|ntuplace1|kraftwerk2]",
                  .summary = "global placement (default: the flow algorithm option)",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     chooseAlgorithm("algorithm", args);
                     flow.globalPlace();
                     return Value();
                 });
    registerStep(interpreter,
                 {.name = "legalize_placement",
                  .usage = "legalize_placement [abacus|tetris|ripplelg]",
                  .summary = "legalize (default: the flow legalizer option); the multi-row "
                             "legalizer when cells span rows",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     chooseAlgorithm("legalizer", args);
                     flow.legalize();
                     return Value();
                 });
    registerStep(interpreter,
                 {.name = "detail_place",
                  .usage = "detail_place",
                  .summary = "detailed placement (FastDP)",
                  .arity = {}},
                 Needs::Design, getAction(&FlowMgr::detailPlace));
    registerStep(interpreter,
                 {.name = "place_design",
                  .usage = "place_design",
                  .summary = "gplace_design, legalize_placement and detail_place",
                  .arity = {}},
                 Needs::Design, getAction([](FlowMgr &flow) {
                     flow.globalPlace();
                     flow.legalize();
                     flow.detailPlace();
                 }));
    registerStep(interpreter,
                 {.name = "write_placement",
                  .usage = "write_placement [file]",
                  .summary = "write the placement (default <work-dir>/placed.pl); returns the path",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     return Value::string(flow.writePlacement(getFirstOr(args, "")));
                 });
    registerStep(interpreter,
                 {.name = "write_plots",
                  .usage = "write_plots",
                  .summary = "draw the GIFs and the final image now",
                  .arity = {}},
                 Needs::Design, getAction(&FlowMgr::writePlots));
    registerStep(interpreter,
                 {.name = "report_hpwl",
                  .usage = "report_hpwl",
                  .summary = "log the half-perimeter wirelength and return it",
                  .arity = {}},
                 Needs::Design, [](FlowMgr &flow, Arguments) {
                     const double hpwl = flow.getHpwl();
                     ktlog.echo("HPWL {:.6e}", hpwl);
                     return Value::real(hpwl);
                 });
    registerStep(interpreter,
                 {.name = "report_design",
                  .usage = "report_design",
                  .summary = "report the design's size and utilisation",
                  .arity = {}},
                 Needs::Design, getAction(&FlowMgr::reportDesign));
    registerStep(interpreter,
                 {.name = "check_placement",
                  .usage = "check_placement",
                  .summary = "check overlaps, die and fences; returns 1 if the placement is legal",
                  .arity = {}},
                 Needs::Design, [](FlowMgr &flow, Arguments) {
                     return Value::boolean(flow.isPlacementLegal());
                 });
}

}  // namespace

tcl::Interpreter &getTclInterpreter() {
    static tcl::Interpreter interpreter;
    static const bool registered = (registerCommands(interpreter), true);
    (void)registered;
    return interpreter;
}

void bindTclCommands(FlowMgr &flow) {
    bound = &flow;
}

void unbindTclCommands(const FlowMgr &flow) {
    if (bound == &flow) {
        bound = nullptr;
    }
}

}  // namespace ktplace
