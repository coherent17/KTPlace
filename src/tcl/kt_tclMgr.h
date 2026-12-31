#pragma once

#include "tcl/kt_tcl.h"

#include <string>

namespace ktplace::tcl {

class TclMgr {
public:
    static TclMgr &getInstance();

    TclMgr();

    void loadScript(const std::string &path);

    Interpreter interpreter;
};

}  // namespace ktplace::tcl
