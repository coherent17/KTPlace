#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct AbacusOptions {
    static constexpr Component component = Component::Abacus;

    std::size_t maxRowDistance = 0;
    std::size_t minSubrowSites = 1;
    std::size_t frames = 24;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("max_row_dist", &AbacusOptions::maxRowDistance,
                   "rows to search above and below a cell"),
            option("min_subrow_sites", &AbacusOptions::minSubrowSites,
                   "leave out row pieces with fewer sites than this"),
            option("frames", &AbacusOptions::frames,
                   "pictures while legalizing; 0 for the first and the last only"),
        };
    }
};

}  // namespace ktplace
