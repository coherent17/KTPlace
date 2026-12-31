#pragma once

#include "legalizer/ripplelg/ripplelg_options.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::ripplelg {

using layout::Cell;
using layout::noRegion;
using layout::Row;
using layout::Subrow;
using NetPin = layout::CellPin;
using Design = layout::CellLayout;

class ripplelgDM final : public StageModel<Design, RipplelgOptions> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] ripplelgDM buildRipplelgDM(const ktDM &db);

}  // namespace ktplace::ripplelg
