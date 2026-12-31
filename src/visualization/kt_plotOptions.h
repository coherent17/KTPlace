#pragma once

#include <cstddef>
#include <string>

namespace ktplace {

struct PlotOptions {
    std::string dir;

    bool animate = true;
    std::size_t frameBudget = 1200;
    double frameZoom = 2.0;
    std::size_t gifByteCap = 96u << 20;
    int frameDelayCs = 12;
    int blendFrames = 3;
    double finalZoom = 8.0;
    std::size_t finalHold = 8;
    bool keepSnapshots = false;
    bool svgFrames = false;
    std::size_t congestionBins = 0;

    [[nodiscard]] static PlotOptions fromOptions(const std::string &plotDir);

    [[nodiscard]] bool isEnabled() const {
        return !dir.empty();
    }

    [[nodiscard]] std::string getSub(const char *stage) const {
        return isEnabled() ? dir + "/" + stage : std::string();
    }
};

}  // namespace ktplace
