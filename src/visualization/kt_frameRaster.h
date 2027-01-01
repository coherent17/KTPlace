#pragma once

#include "datamodel/kt_dm.h"
#include "datamodel/kt_solution.h"
#include "visualization/kt_frame.h"

#include <array>
#include <cstdint>
#include <span>

namespace ktplace {

[[nodiscard]] Image drawPlacement(const FrameScene &scene, const CellPositions &cells,
                                  const Snapshot &snapshot, double zoom, bool withRows = false);

[[nodiscard]] Image drawDemand(const FrameScene &scene, const RoutingDemand &demand,
                               const Snapshot &snapshot, double zoom);

[[nodiscard]] Image drawBounds(std::span<const BoundsPoint> curve);

[[nodiscard]] std::array<std::uint8_t, 4> getDemandColour(float scaled);

}  // namespace ktplace
