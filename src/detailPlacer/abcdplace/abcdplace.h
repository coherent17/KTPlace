#pragma once

#include "datamodel/kt_solution.h"
#include "detailPlacer/abcdplace/abcdplace_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::abcdplace {

[[nodiscard]] Solution runAbcdplace(const ktDM &db, const AbcdplaceOptions &options,
                                    const ProgressHooks &hooks = {});

}  // namespace ktplace::abcdplace
