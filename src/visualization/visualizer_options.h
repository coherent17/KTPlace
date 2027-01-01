#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <tuple>

namespace ktplace {

struct VisualizerOptions {
    static constexpr Component component = Component::Visualizer;

    bool plot = true;
    bool anim = true;
    std::size_t animMaxFrames = 360;
    double animZoom = 2.0;
    std::size_t animBlend = 3;
    double finalZoom = 8.0;
    bool svgFrames = false;
    bool congestion = true;
    std::size_t congestionBins = 128;

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("plot", &VisualizerOptions::plot),
            option("anim", &VisualizerOptions::anim),
            option("anim_max_frames", &VisualizerOptions::animMaxFrames),
            option("anim_zoom", &VisualizerOptions::animZoom),
            option("anim_blend", &VisualizerOptions::animBlend),
            option("final_zoom", &VisualizerOptions::finalZoom),
            option("svg_frames", &VisualizerOptions::svgFrames),
            option("congestion", &VisualizerOptions::congestion),
            option("congestion_bins", &VisualizerOptions::congestionBins),
        };
    }
};

}  // namespace ktplace
