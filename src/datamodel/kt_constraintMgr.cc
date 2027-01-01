#include "datamodel/kt_constraintMgr.h"

#include "datamodel/kt_rows.h"
#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace ktplace {

int ConstraintMgr::addRegion(std::string name, std::vector<BBox> boxes) {
    std::erase_if(boxes, [](const BBox &box) {
        return !(box.getWidth() > 0.0 && box.getHeight() > 0.0);
    });
    if (boxes.empty()) {
        return noRegion;
    }
    Region region{.name = std::move(name), .rects = std::move(boxes), .bounds = BBox::getEmpty()};
    for (const BBox &box : region.rects) {
        region.area += box.getArea();
        region.bounds.extend(box);
    }
    regionList.push_back(std::move(region));
    return static_cast<int>(regionList.size()) - 1;
}

namespace {

constexpr double areaTolerance = 1e-6;

double getOverlapArea(const BBox &a, const BBox &b) {
    const BBox overlap = a.getIntersection(b);
    const double width = overlap.getWidth();
    const double height = overlap.getHeight();
    return width > 0.0 && height > 0.0 ? width * height : 0.0;
}

}  // namespace

bool ConstraintMgr::containsBox(int id, const BBox &box) const {
    const Region *r = getRegion(id);
    if (r == nullptr) {
        return false;
    }
    double covered = 0.0;
    for (const BBox &rect : r->rects) {
        covered += getOverlapArea(rect, box);
    }
    return covered >= box.getArea() * (1.0 - areaTolerance);
}

bool ConstraintMgr::overlapsAnyRegion(const BBox &box) const {
    return std::ranges::any_of(regionList, [&](const Region &r) {
        return std::ranges::any_of(r.rects, [&](const BBox &rect) {
            return getOverlapArea(rect, box) > areaTolerance * box.getArea();
        });
    });
}

bool ConstraintMgr::contains(int id, const Point &p) const {
    if (id == noRegion) {
        return true;
    }
    const Region *r = getRegion(id);
    return r != nullptr && r->contains(p);
}

bool ConstraintMgr::clampToRegion(int id, Point &p) const {
    const Region *r = getRegion(id);
    if (r == nullptr || r->contains(p)) {
        return false;
    }
    const BBox *best = nullptr;
    double bestDist = std::numeric_limits<double>::max();
    for (const BBox &cand : r->rects) {
        const double dx = cand.getX().getClamped(p.x) - p.x;
        const double dy = cand.getY().getClamped(p.y) - p.y;
        const double dist = dx * dx + dy * dy;
        if (dist < bestDist) {
            bestDist = dist;
            best = &cand;
        }
    }
    if (best == nullptr) {
        return false;
    }
    p = Point(best->getX().getClamped(p.x), best->getY().getClamped(p.y));
    return true;
}

double ConstraintMgr::getEscapeEpsilon() const {
    double scale = 0.0;
    for (const Region &r : regionList) {
        scale = std::max({scale, r.bounds.getWidth(), r.bounds.getHeight()});
    }
    return std::max(scale, 1.0) * 1e-6;
}

bool ConstraintMgr::isInsideAnyRegion(const Point &p) const {
    for (const Region &r : regionList) {
        if (r.contains(p)) {
            return true;
        }
    }
    return false;
}

bool ConstraintMgr::pushOutOfRegions(Point &p, const BBox &die) const {
    const std::size_t maxPasses = 4 * (regionList.size() + 1) + 8;
    for (std::size_t pass = 0; pass < maxPasses; ++pass) {
        const BBox *host = nullptr;
        double hostArea = std::numeric_limits<double>::max();
        for (const Region &r : regionList) {
            for (const BBox &cand : r.rects) {
                if (cand.contains(p) && cand.getArea() < hostArea) {
                    hostArea = cand.getArea();
                    host = &cand;
                }
            }
        }
        if (host == nullptr) {
            return pass > 0;
        }

        const double eps = getEscapeEpsilon();
        const Point exits[4] = {
            Point(host->lowerLeft.x - eps, p.y), Point(host->upperRight.x + eps, p.y),
            Point(p.x, host->lowerLeft.y - eps), Point(p.x, host->upperRight.y + eps)};
        const double dists[4] = {p.x - host->lowerLeft.x, host->upperRight.x - p.x,
                                 p.y - host->lowerLeft.y, host->upperRight.y - p.y};

        int best = -1;
        double bestDist = std::numeric_limits<double>::max();
        bool bestLegal = false;
        for (int k = 0; k < 4; ++k) {
            const bool legal = die.contains(exits[k]) && !isInsideAnyRegion(exits[k]);
            if (legal && (!bestLegal || dists[k] < bestDist)) {
                best = k;
                bestDist = dists[k];
                bestLegal = true;
            }
        }
        if (best < 0) {
            best = static_cast<int>(std::min_element(dists, dists + 4) - dists);
        }
        p = exits[best];
    }
    return true;
}

}  // namespace ktplace
