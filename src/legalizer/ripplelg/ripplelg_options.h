#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct RipplelgOptions {
    static constexpr Component component = Component::RippleLg;

    std::size_t maxCellRows = 4;
    double windowWidth = 8.0;
    std::size_t windowRows = 2;
    std::size_t windowGrowth = 8;
    bool powerRailAlignment = true;
    bool matching = true;
    double toleratedDisplacement = 4.0;
    std::size_t matchingGroup = 128;
    bool fixedOrder = true;
    std::size_t frames = 24;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("max_rows", &RipplelgOptions::maxCellRows,
                   "taller cells are placed first, each at the nearest free place"),
            option("window_width", &RipplelgOptions::windowWidth,
                   "half width of the first search window, in row heights"),
            option("window_rows", &RipplelgOptions::windowRows,
                   "half height of the first search window, in rows"),
            option("window_growth", &RipplelgOptions::windowGrowth,
                   "most times the search window is doubled"),
            option("pg_alignment", &RipplelgOptions::powerRailAlignment,
                   "put cells of an even number of rows on even rows"),
            option("matching", &RipplelgOptions::matching,
                   "match cells of the same size to places to limit the largest displacement"),
            option("delta0", &RipplelgOptions::toleratedDisplacement,
                   "displacement in rows the matching tolerates"),
            option("matching_group", &RipplelgOptions::matchingGroup,
                   "most cells matched at a time"),
            option("fixed_order", &RipplelgOptions::fixedOrder,
                   "shift the cells at the end with their rows and order kept"),
            option("frames", &RipplelgOptions::frames,
                   "pictures while legalizing; 0 for the first and the last only"),
        };
    }
};

}  // namespace ktplace
