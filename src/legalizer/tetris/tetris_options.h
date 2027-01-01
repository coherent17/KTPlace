#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct TetrisOptions {
    static constexpr Component component = Component::Tetris;

    double widthFactor = 0.5;
    double leftFactor = 1.0;
    double yWeight = 1.0;
    std::size_t frames = 24;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("width_factor", &TetrisOptions::widthFactor,
                   "cells are taken in order of x minus this times their width"),
            option("left_factor", &TetrisOptions::leftFactor,
                   "places are searched from x minus this times the widest cell"),
            option("y_weight", &TetrisOptions::yWeight,
                   "cost of moving up or down, against moving sideways"),
            option("frames", &TetrisOptions::frames,
                   "pictures while legalizing; 0 for the first and the last only"),
        };
    }
};

}  // namespace ktplace
