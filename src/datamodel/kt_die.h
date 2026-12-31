#pragma once

#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace ktplace {

struct SubrowInfo {
    double originX = 0.0;
    double numSites = 0.0;

    [[nodiscard]] double getXlo() const {
        return originX;
    }
    [[nodiscard]] double getXhi(double spacing) const {
        return originX + numSites * spacing;
    }
};

struct RowInfo {
    double coordinate = 0.0;
    double height = 0.0;
    double sitewidth = 0.0;
    double sitespacing = 0.0;

    [[nodiscard]] double getPitch() const {
        return (sitespacing > 0.0) ? sitespacing : sitewidth;
    }

    std::vector<SubrowInfo> subrows;

    [[nodiscard]] double getXlo() const {
        return subrows.empty() ? 0.0 : subrows.front().getXlo();
    }
    [[nodiscard]] double getXhi() const {
        double hi = 0.0;
        for (const SubrowInfo &sr : subrows) {
            hi = std::max(hi, sr.getXhi(getPitch()));
        }
        return hi;
    }
};

class DieInfo {
public:
    void setDieArea(const BBox &box);
    [[nodiscard]] const BBox &getDieArea() const {
        return area;
    }

    [[nodiscard]] std::size_t addRow(double coordinate, double height, double sitewidth,
                                     double sitespacing);
    [[nodiscard]] std::size_t addSubrow(std::size_t rowId, double originX, double numSites);

    [[nodiscard]] const std::vector<RowInfo> &getRows() const;
    [[nodiscard]] std::size_t getNumRows() const;

    void clear();

private:
    BBox area;
    std::vector<RowInfo> rows;
};

[[nodiscard]] BBox getPlacementDieBox(const DieInfo &die, const Graph &graph);

}  // namespace ktplace
