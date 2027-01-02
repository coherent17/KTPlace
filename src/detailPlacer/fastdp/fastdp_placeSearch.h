#pragma once

#include "detailPlacer/fastdp/fastdp_options.h"
#include "detailPlacer/fastdp/fastdp_stripe.h"
#include "geometry/kt_geometry.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace ktplace::fastdp {

struct Place {
    std::uint32_t segment = none;
    std::size_t index = 0;
};

struct Exchange {
    std::uint32_t cell = none;
    std::uint32_t partner = none;
    Place from = {};
    Place to = {};
    double x = 0.0;
    double partnerX = 0.0;
};

class PlaceSearch {
public:
    PlaceSearch(Stripe &currentStripe, const FastdpOptions &options);

    [[nodiscard]] std::optional<Exchange> getBestInStripe(std::uint32_t cell, double leastGain);
    [[nodiscard]] std::optional<Exchange> getBestInNextRow(std::uint32_t cell, double leastGain);

private:
    bool startSearch(std::uint32_t cell, double leastGain);
    [[nodiscard]] Interval getOptimum(std::size_t lowerEdge);
    [[nodiscard]] std::optional<Exchange> getBest() const;

    [[nodiscard]] double getLengthAt(double x, double y) const;
    [[nodiscard]] double getGain(double x, double y) const {
        return lengthNow - getLengthAt(x, y);
    }
    [[nodiscard]] double getPartnerGain(std::uint32_t partner, const Edges &arriving,
                                        const Edges &leaving);
    [[nodiscard]] double getPenalty(const Place &place, std::size_t numReplaced,
                                    double width) const;
    [[nodiscard]] bool isWorthTrying(double gain) const {
        return gain > bestBenefit && gain >= leastGainTried;
    }

    bool searchRow(std::size_t row);
    void searchSegment(std::uint32_t segment, double x, std::size_t reach);
    double tryPlace(const Place &place, std::uint32_t partner);

    Stripe &stripe;
    const FastdpOptions &opts;
    NetNumbers numberOfNet;
    std::vector<Edges> netBounds;
    std::vector<float> bounds;
    BBox optimal;
    double lengthNow = 0.0;
    double leastGainTried = 0.0;
    double bestBenefit = 0.0;
    Exchange best;
};

}  // namespace ktplace::fastdp
