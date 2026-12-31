#pragma once

#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ktplace {

struct FenceRect {
    BBox box;
    int region = -1;
};

struct RowPiece {
    Interval x;
    int region = -1;
};

inline constexpr int openSpace = -1;

inline std::vector<RowPiece> splitRowByFences(const Interval &row, const Interval &band,
                                              double grid, const std::vector<FenceRect> &rects) {
    constexpr double eps = 1e-9;
    constexpr int blocked = -2;
    struct Span {
        Interval x;
        int region;
    };
    std::vector<Span> spans;
    for (const FenceRect &rc : rects) {
        const Interval x = rc.box.getX();
        const Interval y = rc.box.getY();
        if (!(y.end > band.start + eps && y.start < band.end - eps) ||
            !(x.end > row.start && x.start < row.end)) {
            continue;
        }
        const bool covers = y.start <= band.start + eps && y.end >= band.end - eps;
        spans.push_back(Span{.x = x, .region = covers ? rc.region : blocked});
    }
    if (spans.empty()) {
        return {RowPiece{.x = row, .region = openSpace}};
    }
    std::vector<double> cuts{row.start, row.end};
    for (const Span &sp : spans) {
        if (sp.x.start > row.start && sp.x.start < row.end) {
            cuts.push_back(sp.x.start);
        }
        if (sp.x.end > row.start && sp.x.end < row.end) {
            cuts.push_back(sp.x.end);
        }
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    const auto labelOf = [&](double mid) {
        int label = openSpace;
        for (const Span &sp : spans) {
            if (mid <= sp.x.start || mid >= sp.x.end) {
                continue;
            }
            if (sp.region != blocked) {
                return sp.region;
            }
            label = blocked;
        }
        return label;
    };
    const auto snapLo = [&](double v) {
        return (v == row.start || !(grid > 0.0)) ? v : std::ceil(v / grid - 1e-9) * grid;
    };
    const auto snapHi = [&](double v) {
        return (v == row.end || !(grid > 0.0)) ? v : std::floor(v / grid + 1e-9) * grid;
    };
    std::vector<RowPiece> out;
    std::size_t k = 0;
    while (k + 1 < cuts.size()) {
        const int label = labelOf(0.5 * (cuts[k] + cuts[k + 1]));
        std::size_t e = k + 1;
        while (e + 1 < cuts.size() && labelOf(0.5 * (cuts[e] + cuts[e + 1])) == label) {
            ++e;
        }
        if (label != blocked) {
            const Interval piece(snapLo(cuts[k]), snapHi(cuts[e]));
            if (piece.end > piece.start + eps) {
                out.push_back(RowPiece{.x = piece, .region = label});
            }
        }
        k = e;
    }
    return out;
}

}  // namespace ktplace
