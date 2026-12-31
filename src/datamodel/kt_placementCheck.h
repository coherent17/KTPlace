#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"

#include <cstddef>

namespace ktplace {

struct FenceDefects {
    std::size_t outsideOwn = 0;
    std::size_t insideForeign = 0;
};

[[nodiscard]] std::size_t getCellsOutside(const Graph &graph, const BBox &die);
[[nodiscard]] FenceDefects getFenceDefects(const Graph &graph, const constraintMgr &fences);
[[nodiscard]] std::size_t getOverlappingPairs(const Graph &graph, const BBox &die);

}  // namespace ktplace
