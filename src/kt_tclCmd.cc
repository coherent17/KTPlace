#include "kt_tclCmd.h"

#include "kt_flowMgr.h"

#include "datamodel/kt_configMgr.h"
#include "tcl/kt_tcl.h"
#include "tcl/kt_tclMgr.h"
#include "util/kt_log.h"

#include <functional>
#include <stdexcept>
#include <string>
#include <utility>

namespace ktplace {

namespace {

using tcl::Arguments;
using tcl::Value;
using Step = std::function<Value(FlowMgr &, Arguments)>;

enum class Needs { Session, Design };

FlowMgr *bound = nullptr;

Step getAction(auto method) {
    return [method](FlowMgr &flow, Arguments) {
        std::invoke(method, flow);
        return Value();
    };
}

void registerStep(tcl::CommandSpec spec, Needs needs, Step step) {
    tcl::TclMgr::getInstance().interpreter.registerCommand(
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

void registerCommands() {
    registerStep(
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
    registerStep({.name = "gplace_design",
                  .usage = "gplace_design [simpl|ntuplace1|kraftwerk2]",
                  .summary = "global placement (default: the flow algorithm option)",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     chooseAlgorithm("algorithm", args);
                     flow.globalPlace();
                     return Value();
                 });
    registerStep({.name = "legalize_placement",
                  .usage = "legalize_placement [abacus|tetris|ripplelg]",
                  .summary = "legalize (default: the flow legalizer option); the multi-row "
                             "legalizer when cells span rows",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     chooseAlgorithm("legalizer", args);
                     flow.legalize();
                     return Value();
                 });
    registerStep({.name = "detail_place",
                  .usage = "detail_place",
                  .summary = "detailed placement (FastDP)",
                  .arity = {}},
                 Needs::Design, getAction(&FlowMgr::detailPlace));
    registerStep({.name = "place_design",
                  .usage = "place_design",
                  .summary = "gplace_design, legalize_placement and detail_place",
                  .arity = {}},
                 Needs::Design, getAction([](FlowMgr &flow) {
                     flow.globalPlace();
                     flow.legalize();
                     flow.detailPlace();
                 }));
    registerStep({.name = "write_placement",
                  .usage = "write_placement [file]",
                  .summary = "write the placement (default <work-dir>/placed.pl); returns the path",
                  .arity = {.min = 0, .max = 1}},
                 Needs::Design, [](FlowMgr &flow, Arguments args) {
                     return Value::string(flow.writePlacement(getFirstOr(args, "")));
                 });
    registerStep({.name = "write_plots",
                  .usage = "write_plots",
                  .summary = "draw the GIFs and the final image now",
                  .arity = {}},
                 Needs::Design, getAction(&FlowMgr::writePlots));
    registerStep({.name = "report_hpwl",
                  .usage = "report_hpwl",
                  .summary = "log the half-perimeter wirelength and return it",
                  .arity = {}},
                 Needs::Design, [](FlowMgr &flow, Arguments) {
                     const double hpwl = flow.getHpwl();
                     ktlog.echo("HPWL {:.6e}", hpwl);
                     return Value::real(hpwl);
                 });
    registerStep({.name = "report_design",
                  .usage = "report_design",
                  .summary = "report the design's size and utilisation",
                  .arity = {}},
                 Needs::Design, getAction(&FlowMgr::reportDesign));
    registerStep({.name = "check_placement",
                  .usage = "check_placement",
                  .summary = "check overlaps, die and fences; returns 1 if the placement is legal",
                  .arity = {}},
                 Needs::Design, [](FlowMgr &flow, Arguments) {
                     return Value::boolean(flow.isPlacementLegal());
                 });
}

}  // namespace

void bindTclCommands(FlowMgr &flow) {
    static const bool registered = (registerCommands(), true);
    (void)registered;
    bound = &flow;
}

void unbindTclCommands(const FlowMgr &flow) {
    if (bound == &flow) {
        bound = nullptr;
    }
}

}  // namespace ktplace
