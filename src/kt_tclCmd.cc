#include "kt_tclCmd.h"

#include "kt_flowMgr.h"

#include "cluster/cluster_options.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "detailPlacer/abcdplace/abcdplace_options.h"
#include "detailPlacer/fastdp/fastdp_options.h"
#include "geometry/kt_geometry.h"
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
#include <cstddef>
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

void chooseAlgorithm(Component stage, Arguments args) {
    if (!args.empty()) {
        ConfigMgr::getInstance().set(stage, "algorithm", args.front().asString());
    }
}

std::vector<BBox> getBoxes(Arguments args) {
    std::vector<double> numbers;
    for (const Value &arg : args) {
        for (const Value &number : arg.asList()) {
            numbers.push_back(number.asDouble());
        }
    }
    if (numbers.size() % 4 != 0) {
        throw std::invalid_argument("a box is four numbers, {x1 y1 x2 y2}");
    }
    std::vector<BBox> boxes;
    for (std::size_t k = 0; k < numbers.size(); k += 4) {
        BBox &box = boxes.emplace_back(BBox::getEmpty());
        box.extend(numbers[k], numbers[k + 1]);
        box.extend(numbers[k + 2], numbers[k + 3]);
    }
    return boxes;
}

std::vector<std::uint32_t> getCellsOn(const Graph &graph, std::span<const std::uint32_t> nets) {
    std::vector<std::uint32_t> cells;
    for (const std::uint32_t net : nets) {
        for (const Pin &pin : graph.getNetPins(net)) {
            cells.push_back(pin.cellId);
        }
    }
    std::ranges::sort(cells);
    const auto repeated = std::ranges::unique(cells);
    cells.erase(repeated.begin(), repeated.end());
    return cells;
}

std::vector<std::uint32_t> getNetsOn(const Graph &graph, std::span<const std::uint32_t> cells) {
    std::vector<bool> isWanted(graph.getNumCells());
    for (const std::uint32_t cell : cells) {
        isWanted[cell] = true;
    }
    std::vector<std::uint32_t> nets;
    for (const Pin &pin : graph.getPins()) {
        if (isWanted[pin.cellId] && (nets.empty() || nets.back() != pin.netId)) {
            nets.push_back(pin.netId);
        }
    }
    return nets;
}

bool isAskingForObjects(Arguments args) {
    return !args.empty() && args.front().asString() == "-of_objects";
}

Value getCells(const Graph &graph, Arguments args) {
    const std::vector<std::uint32_t> cells =
        isAskingForObjects(args)
            ? getCellsOn(graph, graph.getNetsNamed(tcl::getWords(args.subspan(1))))
            : graph.getCellsNamed(tcl::getWords(args));
    std::vector<Value> names;
    for (const std::uint32_t cell : cells) {
        names.push_back(Value::string(graph.getCell(cell).name));
    }
    return Value::list(std::move(names));
}

Value getNets(const Graph &graph, Arguments args) {
    const std::vector<std::uint32_t> nets =
        isAskingForObjects(args)
            ? getNetsOn(graph, graph.getCellsNamed(tcl::getWords(args.subspan(1))))
            : graph.getNetsNamed(tcl::getWords(args));
    std::vector<Value> names;
    for (const std::uint32_t net : nets) {
        names.push_back(Value::string(graph.getNet(net).name));
    }
    return Value::list(std::move(names));
}

