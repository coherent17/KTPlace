#pragma once

namespace ktplace {

class FlowMgr;

namespace tcl {
class Interpreter;
}

[[nodiscard]] tcl::Interpreter &getTclInterpreter();
void bindTclCommands(FlowMgr &flow);
void unbindTclCommands(const FlowMgr &flow);

}  // namespace ktplace
