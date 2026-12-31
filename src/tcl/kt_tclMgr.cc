#include "tcl/kt_tclMgr.h"

#include "datamodel/kt_configMgr.h"
#include "detailPlacer/fastdp/fastdp_options.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"
#include "globalPlacer/ntuplace1/ntuplace1_options.h"
#include "globalPlacer/simpl/simpl_options.h"
#include "legalizer/abacus/abacus_options.h"
#include "legalizer/multirow/multirow_options.h"
#include "legalizer/ripplelg/ripplelg_options.h"
#include "legalizer/tetris/tetris_options.h"
#include "visualization/visualizer_options.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace::tcl {

namespace {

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

Value addOption(Interpreter &, Arguments args) {
    const std::string component = args[0].asString();
    const std::string key = args[1].asString();
    if (component.empty() || key.empty()) {
        throw Error("add_option: the component and the key must not be empty");
    }
    const std::optional<Component> id = getComponentFromName(component);
    if (!id) {
        throw Error(std::format("add_option: '{}' is not a known component (try one of: {})",
                                component, getList(componentNames)));
    }
    const std::vector<std::string_view> names = getOptionNamesOf(*id);
    if (!std::ranges::contains(names, key)) {
        throw Error(std::format("add_option: '{}' is not an option of {} (try one of: {})", key,
                                component, getList(names)));
    }
    ConfigMgr::getInstance().set(*id, key, toOptionValue(args[2]));
    return {};
}

}  // namespace

TclMgr &TclMgr::getInstance() {
    static TclMgr manager;
    return manager;
}

TclMgr::TclMgr() {
    interpreter.registerCommand({.name = "add_option",
                                 .usage = "add_option <component> <key> <value>",
                                 .summary = "set an option, e.g. add_option simpl grid 64",
                                 .arity = {.min = 3, .max = 3}},
                                addOption);
}

void TclMgr::loadScript(const std::string &path) {
    interpreter.evalFile(path);
    ConfigMgr::getInstance().report();
}

}  // namespace ktplace::tcl
