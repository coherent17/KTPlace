#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct FastdpOptions {
    static constexpr Component component = Component::FastDp;

    std::size_t maxIterations = 20;
    double minImprovement = 2e-4;
    std::size_t reorderWindow = 3;
    double allowedLoss = 1.0;
    std::size_t lossPasses = 20;
    bool searchAround = true;
    bool exactGain = true;
    std::size_t stripeRows = 24;
    std::size_t traceEvery = 5;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("max_iterations", &FastdpOptions::maxIterations,
                   "most passes once no loss is allowed"),
            option("min_improvement", &FastdpOptions::minImprovement,
                   "stop when a pass gains less than this share of the wirelength"),
            option("window", &FastdpOptions::reorderWindow,
                   "neighbouring cells of which every order is tried, 2 to 5"),
            option("allowed_loss", &FastdpOptions::allowedLoss,
                   "row heights of wirelength a swap may lose in the first pass, less from pass "
                   "to pass; 0 takes only swaps that gain, as in the paper"),
            option("loss_passes", &FastdpOptions::lossPasses,
                   "passes until no loss is allowed; more are slower and a little better"),
            option("search_around", &FastdpOptions::searchAround,
                   "look for places beyond a cell's optimal region too; 0 only inside it, as in "
                   "the paper"),
            option("exact_gain", &FastdpOptions::exactGain,
                   "shift the neighbours before a swap is judged; 0 estimates it with the paper's "
                   "penalties for overlap"),
            option("stripe_rows", &FastdpOptions::stripeRows,
                   "rows of a stripe: a pass cuts the die into stripes along the rows, the next "
                   "across them, and improves all stripes at the same time"),
            option("trace_every", &FastdpOptions::traceEvery,
                   "passes between two animation frames"),
        };
    }
};

}  // namespace ktplace
