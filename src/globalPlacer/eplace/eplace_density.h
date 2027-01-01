#pragma once

#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "solver/poisson/kt_poissonSolver.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ktplace::eplace {

using Force = std::array<float, 2>;

struct Charge {
    std::uint32_t object = 0;
    float offsetX = 0.0F;
    float offsetY = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
    float density = 0.0F;
    float left = 0.0F;
    float bottom = 0.0F;
};

class DensityField {
public:
    DensityField(const BBox &region, std::size_t binsPerAxis, double density);

    void addFreeBox(const BBox &box);
    void addCells(std::span<const std::uint32_t> cells, const Solution &sizes);
    void addFillers(std::span<const std::uint32_t> fillers, const Solution &sizes);

    void update(std::span<const double> x, std::span<const double> y);

    void getPushes(std::vector<Force> &pushes) const;
    [[nodiscard]] std::vector<BBox> getFreeBins(std::size_t count) const;
    [[nodiscard]] double getExcessArea() const noexcept {
        return excessArea;
    }
    [[nodiscard]] double getBinSize() const noexcept {
        return (potential.getBinWidth() + potential.getBinHeight()) / 2.0;
    }

private:
    struct Strip {
        std::size_t firstRow = 0;
        std::size_t endRow = 0;
        std::vector<float> occupancy;
    };

    void addCharges(std::span<const std::uint32_t> objects, const Solution &sizes);
    void sortByRow(std::span<Charge> layer) const;
    void rasterize(std::span<const double> x, std::span<const double> y, std::span<Charge> layer,
                   std::vector<Strip> &strips) const;
    void addRow(const std::vector<Strip> &strips, std::size_t row);
    void occupyBins();
    [[nodiscard]] std::size_t getIndex(float coordinate) const;
    template <typename Visit>
    void visitBins(const Charge &charge, Visit visit) const;

    BBox area;
    solver::PoissonSolver potential;
    std::size_t n;
    double binArea;
    float targetDensity;
    std::vector<float> blocked;
    std::vector<float> occupancy;
    std::vector<Charge> charges;
    std::size_t numCells = 0;
    std::vector<Strip> cellStrips;
    std::vector<Strip> fillerStrips;
    double excessArea = 0.0;
    std::size_t numUpdates = 0;
};

}  // namespace ktplace::eplace
