#pragma once

#include "datamodel/kt_solution.h"
#include "datamodel/kt_workingCopy.h"
#include "legalizer/ripplelg/ripplelg_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::ripplelg {

using workingcopy::Cell;
using workingcopy::noRegion;
using workingcopy::Row;
using workingcopy::Subrow;
using NetPin = workingcopy::CellPin;
using Design = workingcopy::AllCellDesign;

[[nodiscard]] Solution runRipplelg(const ktDM &db, const RipplelgOptions &options,
                                   const ProgressHooks &hooks = {});

}  // namespace ktplace::ripplelg
