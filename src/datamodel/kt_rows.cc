#include "datamodel/kt_rows.h"

#include "datamodel/kt_constraintMgr.h"
#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <ranges>
#include <span>
#include <vector>

namespace ktplace {

namespace {

constexpr int partlyFenced = noRegion - 1;

int getRegionAround(const BBox &piece, std::span<const Region> fences) {
    int region = noRegion;
    for (std::size_t id = 0; id < fences.size(); ++id) {
        for (const BBox &box : fences[id].rects) {
            if (box.contains(piece.lowerLeft) && box.contains(piece.upperRight)) {
                return static_cast<int>(id);
            }
            region = box.isOverlapping(piece) ? partlyFenced : region;
        }
    }
    return region;
}

std::vector<Subrow> cutAtFences(const BBox &subrow, std::span<const Region> fences) {
    std::vector<double> cuts{subrow.lowerLeft.x, subrow.upperRight.x};
    for (const Region &fence : fences) {
        for (const BBox &box : fence.rects) {
            if (box.isOverlapping(subrow)) {
                const Interval x = box.getIntersection(subrow).getX();
                cuts.insert(cuts.end(), {x.start, x.end});
            }
        }
    }
    std::ranges::sort(cuts);
    std::vector<Subrow> pieces;
    for (std::size_t i = 1; i < cuts.size(); ++i) {
        if (cuts[i] > cuts[i - 1]) {
            const BBox piece(Point(cuts[i - 1], subrow.lowerLeft.y),
                             Point(cuts[i], subrow.upperRight.y));
            pieces.push_back({.x = piece.getX(), .region = getRegionAround(piece, fences)});
        }
    }
    return pieces;
}

}  // namespace

std::vector<Subrow> getFencedSubrows(const Row &row, std::span<const Region> fences) {
    constexpr double tolerance = 1e-9;
    const Interval y(row.getY().start + tolerance, row.getY().end - tolerance);
    const auto isSameRegion = [](const Subrow &a, const Subrow &b) {
        return a.region == b.region;
    };
    std::vector<Subrow> fenced;
    for (const Subrow &subrow : row.subrows) {
        const std::vector<Subrow> pieces =
            cutAtFences(BBox(Point(subrow.x.start, y.start), Point(subrow.x.end, y.end)), fences);
        for (const auto joined : pieces | std::views::chunk_by(isSameRegion)) {
            const Interval cut(joined.front().x.start, joined.back().x.end);
            const Interval x(
                cut.start == subrow.x.start ? cut.start : row.sites.getSiteAtOrAfter(cut.start),
                cut.end == subrow.x.end ? cut.end : row.sites.getSiteAtOrBefore(cut.end));
            if (joined.front().region != partlyFenced && x.getLength() > tolerance) {
                fenced.push_back({.x = x, .region = joined.front().region});
            }
        }
    }
    return fenced;
}

BBox getBoxAround(std::span<const Row> rows) {
    BBox box = BBox::getEmpty();
    for (const Row &row : rows) {
        for (const Subrow &subrow : row.subrows) {
            box.extend(row.getBox(subrow.x));
        }
    }
    return box;
}

std::size_t getRowSpan(double cellHeight, double rowHeight) {
    return static_cast<std::size_t>(std::max(1.0, std::ceil(cellHeight / rowHeight - 1e-6)));
}

bool isStacked(std::span<const Row> rows, std::size_t bottom, std::size_t count) {
    constexpr double tolerance = 1e-6;
    if (bottom + count > rows.size()) {
        return false;
    }
    for (std::size_t k = bottom + 1; k < bottom + count; ++k) {
        if (std::abs(rows[k].y - rows[k - 1].getY().end) > tolerance) {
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
    const std::vector<Interval> taken = getBlockedX(row.getY(), blockages, tolerance);
    std::vector<Subrow> open;
    for (const Subrow &subrow : row.subrows) {
        for (const Interval &x : getUncovered(subrow.x, taken)) {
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

}  // namespace ktplace
