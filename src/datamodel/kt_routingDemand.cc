#include "datamodel/kt_routingDemand.h"

#include "datamodel/kt_graph.h"

#include <algorithm>
#include <cmath>

namespace ktplace {

namespace {

constexpr double degenerateFraction = 1e-3;
constexpr double hotFactor = 2.0;
constexpr float faintDemand = 0.03F;

RoutingDemand getEmptyGrid(const BBox &die, std::size_t binsAcross) {
    RoutingDemand map;
    const double spanX = std::max(die.getWidth(), 1e-9);
    const double spanY = std::max(die.getHeight(), 1e-9);
    const double bin =
        std::max(spanX, spanY) / static_cast<double>(std::max<std::size_t>(binsAcross, 1));
    map.nx = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(spanX / bin)));
    map.ny = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(spanY / bin)));
    map.origin = die.lowerLeft;
    map.binW = bin;
    map.binH = bin;
    map.demand.assign(map.nx * map.ny, 0.0F);
    return map;
}

Interval getWidened(const Interval &span, double minLength) {
    if (span.getLength() >= minLength) {
        return span;
    }
    const double center = (span.start + span.end) / 2.0;
    return Interval(center - minLength / 2.0, center + minLength / 2.0);
}

std::size_t getBinAt(double v, double origin, double size, std::size_t count) {
    const auto i = static_cast<long>(std::floor((v - origin) / size));
    return static_cast<std::size_t>(std::clamp<long>(i, 0, static_cast<long>(count) - 1));
}

void addNet(RoutingDemand &map, const BBox &pinBox) {
    const Interval x = getWidened(pinBox.getX(), degenerateFraction * map.binW);
    const Interval y = getWidened(pinBox.getY(), degenerateFraction * map.binH);
    const double density = 1.0 / (x.getLength() * y.getLength());
    const std::size_t lastX = getBinAt(x.end, map.origin.x, map.binW, map.nx);
    const std::size_t lastY = getBinAt(y.end, map.origin.y, map.binH, map.ny);
    for (std::size_t iy = getBinAt(y.start, map.origin.y, map.binH, map.ny); iy <= lastY; ++iy) {
        const double binY = map.origin.y + static_cast<double>(iy) * map.binH;
        const double overlapY = std::min(y.end, binY + map.binH) - std::max(y.start, binY);
        if (overlapY <= 0.0) {
            continue;
        }
        for (std::size_t ix = getBinAt(x.start, map.origin.x, map.binW, map.nx); ix <= lastX;
             ++ix) {
            const double binX = map.origin.x + static_cast<double>(ix) * map.binW;
            const double overlapX = std::min(x.end, binX + map.binW) - std::max(x.start, binX);
            if (overlapX > 0.0) {
                map.demand[iy * map.nx + ix] += static_cast<float>(density * overlapX * overlapY);
            }
        }
    }
    ++map.nets;
}

void measureStatistics(RoutingDemand &map) {
    double sum = 0.0;
    for (std::size_t i = 0; i < map.demand.size(); ++i) {
        sum += map.demand[i];
        if (map.demand[i] > map.peak) {
            map.peak = map.demand[i];
            map.peakBin = i;
        }
    }
    map.mean = static_cast<float>(sum / static_cast<double>(map.demand.size()));
    std::vector<float> sorted = map.demand;
    const auto rank = sorted.begin() + static_cast<std::ptrdiff_t>((sorted.size() - 1) * 99 / 100);
    std::ranges::nth_element(sorted, rank);
    map.p99 = *rank;
    const auto hot = std::ranges::count_if(map.demand, [&map](float v) {
        return v > hotFactor * map.mean;
    });
    map.hotShare = static_cast<double>(hot) / static_cast<double>(map.demand.size());
}

}  // namespace

NetlistPins NetlistPins::of(const Graph &graph) {
    NetlistPins pins;
    pins.netPinStart.reserve(graph.getNumNets() + 1);
    pins.netPinStart.push_back(0);
    for (std::size_t net = 0; net < graph.getNumNets(); ++net) {
        for (const std::size_t pinId : graph.getNetPins(net)) {
            const Pin &pin = graph.getPin(pinId);
            pins.pinCell.push_back(static_cast<std::uint32_t>(pin.cellId));
            pins.pinDx.push_back(static_cast<float>(pin.offset.x));
            pins.pinDy.push_back(static_cast<float>(pin.offset.y));
        }
        pins.netPinStart.push_back(static_cast<std::uint32_t>(pins.pinCell.size()));
    }
    return pins;
}

RoutingDemand getRoutingDemand(std::span<const std::uint32_t> netPinStart,
                               std::span<const std::uint32_t> pinCell, std::span<const float> pinDx,
                               std::span<const float> pinDy, std::span<const float> x,
                               std::span<const float> y, const BBox &die, std::size_t binsAcross) {
    RoutingDemand map = getEmptyGrid(die, binsAcross);
    for (std::size_t net = 0; net + 1 < netPinStart.size(); ++net) {
        const std::uint32_t first = netPinStart[net];
        const std::uint32_t last = netPinStart[net + 1];
        if (last - first < 2) {
            continue;
        }
        BBox pinBox = BBox::getEmpty();
        for (std::uint32_t p = first; p < last; ++p) {
            const std::uint32_t cell = pinCell[p];
            pinBox.extend(x[cell] + pinDx[p], y[cell] + pinDy[p]);
        }
        addNet(map, pinBox);
    }
    measureStatistics(map);
    return map;
}

std::array<std::uint8_t, 4> getDemandColour(float scaled) {
    const float v = std::clamp(scaled, 0.0F, 1.0F);
    struct Stop {
        float at;
        float r, g, b;
    };
    constexpr std::array<Stop, 5> stops{{{.at = 0.0F, .r = 0x1f, .g = 0x4e, .b = 0xd8},
                                         {.at = 0.35F, .r = 0x1f, .g = 0xb5, .b = 0x8f},
                                         {.at = 0.6F, .r = 0xe6, .g = 0xd2, .b = 0x2e},
                                         {.at = 0.8F, .r = 0xf0, .g = 0x8a, .b = 0x24},
                                         {.at = 1.0F, .r = 0xe5, .g = 0x2b, .b = 0x2b}}};
    std::size_t k = 1;
    while (k + 1 < stops.size() && v > stops[k].at) {
        ++k;
    }
    const Stop &a = stops[k - 1];
    const Stop &b = stops[k];
    const float t = std::clamp((v - a.at) / (b.at - a.at), 0.0F, 1.0F);
    const auto mix = [t](float p, float q) {
        return static_cast<std::uint8_t>(std::lround(p + (q - p) * t));
    };
    const auto alpha = static_cast<std::uint8_t>(
        v < faintDemand ? 0 : std::lround(255.0F * 0.78F * std::pow(v, 0.6F)));
    return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), alpha};
}

}  // namespace ktplace
