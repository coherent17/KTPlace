#include "visualization/kt_plotRecorder.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "util/kt_configMgr.h"
#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"
#include "visualization/kt_animation.h"
#include "visualization/kt_frame.h"
#include "visualization/kt_frameRaster.h"
#include "visualization/kt_frameSvg.h"
#include "visualization/kt_png.h"
#include "visualization/visualizer_options.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <oneapi/tbb/parallel_for.h>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ktplace {

namespace {

struct AnimationFrame {
    std::size_t snapshot = 0;
    float progress = 1.0F;
};

std::vector<AnimationFrame> getAnimationFrames(std::size_t numSnapshots,
                                               const VisualizerOptions &options) {
    const std::size_t steps = std::max<std::size_t>(options.animBlend, 1);
    std::vector<AnimationFrame> all{{.snapshot = 0}};
    for (std::size_t snapshot = 1; snapshot < numSnapshots; ++snapshot) {
        for (std::size_t step = 1; step <= steps; ++step) {
            all.push_back({.snapshot = snapshot,
                           .progress = static_cast<float>(step) / static_cast<float>(steps)});
        }
    }
    const std::size_t numFrames =
        std::min(all.size(), std::max<std::size_t>(options.animMaxFrames, 2));
    std::vector<AnimationFrame> chosen;
    for (std::size_t i = 0; i < numFrames; ++i) {
        chosen.push_back(all[i * (all.size() - 1) / (numFrames - 1)]);
    }
    return chosen;
}

void blend(std::vector<float> &to, const std::vector<float> &from, float progress) {
    std::ranges::transform(from, to, to.begin(), [progress](float start, float end) {
        return std::lerp(start, end, progress);
    });
}

CellPositions getPlacement(const Graph &graph) {
    CellPositions cells;
    for (const Vertex &cell : graph.getCells()) {
        cells.x.push_back(static_cast<float>(cell.position.x));
        cells.y.push_back(static_cast<float>(cell.position.y));
    }
    return cells;
}

}  // namespace

class PlotRecorder::Impl {
public:
    explicit Impl(const std::string &plotDir);
    ~Impl();

    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;

    void record(const CellPositions &cells, const Snapshot &snapshot);
    void draw(const ktDM &db);

    VisualizerOptions options = loadOptions<VisualizerOptions>();
    Snapshot stage;
    std::vector<BoundsPoint> bounds;

private:
    const std::filesystem::path directory;
    const std::filesystem::path snapshotFile = directory / "snapshots.ktsnap";
    std::ofstream positions;
    std::vector<Snapshot> snapshots;

    [[nodiscard]] CellPositions readPositions(std::size_t snapshot, std::size_t numCells) const;
    void save(const Image &image, const std::string &name) const;
    void drawSvgFrames(const FrameScene &scene, std::size_t numCells) const;
    void animate(const std::string &name, std::size_t numFrames, const DrawFrame &drawFrame) const;
    void animatePlacement(const FrameScene &scene, std::size_t numCells) const;
    void animateDemand(const FrameScene &scene, const Graph &graph) const;
};

PlotRecorder::Impl::Impl(const std::string &plotDir) : directory(plotDir) {
    reportOptions(options);
    if (!options.plot) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (options.anim || options.svgFrames) {
        positions.open(snapshotFile, std::ios::binary);
    }
}

PlotRecorder::Impl::~Impl() {
    positions.close();
    std::error_code ignored;
    std::filesystem::remove(snapshotFile, ignored);
}

void PlotRecorder::Impl::record(const CellPositions &cells, const Snapshot &snapshot) {
    for (const std::vector<float> *values : {&cells.x, &cells.y}) {
        positions.write(reinterpret_cast<const char *>(values->data()),
                        static_cast<std::streamsize>(values->size() * sizeof(float)));
    }
    if (positions.flush()) {
        snapshots.push_back(snapshot);
    } else {
        ktlog.warning("cannot write '{}': this run draws no animation", snapshotFile.string());
        options.anim = false;
        options.svgFrames = false;
    }
}

CellPositions PlotRecorder::Impl::readPositions(std::size_t snapshot, std::size_t numCells) const {
    CellPositions cells{.x = std::vector<float>(numCells), .y = std::vector<float>(numCells)};
    const std::size_t numBytes = numCells * sizeof(float);
    std::ifstream in(snapshotFile, std::ios::binary);
    in.seekg(static_cast<std::streamoff>(2 * snapshot * numBytes));
    for (std::vector<float> *values : {&cells.x, &cells.y}) {
        in.read(reinterpret_cast<char *>(values->data()), static_cast<std::streamsize>(numBytes));
    }
    return cells;
}

