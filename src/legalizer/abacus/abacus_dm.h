#pragma once

#include "legalizer/abacus/abacus_options.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::abacus {

using layout::Cells;
using layout::noRegion;
using layout::noSlot;
using layout::Row;
using layout::Subrow;
using NetPin = layout::SlotPin;
using Design = layout::SlotLayout;

class abacusDM final : public StageModel<Design, AbacusOptions> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] abacusDM buildAbacusDM(const ktDM &db);

}  // namespace ktplace::abacus
