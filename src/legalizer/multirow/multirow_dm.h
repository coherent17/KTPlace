#pragma once

#include "datamodel/kt_solution.h"
#include "datamodel/kt_workingCopy.h"
#include "legalizer/multirow/multirow_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::multirow {

using workingcopy::Cell;
using workingcopy::noRegion;
using workingcopy::Row;
using workingcopy::Subrow;
using NetPin = workingcopy::CellPin;
using Design = workingcopy::AllCellDesign;

[[nodiscard]] Solution runMultiRow(const ktDM &db, const MultiRowOptions &options,
                                   const ProgressHooks &hooks = {});

}  // namespace ktplace::multirow
