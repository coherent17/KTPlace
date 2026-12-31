#pragma once

#include "datamodel/kt_solution.h"
#include "globalPlacer/ntuplace1/ntuplace1_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::ntuplace1 {

[[nodiscard]] Solution runNtuplace1(const ktDM &db, const Ntuplace1Options &options,
                                    const ProgressHooks &hooks = {});

}  // namespace ktplace::ntuplace1
