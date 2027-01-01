#pragma once

#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace {

struct Region {
    std::string name;
    std::vector<BBox> rects;
    double area = 0.0;
    BBox bounds;

    [[nodiscard]] bool contains(const Point &p) const {
        return bounds.contains(p) && std::ranges::any_of(rects, [&](const BBox &r) {
                   return r.contains(p);
               });
    }
};

class ConstraintMgr {
public:
    int addRegion(std::string name, const std::vector<Point> &points);

    std::size_t assignByPrefix(int regionId, std::string_view prefix, Graph &graph);

    [[nodiscard]] std::size_t getNumRegions() const {
        return regionList.size();
    }

    [[nodiscard]] const Region *getRegion(int id) const {
        return (id >= 0 && static_cast<std::size_t>(id) < regionList.size()) ? &regionList[id]
                                                                             : nullptr;
    }

    [[nodiscard]] const std::vector<Region> &getRegions() const {
        return regionList;
    }

    [[nodiscard]] bool contains(int id, const Point &p) const;
    [[nodiscard]] bool containsBox(int id, const BBox &box) const;
    [[nodiscard]] bool overlapsAnyRegion(const BBox &box) const;

    bool clampToRegion(int id, Point &p) const;

    bool pushOutOfRegions(Point &p, const BBox &die) const;

private:
    [[nodiscard]] bool isInsideAnyRegion(const Point &p) const;

    [[nodiscard]] double getEscapeEpsilon() const;

    std::vector<Region> regionList;
};

}  // namespace ktplace
