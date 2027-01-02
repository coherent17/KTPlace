#pragma once

#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ktplace {

inline constexpr int noRegion = -1;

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
};

struct Row {
    double coordinate = 0.0;
    double height = 0.0;
    SiteGrid sites;
    std::vector<Subrow> subrows;
};

struct RowSegment {
    Interval x;
    double y = 0.0;
    SiteGrid sites;
    int region = noRegion;
    std::vector<std::uint32_t> cells;
};

struct FenceRect {
    BBox box;
    int region = noRegion;
};

[[nodiscard]] std::vector<Subrow> splitRowByFences(const Interval &row, const Interval &band,
                                                   const SiteGrid &sites,
                                                   const std::vector<FenceRect> &rects);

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
