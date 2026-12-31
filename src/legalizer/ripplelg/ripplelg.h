#pragma once

#include "datamodel/kt_solution.h"
#include "legalizer/ripplelg/ripplelg_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::ripplelg {

[[nodiscard]] Solution runRipplelg(const ktDM &db, const RipplelgOptions &options,
                                   const ProgressHooks &hooks = {});

}  // namespace ktplace::ripplelg
