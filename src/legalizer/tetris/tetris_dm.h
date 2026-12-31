#pragma once

#include "datamodel/kt_solution.h"
#include "datamodel/kt_workingCopy.h"
#include "legalizer/tetris/tetris_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::tetris {

using workingcopy::Cells;
using workingcopy::noRegion;
using workingcopy::noSlot;
using workingcopy::Row;
using workingcopy::Subrow;
using NetPin = workingcopy::MovableCellPin;
using Design = workingcopy::MovableCellDesign;

[[nodiscard]] Solution runTetris(const ktDM &db, const TetrisOptions &options,
                                 const ProgressHooks &hooks = {});

}  // namespace ktplace::tetris
