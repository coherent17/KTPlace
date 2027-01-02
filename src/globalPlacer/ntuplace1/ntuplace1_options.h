#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct Ntuplace1Options {
    static constexpr Component component = Component::NtuPlace1;

    std::size_t leafCells = 10;
    std::size_t maxLevels = 32;
    std::size_t maxRetries = 16;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("leaf_cells", &Ntuplace1Options::leafCells,
                   "stop cutting a part of the chip with at most this many cells"),
            option("max_levels", &Ntuplace1Options::maxLevels, "most levels of cuts"),
            option("retries", &Ntuplace1Options::maxRetries,
                   "times a cut line is moved when the cells do not fit into the rows beside it"),
        };
    }
};

}  // namespace ktplace
