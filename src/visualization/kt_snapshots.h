#pragma once

#include "geometry/kt_geometry.h"
#include "visualization/kt_visualizer.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace {

class SnapshotWriter {
public:
    explicit SnapshotWriter(const std::string &path);
    ~SnapshotWriter();

    SnapshotWriter(const SnapshotWriter &) = delete;
    SnapshotWriter &operator=(const SnapshotWriter &) = delete;

    void beginStage(const StageVisual &stage);
    void frame(const std::vector<float> &x, const std::vector<float> &y, const BBox &die,
               bool withFences, const VisualFrame &what);
    void boundsCurve(std::string_view name, std::string_view title,
                     std::span<const BoundsSample> curve);
    void holdBack(std::size_t frames);

    void close();

    [[nodiscard]] std::size_t getFrameCount() const noexcept {
        return frames;
    }
    [[nodiscard]] const std::string &getPath() const noexcept {
        return file;
    }

private:
    class Out;
    std::unique_ptr<Out> out;
    std::string file;
    std::size_t frames = 0;
};

std::size_t replaySnapshots(const std::string &path, Visualizer &viz, const Graph &graph,
                            const constraintMgr *fences);

}  // namespace ktplace
