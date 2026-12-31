#pragma once

#include "datamodel/kt_solution.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::kraftwerk2 {

[[nodiscard]] Solution runKraftwerk2(const ktDM &db, const Kraftwerk2Options &options,
                                     const ProgressHooks &hooks = {});

}  // namespace ktplace::kraftwerk2
