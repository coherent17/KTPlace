#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "visualization/kt_frame.h"
#include "visualization/kt_frameRaster.h"
#include "visualization/visualizer_options.h"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <oneapi/tbb/task_group.h>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace {

struct StageVisual {
    std::string stage;
    std::string subdir;
};

class Visualizer {
public:
    static Visualizer &getInstance() noexcept;

    Visualizer(const Visualizer &) = delete;
    Visualizer &operator=(const Visualizer &) = delete;

    void configure(const VisualizerOptions &options);
    void reset();

    void beginStage(StageVisual next);
    void holdBack(std::size_t frames);
    void frame(const Graph &graph, const std::vector<float> &x, const std::vector<float> &y,
               const BBox &die, const ConstraintMgr *fences, const FrameInfo &what);
    void boundsCurve(std::string_view name, std::string_view title,
                     std::span<const BoundsPoint> curve);
    void finalImage(const Graph &graph, const ConstraintMgr *fences, double hpwl);
    [[nodiscard]] bool finish(const Graph &graph, const BBox &die, const ConstraintMgr *fences,
                              double hpwl);

    [[nodiscard]] const std::string &getDirectory() const noexcept {
        return opts.directory;
    }
    [[nodiscard]] std::size_t getFrameCount() const noexcept {
        return animation.kept;
    }

private:
    struct Coordinates {
        std::vector<float> x;
        std::vector<float> y;
    };
    using SharedCoordinates = std::shared_ptr<const Coordinates>;

    struct Animation {
        bool isOn = false;
        bool isCapReported = false;
        std::filesystem::path stills;
        std::filesystem::path demandStills;
        std::size_t budget = 0;
        std::size_t kept = 0;
        std::size_t offered = 0;
        std::size_t stride = 1;
        std::size_t held = 0;
        SharedCoordinates previous;

        [[nodiscard]] std::size_t getAllowance() const {
            return budget - held;
        }
    };

    struct Shot {
        const Graph &graph;
        BBox die;
        const ConstraintMgr *fences;
        FrameCaption caption;
        bool isMandatory;
    };

    Visualizer() = default;

    [[nodiscard]] static SharedCoordinates getPlacement(const Graph &graph);
    [[nodiscard]] std::string getHeading() const;
    [[nodiscard]] std::filesystem::path getSvgPath(const FrameInfo &what) const;
    void render(std::function<void()> job);
    void record(const Shot &shot, const SharedCoordinates &at);
    void keep(const Shot &shot, const SharedCoordinates &at);
    void drawStill(const Shot &shot, const SharedCoordinates &at);

    VisualizerOptions opts;
    StageVisual stage;
    Animation animation;
    std::atomic<std::size_t> pending{0};
    tbb::task_group renders;
};

}  // namespace ktplace
