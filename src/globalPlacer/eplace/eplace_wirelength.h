#pragma once

#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace ktplace::eplace {

[[nodiscard]] double getSmoothing(double binSize, double overflow);

class SmoothWirelength {
public:
    explicit SmoothWirelength(const Graph &netlist);

    void update(std::span<const double> x, std::span<const double> y, double smoothing);

    [[nodiscard]] Point getPull(std::size_t cell) const;
    [[nodiscard]] double getNumPins(std::size_t cell) const {
        return static_cast<double>(pinsByCell.getPinIds(cell).size());
    }
    [[nodiscard]] double getHpwl() const noexcept {
        return hpwl;
    }

private:
    double updateNet(std::size_t net, std::span<const double> x, std::span<const double> y,
                     double smoothing);

    const Graph &graph;
    PinsByCell pinsByCell;
    std::vector<std::array<float, 2>> pinPull;
    double hpwl = 0.0;
};

}  // namespace ktplace::eplace
