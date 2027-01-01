#pragma once

#include "util/kt_configMgr.h"

#include <vector>

namespace ktplace {

class FlowMgr;

namespace tcl {
class Interpreter;
}

[[nodiscard]] std::vector<OptionRow> getOptionRowsOf(Component component);
[[nodiscard]] tcl::Interpreter &getTclInterpreter();
void bindTclCommands(FlowMgr &flow);
void unbindTclCommands(const FlowMgr &flow);

}  // namespace ktplace
