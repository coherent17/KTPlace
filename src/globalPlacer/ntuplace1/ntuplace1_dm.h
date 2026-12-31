#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/ntuplace1/ntuplace1_options.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::ntuplace1 {

struct Cells {
    std::vector<std::size_t> id;
    std::vector<double> width;
    std::vector<double> height;
    std::vector<double> area;
    std::vector<int> region;
    std::vector<double> x;
    std::vector<double> y;

    [[nodiscard]] std::size_t size() const noexcept {
        return id.size();
    }
};

struct HyperNet {
    std::vector<std::uint32_t> cells;
    BBox fixedPinBox = BBox::getEmpty();
    std::size_t fixedPins = 0;
};

struct Design {
    Cells cells;
    std::vector<HyperNet> hyperNets;
    std::vector<std::vector<std::uint32_t>> cellNets;
    std::vector<BBox> fixedRects;
    std::vector<BBox> rowRects;
    BBox rowBox;
    double maxRowH = 0.0;
    std::vector<double> vertexX;
    std::vector<double> vertexY;
    BBox die;
    constraintMgr fences;
    FrameHook onFrame;

    [[nodiscard]] std::vector<Point> getPositions() const;
};

[[nodiscard]] Solution runNtuplace1(const ktDM &db, const Ntuplace1Options &options,
                                    const ProgressHooks &hooks = {});

}  // namespace ktplace::ntuplace1
