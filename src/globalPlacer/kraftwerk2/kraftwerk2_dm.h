#pragma once

#include "datamodel/kt_placementAlgorithm.h"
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

class kraftwerk2DM final : public PlacementAlgorithmBase<Design, Kraftwerk2Options> {
public:
    using PlacementAlgorithmBase::PlacementAlgorithmBase;

    void run() override;
};

[[nodiscard]] kraftwerk2DM buildKraftwerk2DM(const ktDM &db);

}  // namespace ktplace::kraftwerk2
