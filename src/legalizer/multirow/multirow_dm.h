#pragma once

#include "geometry/kt_geometry.h"
#include "legalizer/multirow/multirow_options.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"
#include "util/kt_packedLists.h"

#include <cstddef>

namespace ktplace {
class ktDM;
}  // namespace ktplace

namespace ktplace::multirow {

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

class multirowDM final : public StageModel<Design, MultiRowOptions> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] multirowDM buildMultiRowDM(const ktDM &db);

}  // namespace ktplace::multirow
