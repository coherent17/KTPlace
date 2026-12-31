#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cstddef>

namespace ktplace {

std::vector<Interval> getUncovered(const Interval &span, std::span<const Interval> sortedCovers) {
    std::vector<Interval> open;
    double cursor = span.start;
    for (const Interval &cover : sortedCovers) {
        if (cover.end <= cursor) {
            continue;
        }
        if (cover.start >= span.end) {
            break;
        }
        if (cover.start > cursor) {
            open.emplace_back(cursor, cover.start);
        }
        cursor = cover.end;
    }
    if (span.end > cursor) {
        open.emplace_back(cursor, span.end);
    }
    return open;
}

std::vector<Interval> getIntersections(std::span<const Interval> sortedA,
                                       std::span<const Interval> sortedB) {
    std::vector<Interval> common;
    std::size_t a = 0;
    std::size_t b = 0;
    while (a < sortedA.size() && b < sortedB.size()) {
        const double start = std::max(sortedA[a].start, sortedB[b].start);
        const double end = std::min(sortedA[a].end, sortedB[b].end);
        if (end > start) {
            common.emplace_back(start, end);
        }
        sortedA[a].end < sortedB[b].end ? ++a : ++b;
    }
    return common;
}

}  // namespace ktplace
