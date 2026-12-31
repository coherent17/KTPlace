#pragma once

#include "datamodel/kt_placementAlgorithm.h"
#include "geometry/kt_geometry.h"
#include "visualization/kt_plotOptions.h"
#include "visualization/kt_snapshots.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace {

class ktDM;

class PlotRecorder {
public:
    void prepare(const std::string &plotDir);
    void releaseHeldFrames();
    void beginStage(std::string_view name, std::string_view directory);
    void recordFrame(const std::vector<float> &xs, const std::vector<float> &ys, const BBox &die,
                     const FrameInfo &info);
    void recordBounds(std::span<const BoundsPoint> curve);
    void draw(const ktDM &db);
    void discard();
    [[nodiscard]] bool isRecording() const noexcept;

private:
    PlotOptions options;
    std::unique_ptr<SnapshotWriter> snapshots;
    bool isPrepared = false;
};

}  // namespace ktplace
