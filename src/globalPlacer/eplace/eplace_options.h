#pragma once

#include "util/kt_configMgr.h"

#include <array>
#include <cstddef>
#include <numbers>
#include <string>
#include <string_view>
#include <tuple>

namespace ktplace {

struct EplaceOptions {
    static constexpr Component component = Component::Eplace;
    static constexpr std::array<std::string_view, 2> starts{"center", "quadratic"};

    std::string start = "center";
    std::size_t binsPerAxis = 0;
    std::size_t maxIters = 3000;
    double targetDensity = 0.97;
    double targetOverflow = 0.07;
    double firstWeight = 0.01;
    double weightGrowth = 1.015;
    double lateGrowth = 1.03;
    double hpwlStep = 0.0;
    double coarseUntil = 0.2;
    double smallestCharge = std::numbers::sqrt2;
    double fillersPerCell = 0.5;
    double clusterOverflow = 0.5;
    std::size_t traceEvery = 10;
    std::size_t reportEvery = 50;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("start", &EplaceOptions::start,
                   "where the cells start: in the middle of the die, or where their nets are "
                   "shortest, as in the paper",
                   starts),
            option("grid", &EplaceOptions::binsPerAxis,
                   "density bins along each axis; 0 picks them from the number of cells"),
            option("iters", &EplaceOptions::maxIters, "most iterations"),
            option("density", &EplaceOptions::targetDensity,
                   "most a bin may be filled; the paper: 1"),
            option("overflow", &EplaceOptions::targetOverflow,
                   "stop when this share of the cell area is still in overfull bins; the paper: "
                   "0.1"),
            option("first_weight", &EplaceOptions::firstWeight,
                   "push of the density over pull of the nets at the start; the paper: 1"),
            option("growth", &EplaceOptions::weightGrowth,
                   "growth of the push per iteration; closer to 1 is slower and a little shorter; "
                   "the paper: 1.1"),
            option("late_growth", &EplaceOptions::lateGrowth,
                   "growth once the cells have found their order, at an overflow of 0.3; the "
                   "paper: the same as growth"),
            option("hpwl_step", &EplaceOptions::hpwlStep,
                   "let the push grow less the more wirelength an iteration adds, and shrink above "
                   "this much; 0 for never; the paper: 350000"),
            option("coarse_until", &EplaceOptions::coarseUntil,
                   "use bins of twice the width until the overflow is below this; 0 for never, as "
                   "in the paper"),
            option("smallest_charge", &EplaceOptions::smallestCharge,
                   "least width and height of a cell's charge, in bins; the paper: 1"),
            option("fillers_per_cell", &EplaceOptions::fillersPerCell,
                   "most filler cells per cell, larger ones where there is more space to fill; 0 "
                   "for no limit, as in the paper"),
            option("cluster_overflow", &EplaceOptions::clusterOverflow,
                   "overflow at which the placement of clusters ends and that of their cells "
                   "begins"),
            option("trace_every", &EplaceOptions::traceEvery,
                   "a picture every so many iterations; 0 for none"),
            option("report_every", &EplaceOptions::reportEvery,
                   "a row of the progress table every so many iterations; 0 for no table"),
        };
    }
};

}  // namespace ktplace
