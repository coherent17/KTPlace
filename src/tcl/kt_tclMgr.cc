#include "tcl/kt_tclMgr.h"

#include "datamodel/kt_optionDb.h"

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ktplace::tcl {

namespace {

std::string getComponentList() {
    std::string out;
    for (const std::string_view name : componentNames) {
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

Value addOption(Interpreter &, Arguments args) {
    const std::string component = args[0].asString();
    const std::string key = args[1].asString();
    if (component.empty() || key.empty()) {
        throw Error("add_option: the component and the key must not be empty");
    }
    const std::optional<Component> id = getComponentFromName(component);
    if (!id) {
        throw Error(std::format("add_option: '{}' is not a known component (try one of: {})",
                                component, getComponentList()));
    }
    OptionDb::getInstance().set(*id, key, toOptionValue(args[2]));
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
    OptionDb::getInstance().report();
}

}  // namespace ktplace::tcl
