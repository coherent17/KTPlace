#include "gui/kt_gui.h"
#include "util/kt_log.h"

namespace ktplace {

int runGui(const kt_option &) {
    ktlog.fatal("this ktplace was built without its window; rebuild it with 'make GUI=1'");
}

}  // namespace ktplace
