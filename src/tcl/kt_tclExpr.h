#pragma once

#include "tcl/kt_tclValue.h"

#include <string_view>

namespace ktplace::tcl {

class Interpreter;

[[nodiscard]] Value evaluateExpression(Interpreter &interpreter, std::string_view text);

}  // namespace ktplace::tcl
