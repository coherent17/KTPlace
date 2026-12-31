#pragma once

#include "detailPlacer/fastdp/fastdp_options.h"
#include "geometry/kt_geometry.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageModel.h"
#include "util/kt_packedLists.h"

#include <cstddef>
#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::fastdp {

using layout::Cells;
using layout::noRegion;
using layout::noSlot;
using layout::Row;
using layout::Subrow;

inline constexpr double eps = 1e-6;

using NetPin = layout::SlotPin;
struct Design : layout::SlotLayout {
    std::vector<BBox> blockages;
    std::size_t tallCells = 0;
};

class fastdpDM final : public StageModel<Design, FastdpOptions> {
public:
    using StageModel::StageModel;

    void run() override;
};

[[nodiscard]] fastdpDM buildFastdpDM(const ktDM &db);

}  // namespace ktplace::fastdp
