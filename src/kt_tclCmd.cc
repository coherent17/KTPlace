#include "kt_tclCmd.h"

#include "kt_flowMgr.h"

#include "detailPlacer/abcdplace/abcdplace_options.h"
#include "detailPlacer/fastdp/fastdp_options.h"
#include "globalPlacer/eplace/eplace_options.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"
#include "globalPlacer/ntuplace1/ntuplace1_options.h"
#include "globalPlacer/simpl/simpl_options.h"
#include "legalizer/abacus/abacus_options.h"
#include "legalizer/ripplelg/ripplelg_options.h"
#include "legalizer/tetris/tetris_options.h"
#include "tcl/kt_tcl.h"
#include "util/kt_configMgr.h"
#include "util/kt_log.h"
#include "util/kt_reportTable.h"
#include "visualization/visualizer_options.h"

#include <algorithm>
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

Component getComponent(const std::string &name) {
    const std::optional<Component> id = getComponentFromName(name);
    if (!id) {
        throw std::invalid_argument(std::format("'{}' is not a known component (try one of: {})",
                                                name, getList(componentNames)));
    }
    return *id;
}

Value addOption(tcl::Interpreter &, Arguments args) {
    const Component component = getComponent(args[0].asString());
    const std::string key = args[1].asString();
    std::vector<std::string_view> names;
    for (const OptionRow &row : getOptionRowsOf(component)) {
        names.push_back(row.name);
    }
    if (!std::ranges::contains(names, key)) {
        throw std::invalid_argument(std::format("'{}' is not an option of {} (try one of: {})", key,
                                                args[0].asString(), getList(names)));
    }
    ConfigMgr::getInstance().set(component, key, toOptionValue(args[2]));
    return {};
}

Value explainOptions(tcl::Interpreter &, Arguments args) {
    std::vector<std::string_view> names(componentNames.begin(), componentNames.end());
    const std::string wanted = args.empty() ? std::string() : args[0].asString();
    if (!args.empty()) {
        names = {toString(getComponent(wanted))};
    }
    for (const std::string_view name : names) {
        ReportTable table(std::format("{} options", name));
        table.setHeaders({"option", "value", "default", "meaning"});
        for (const OptionRow &row : getOptionRowsOf(*getComponentFromName(name))) {
            table.addRow({std::string(row.name), toText(row.value), toText(row.defaultValue),
                          std::string(row.meaning)});
        }
        table.emit();
    }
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
    interpreter.registerCommand({.name = "report_options",
                                 .usage = "report_options [component]",
                                 .summary = "list the options, their values and what they mean",
                                 .arity = {.min = 0, .max = 1}},
                                explainOptions);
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
                  .usage = "gplace_design [eplace|simpl|ntuplace1|kraftwerk2]",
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
                  .summary = "legalize (default: the flow legalizer option)",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     chooseAlgorithm("legalizer", args);
                     flow.legalize();
                     return Value();
                 });
    registerStep(interpreter,
                 {.name = "detail_place",
                  .usage = "detail_place [fastdp|abcdplace]",
                  .summary = "detailed placement (default: the flow detailed_placer option)",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     chooseAlgorithm("detailed_placer", args);
                     flow.detailPlace();
                     return Value();
                 });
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

std::vector<OptionRow> getOptionRowsOf(Component component) {
    switch (component) {
        case Component::Simpl:
            return getOptionRows(loadOptions<SimplOptions>());
        case Component::NtuPlace1:
            return getOptionRows(loadOptions<Ntuplace1Options>());
        case Component::Kraftwerk2:
            return getOptionRows(loadOptions<Kraftwerk2Options>());
        case Component::Eplace:
            return getOptionRows(loadOptions<EplaceOptions>());
        case Component::Abacus:
            return getOptionRows(loadOptions<AbacusOptions>());
        case Component::Tetris:
            return getOptionRows(loadOptions<TetrisOptions>());
        case Component::RippleLg:
            return getOptionRows(loadOptions<RipplelgOptions>());
        case Component::FastDp:
            return getOptionRows(loadOptions<FastdpOptions>());
        case Component::Abcdplace:
            return getOptionRows(loadOptions<AbcdplaceOptions>());
        case Component::Visualizer:
            return getOptionRows(loadOptions<VisualizerOptions>());
        case Component::Flow:
            return getOptionRows(loadOptions<FlowOptions>());
    }
    return {};
}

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
