#pragma once

#include "datamodel/kt_placementAlgorithm.h"
#include "datamodel/kt_workingCopy.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/simpl/simpl_grid.h"
#include "globalPlacer/simpl/simpl_lss.h"
#include "globalPlacer/simpl/simpl_options.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::simpl {

struct Region {
    std::string name;
    std::vector<BBox> rects;
    BBox bounds;

    [[nodiscard]] bool contains(const Point &p) const {
        return bounds.contains(p) && std::ranges::any_of(rects, [&](const BBox &r) {
                   return r.contains(p);
               });
    }
};

class Fences {
public:
    static constexpr int noRegion = -1;

    [[nodiscard]] std::size_t getNumRegions() const noexcept {
        return regions.size();
    }
    [[nodiscard]] const Region &getRegion(int id) const {
        return regions.at(static_cast<std::size_t>(id));
    }

    bool clampToRegion(int id, Point &p) const;

    bool pushOutOfRegions(Point &p, const BBox &die) const;

    [[nodiscard]] std::size_t countViolations(const std::vector<Point> &positions,
                                              const std::vector<int> &regionIds) const;

    void addRegion(Region r) {
        regions.push_back(std::move(r));
    }

private:
    std::vector<Region> regions;
};

struct Design {
    Netlist netlist;
    std::vector<double> width;
    std::vector<double> height;
    std::vector<double> area;
    std::vector<int> region;
    std::vector<BBox> obstacles;
    std::size_t numFixed = 0;
    std::vector<double> x;
    std::vector<double> y;
    std::vector<workingcopy::Row> rows;
    BBox die;
    Fences fences;
    FrameHook onFrame;
    BoundsHook onBounds;

    [[nodiscard]] std::vector<Point> getPositions() const;
};

class simplDM final : public PlacementAlgorithmBase<Design, SimplOptions> {
public:
    using PlacementAlgorithmBase::PlacementAlgorithmBase;

    void run() override;
    void setBoundsHook(BoundsHook hook) override {
        design.onBounds = std::move(hook);
    }
};

[[nodiscard]] simplDM buildSimplDM(const ktDM &db);

}  // namespace ktplace::simpl
