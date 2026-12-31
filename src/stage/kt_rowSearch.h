#pragma once

#include <cstddef>

namespace ktplace::layout {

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

}  // namespace ktplace::layout
