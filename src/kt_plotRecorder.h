#pragma once

#include "kt_flowObserver.h"
#include "kt_stageCatalog.h"

#include "visualization/kt_plotOptions.h"
#include "visualization/kt_snapshots.h"

#include <memory>
#include <string>

namespace ktplace {

class ktDM;

class PlotRecorder {
public:
    void prepare(const std::string &plotDir);
    void releaseHeldFrames();
    void watch(Stage &stage, const StageEntry &entry, const ktDM &db, const FlowObserver &observer);
    void draw(const ktDM &db);
    void discard();

private:
    PlotOptions options;
    std::unique_ptr<SnapshotWriter> snapshots;
    bool isPrepared = false;
};

}  // namespace ktplace
