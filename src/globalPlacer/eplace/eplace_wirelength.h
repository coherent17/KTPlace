#pragma once

#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace ktplace::eplace {

using Force = std::array<float, 2>;

inline constexpr std::uint32_t noCell = std::numeric_limits<std::uint32_t>::max();

[[nodiscard]] double getExponential(double exponent);
[[nodiscard]] double getSmoothing(double binSize, double overflow);

class SmoothWirelength {
public:
    SmoothWirelength() = default;
    SmoothWirelength(const Graph &graph, const Solution &placement,
                     std::span<const std::uint32_t> cellOfObject);

    void update(std::span<const float> positions, double smoothing);

    [[nodiscard]] Force getPull(std::size_t object) const;
    [[nodiscard]] float getNumPins(std::size_t object) const {
        return static_cast<float>(firstPullOfObject[object + 1] - firstPullOfObject[object]);
    }
    [[nodiscard]] double getHpwl() const noexcept {
        return hpwl;
    }

private:
    struct PinOfNet {
        std::uint32_t object = 0;
        std::uint32_t pull = 0;
        float offsetX = 0.0F;
        float offsetY = 0.0F;
    };
    struct Net {
        std::uint32_t firstPin = 0;
        float weight = 1.0F;
    };

    void addNets(const Graph &graph, const Solution &placement,
                 std::span<const std::uint32_t> cellOfObject);
    void groupPullsByObject(std::size_t numObjects);
    double updateNet(std::size_t net, std::span<const float> positions, float scale);

    std::vector<Net> nets;
    std::vector<PinOfNet> pins;
    std::vector<Force> pulls;
    std::vector<std::uint32_t> firstPullOfObject;
    double hpwl = 0.0;
};

}  // namespace ktplace::eplace