void PlotRecorder::Impl::draw(const ktDM &db) {
    const ScopedTimer timer("draw", true);
    const FrameScene scene(db);
    const CellPositions placed = getPlacement(db.getGraph());
    const Snapshot last{.stage = "final",
                        .heading = "Final placement",
                        .note = stage.heading.empty() ? "" : "After " + stage.heading,
                        .hpwl = db.getHpwl()};
    if (!bounds.empty()) {
        save(drawBounds(bounds), "simpl_convergence.png");
    }
    save(drawPlacement(scene, placed, last, options.finalZoom, true), "placement.png");
    if (snapshots.empty()) {
        return;
    }
    record(placed, last);
    ktlog.echo("drawing {} recorded snapshots", snapshots.size());
    if (options.svgFrames) {
        drawSvgFrames(scene, db.getNumCells());
    }
    if (options.anim) {
        animatePlacement(scene, db.getNumCells());
        if (options.congestion) {
            animateDemand(scene, db.getGraph());
        }
    }
}

void PlotRecorder::Impl::save(const Image &image, const std::string &name) const {
    const std::filesystem::path path = directory / name;
    if (writePng(path.string(), image)) {
        ktlog.echo("picture: {} ({}x{})", path.string(), image.width, image.height);
    } else {
        ktlog.warning("cannot write '{}'", path.string());
    }
}

void PlotRecorder::Impl::drawSvgFrames(const FrameScene &scene, std::size_t numCells) const {
    const std::filesystem::path frames = directory / "frames";
    std::error_code error;
    std::filesystem::create_directories(frames, error);
    tbb::parallel_for(std::size_t{0}, snapshots.size(), [&](std::size_t i) {
        const std::string name = std::format("{:05}_{}.svg", i, snapshots[i].stage);
        writeFrameSvg((frames / name).string(), scene, readPositions(i, numCells), snapshots[i],
                      i + 1, snapshots.size());
    });
}

void PlotRecorder::Impl::animate(const std::string &name, std::size_t numFrames,
                                 const DrawFrame &drawFrame) const {
    const std::filesystem::path path = directory / name;
    if (writeAnimation(path.string(), numFrames, drawFrame)) {
        ktlog.echo("animation: {} ({} frames)", path.string(), numFrames);
    } else {
        ktlog.warning("cannot write '{}'", path.string());
    }
}

void PlotRecorder::Impl::animatePlacement(const FrameScene &scene, std::size_t numCells) const {
    const ScopedTimer timer("placement animation");
    const std::vector<AnimationFrame> frames = getAnimationFrames(snapshots.size(), options);
    animate("placement.gif", frames.size(), [&](std::size_t i) {
        const auto [snapshot, progress] = frames[i];
        CellPositions cells = readPositions(snapshot, numCells);
        if (progress < 1.0F) {
            const CellPositions from = readPositions(snapshot - 1, numCells);
            blend(cells.x, from.x, progress);
            blend(cells.y, from.y, progress);
        }
        return drawPlacement(scene, cells, snapshots[snapshot], options.animZoom);
    });
}

void PlotRecorder::Impl::animateDemand(const FrameScene &scene, const Graph &graph) const {
    const ScopedTimer timer("demand animation");
    const NetlistPins pins = NetlistPins::of(graph);
    std::vector<HeatMap> demands(snapshots.size());
    tbb::parallel_for(std::size_t{0}, snapshots.size(), [&](std::size_t i) {
        const CellPositions cells = readPositions(i, graph.getNumCells());
        demands[i] = getRoutingDemand(pins, cells.x, cells.y, scene.die, options.congestionBins);
    });
    const std::vector<AnimationFrame> frames = getAnimationFrames(snapshots.size(), options);
    animate("routing_demand.gif", frames.size(), [&](std::size_t i) {
        const auto [snapshot, progress] = frames[i];
        HeatMap demand = demands[snapshot];
        if (progress < 1.0F) {
            const HeatMap &from = demands[snapshot - 1];
            blend(demand.values, from.values, progress);
            demand.p99 = std::lerp(from.p99, demand.p99, progress);
        }
        return drawDemand(scene, demand, snapshots[snapshot], options.animZoom);
    });
}

PlotRecorder::PlotRecorder() = default;
PlotRecorder::~PlotRecorder() = default;

void PlotRecorder::prepare(const std::string &plotDir) {
    if (!pImpl) {
        pImpl = std::make_unique<Impl>(plotDir);
    }
}

bool PlotRecorder::isRecordingFrames() const {
    return pImpl && pImpl->options.plot && (pImpl->options.anim || pImpl->options.svgFrames);
}

void PlotRecorder::beginStage(std::string_view name, std::string_view heading, double hpwlBefore) {
    pImpl->stage = {
        .stage = std::string(name), .heading = std::string(heading), .hpwlBefore = hpwlBefore};
}

void PlotRecorder::recordFrame(const CellPositions &cells, double hpwl, const FrameInfo &info) {
    if (isRecordingFrames()) {
        Snapshot snapshot = pImpl->stage;
        snapshot.note = info.note;
        snapshot.hpwl = hpwl;
        snapshot.overflow = info.overflow;
        pImpl->record(cells, snapshot);
    }
}

void PlotRecorder::recordBounds(std::span<const BoundsPoint> curve) {
    pImpl->bounds.assign(curve.begin(), curve.end());
}

void PlotRecorder::draw(const ktDM &db) {
    if (pImpl && pImpl->options.plot) {
        ktlog.beginStep("draw");
        pImpl->draw(db);
    }
    discard();
}

void PlotRecorder::discard() {
    pImpl.reset();
}

}  // namespace ktplace
