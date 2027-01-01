#include "globalPlacer/eplace/eplace_wirelength.h"

#include "geometry/kt_geometry.h"
#include "util/kt_parallel.h"

#include <algorithm>
#include <bit>
#include <experimental/simd>
#include <limits>
#include <numbers>
#include <numeric>

namespace ktplace::eplace {

namespace {

using Sides = std::experimental::simd<float, std::experimental::simd_abi::deduce_t<float, 4>>;
using SideBits = std::experimental::rebind_simd_t<std::uint32_t, Sides>;

inline Sides getExponentials(const Sides &exponents) {
    constexpr float shifter = 0x1.8p23F;
    const Sides shifted = exponents * std::numbers::log2e_v<float> + shifter;
    const Sides r = exponents - (shifted - shifter) * std::numbers::ln2_v<float>;
    const Sides power =
        1.0F +
        r * (1.0F + r * (1.0F / 2.0F +
                         r * (1.0F / 6.0F +
                              r * (1.0F / 24.0F + r * (1.0F / 120.0F + r * (1.0F / 720.0F))))));
    return std::bit_cast<Sides>(std::bit_cast<SideBits>(power) +
                                (std::bit_cast<SideBits>(shifted) << 23));
}

Sides getSides(float x, float y) {
    const std::array sides{x, -x, y, -y};
    return Sides(sides.data(), std::experimental::element_aligned);
}

}  // namespace

double getExponential(double exponent) {
    return getExponentials(Sides(static_cast<float>(exponent)))[0];
}

double getSmoothing(double binSize, double overflow) {
    const double powerOfTen = (overflow - 0.1) * 20.0 / 9.0 - 1.0;
    return 8.0 * binSize * getExponential(std::numbers::ln10 * powerOfTen);
}

SmoothWirelength::SmoothWirelength(const Graph &graph, const Solution &placement,
                                   std::span<const std::uint32_t> cellOfObject) {
    addNets(graph, placement, cellOfObject);
    groupPullsByObject(cellOfObject.size() + 1);
}

void SmoothWirelength::addNets(const Graph &graph, const Solution &placement,
                               std::span<const std::uint32_t> cellOfObject) {
    const auto fixedObject = static_cast<std::uint32_t>(cellOfObject.size());
    std::vector<std::uint32_t> objectOfCell(graph.getNumCells(), fixedObject);
    for (std::uint32_t object = 0; object < fixedObject; ++object) {
        if (cellOfObject[object] != noCell) {
            objectOfCell[cellOfObject[object]] = object;
        }
    }
    std::vector<std::uint32_t> firstObject(graph.getNumNets(), fixedObject);
    std::vector<std::uint32_t> order;
    for (std::uint32_t net = 0; net < graph.getNumNets(); ++net) {
        for (const Pin &pin : graph.getNetPins(net)) {
            firstObject[net] = std::min(firstObject[net], objectOfCell[pin.cellId]);
        }
        if (firstObject[net] != fixedObject && graph.getNetPins(net).size() > 1) {
            order.push_back(net);
        }
    }
    std::ranges::stable_sort(order, {}, [&firstObject](std::uint32_t net) {
        return firstObject[net];
    });
    for (const std::uint32_t net : order) {
        nets.push_back({.firstPin = static_cast<std::uint32_t>(pins.size()),
                        .weight = static_cast<float>(graph.getNet(net).weight)});
        for (const Pin &pin : graph.getNetPins(net)) {
            const std::uint32_t object = objectOfCell[pin.cellId];
            const Point base =
                object == fixedObject ? placement.getPosition(pin.cellId) : Point(0.0, 0.0);
            pins.push_back({.object = object,
                            .offsetX = static_cast<float>(base.x + pin.offset.x),
                            .offsetY = static_cast<float>(base.y + pin.offset.y)});
        }
    }
    nets.push_back({.firstPin = static_cast<std::uint32_t>(pins.size())});
}

void SmoothWirelength::groupPullsByObject(std::size_t numObjects) {
    firstPullOfObject.assign(numObjects + 1, 0);
    for (const PinOfNet &pin : pins) {
        ++firstPullOfObject[pin.object + 1];
    }
    std::partial_sum(firstPullOfObject.begin(), firstPullOfObject.end(), firstPullOfObject.begin());
    std::vector<std::uint32_t> next = firstPullOfObject;
    for (PinOfNet &pin : pins) {
        pin.pull = next[pin.object]++;
    }
    pulls.resize(pins.size());
}

void SmoothWirelength::update(std::span<const float> positions, double smoothing) {
    const auto scale = static_cast<float>(1.0 / smoothing);
    hpwl = getDeterministicSum(nets.size() - 1, [&](std::size_t net) {
        return updateNet(net, positions, scale);
    });
}

double SmoothWirelength::updateNet(std::size_t net, std::span<const float> positions, float scale) {
    struct Term {
        Sides outward;
        Sides weight;
    };
    thread_local std::vector<Term> terms;
    constexpr float leastInset = -80.0F;
    const std::uint32_t first = nets[net].firstPin;
    const std::size_t numPins = nets[net + 1].firstPin - first;
    if (terms.size() < numPins) {
        terms.resize(numPins);
    }

    Sides outermost(std::numeric_limits<float>::lowest());
    for (std::size_t p = 0; p < numPins; ++p) {
        const auto &[object, pull, offsetX, offsetY] = pins[first + p];
        terms[p].outward =
            getSides(positions[2 * object] + offsetX, positions[2 * object + 1] + offsetY);
        outermost = max(outermost, terms[p].outward);
    }
    Sides total(0.0F);
    Sides moment(0.0F);
    for (std::size_t p = 0; p < numPins; ++p) {
        auto &[inset, weight] = terms[p];
        inset = max((inset - outermost) * scale, Sides(leastInset));
        weight = getExponentials(inset);
        total += weight;
        moment += weight * inset;
    }
    moment = 1.0F - moment / total;
    total = nets[net].weight / total;
    for (std::size_t p = 0; p < numPins; ++p) {
        const Sides pull = terms[p].weight * total * (terms[p].outward + moment);
        pulls[pins[first + p].pull] = {pull[0] - pull[1], pull[2] - pull[3]};
    }
    return (outermost[0] + outermost[1]) + (outermost[2] + outermost[3]);
}

Force SmoothWirelength::getPull(std::size_t object) const {
    Force sum{};
    for (std::uint32_t k = firstPullOfObject[object]; k < firstPullOfObject[object + 1]; ++k) {
        sum[0] += pulls[k][0];
        sum[1] += pulls[k][1];
    }
    return sum;
}

}  // namespace ktplace::eplace
