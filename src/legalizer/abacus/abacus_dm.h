#pragma once

#include "datamodel/kt_solution.h"
#include "datamodel/kt_workingCopy.h"
#include "legalizer/abacus/abacus_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::abacus {

using workingcopy::Cells;
using workingcopy::noRegion;
using workingcopy::noSlot;
using workingcopy::Row;
using workingcopy::Subrow;
using NetPin = workingcopy::MovableCellPin;
using Design = workingcopy::MovableCellDesign;

[[nodiscard]] Solution runAbacus(const ktDM &db, const AbacusOptions &options,
                                 const ProgressHooks &hooks = {});

}  // namespace ktplace::abacus
