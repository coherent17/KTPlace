#pragma once

#include "geometry/kt_geometry.h"
#include "solver/poisson/kt_cosineTransform.h"

#include <cstddef>
#include <vector>

namespace ktplace::solver {

class PoissonSolver {
public:
    PoissonSolver(const BBox &region, std::size_t bins);

    [[nodiscard]] std::size_t getBins() const noexcept {
        return n;
    }
    [[nodiscard]] const BBox &getRegion() const noexcept {
        return area;
    }
    [[nodiscard]] double getBinWidth() const noexcept {
        return binWidth;
    }
    [[nodiscard]] double getBinHeight() const noexcept {
        return binHeight;
    }

    void solve(const std::vector<float> &charge);
    [[nodiscard]] Point getGradient(const Point &p) const;
    [[nodiscard]] const std::vector<float> &getGradientsX() const noexcept {
        return gradX;
    }
    [[nodiscard]] const std::vector<float> &getGradientsY() const noexcept {
        return gradY;
    }

private:
    void setField(std::size_t columns);

    BBox area;
    std::size_t n;
    double binWidth;
    double binHeight;
    CosineTransform transform;
    std::vector<Lanes> alongX;
    std::vector<Lanes> alongY;
    std::vector<float> gradX;
    std::vector<float> gradY;
};

}  // namespace ktplace::solver
