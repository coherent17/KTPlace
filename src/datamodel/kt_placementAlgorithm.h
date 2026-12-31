#pragma once

#include "datamodel/kt_configMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_solution.h"
#include "util/kt_log.h"

#include <concepts>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace {

struct FrameInfo {
    std::string note;
    std::string series;
    std::size_t step = 0;
    std::size_t numSteps = 0;
    double hpwl = 0.0;
    double hpwlInitial = 0.0;
    double overflow = 0.0;
    bool mandatory = false;
};

using FrameHook = std::function<void(const std::vector<float> &xs, const std::vector<float> &ys,
                                     const FrameInfo &info)>;

struct BoundsPoint {
    double upper = 0.0;
    double lower = 0.0;
};

using BoundsHook = std::function<void(std::span<const BoundsPoint> curve)>;

class PlacementAlgorithm {
public:
    virtual ~PlacementAlgorithm() = default;

    virtual void run() = 0;
    [[nodiscard]] virtual Solution getSolution() const = 0;
    virtual void setFrameHook(FrameHook hook) = 0;
    virtual void setBoundsHook(BoundsHook) {}

protected:
    PlacementAlgorithm() = default;
    PlacementAlgorithm(const PlacementAlgorithm &) = default;
    PlacementAlgorithm &operator=(const PlacementAlgorithm &) = default;
    PlacementAlgorithm(PlacementAlgorithm &&) = default;
    PlacementAlgorithm &operator=(PlacementAlgorithm &&) = default;
};

template <typename Design>
concept WorkingDesign = requires(Design &design, const Design &finished, FrameHook hook) {
    { finished.getPositions() } -> std::same_as<std::vector<Point>>;
    design.onFrame = std::move(hook);
};

template <WorkingDesign Design, ComponentOptionSet Options>
class PlacementAlgorithmBase : public PlacementAlgorithm {
public:
    using OptionSet = Options;

    PlacementAlgorithmBase(Design workingDesign, Options stageOptions)
        : design(std::move(workingDesign)), options(std::move(stageOptions)) {}

    [[nodiscard]] const Options &getOptions() const noexcept {
        return options;
    }
    [[nodiscard]] Options &getOptions() noexcept {
        return options;
    }
    [[nodiscard]] const Design &getDesign() const noexcept {
        return design;
    }

    void setFrameHook(FrameHook hook) override {
        design.onFrame = std::move(hook);
    }
    [[nodiscard]] Solution getSolution() const override {
        return {.positions = design.getPositions()};
    }

protected:
    Design design;
    Options options;
};

template <ComponentOptionSet Options>
void reportWorkingCopy(const ktDM &db, std::size_t movable, const Options &options) {
    ktlog.beginStep(std::string(toString(Options::component)));
    ktlog.echo(
        "database built from ktDM {:08x}: {} cells ({} movable, {} fixed), {} nets, {} pins, {} "
        "rows",
        db.getChecksum(), db.getNumCells(), movable, db.getNumCells() - movable, db.getNumNets(),
        db.getNumPins(), db.getNumRows());
    reportOptions(options);
}

template <typename Model, typename Design>
[[nodiscard]] Model makeAlgorithm(const ktDM &db, Design design, std::size_t movable) {
    Model model(std::move(design), loadOptions<typename Model::OptionSet>());
    reportWorkingCopy(db, movable, model.getOptions());
    return model;
}

}  // namespace ktplace
