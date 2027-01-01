#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct AbcdplaceOptions {
    static constexpr Component component = Component::Abcdplace;

    std::size_t window = 4;
    std::size_t setSize = 128;
    std::size_t maxMatchings = 10;
    double minImprovement = 1e-3;
    std::size_t batchSize = 256;
    double searchRows = 3.0;
    std::size_t largestNet = 100;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("window", &AbcdplaceOptions::window,
                   "neighbouring cells whose best order is searched at once, at most 6"),
            option("set_size", &AbcdplaceOptions::setSize,
                   "most unconnected cells that exchange their places at once"),
            option("max_matchings", &AbcdplaceOptions::maxMatchings,
                   "most rounds of independent set matching"),
            option("min_improvement", &AbcdplaceOptions::minImprovement,
                   "stop the matching when a round gains less than this share of the wirelength"),
            option("batch_size", &AbcdplaceOptions::batchSize,
                   "cells whose best swap is searched at the same time"),
        };
    }
};

}  // namespace ktplace
