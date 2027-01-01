#pragma once

#include "geometry/kt_geometry.h"
#include "globalPlacer/eplace/eplace_wirelength.h"
#include "solver/poisson/kt_poissonSolver.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ktplace::eplace {

struct ChargedBox {
    Point size;
    double charge = 0.0;
};

class DensityField {
public:
    DensityField(const BBox &region, std::size_t binsPerAxis, double density,
                 double smallestChargeBins);

    void addFreeBox(const BBox &box);
    [[nodiscard]] double getCharge(const Point &size) const;
    void setObjects(std::span<const ChargedBox> cells, std::size_t numFillers,
                    const ChargedBox &filler);

    void update(std::span<const float> positions);

    [[nodiscard]] Force getPush(std::size_t object, float x, float y) const;
    [[nodiscard]] double getExcessArea() const noexcept {
        return excessArea;
    }
    [[nodiscard]] double getBinSize() const noexcept {
        return (potential.getBinWidth() + potential.getBinHeight()) / 2.0;
    }

private:
    struct Footprint {
        float offsetX = 0.0F;
        float offsetY = 0.0F;
        float width = 0.0F;
        float height = 0.0F;
        float density = 0.0F;
    };
    struct Box {
        float left = 0.0F;
        float bottom = 0.0F;
        float right = 0.0F;
        float top = 0.0F;
        float density = 0.0F;
    };
    struct Group {
        std::uint32_t firstObject = 0;
        std::uint32_t endObject = 0;
        std::vector<std::vector<std::uint32_t>> objectsOfBand;
    };

    [[nodiscard]] Footprint getFootprint(const ChargedBox &box) const;
    [[nodiscard]] Box getBox(std::size_t object, float x, float y) const {
        const Footprint &footprint = footprints[std::min(object, footprints.size() - 1)];
        const float left = footprint.offsetX + x * binsPerX;
        const float bottom = footprint.offsetY + y * binsPerY;
        return {.left = left,
                .bottom = bottom,
                .right = left + footprint.width,
                .top = bottom + footprint.height,
                .density = footprint.density};
    }
    [[nodiscard]] std::size_t getBin(float coordinate) const {
        return static_cast<std::size_t>(
            static_cast<int>(std::clamp(coordinate, 0.0F, static_cast<float>(n - 1))));
    }

    void addGroups(std::size_t firstObject, std::size_t endObject);
    void listObjectsOfBands(Group &group, std::span<const float> positions) const;
    [[nodiscard]] double fillBand(std::size_t band, std::span<const float> positions);
    void addObjects(std::span<const Group> added, std::size_t band,
                    std::span<const float> positions, std::span<float> bins) const;
    template <typename Visit>
    void visitBins(const Box &box, std::size_t firstRow, std::size_t endRow, Visit visit) const;

    solver::PoissonSolver potential;
    std::size_t n;
    float binsPerX;
    float binsPerY;
    double binArea;
    float targetDensity;
    double smallestCharge;
    std::vector<float> blocked;
    std::vector<Footprint> footprints;
    std::vector<Group> groups;
    std::size_t numCellGroups = 0;
    double excessArea = 0.0;
};

}  // namespace ktplace::eplace
