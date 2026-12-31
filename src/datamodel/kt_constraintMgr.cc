#include "datamodel/kt_constraintMgr.h"

#include <algorithm>
#include <limits>

namespace ktplace {

int ConstraintMgr::addRegion(std::string name, const std::vector<Point> &points) {
    Region region;
    region.name = std::move(name);

    for (std::size_t i = 0; i + 1 < points.size(); i += 2) {
        const BBox r(
            Point(std::min(points[i].x, points[i + 1].x), std::min(points[i].y, points[i + 1].y)),
            Point(std::max(points[i].x, points[i + 1].x), std::max(points[i].y, points[i + 1].y)));
        if (!(r.getArea() > 0.0)) {
            continue;
        }
        region.rects.push_back(r);
    }
    if (region.rects.empty()) {
        return noRegion;
    }

    region.area = 0.0;
    for (const BBox &r : region.rects) {
        region.area += r.getArea();
    }
    region.bounds = BBox::getEmpty();
    for (const BBox &r : region.rects) {
        region.bounds.extend(r);
    }

    const int id = static_cast<int>(regionList.size());
    idByName[region.name] = id;
    regionList.push_back(std::move(region));
    return id;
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
        scale = std::max(scale, std::max(r.bounds.getWidth(), r.bounds.getHeight()));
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

std::size_t ConstraintMgr::assignByPrefix(int regionId, const std::string &prefix, Graph &graph) {
    if (regionId == noRegion || getRegion(regionId) == nullptr || prefix.empty()) {
        return 0;
    }
    std::size_t assigned = 0;
    const std::size_t count = graph.getNumCells();
    for (std::size_t v = 0; v < count; ++v) {
        Vertex &vert = graph.getCell(v);
        if (vert.regionId != noRegion) {
            continue;
        }
        if (vert.name.compare(0, prefix.size(), prefix) == 0) {
            vert.regionId = regionId;
            ++assigned;
        }
    }
    if (regionId < static_cast<int>(regionList.size())) {
        regionList[regionId].cellCount = assigned;
    }
    return assigned;
}

}  // namespace ktplace
