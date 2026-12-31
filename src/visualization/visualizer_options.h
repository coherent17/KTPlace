#pragma once

#include "util/kt_configMgr.h"

#include <cstddef>
#include <string>
#include <tuple>

namespace ktplace {

struct VisualizerOptions {
    static constexpr Component component = Component::Visualizer;

    bool plot = true;
    bool anim = true;
    std::size_t animMaxFrames = 1200;
    double animZoom = 2.0;
    double finalZoom = 8.0;
    int animBlend = 3;
    bool keepSnapshots = false;
    bool svgFrames = false;
    bool congestion = true;
    std::size_t congestionBins = 128;

    std::string directory;
    std::size_t gifByteCap = 96u << 20;
    int frameDelayCs = 12;
    std::size_t finalHold = 8;

    [[nodiscard]] bool isEnabled() const {
        return !directory.empty();
    }
    [[nodiscard]] std::string getSubdirectory(const std::string &name) const {
        return directory + "/" + name;
    }

    static constexpr auto getConfigurableOptions() {
        return std::tuple{
            option("plot", &VisualizerOptions::plot),
            option("anim", &VisualizerOptions::anim),
            option("anim_max_frames", &VisualizerOptions::animMaxFrames),
            option("anim_zoom", &VisualizerOptions::animZoom),
            option("final_zoom", &VisualizerOptions::finalZoom),
            option("anim_blend", &VisualizerOptions::animBlend),
            option("keep_snapshots", &VisualizerOptions::keepSnapshots),
            option("svg_frames", &VisualizerOptions::svgFrames),
            option("congestion", &VisualizerOptions::congestion),
            option("congestion_bins", &VisualizerOptions::congestionBins),
        };
    }
};

}  // namespace ktplace
