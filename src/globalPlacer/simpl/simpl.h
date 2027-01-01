#pragma once

#include "datamodel/kt_solution.h"
#include "globalPlacer/simpl/simpl_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::simpl {

[[nodiscard]] Solution runSimpl(const ktDM &db, const SimplOptions &options,
                                const ProgressHooks &hooks = {});

[[nodiscard]] Solution resumeSimpl(const ktDM &db, const SimplOptions &options,
                                   const ProgressHooks &hooks = {});

[[nodiscard]] Solution getQuadraticPlacement(const ktDM &db);

}  // namespace ktplace::simpl
