#pragma once

#include "datamodel/kt_optionDb.h"
#include "tcl/kt_tcl.h"

#include <string>

namespace ktplace::tcl {

class TclMgr {
public:
    static TclMgr &getInstance();

    TclMgr();

    void loadScript(const std::string &path);

    void registerCommand(tcl::CommandHelp help, tcl::Command command);

    tcl::Interpreter interpreter;

private:
    void installCommands();
};

}  // namespace ktplace::tcl
