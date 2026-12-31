#pragma once

#include "globalPlacer/kraftwerk2/kraftwerk2_options.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"

#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::kraftwerk2 {

using layout::Cells;
using layout::noSlot;
using NetPin = layout::SlotPin;

struct Design : layout::SlotLayout {
    std::vector<double> netWeight;
};

class kraftwerk2DM final : public StageModel<Design, Kraftwerk2Options> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] kraftwerk2DM buildKraftwerk2DM(const ktDM &db);

}  // namespace ktplace::kraftwerk2
