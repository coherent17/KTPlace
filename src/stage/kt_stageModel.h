#pragma once

#include "datamodel/kt_optionDb.h"
#include "datamodel/kt_solution.h"
#include "stage/kt_stage.h"

#include <concepts>
#include <utility>
#include <vector>

namespace ktplace {

template <typename Design>
concept StageDesign = requires(Design &design, const Design &finished, FrameHook hook) {
    { finished.getPositions() } -> std::same_as<std::vector<Point>>;
    design.onFrame = std::move(hook);
};

template <StageDesign Design, ComponentOptionSet Options>
class StageModel : public Stage {
public:
    using OptionSet = Options;

    StageModel(Design workingDesign, Options stageOptions)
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

}  // namespace ktplace
