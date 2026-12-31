#pragma once

#include "datamodel/kt_solution.h"
#include "legalizer/multirow/multirow_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::multirow {

[[nodiscard]] Solution runMultiRow(const ktDM &db, const MultiRowOptions &options,
                                   const ProgressHooks &hooks = {});

}  // namespace ktplace::multirow
