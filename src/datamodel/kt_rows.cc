#include "datamodel/kt_rows.h"

#include <algorithm>
#include <cmath>

namespace ktplace {

std::vector<Subrow> splitRowByFences(const Interval &row, const Interval &band,
                                     const SiteGrid &sites, const std::vector<FenceRect> &rects) {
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
        return {Subrow{.x = row, .region = noRegion}};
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
        int label = noRegion;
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
    std::vector<Subrow> out;
    std::size_t k = 0;
    while (k + 1 < cuts.size()) {
        const int label = labelOf(0.5 * (cuts[k] + cuts[k + 1]));
        std::size_t e = k + 1;
        while (e + 1 < cuts.size() && labelOf(0.5 * (cuts[e] + cuts[e + 1])) == label) {
            ++e;
        }
        if (label != blocked) {
            const Interval piece(cuts[k] == row.start ? row.start : sites.getSiteAtOrAfter(cuts[k]),
                                 cuts[e] == row.end ? row.end : sites.getSiteAtOrBefore(cuts[e]));
            if (piece.end > piece.start + eps) {
                out.push_back(Subrow{.x = piece, .region = label});
            }
        }
        k = e;
    }
    return out;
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

}  // namespace ktplace
