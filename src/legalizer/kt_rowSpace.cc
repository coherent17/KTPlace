#include "legalizer/kt_rowSpace.h"

#include <algorithm>
#include <cmath>

namespace ktplace::rowspace {

bool isStacked(std::span<const Row> rows, std::size_t bottom, std::size_t count) {
    constexpr double tolerance = 1e-6;
    if (bottom + count > rows.size()) {
        return false;
    }
    for (std::size_t k = bottom + 1; k < bottom + count; ++k) {
        const double top = rows[k - 1].coordinate + rows[k - 1].height;
        if (std::abs(rows[k].coordinate - top) > tolerance) {
            return false;
        }
    }
    return true;
}

std::vector<Interval> getBlockedX(const Interval &band, std::span<const BBox> boxes,
                                  double tolerance) {
    std::vector<Interval> blocked;
    for (const BBox &box : boxes) {
        if (box.upperRight.y > band.start + tolerance && box.lowerLeft.y < band.end - tolerance &&
            box.upperRight.x > box.lowerLeft.x) {
            blocked.push_back(box.getX());
        }
    }
    std::ranges::stable_sort(blocked);
    return blocked;
}

std::vector<Subrow> getFreeSubrows(const Row &row, std::span<const BBox> blockages,
                                   double tolerance) {
    const Interval band(row.coordinate, row.coordinate + row.height);
    const std::vector<Interval> blocked = getBlockedX(band, blockages, tolerance);
    std::vector<Subrow> open;
    for (const Subrow &subrow : row.subrows) {
        for (const Interval &x : getUncovered(subrow.x, blocked)) {
            if (x.getLength() > tolerance) {
                open.push_back({.x = x, .region = subrow.region});
            }
        }
    }
    std::ranges::stable_sort(open, {}, [](const Subrow &subrow) {
        return subrow.x.start;
    });
    return open;
}

}  // namespace ktplace::rowspace
