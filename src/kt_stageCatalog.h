#pragma once

#include "stage/kt_stage.h"

#include <memory>
#include <string_view>

namespace ktplace {

class ktDM;

struct StageEntry {
    std::string_view name;
    std::unique_ptr<Stage> (*build)(const ktDM &db) = nullptr;
    std::string_view frameName = {};
    std::string_view frameDirectory = {};
    bool placesTallCells = false;

    [[nodiscard]] bool offersFrames() const noexcept {
        return !frameName.empty();
    }
};

[[nodiscard]] const StageEntry &getChosenGlobalPlacer();
[[nodiscard]] const StageEntry &getChosenLegalizer();
[[nodiscard]] const StageEntry &getMultiRowLegalizer();
[[nodiscard]] const StageEntry &getDetailedPlacer();

}  // namespace ktplace
