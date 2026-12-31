#pragma once

#include "datamodel/kt_solution.h"
#include "legalizer/abacus/abacus_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::abacus {

[[nodiscard]] Solution runAbacus(const ktDM &db, const AbacusOptions &options,
                                 const ProgressHooks &hooks = {});

}  // namespace ktplace::abacus
