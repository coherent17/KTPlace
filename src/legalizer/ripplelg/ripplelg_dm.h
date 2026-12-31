#pragma once

#include "datamodel/kt_placementAlgorithm.h"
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

class ripplelgDM final : public PlacementAlgorithmBase<Design, RipplelgOptions> {
public:
    using PlacementAlgorithmBase::PlacementAlgorithmBase;

    void run() override;
};

[[nodiscard]] ripplelgDM buildRipplelgDM(const ktDM &db);

}  // namespace ktplace::ripplelg
