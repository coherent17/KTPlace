#pragma once

#include "legalizer/tetris/tetris_options.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::tetris {

using layout::Cells;
using layout::noRegion;
using layout::noSlot;
using layout::Row;
using layout::Subrow;
using NetPin = layout::SlotPin;
using Design = layout::SlotLayout;

class tetrisDM final : public StageModel<Design, TetrisOptions> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] tetrisDM buildTetrisDM(const ktDM &db);

}  // namespace ktplace::tetris
