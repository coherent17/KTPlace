#pragma once

#include "geometry/kt_geometry.h"
#include "legalizer/ripplelg/ripplelg_options.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"
#include "util/kt_packedLists.h"

#include <cstddef>

namespace ktplace {
class ktDM;
}  // namespace ktplace

namespace ktplace::ripplelg {

using layout::Cell;
using layout::noRegion;
using layout::Row;
using layout::Subrow;

struct NetPin {
    std::size_t cellId = 0;
    Point offset;
};

using Nets = PackedLists<NetPin>;

struct Design : layout::CellLayout {
    Nets nets;
};

class ripplelgDM final : public StageModel<Design, RipplelgOptions> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] ripplelgDM buildRipplelgDM(const ktDM &db);

}  // namespace ktplace::ripplelg