Value addCellsToFence(FlowMgr &flow, Arguments args) {
    const std::string fence = args.front().asString();
    const std::vector<std::uint32_t> cells =
        flow.getDesign().getGraph().getCellsNamed(tcl::getWords(args.subspan(1)));
    if (cells.empty()) {
        throw std::invalid_argument("no cell has such a name");
    }
    const std::size_t numAdded = flow.addCellsToFence(fence, cells);
    ktlog.echo("fence {}: {} cells added", fence, numAdded);
    return Value::integer(static_cast<std::int64_t>(numAdded));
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
                 {.name = "get_cells",
                  .usage = "get_cells <pattern> ... | get_cells -of_objects <nets>",
                  .summary = "list the cells whose names match (* and ?), or the cells on nets",
                  .arity = {.min = 1, .max = tcl::Arity::unlimited}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     return getCells(flow.getDesign().getGraph(), args);
                 });
    registerStep(interpreter,
                 {.name = "get_nets",
                  .usage = "get_nets <pattern> ... | get_nets -of_objects <cells>",
                  .summary = "list the nets whose names match (* and ?), or the nets of cells",
                  .arity = {.min = 1, .max = tcl::Arity::unlimited}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     return getNets(flow.getDesign().getGraph(), args);
                 });
    registerStep(interpreter,
                 {.name = "create_fence",
                  .usage = "create_fence <name> {x1 y1 x2 y2} ...",
                  .summary = "keep these boxes for the cells of add_cells_to_fence",
                  .arity = {.min = 2, .max = tcl::Arity::unlimited}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     flow.createFence(args.front().asString(), getBoxes(args.subspan(1)));
                     return Value();
                 });
    registerStep(interpreter,
                 {.name = "add_cells_to_fence",
                  .usage = "add_cells_to_fence <fence> <cell or pattern> ...",
                  .summary = "keep the cells inside a fence; returns how many",
                  .arity = {.min = 2, .max = tcl::Arity::unlimited}},
                 Needs::Design, addCellsToFence);
    registerStep(interpreter,
                 {.name = "gplace_design",
                  .usage = "gplace_design [eplace|simpl|ntuplace1|kraftwerk2]",
                  .summary = "global placement (default: the algorithm option of global_placer)",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     chooseAlgorithm(Component::GlobalPlacer, args);
                     flow.globalPlace();
                     return Value();
                 });
    registerStep(interpreter,
                 {.name = "legalize_placement",
                  .usage = "legalize_placement [abacus|tetris|ripplelg]",
                  .summary = "legalize (default: the algorithm option of legalizer)",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     chooseAlgorithm(Component::Legalizer, args);
                     flow.legalize();
                     return Value();
                 });
    registerStep(
        interpreter,
        {.name = "detail_place",
         .usage = "detail_place [fastdp|abcdplace]",
         .summary = "detailed placement (default: the algorithm option of detailed_placer)",
         .arity = {.min = 0, .max = 1}},
        Needs::Design, [](FlowMgr &flow, Arguments args) {
            chooseAlgorithm(Component::DetailedPlacer, args);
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
                     const double hpwl = flow.getDesign().getHpwl();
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
        case Component::Flow:
            return getOptionRows(loadOptions<FlowOptions>());
        case Component::Cluster:
            return getOptionRows(loadOptions<ClusterOptions>());
        case Component::GlobalPlacer:
            return getOptionRows(loadOptions<GlobalPlacerOptions>());
        case Component::Eplace:
            return getOptionRows(loadOptions<EplaceOptions>());
        case Component::Simpl:
            return getOptionRows(loadOptions<SimplOptions>());
        case Component::NtuPlace1:
            return getOptionRows(loadOptions<Ntuplace1Options>());
        case Component::Kraftwerk2:
            return getOptionRows(loadOptions<Kraftwerk2Options>());
        case Component::Legalizer:
            return getOptionRows(loadOptions<LegalizerOptions>());
        case Component::Abacus:
            return getOptionRows(loadOptions<AbacusOptions>());
        case Component::Tetris:
            return getOptionRows(loadOptions<TetrisOptions>());
        case Component::RippleLg:
            return getOptionRows(loadOptions<RipplelgOptions>());
        case Component::DetailedPlacer:
            return getOptionRows(loadOptions<DetailedPlacerOptions>());
        case Component::FastDp:
            return getOptionRows(loadOptions<FastdpOptions>());
        case Component::Abcdplace:
            return getOptionRows(loadOptions<AbcdplaceOptions>());
        case Component::Visualizer:
            return getOptionRows(loadOptions<VisualizerOptions>());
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
