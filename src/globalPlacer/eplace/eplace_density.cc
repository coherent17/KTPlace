#include "globalPlacer/eplace/eplace_density.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <experimental/simd>
#include <functional>
#include <numbers>
#include <numeric>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_sort.h>

namespace ktplace::eplace {

namespace {

constexpr std::size_t numStrips = 64;
constexpr std::size_t updatesPerSort = 25;

using std::experimental::element_aligned;
using Lanes = std::experimental::fixed_size_simd<float, 4>;

float getSum(const Lanes &lanes) {
    return (lanes[0] + lanes[1]) + (lanes[2] + lanes[3]);
}

}  // namespace

DensityField::DensityField(const BBox &region, std::size_t binsPerAxis, double density)
    : area(region),
      potential(region, binsPerAxis),
      n(potential.getBins()),
      binArea(potential.getBinWidth() * potential.getBinHeight()),
      targetDensity(static_cast<float>(density)),
      blocked(n * n, targetDensity),
      occupancy(n * n, 0.0F),
      cellStrips(numStrips),
      fillerStrips(numStrips) {}

void DensityField::addFreeBox(const BBox &box) {
    Charge free;
    free.left = static_cast<float>((box.lowerLeft.x - area.lowerLeft.x) / potential.getBinWidth());
    free.bottom =
        static_cast<float>((box.lowerLeft.y - area.lowerLeft.y) / potential.getBinHeight());
    free.width = static_cast<float>(box.getWidth() / potential.getBinWidth());
    free.height = static_cast<float>(box.getHeight() / potential.getBinHeight());
    free.density = targetDensity;
    visitBins(free, [this](std::size_t bin, const Lanes &shares) {
        (Lanes(&blocked[bin], element_aligned) - shares).copy_to(&blocked[bin], element_aligned);
    });
}

void DensityField::addCells(std::span<const std::uint32_t> cells, const Solution &sizes) {
    addCharges(cells, sizes);
    numCells = charges.size();
}

void DensityField::addFillers(std::span<const std::uint32_t> fillers, const Solution &sizes) {
    addCharges(fillers, sizes);
}

void DensityField::addCharges(std::span<const std::uint32_t> objects, const Solution &sizes) {
    for (const std::uint32_t object : objects) {
        const double width = sizes.x[object] / potential.getBinWidth();
        const double height = sizes.y[object] / potential.getBinHeight();
        const double wide = std::max(width, std::numbers::sqrt2);
        const double high = std::max(height, std::numbers::sqrt2);
        charges.push_back({.object = object,
                           .offsetX = static_cast<float>((width - wide) / 2.0),
                           .offsetY = static_cast<float>((height - high) / 2.0),
                           .width = static_cast<float>(wide),
                           .height = static_cast<float>(high),
                           .density = std::min(
                               targetDensity, static_cast<float>(width * height / (wide * high)))});
    }
}

std::vector<BBox> DensityField::getFreeBins(std::size_t count) const {
    std::vector<double> freeUpTo(occupancy.size());
    std::transform_inclusive_scan(occupancy.begin(), occupancy.end(), freeUpTo.begin(),
                                  std::plus<>{}, [this](float occupied) {
                                      return std::max(0.0, double{targetDensity} - occupied);
                                  });
    std::vector<BBox> bins;
    std::size_t bin = 0;
    for (std::size_t k = 0; k < count; ++k) {
        const double wanted =
            freeUpTo.back() * (static_cast<double>(k) + 0.5) / static_cast<double>(count);
        while (bin + 1 < freeUpTo.size() && freeUpTo[bin] < wanted) {
            ++bin;
        }
        bins.push_back(
            BBox::of(area.lowerLeft.x + static_cast<double>(bin % n) * potential.getBinWidth(),
                     area.lowerLeft.y + static_cast<double>(bin / n) * potential.getBinHeight(),
                     potential.getBinWidth(), potential.getBinHeight()));
    }
    return bins;
}

std::size_t DensityField::getIndex(float coordinate) const {
    return static_cast<std::size_t>(
        static_cast<int>(std::clamp(coordinate, 0.0F, static_cast<float>(n - 1))));
}

template <typename Visit>
void DensityField::visitBins(const Charge &charge, Visit visit) const {
    const float right = std::min(charge.left + charge.width, static_cast<float>(n));
    const float top = charge.bottom + charge.height;
    const std::size_t firstRow = getIndex(charge.bottom);
    const std::size_t lastRow = getIndex(top);
    for (float from = std::max(charge.left, 0.0F); from < right;) {
        const std::size_t column = std::min(getIndex(from), n - Lanes::size());
        const auto x = static_cast<float>(static_cast<int>(column));
        const Lanes binLeft = x + Lanes([](auto k) {
                                  return static_cast<float>(k);
                              });
        const Lanes widths = charge.density * max(Lanes(0.0F), min(Lanes(right), binLeft + 1.0F) -
                                                                   max(Lanes(from), binLeft));
        for (std::size_t row = firstRow; row <= lastRow; ++row) {
            const auto y = static_cast<float>(static_cast<int>(row));
            visit(row * n + column,
                  (std::min(top, y + 1.0F) - std::max(charge.bottom, y)) * widths);
        }
        from = x + static_cast<float>(Lanes::size());
    }
}

void DensityField::sortByRow(std::span<Charge> layer) const {
    tbb::parallel_sort(layer.begin(), layer.end(), [](const Charge &a, const Charge &b) {
        return a.bottom != b.bottom ? a.bottom < b.bottom : a.object < b.object;
    });
}

void DensityField::rasterize(const Solution &placement, std::span<Charge> layer,
                             std::vector<Strip> &strips) const {
    const double binsPerX = 1.0 / potential.getBinWidth();
    const double binsPerY = 1.0 / potential.getBinHeight();
    parallelFor(layer.size(), [&](std::size_t c) {
        Charge &charge = layer[c];
        charge.left =
            charge.offsetX +
            static_cast<float>((placement.x[charge.object] - area.lowerLeft.x) * binsPerX);
        charge.bottom =
            charge.offsetY +
            static_cast<float>((placement.y[charge.object] - area.lowerLeft.y) * binsPerY);
    });
    if (numUpdates % updatesPerSort == 0) {
        sortByRow(layer);
    }
    const std::size_t perStrip = (layer.size() + numStrips - 1) / numStrips;
    tbb::parallel_for(std::size_t{0}, numStrips, [&](std::size_t s) {
        const std::size_t begin = std::min(layer.size(), s * perStrip);
        const std::span<const Charge> members =
            layer.subspan(begin, std::min(layer.size() - begin, perStrip));
        Strip &strip = strips[s];
        strip.firstRow = n;
        strip.endRow = 0;
        for (const Charge &charge : members) {
            strip.firstRow = std::min(strip.firstRow, getIndex(charge.bottom));
            strip.endRow = std::max(strip.endRow, getIndex(charge.bottom + charge.height) + 1);
        }
        strip.occupancy.assign(members.empty() ? 0 : (strip.endRow - strip.firstRow) * n, 0.0F);
        const std::size_t firstBin = strip.firstRow * n;
        for (const Charge &charge : members) {
            visitBins(charge, [&](std::size_t bin, const Lanes &shares) {
                float *const at = &strip.occupancy[bin - firstBin];
                (Lanes(at, element_aligned) + shares).copy_to(at, element_aligned);
            });
        }
    });
}

void DensityField::addRow(const std::vector<Strip> &strips, std::size_t row) {
    for (const Strip &strip : strips) {
        if (row < strip.firstRow || row >= strip.endRow) {
            continue;
        }
        const float *const from = &strip.occupancy[(row - strip.firstRow) * n];
        float *const to = &occupancy[row * n];
        for (std::size_t i = 0; i < n; i += Lanes::size()) {
            (Lanes(to + i, element_aligned) + Lanes(from + i, element_aligned))
                .copy_to(to + i, element_aligned);
        }
    }
}

void DensityField::occupyBins() {
    std::vector<double> excess(n, 0.0);
    parallelFor(
        n,
        [&](std::size_t row) {
            const auto first = static_cast<std::ptrdiff_t>(row * n);
            std::copy_n(blocked.begin() + first, n, occupancy.begin() + first);
            addRow(cellStrips, row);
            for (std::size_t bin = row * n; bin < (row + 1) * n; ++bin) {
                excess[row] += std::max(0.0F, occupancy[bin] - targetDensity);
            }
            addRow(fillerStrips, row);
        },
        8);
    excessArea = binArea * std::accumulate(excess.begin(), excess.end(), 0.0);
}

void DensityField::update(const Solution &placement) {
    const std::span<Charge> all(charges);
    rasterize(placement, all.first(numCells), cellStrips);
    rasterize(placement, all.subspan(numCells), fillerStrips);
    ++numUpdates;
    occupyBins();
    potential.solve(occupancy);
}

void DensityField::getPushes(std::vector<Force> &pushes) const {
    const std::vector<float> &slopeX = potential.getGradientsX();
    const std::vector<float> &slopeY = potential.getGradientsY();
    const auto scale = static_cast<float>(binArea);
    parallelFor(charges.size(), [&](std::size_t c) {
        Lanes x(0.0F);
        Lanes y(0.0F);
        visitBins(charges[c], [&](std::size_t bin, const Lanes &shares) {
            x += shares * Lanes(&slopeX[bin], element_aligned);
            y += shares * Lanes(&slopeY[bin], element_aligned);
        });
        pushes[charges[c].object] = {scale * getSum(x), scale * getSum(y)};
    });
}

}  // namespace ktplace::eplace
