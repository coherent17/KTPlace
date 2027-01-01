#include "kt_batch.h"
#include "kt_option.h"
#include "kt_shell.h"

#include "gui/kt_gui.h"
#include "util/kt_log.h"
#include "util/kt_platform.h"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <utility>

using namespace ktplace;

int main(int argc, char *argv[]) try {
    prepareConsole();
    kt_option options;
    if (!options.parse(argc, argv)) {
        return 0;
    }
    switch (options.mode) {
        case Mode::Batch:
            return runBatch(options);
        case Mode::Shell:
            return runShell(options, std::cin);
        case Mode::Gui:
            return runGui(options);
    }
    std::unreachable();
} catch (const FatalError &) {
    return EXIT_FAILURE;
} catch (const std::exception &e) {
    ktlog.throwOnFatal(false);
    ktlog.fatal("Error: {}", e.what());
}
