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
            option("plot", &VisualizerOptions::plot, "draw pictures at all"),
            option("anim", &VisualizerOptions::anim, "record the run as an animated GIF"),
            option("anim_max_frames", &VisualizerOptions::animMaxFrames,
                   "most pictures in a GIF; a longer run is thinned out evenly"),
            option("anim_zoom", &VisualizerOptions::animZoom, "size of the GIF, 1 is 768 by 768"),
            option("anim_blend", &VisualizerOptions::animBlend,
                   "GIF pictures per placement step, the extra ones drawn in between; 1 for none"),
            option("final_zoom", &VisualizerOptions::finalZoom,
                   "size of the final picture, 1 is 768 by 768"),
            option("svg_frames", &VisualizerOptions::svgFrames,
                   "write every picture as an SVG file too"),
            option("congestion", &VisualizerOptions::congestion,
                   "record the routing demand as a second GIF"),
            option("congestion_bins", &VisualizerOptions::congestionBins,
                   "bins across the die in the routing demand"),
        };
    }
};

}  // namespace ktplace
