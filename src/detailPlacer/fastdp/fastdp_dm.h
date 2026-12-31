#pragma once

#include "datamodel/kt_placementAlgorithm.h"
#include "datamodel/kt_workingCopy.h"
#include "detailPlacer/fastdp/fastdp_options.h"
#include "geometry/kt_geometry.h"
#include "util/kt_packedLists.h"

#include <cstddef>
#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::fastdp {

using workingcopy::Cells;
using workingcopy::noRegion;
using workingcopy::noSlot;
using workingcopy::Row;
using workingcopy::Subrow;

inline constexpr double eps = 1e-6;

using NetPin = workingcopy::MovableCellPin;
struct Design : workingcopy::MovableCellDesign {
    std::vector<BBox> blockages;
    std::size_t tallCells = 0;
};

class fastdpDM final : public PlacementAlgorithmBase<Design, FastdpOptions> {
public:
    using PlacementAlgorithmBase::PlacementAlgorithmBase;

    void run() override;
};

[[nodiscard]] fastdpDM buildFastdpDM(const ktDM &db);

}  // namespace ktplace::fastdp
