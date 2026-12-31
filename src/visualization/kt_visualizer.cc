#include "visualization/kt_visualizer.h"

#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"
#include "visualization/kt_animation.h"
#include "visualization/kt_frameSvg.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <oneapi/tbb/task_arena.h>
#include <system_error>
#include <utility>

namespace ktplace {

namespace {

void createDirectory(const std::filesystem::path &dir) {
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    if (error) {
        ktlog.warning("cannot create '{}': {}", dir.string(), error.message());
    }
}

std::size_t getFrameBudget(const PlotOptions &options) {
    constexpr double bytesPerPixel = 0.9 / 8.0;
    const double side = frameSize * options.frameZoom;
    const auto fitting = static_cast<std::size_t>(static_cast<double>(options.gifByteCap) /
                                                  (side * side * bytesPerPixel));
    return std::max<std::size_t>(1, std::min(options.frameBudget, fitting));
}

std::vector<float> getBlend(const std::vector<float> &from, const std::vector<float> &to,
                            double t) {
    std::vector<float> out(to.size());
    for (std::size_t v = 0; v < out.size(); ++v) {
        out[v] = static_cast<float>(from[v] + t * (to[v] - from[v]));
    }
    return out;
}

}  // namespace

Visualizer &Visualizer::getInstance() noexcept {
    static Visualizer instance;
    return instance;
}

void Visualizer::render(std::function<void()> job) {
    if (pending >= 2 * static_cast<std::size_t>(tbb::this_task_arena::max_concurrency())) {
        renders.wait();
    }
    ++pending;
    renders.run([this, job = std::move(job)] {
        job();
        --pending;
    });
}

void Visualizer::reset() {
    configure({});
}

void Visualizer::configure(const PlotOptions &options) {
    renders.wait();
    opts = options;
    stage = {};
    animation = {};
    if (!opts.isEnabled()) {
        return;
    }
    createDirectory(opts.dir);
    if (!opts.animate) {
        return;
    }
    animation.isOn = true;
    animation.budget = getFrameBudget(opts);
    animation.stills = opts.getSub("frames");
    createDirectory(animation.stills);
    if (opts.congestionBins > 0) {
        animation.demandStills = opts.getSub("frames_demand");
        createDirectory(animation.demandStills);
    }
}

void Visualizer::beginStage(StageVisual next) {
    stage = std::move(next);
    if (opts.isEnabled() && opts.svgFrames) {
        createDirectory(std::filesystem::path(opts.dir) / stage.subdir);
    }
}

void Visualizer::holdBack(std::size_t frames) {
    animation.held = frames < animation.budget ? frames : animation.budget / 2;
    animation.isCapReported = false;
}

std::filesystem::path Visualizer::getSvgPath(const VisualFrame &what) const {
    const std::string series = what.series.empty() ? "" : "_" + what.series;
    return std::filesystem::path(opts.dir) / stage.subdir /
           std::format("{}{}_{:06}.svg", stage.stage, series, what.step);
}

Visualizer::SharedCoordinates Visualizer::getPlacement(const Graph &graph) {
    Coordinates at;
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        at.x.push_back(static_cast<float>(graph.getCell(v).position.x));
        at.y.push_back(static_cast<float>(graph.getCell(v).position.y));
    }
    return std::make_shared<const Coordinates>(std::move(at));
}

std::string Visualizer::getHeading() const {
    constexpr std::array<std::pair<std::string_view, std::string_view>, 8> headings{{
        {"simpl", "Global placement - SimPL"},
        {"ntuplace1", "Global placement - NTUPlace"},
        {"kraftwerk2", "Global placement - Kraftwerk2"},
        {"legalize", "Legalization - Abacus"},
        {"legalize_multi", "Legalization - multi-row"},
        {"legalize_tetris", "Legalization - Tetris"},
        {"legalize_ripple", "Legalization - RippleLG"},
        {"detailplace", "Detailed placement - FastDP"},
    }};
    const auto *const found = std::ranges::find(headings, std::string_view(stage.stage),
                                                &decltype(headings)::value_type::first);
    return found != headings.end() ? std::string(found->second) : stage.stage;
}

