#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ktplace {

struct SiteGrid {
    static constexpr double tolerance = 1e-6;

    double origin = 0.0;
    double pitch = 1.0;

    [[nodiscard]] double getSiteAtOrAfter(double x) const {
        return origin + std::ceil((x - origin) / pitch - tolerance) * pitch;
    }
    [[nodiscard]] double getSiteAtOrBefore(double x) const {
        return origin + std::floor((x - origin) / pitch + tolerance) * pitch;
    }
    [[nodiscard]] double getNearestSite(double x) const {
        return origin + std::round((x - origin) / pitch) * pitch;
    }
    [[nodiscard]] double getRoom(const Interval &gap) const {
        return getSiteAtOrBefore(gap.end) - getSiteAtOrAfter(gap.start);
    }
    [[nodiscard]] double getClampedSite(double x, double width, const Interval &gap) const {
        const double nearest = getNearestSite(x);
        if (nearest >= gap.start && nearest + width <= gap.end) {
            return nearest;
        }
        const double first = getSiteAtOrAfter(gap.start);
        return std::clamp(nearest, first, std::max(first, getSiteAtOrBefore(gap.end - width)));
    }
    [[nodiscard]] std::optional<double> getFittingSite(double x, double width,
                                                       const Interval &gap) const {
        const double site = getClampedSite(x, width, gap);
        return site + width <= gap.end + tolerance * pitch ? std::optional(site) : std::nullopt;
    }
};

struct Subrow {
    Interval x;
    int region = noRegion;

    friend bool operator==(const Subrow &, const Subrow &) = default;
};

struct Row {
    double y = 0.0;
    double height = 0.0;
    SiteGrid sites;
    std::vector<Subrow> subrows;

    [[nodiscard]] Interval getY() const {
        return Interval(y, y + height);
    }
    [[nodiscard]] BBox getBox(const Interval &x) const {
        return BBox(Point(x.start, y), Point(x.end, y + height));
    }
};

struct RowSegment {
    Interval x;
    double y = 0.0;
    SiteGrid sites;
    int region = noRegion;
    std::vector<std::uint32_t> cells;
};

[[nodiscard]] std::vector<Subrow> getFencedSubrows(const Row &row, std::span<const Region> fences);

[[nodiscard]] BBox getBoxAround(std::span<const Row> rows);
[[nodiscard]] std::size_t getRowSpan(double cellHeight, double rowHeight);
[[nodiscard]] bool isStacked(std::span<const Row> rows, std::size_t bottom, std::size_t count);
[[nodiscard]] std::vector<Interval> getBlockedX(const Interval &band, std::span<const BBox> boxes,
                                                double tolerance);
[[nodiscard]] std::vector<Subrow> getFreeSubrows(const Row &row, std::span<const BBox> blockages,
                                                 double tolerance);

enum class TieBreak { Above, Below };

template <typename GetDistance, typename IsWorthTrying, typename Visit>
void visitNearestRows(std::size_t numRows, std::size_t firstAbove, TieBreak tieBreak,
                      GetDistance getDistance, IsWorthTrying isWorthTrying, Visit visit) {
    std::size_t above = firstAbove;
    std::size_t below = firstAbove;
    while (above < numRows || below > 0) {
        const bool goUp =
            above < numRows &&
            (below == 0 || getDistance(above) < getDistance(below - 1) ||
             (tieBreak == TieBreak::Above && getDistance(above) == getDistance(below - 1)));
        const std::size_t row = goUp ? above : below - 1;
        if (!isWorthTrying(getDistance(row))) {
            (goUp ? above : below) = goUp ? numRows : 0;
            continue;
        }
        visit(row);
        goUp ? ++above : --below;
    }
}

}  // namespace ktplace
