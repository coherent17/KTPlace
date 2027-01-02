#include "detailPlacer/fastdp/fastdp_placeSearch.h"

#include "datamodel/kt_rows.h"

#include <algorithm>
#include <limits>

namespace ktplace::fastdp {

namespace {

constexpr double infinity = std::numeric_limits<double>::infinity();
constexpr std::size_t nearbyPlaces = 3;

template <typename IsWorthwhile>
void walkOutwards(std::size_t start, std::size_t size, std::size_t reach,
                  IsWorthwhile isWorthwhile) {
    std::size_t up = start;
    while (up < std::min(size, start + reach) && isWorthwhile(up)) {
        ++up;
    }
    std::size_t down = start;
    while (down > start - std::min(start, reach) && isWorthwhile(down - 1)) {
        --down;
    }
}

double getNearestIn(const Interval &space, double x, double width) {
    return width <= space.getLength() ? std::clamp(x, space.start, space.end - width)
                                      : space.getCenter() - 0.5 * width;
}

}  // namespace

PlaceSearch::PlaceSearch(Stripe &currentStripe, const FastdpOptions &options)
    : stripe(currentStripe), opts(options), numberOfNet(currentStripe.getNumNets()) {}

std::optional<Exchange> PlaceSearch::getBestInStripe(std::uint32_t cell, double leastGain) {
    if (!startSearch(cell, leastGain)) {
        return std::nullopt;
    }
    const Point wanted = optimal.getCenter();
    leastGainTried =
        opts.searchAround ? -infinity : getGain(wanted.x, wanted.y) - 0.01 * stripe.getWidestCell();
    walkOutwards(stripe.getRowAt(wanted.y), stripe.getNumRows(), stripe.getNumRows(),
                 [this](std::size_t row) {
                     return searchRow(row);
                 });
    return getBest();
}

std::optional<Exchange> PlaceSearch::getBestInNextRow(std::uint32_t cell, double leastGain) {
    if (!startSearch(cell, leastGain)) {
        return std::nullopt;
    }
    leastGainTried = -infinity;
    const double y = stripe.getY(cell);
    const std::size_t row = stripe.getRowAt(y);
    const bool isBelow = y < optimal.lowerLeft.y - eps && row + 1 < stripe.getNumRows();
    const bool isAbove = y > optimal.upperRight.y + eps && row > 0;
    if (isBelow || isAbove) {
        const double x = stripe.getCell(cell).x;
        searchSegment(stripe.getSegmentAt(isBelow ? row + 1 : row - 1, x), x, nearbyPlaces);
    }
    return getBest();
}

bool PlaceSearch::startSearch(std::uint32_t cell, double leastGain) {
    netBounds.clear();
    numberOfNet.clear();
    const Edges position = stripe.getEdgesOfCell(cell);
    stripe.lift(cell);
    for (const auto &[offsets, net] : stripe.getPins(cell)) {
        if (const Edges others = stripe.getEdgesOfOthers(net, position + offsets);
            others[0] != unreached) {
            numberOfNet.set(net, netBounds.size());
            netBounds.push_back(others - offsets);
        }
    }
    stripe.putBack(cell);
    if (netBounds.empty()) {
        return false;
    }
    const Point origin = stripe.getOrigin();
    const Interval x = getOptimum(0);
    const Interval y = getOptimum(2);
    optimal = BBox(Point(origin.x + x.start, origin.y + y.start),
                   Point(origin.x + x.end, origin.y + y.end));
    lengthNow = getLengthAt(stripe.getCell(cell).x, stripe.getY(cell));
    const std::uint32_t segment = stripe.getCell(cell).segment;
    const std::vector<std::uint32_t> &row = stripe.getSegment(segment).cells;
    const auto index = static_cast<std::size_t>(std::ranges::find(row, cell) - row.begin());
    best = {.cell = cell, .from = {.segment = segment, .index = index}};
    bestBenefit = leastGain;
    return true;
}

Interval PlaceSearch::getOptimum(std::size_t lowerEdge) {
    bounds.clear();
    for (const Edges &net : netBounds) {
        bounds.push_back(net[lowerEdge]);
        bounds.push_back(-net[lowerEdge + 1]);
    }
    std::ranges::sort(bounds);
    return Interval(bounds[bounds.size() / 2 - 1], bounds[bounds.size() / 2]);
}

std::optional<Exchange> PlaceSearch::getBest() const {
    return best.to.segment == none ? std::nullopt : std::optional(best);
}

double PlaceSearch::getLengthAt(double x, double y) const {
    const Edges position = stripe.getEdges(x, y);
    Edges sum(0.0F);
    for (const Edges &net : netBounds) {
        sum += min(net, position);
    }
    return getHalfPerimeter(sum);
}

double PlaceSearch::getPartnerGain(std::uint32_t partner, const Edges &arriving,
                                   const Edges &leaving) {
    const Edges position = stripe.getEdgesOfCell(partner);
    const Edges positionOfCell = stripe.getEdgesOfCell(best.cell);
    stripe.lift(partner);
    Edges change(0.0F);
    for (const auto &[offsets, net] : stripe.getPins(partner)) {
        if (numberOfNet.contains(net)) {
            const Edges &bound = netBounds[numberOfNet[net]];
            change += min(bound, arriving) - min(bound, positionOfCell);
        } else {
            change += stripe.getEdgesOfNet(net) -
                      min(stripe.getEdgesOfOthers(net, position + offsets), leaving + offsets);
        }
    }
    stripe.putBack(partner);
    return getHalfPerimeter(change);
}

double PlaceSearch::getPenalty(const Place &place, std::size_t numReplaced, double width) const {
    constexpr double weightWhenExact = 0.1;
    constexpr double weightOfFarCells = 5.0;
    const RowSegment &row = stripe.getSegment(place.segment);
    const std::size_t next = place.index + numReplaced;
    const double missing = width - stripe.getSpace(row, place.index, next).getLength();
    if (missing <= 0.0) {
        return 0.0;
    }
    double nextSpaces = 0.0;
    if (place.index > 0) {
        nextSpaces += stripe.getGap(row, place.index - 1).getLength();
    }
    if (next < row.cells.size()) {
        nextSpaces += stripe.getGap(row, next + 1).getLength();
    }
    return (opts.exactGain ? weightWhenExact : 1.0) *
           (missing + weightOfFarCells * std::max(0.0, missing - nextSpaces));
}

bool PlaceSearch::searchRow(std::size_t row) {
    const double wanted = optimal.getX().getCenter();
    if (!isWorthTrying(getGain(wanted, stripe.getRowY(row)))) {
        return false;
    }
    const std::uint32_t first = stripe.getFirstSegment(row);
    const std::size_t numSegments = stripe.getFirstSegment(row + 1) - first;
    walkOutwards(stripe.getSegmentAt(row, wanted) - first, numSegments, numSegments,
                 [&](std::size_t k) {
                     const std::uint32_t s = first + static_cast<std::uint32_t>(k);
                     const RowSegment &segment = stripe.getSegment(s);
                     const double x = getNearestIn(segment.x, wanted, stripe.getWidth(best.cell));
                     if (!isWorthTrying(getGain(x, segment.y))) {
                         return false;
                     }
                     searchSegment(s, x, segment.cells.size() + 1);
                     return true;
                 });
    return true;
}

void PlaceSearch::searchSegment(std::uint32_t segment, double x, std::size_t reach) {
    const RowSegment &to = stripe.getSegment(segment);
    if (to.region != stripe.getSegment(best.from.segment).region) {
        return;
    }
    walkOutwards(stripe.getIndexAt(to, x), to.cells.size() + 1, reach, [&](std::size_t k) {
        const Place place{.segment = segment, .index = k};
        double gain = -infinity;
        if (stripe.getGap(to, k).getLength() > eps) {
            gain = tryPlace(place, none);
        }
        if (k < to.cells.size()) {
            gain = std::max(gain, tryPlace(place, to.cells[k]));
        }
        return isWorthTrying(gain);
    });
}

double PlaceSearch::tryPlace(const Place &place, std::uint32_t partner) {
    const Stripe::Cell &cell = stripe.getCell(best.cell);
    const Place &home = best.from;
    const std::size_t numReplaced = partner == none ? 0 : 1;
    const RowSegment &to = stripe.getSegment(place.segment);
    const Interval space = stripe.getSpace(to, place.index, place.index + numReplaced);
    const double x = getNearestIn(space, optimal.getX().getCenter(), cell.width);
    const double gain = getGain(x, to.y);
    const double growth = cell.width - stripe.getWidth(partner);
    const bool fits =
        place.segment == home.segment
            ? place.index != home.index && (partner != none || place.index != home.index + 1)
            : growth <= stripe.getFreeWidth(place.segment) + eps &&
                  -growth <= stripe.getFreeWidth(home.segment) + eps;
    double benefit = gain - getPenalty(place, numReplaced, cell.width);
    if (!fits || benefit <= bestBenefit) {
        return gain;
    }
    double partnerX = 0.0;
    if (partner != none) {
        const RowSegment &from = stripe.getSegment(home.segment);
        const Interval vacated = stripe.getSpace(from, home.index, home.index + 1);
        partnerX = getNearestIn(vacated, cell.x + 0.5 * growth, stripe.getWidth(partner));
        benefit +=
            getPartnerGain(partner, stripe.getEdges(x, to.y), stripe.getEdges(partnerX, from.y)) -
            getPenalty(home, 1, stripe.getWidth(partner));
    }
    if (benefit > bestBenefit) {
        bestBenefit = benefit;
        best.to = place;
        best.partner = partner;
        best.x = x;
        best.partnerX = partnerX;
    }
    return gain;
}

}  // namespace ktplace::fastdp
