#pragma once

#include "datamodel/kt_placementAlgorithm.h"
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

class abacusDM final : public PlacementAlgorithmBase<Design, AbacusOptions> {
public:
    using PlacementAlgorithmBase::PlacementAlgorithmBase;

    void run() override;
};

[[nodiscard]] abacusDM buildAbacusDM(const ktDM &db);

}  // namespace ktplace::abacus
