#include "kt_plotRecorder.h"

#include "datamodel/kt_dm.h"
#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"
#include "visualization/kt_visualizer.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace ktplace {

namespace {

std::string getSnapshotFile(const std::string &plotDir) {
    return (std::filesystem::path(plotDir) / "snapshots.ktsnap").string();
}

std::vector<float> getCellCoordinates(const Graph &graph, double Point::*axis) {
    std::vector<float> out(graph.getNumCells());
    for (std::size_t v = 0; v < out.size(); ++v) {
        out[v] = static_cast<float>(graph.getCell(v).position.*axis);
    }
    return out;
}

VisualFrame toVisualFrame(const FrameInfo &info) {
    return {info.series,      info.step,     info.numSteps, info.note, info.hpwl,
            info.hpwlInitial, info.overflow, info.mandatory};
}

void recordBounds(SnapshotWriter &snapshots, std::span<const BoundsPoint> curve) {
    std::vector<BoundsSample> samples;
    samples.reserve(curve.size());
    for (const BoundsPoint &point : curve) {
        samples.push_back({.upper = point.upper, .lower = point.lower});
    }
    snapshots.boundsCurve("simpl_convergence",
                          "SimPL convergence: HPWL of the lower and upper bounds", samples);
}

void finishAnimation(const ktDM &db) {
    const Graph &graph = db.getGraph();
    Visualizer &viz = Visualizer::getInstance();
    const bool written = viz.finish(graph, getCellCoordinates(graph, &Point::x),
                                    getCellCoordinates(graph, &Point::y), db.getPlacementDieBox(),
                                    &db.getConstraints(), db.getHpwl());
    if (written) {
        ktlog.echo(
            "animation: {} frames -> {}/placement.gif (global placement, then "
            "legalization, then detailed placement)",
            viz.getFrameCount(), viz.getDirectory());
    } else {
        ktlog.echo(
            "animation: {} frame(s) recorded, no GIF written (one animation needs at "
            "least two frames)",
            viz.getFrameCount());
    }
}

}  // namespace

void PlotRecorder::prepare(const std::string &plotDir) {
    if (isPrepared) {
        return;
    }
    isPrepared = true;
    options = PlotOptions::fromOptions(plotDir);
    Visualizer::getInstance().configure(options.dir, options);
    if (options.isEnabled()) {
        snapshots = std::make_unique<SnapshotWriter>(getSnapshotFile(options.dir));
        snapshots->holdBack(options.frameBudget * 2 / 5);
    }
}

void PlotRecorder::releaseHeldFrames() {
    if (snapshots) {
        snapshots->holdBack(0);
    }
}

void PlotRecorder::watch(Stage &stage, const StageEntry &entry, const ktDM &db,
                         const FlowObserver &observer) {
    if (!entry.offersFrames() || (!snapshots && !observer.frame)) {
        return;
    }
    SnapshotWriter *writer = snapshots.get();
    if (writer != nullptr) {
        writer->beginStage({.stage = std::string(entry.frameName),
                            .subdir = std::string(entry.frameDirectory),
                            .cadence = 0});
        stage.setBoundsHook([writer](std::span<const BoundsPoint> curve) {
            recordBounds(*writer, curve);
        });
    }
    stage.setFrameHook([writer, frame = observer.frame, name = entry.frameName,
                        die = db.getPlacementDieBox()](const std::vector<float> &xs,
                                                       const std::vector<float> &ys,
                                                       const FrameInfo &info) {
        if (writer != nullptr) {
            writer->frame(xs, ys, die, true, toVisualFrame(info));
        }
        if (frame) {
            frame(name, xs, ys, info.hpwl);
        }
    });
}

void PlotRecorder::draw(const ktDM &db) {
    if (!snapshots) {
        return;
    }
    ktlog.beginStep("draw");
    ScopedTimer timer("draw", true);
    snapshots->close();
    ktlog.echo("replaying {} recorded snapshot(s)", snapshots->getFrameCount());
    Visualizer &viz = Visualizer::getInstance();
    (void)replaySnapshots(snapshots->getPath(), viz, db.getGraph(), &db.getConstraints());
    viz.finalImage(db.getGraph(), &db.getConstraints(), db.getHpwl());
    finishAnimation(db);
    if (options.keepSnapshots) {
        ktlog.echo("Kept the recorded snapshots: {}", snapshots->getPath());
    } else {
        std::error_code ignored;
        std::filesystem::remove(snapshots->getPath(), ignored);
    }
    discard();
}

void PlotRecorder::discard() {
    snapshots.reset();
    isPrepared = false;
}

}  // namespace ktplace
