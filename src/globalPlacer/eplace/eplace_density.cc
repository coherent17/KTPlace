#include "globalPlacer/eplace/eplace_density.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <cmath>
#include <experimental/simd>
#include <numeric>

namespace ktplace::eplace {

namespace {

constexpr std::size_t rowsPerBand = solver::PoissonSolver::rowsPerStrip;
constexpr std::size_t objectsPerGroup = 4096;

using std::experimental::element_aligned;
using Lanes = std::experimental::simd<float, std::experimental::simd_abi::deduce_t<float, 4>>;

float getSum(const Lanes &lanes) {
    return (lanes[0] + lanes[1]) + (lanes[2] + lanes[3]);
}

}  // namespace

DensityField::DensityField(const BBox &region, std::size_t binsPerAxis, double density,
                           double smallestChargeBins)
    : potential(region, binsPerAxis),
      n(potential.getBins()),
      binsPerX(static_cast<float>(1.0 / potential.getBinWidth())),
      binsPerY(static_cast<float>(1.0 / potential.getBinHeight())),
      binArea(potential.getBinWidth() * potential.getBinHeight()),
      targetDensity(static_cast<float>(density)),
      smallestCharge(smallestChargeBins),
      blocked(n * n, targetDensity) {}

void DensityField::addFreeBox(const BBox &box) {
    const Point &corner = potential.getRegion().lowerLeft;
    const Box free{.left = static_cast<float>((box.lowerLeft.x - corner.x) * binsPerX),
                   .bottom = static_cast<float>((box.lowerLeft.y - corner.y) * binsPerY),
                   .right = static_cast<float>((box.upperRight.x - corner.x) * binsPerX),
                   .top = static_cast<float>((box.upperRight.y - corner.y) * binsPerY),
                   .density = targetDensity};
    visitBins(free, 0, n, [this](std::size_t bin, const Lanes &shares) {
        (Lanes(&blocked[bin], element_aligned) - shares).copy_to(&blocked[bin], element_aligned);
    });
}

double DensityField::getCharge(const Point &size) const {
    const Footprint full = getFootprint({.size = size, .charge = size.x * size.y});
    return size.x * size.y * std::min(1.0F, targetDensity / full.density);
}

void DensityField::setObjects(std::span<const ChargedBox> cells, std::size_t numFillers,
                              const ChargedBox &filler) {
    footprints.clear();
    for (const ChargedBox &cell : cells) {
        footprints.push_back(getFootprint(cell));
    }
    footprints.push_back(getFootprint(filler));
    groups.clear();
    addGroups(0, cells.size());
    numCellGroups = groups.size();
    addGroups(cells.size(), cells.size() + numFillers);
}

DensityField::Footprint DensityField::getFootprint(const ChargedBox &box) const {
    const Point &corner = potential.getRegion().lowerLeft;
    const double width = box.size.x / potential.getBinWidth();
    const double height = box.size.y / potential.getBinHeight();
    const double wide = std::max(width, smallestCharge);
    const double high = std::max(height, smallestCharge);
    return {
        .offsetX = static_cast<float>((width - wide) / 2.0 - corner.x / potential.getBinWidth()),
        .offsetY = static_cast<float>((height - high) / 2.0 - corner.y / potential.getBinHeight()),
        .width = static_cast<float>(wide),
        .height = static_cast<float>(high),
        .density = static_cast<float>(box.charge / (wide * high * binArea))};
}

void DensityField::addGroups(std::size_t firstObject, std::size_t endObject) {
    for (std::size_t object = firstObject; object < endObject; object += objectsPerGroup) {
        groups.push_back(
            {.firstObject = static_cast<std::uint32_t>(object),
             .endObject = static_cast<std::uint32_t>(std::min(endObject, object + objectsPerGroup)),
             .objectsOfBand = std::vector<std::vector<std::uint32_t>>(n / rowsPerBand)});
    }
}

template <typename Visit>
void DensityField::visitBins(const Box &box, std::size_t firstRow, std::size_t endRow,
                             Visit visit) const {
    const float right = std::min(box.right, static_cast<float>(n));
    const std::size_t first = std::max(firstRow, getBin(box.bottom));
    const std::size_t end = std::min(endRow, getBin(box.top) + 1);
    for (float from = std::max(box.left, 0.0F); from < right;) {
        const std::size_t column = std::min(getBin(from), n - Lanes::size());
        const auto x = static_cast<float>(static_cast<int>(column));
        const Lanes binLeft = x + Lanes([](auto lane) {
                                  return static_cast<float>(lane);
                              });
        const Lanes widths = box.density * max(Lanes(0.0F), min(Lanes(right), binLeft + 1.0F) -
                                                                max(Lanes(from), binLeft));
        for (std::size_t row = first; row < end; ++row) {
            const auto y = static_cast<float>(static_cast<int>(row));
            visit(row * n + column,
                  (std::min(box.top, y + 1.0F) - std::max(box.bottom, y)) * widths);
        }
        from = x + static_cast<float>(Lanes::size());
    }
}

void DensityField::update(std::span<const float> positions) {
    parallelFor(
        groups.size(),
        [&](std::size_t g) {
            listObjectsOfBands(groups[g], positions);
        },
        1);
    std::vector<double> excessOfBand(n / rowsPerBand);
    parallelFor(
        excessOfBand.size(),
        [&](std::size_t band) {
            excessOfBand[band] = fillBand(band, positions);
        },
        1);
    excessArea = binArea * std::accumulate(excessOfBand.begin(), excessOfBand.end(), 0.0);
    potential.solve();
}

void DensityField::listObjectsOfBands(Group &group, std::span<const float> positions) const {
    for (std::vector<std::uint32_t> &objects : group.objectsOfBand) {
        objects.clear();
    }
    for (std::uint32_t object = group.firstObject; object < group.endObject; ++object) {
        const Box box = getBox(object, positions[2 * object], positions[2 * object + 1]);
        const std::size_t lastBand = getBin(box.top) / rowsPerBand;
        for (std::size_t band = getBin(box.bottom) / rowsPerBand; band <= lastBand; ++band) {
            group.objectsOfBand[band].push_back(object);
        }
    }
}

double DensityField::fillBand(std::size_t band, std::span<const float> positions) {
    thread_local std::vector<float> bins;
    const std::size_t size = rowsPerBand * n;
    const auto empty = std::span(blocked).subspan(band * size, size);
    bins.assign(empty.begin(), empty.end());
    addObjects(std::span(groups).first(numCellGroups), band, positions, bins);
    double excess = 0.0;
    for (const float bin : bins) {
        excess += std::max(0.0F, bin - targetDensity);
    }
    addObjects(std::span(groups).subspan(numCellGroups), band, positions, bins);
    potential.setCharge(band, bins);
    return excess;
}

void DensityField::addObjects(std::span<const Group> added, std::size_t band,
                              std::span<const float> positions, std::span<float> bins) const {
    const std::size_t firstRow = band * rowsPerBand;
    for (const Group &group : added) {
        for (const std::uint32_t object : group.objectsOfBand[band]) {
            visitBins(getBox(object, positions[2 * object], positions[2 * object + 1]), firstRow,
                      firstRow + rowsPerBand, [&](std::size_t bin, const Lanes &shares) {
                          float *const four = &bins[bin - firstRow * n];
                          (Lanes(four, element_aligned) + shares).copy_to(four, element_aligned);
                      });
        }
    }
}

Force DensityField::getPush(std::size_t object, float x, float y) const {
    const std::vector<float> &slopeX = potential.getGradientsX();
    const std::vector<float> &slopeY = potential.getGradientsY();
    Lanes pushX(0.0F);
    Lanes pushY(0.0F);
    visitBins(getBox(object, x, y), 0, n, [&](std::size_t bin, const Lanes &shares) {
        pushX += shares * Lanes(&slopeX[bin], element_aligned);
        pushY += shares * Lanes(&slopeY[bin], element_aligned);
    });
    const auto scale = static_cast<float>(binArea);
    return {scale * getSum(pushX), scale * getSum(pushY)};
}

}  // namespace ktplace::eplace
