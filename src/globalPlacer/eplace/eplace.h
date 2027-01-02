#pragma once

#include "datamodel/kt_solution.h"
#include "globalPlacer/eplace/eplace_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::eplace {

[[nodiscard]] Solution runEplace(const ktDM &db, const EplaceOptions &options,
                                 const ProgressHooks &hooks = {});

[[nodiscard]] Solution placeClusters(const ktDM &db, const EplaceOptions &options,
                                     const ProgressHooks &hooks = {});

[[nodiscard]] Solution resumeEplace(const ktDM &db, const EplaceOptions &options,
                                    const ProgressHooks &hooks = {});

}  // namespace ktplace::eplace
