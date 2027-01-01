#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct Ntuplace1Options {
    static constexpr Component component = Component::NtuPlace1;

    std::size_t targetLeafCells = 100;
    std::size_t maxLevels = 32;
    std::size_t maxRatioRetries = 4;
    std::size_t drawnCutLevels = 6;
    bool verbose = false;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("leaf_cells", &Ntuplace1Options::targetLeafCells,
                   "stop cutting a region with at most this many cells"),
            option("max_levels", &Ntuplace1Options::maxLevels, "most levels of cuts"),
            option("retries", &Ntuplace1Options::maxRatioRetries,
                   "times a cut is tried again with another ratio"),
            option("verbose", &Ntuplace1Options::verbose, "report every cut"),
        };
    }
};

}  // namespace ktplace
