#pragma once

#include "datamodel/kt_placementAlgorithm.h"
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

class multirowDM final : public PlacementAlgorithmBase<Design, MultiRowOptions> {
public:
    using PlacementAlgorithmBase::PlacementAlgorithmBase;

    void run() override;
};

[[nodiscard]] multirowDM buildMultiRowDM(const ktDM &db);

}  // namespace ktplace::multirow
