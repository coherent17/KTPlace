#include "globalPlacer/eplace/eplace_wirelength.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>

namespace ktplace::eplace {

namespace {

constexpr std::size_t numSides = 4;
using Sides = std::array<float, numSides>;

struct PinTerm {
    std::array<double, numSides> outward;
    Sides inset;
    Sides weight;
};

Sides getExponentials(const Sides &exponents) {
    constexpr float shifter = 0x1.8p23F;
    Sides powers;
    for (std::size_t s = 0; s < numSides; ++s) {
        const float z = exponents[s];
        const float shifted = z * std::numbers::log2e_v<float> + shifter;
        const float r = z - (shifted - shifter) * std::numbers::ln2_v<float>;
        const float power =
            1.0F +
            r * (1.0F + r * (1.0F / 2.0F +
                             r * (1.0F / 6.0F +
                                  r * (1.0F / 24.0F + r * (1.0F / 120.0F + r * (1.0F / 720.0F))))));
        powers[s] = std::bit_cast<float>(std::bit_cast<std::uint32_t>(power) +
                                         (std::bit_cast<std::uint32_t>(shifted) << 23U));
    }
    return powers;
}

}  // namespace

double getSmoothing(double binSize, double overflow) {
    const double powerOfTen = (overflow - 0.1) * 20.0 / 9.0 - 1.0;
    return 8.0 * binSize *
           getExponentials({static_cast<float>(std::numbers::ln10 * powerOfTen)}).front();
}

SmoothWirelength::SmoothWirelength(const Graph &netlist)
    : graph(netlist), pinsByCell(netlist), pinPull(netlist.getNumPins()) {}

void SmoothWirelength::update(std::span<const double> x, std::span<const double> y,
                              double smoothing) {
    hpwl = getDeterministicSum(graph.getNumNets(), [&](std::size_t net) {
        return updateNet(net, x, y, smoothing);
    });
}

double SmoothWirelength::updateNet(std::size_t net, std::span<const double> x,
                                   std::span<const double> y, double smoothing) {
    constexpr float leastInset = -80.0F;
    const std::span<const Pin> pins = graph.getNetPins(net);
    if (pins.size() < 2) {
        return 0.0;
    }
    thread_local std::vector<PinTerm> terms;
    terms.resize(pins.size());

    std::array<double, numSides> outermost;
    outermost.fill(std::numeric_limits<double>::lowest());
    for (std::size_t p = 0; p < pins.size(); ++p) {
        const double pinX = x[pins[p].cellId] + pins[p].offset.x;
        const double pinY = y[pins[p].cellId] + pins[p].offset.y;
        terms[p].outward = {pinX, -pinX, pinY, -pinY};
        for (std::size_t s = 0; s < numSides; ++s) {
            outermost[s] = std::max(outermost[s], terms[p].outward[s]);
        }
    }

    const double scale = 1.0 / smoothing;
    Sides total{};
    Sides moment{};
    for (PinTerm &term : terms) {
        for (std::size_t s = 0; s < numSides; ++s) {
            const auto inset = static_cast<float>((term.outward[s] - outermost[s]) * scale);
            term.inset[s] = std::max(inset, leastInset);
        }
        term.weight = getExponentials(term.inset);
        for (std::size_t s = 0; s < numSides; ++s) {
            total[s] += term.weight[s];
            moment[s] += term.weight[s] * term.inset[s];
        }
    }

    const auto weight = static_cast<float>(graph.getNet(net).weight);
    for (std::size_t s = 0; s < numSides; ++s) {
        moment[s] = 1.0F - moment[s] / total[s];
        total[s] = weight / total[s];
    }
    const std::size_t firstPin = graph.getFirstPin(net);
    for (std::size_t p = 0; p < pins.size(); ++p) {
        Sides pull;
        for (std::size_t s = 0; s < numSides; ++s) {
            pull[s] = terms[p].weight[s] * total[s] * (terms[p].inset[s] + moment[s]);
        }
        pinPull[firstPin + p] = {pull[0] - pull[1], pull[2] - pull[3]};
    }
    return outermost[0] + outermost[1] + outermost[2] + outermost[3];
}

Point SmoothWirelength::getPull(std::size_t cell) const {
    Point sum(0.0, 0.0);
    for (const std::uint32_t pin : pinsByCell.getPinIds(cell)) {
        sum.x += pinPull[pin][0];
        sum.y += pinPull[pin][1];
    }
    return sum;
}

}  // namespace ktplace::eplace