void Visualizer::frame(const Graph &graph, const std::vector<float> &x, const std::vector<float> &y,
                       const BBox &die, const constraintMgr *fences, const VisualFrame &what) {
    if (!opts.isEnabled() || stage.stage.empty() || x.size() != graph.getNumCells() ||
        y.size() != graph.getNumCells()) {
        return;
    }
    const auto at = std::make_shared<const Coordinates>(x, y);
    const Shot shot{.graph = graph,
                    .die = die,
                    .fences = fences,
                    .caption = {.heading = getHeading(),
                                .note = what.note,
                                .hpwl = what.hpwl,
                                .hpwlInitial = what.hpwlInitial,
                                .overflow = what.overflow},
                    .isMandatory = what.mandatory};
    if (opts.svgFrames) {
        render([shot, at, path = getSvgPath(what), step = what.step, numSteps = what.numSteps] {
            writeFrameSvg(path.string(), {shot.graph, at->x, at->y, shot.die, shot.fences},
                          shot.caption, step, numSteps);
        });
    }
    if (animation.isOn) {
        record(shot, at);
    }
}

void Visualizer::record(const Shot &shot, const SharedCoordinates &at) {
    if (!shot.isMandatory && animation.kept >= animation.getAllowance()) {
        if (!std::exchange(animation.isCapReported, true)) {
            ktlog.echo(
                "animation: this stage used its {} frame allowance; later stages may not be "
                "represented. Raise 'visualizer anim_max_frames', or lower 'simpl cg_every'.",
                animation.getAllowance());
        }
        return;
    }
    const SharedCoordinates from = std::exchange(animation.previous, at);
    for (int step = 1; from && step < opts.blendFrames; ++step) {
        if (animation.kept >= animation.getAllowance()) {
            break;
        }
        const double t = static_cast<double>(step) / opts.blendFrames;
        keep(shot, std::make_shared<const Coordinates>(getBlend(from->x, at->x, t),
                                                       getBlend(from->y, at->y, t)));
    }
    keep(shot, at);
}

void Visualizer::keep(const Shot &shot, const SharedCoordinates &at) {
    const std::size_t index = animation.offered++;
    if (!shot.isMandatory) {
        if (index % animation.stride != 0) {
            return;
        }
        if (animation.kept >= animation.getAllowance()) {
            animation.stride *= 2;
            return;
        }
    }
    drawStill(shot, at);
}

void Visualizer::drawStill(const Shot &shot, const SharedCoordinates &at) {
    const std::string name = std::format("frame_{:06}.ppm", animation.kept++);
    render([shot, at, path = animation.stills / name, zoom = opts.frameZoom] {
        writeFrameRaster(path.string(), {shot.graph, at->x, at->y, shot.die, shot.fences},
                         shot.caption, zoom);
    });
    if (!animation.demandStills.empty()) {
        render([shot, at, path = animation.demandStills / name, zoom = opts.frameZoom,
                bins = opts.congestionBins] {
            writeDemandRaster(path.string(), {shot.graph, at->x, at->y, shot.die, shot.fences},
                              shot.caption, zoom, bins);
        });
    }
}

void Visualizer::boundsCurve(std::string_view name, std::string_view title,
                             std::span<const BoundsSample> curve) {
    if (opts.isEnabled()) {
        (void)writeBoundsPng(std::format("{}/{}.png", opts.dir, name), title, curve);
    }
}

void Visualizer::finalImage(const Graph &graph, const constraintMgr *fences, double hpwl) {
    if (!opts.isEnabled()) {
        return;
    }
    renders.wait();
    ScopedTimer timer("final-image");
    const SharedCoordinates at = getPlacement(graph);
    const double zoom = std::max(1.0, opts.finalZoom);
    const std::string path = opts.dir + "/placement.png";
    writeFrameRaster(
        path, {graph, at->x, at->y, getFixedCellBBox(graph), fences},
        {.heading = "Final placement", .note = "Legalized and detail-placed", .hpwl = hpwl}, zoom,
        true);
    const auto side = std::lround(zoom * frameSize);
    ktlog.echo("final placement image: {} ({}x{})", path, side, side);
}

bool Visualizer::finish(const Graph &graph, const BBox &die, const constraintMgr *fences,
                        double hpwl) {
    if (animation.kept < 2) {
        renders.wait();
        return false;
    }
    ScopedTimer timer("anim-finish");
    drawStill({.graph = graph,
               .die = die,
               .fences = fences,
               .caption = {.heading = "Final placement",
                           .note = "Detailed placement result",
                           .hpwl = hpwl},
               .isMandatory = true},
              getPlacement(graph));
    renders.wait();
    const GifTiming timing{.delayCs = opts.frameDelayCs,
                           .lastDelayCs = opts.frameDelayCs * static_cast<int>(opts.finalHold)};
    const bool isWritten = writeAnimatedGif(animation.stills, opts.dir + "/placement.gif", timing);
    if (!animation.demandStills.empty()) {
        (void)writeAnimatedGif(animation.demandStills, opts.dir + "/routing_demand.gif", timing);
    }
    return isWritten;
}

}  // namespace ktplace
