#pragma once

#include "datamodel/kt_solution.h"
#include "datamodel/kt_workingCopy.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"

#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::kraftwerk2 {

using workingcopy::Cells;
using workingcopy::noSlot;
using NetPin = workingcopy::MovableCellPin;

struct Design : workingcopy::MovableCellDesign {
    std::vector<double> netWeight;
};

[[nodiscard]] Solution runKraftwerk2(const ktDM &db, const Kraftwerk2Options &options,
                                     const ProgressHooks &hooks = {});

}  // namespace ktplace::kraftwerk2
