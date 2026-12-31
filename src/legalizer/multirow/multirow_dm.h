#pragma once

#include "legalizer/multirow/multirow_options.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::multirow {

using layout::Cell;
using layout::noRegion;
using layout::Row;
using layout::Subrow;
using NetPin = layout::CellPin;
using Design = layout::CellLayout;

class multirowDM final : public StageModel<Design, MultiRowOptions> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] multirowDM buildMultiRowDM(const ktDM &db);

}  // namespace ktplace::multirow
