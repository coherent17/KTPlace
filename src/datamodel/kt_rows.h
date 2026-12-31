#pragma once

#include "geometry/kt_geometry.h"

#include <cstddef>
#include <span>
#include <vector>

namespace ktplace {

inline constexpr int noRegion = -1;

struct Subrow {
    Interval x;
    int region = noRegion;
};

struct Row {
    double coordinate = 0.0;
    double height = 0.0;
    double sitePitch = 0.0;
    std::vector<Subrow> subrows;

    [[nodiscard]] double getPitch() const noexcept {
        return sitePitch;
    }
};

struct FenceRect {
    BBox box;
    int region = noRegion;
};

[[nodiscard]] std::vector<Subrow> splitRowByFences(const Interval &row, const Interval &band,
                                                   double grid,
                                                   const std::vector<FenceRect> &rects);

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
