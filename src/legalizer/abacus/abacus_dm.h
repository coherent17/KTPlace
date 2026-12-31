#pragma once

#include "geometry/kt_geometry.h"
#include "legalizer/abacus/abacus_options.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"
#include "util/kt_packedLists.h"

#include <cstddef>

namespace ktplace {
class ktDM;
}  // namespace ktplace

namespace ktplace::abacus {

using layout::Cells;
using layout::noRegion;
using layout::noSlot;
using layout::Row;
using layout::Subrow;

struct NetPin {
    std::size_t slot = noSlot;
    Point offset;
    Point fixedPosition;
};

using Nets = PackedLists<NetPin>;

struct Design : layout::SlotLayout {
    Nets nets;
};

class abacusDM final : public StageModel<Design, AbacusOptions> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] abacusDM buildAbacusDM(const ktDM &db);

}  // namespace ktplace::abacus
