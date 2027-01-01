#pragma once

#include "datamodel/kt_solution.h"
#include "visualization/kt_frame.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace ktplace {

class ktDM;

class PlotRecorder {
public:
    PlotRecorder();
    ~PlotRecorder();

    PlotRecorder(const PlotRecorder &) = delete;
    PlotRecorder &operator=(const PlotRecorder &) = delete;

    void prepare(const std::string &plotDir);
    [[nodiscard]] bool isRecordingFrames() const;

    void beginStage(std::string_view name, std::string_view heading, double hpwlBefore);
    void recordFrame(const CellPositions &cells, double hpwl, const FrameInfo &info);
    void recordBounds(std::span<const BoundsPoint> curve);

    void draw(const ktDM &db);
    void discard();

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};

}  // namespace ktplace
