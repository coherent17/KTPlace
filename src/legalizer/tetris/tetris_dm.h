#pragma once

#include "datamodel/kt_placementAlgorithm.h"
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

class tetrisDM final : public PlacementAlgorithmBase<Design, TetrisOptions> {
public:
    using PlacementAlgorithmBase::PlacementAlgorithmBase;

    void run() override;
};

[[nodiscard]] tetrisDM buildTetrisDM(const ktDM &db);

}  // namespace ktplace::tetris
