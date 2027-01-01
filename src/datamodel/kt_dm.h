#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"

#include <cstddef>
#include <cstdint>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace {

class ktDM {
public:
    ktDM() = default;

    ktDM(const ktDM &) = delete;
    ktDM &operator=(const ktDM &) = delete;

    [[nodiscard]] const ConstraintMgr &getConstraints() const;
    [[nodiscard]] bool hasFences() const;

    struct Defect {
        std::string what;
        std::size_t count = 0;
    };

    [[nodiscard]] std::vector<Defect> getDefects() const;

    void checkPlacement() const;

    [[nodiscard]] double getHpwl() const;
    [[nodiscard]] double getHpwl(const Solution &solution) const;

    int addFence(std::string name, std::vector<BBox> boxes);
    std::size_t addCellsToFence(int fence, std::span<const std::uint32_t> cells);

    [[nodiscard]] Solution getSolution() const;
    void setSolution(const Solution &solution);

    std::size_t addCell(std::string_view name, double width, double height,
                        bool isTerminal = false);
    [[nodiscard]] std::size_t getCellId(std::string_view name) const;
    [[nodiscard]] std::size_t getNumCells() const;
    [[nodiscard]] std::size_t getNumTerminals() const;
    [[nodiscard]] std::size_t getNumMovableCells() const;
    [[nodiscard]] std::vector<std::size_t> getMovableCells() const;
    [[nodiscard]] double getMovableArea() const;
    [[nodiscard]] std::vector<BBox> getFixedCellBoxes() const;
    [[nodiscard]] std::vector<BBox> getFixedCellAndIoPinBoxes() const;

    std::size_t addNet(std::string_view name, double weight = 1.0);
    [[nodiscard]] std::size_t getNetId(std::string_view name) const;
    [[nodiscard]] std::size_t getNumNets() const;

    std::size_t addPin(std::string_view cellName, std::string_view netName, const Point &offset);
    [[nodiscard]] std::size_t getNumPins() const;

    void setCellPosition(std::size_t cellId, const Point &position);
    void setCellPosition(std::string_view cellName, const Point &position);
    [[nodiscard]] Point getCellPosition(std::size_t cellId) const;
    [[nodiscard]] Point getCellPosition(std::string_view cellName) const;

    void setCellFixed(std::size_t cellId, bool fixed);
    void setCellFixed(std::string_view cellName, bool fixed);

    std::size_t addRow(double coordinate, double height, double sitewidth, double sitespacing);
    std::size_t addSubrow(std::size_t rowId, double originX, double numSites);
    [[nodiscard]] std::size_t getNumRows() const;
    [[nodiscard]] const std::vector<RowInfo> &getRows() const;

    [[nodiscard]] const DieInfo &getDie() const {
        return dieInfo;
    }

    void setDieArea(const BBox &box);

    [[nodiscard]] BBox getPlacementDieBox() const;

    [[nodiscard]] double getRowHeight() const;
    [[nodiscard]] std::vector<std::size_t> getCellsTallerThan(std::size_t rows) const;
    [[nodiscard]] std::vector<Row> getFencedRows() const;
    [[nodiscard]] std::vector<RowSegment> getRowSegments() const;
    [[nodiscard]] double getFreeRowArea() const;
    [[nodiscard]] std::vector<double> getFreeRowAreaByRegion() const;
    [[nodiscard]] int getRegionOf(std::size_t cellId) const;

    [[nodiscard]] Graph &getGraph() {
        return graph;
    }
    [[nodiscard]] const Graph &getGraph() const {
        return graph;
    }

    void report() const;
    void reportStatistics() const;
    void reportUtilisation() const;
    void reportFences() const;

    [[nodiscard]] std::uint32_t getChecksum() const;

private:
    [[nodiscard]] std::vector<Defect> getLegalityCounts() const;

    Graph graph;
    DieInfo dieInfo;
    ConstraintMgr fences;
};

struct NetlistPins {
    std::vector<std::uint32_t> netPinStart;
    std::vector<std::uint32_t> pinCell;
    std::vector<float> pinDx;
    std::vector<float> pinDy;

    [[nodiscard]] static NetlistPins of(const Graph &graph);

    [[nodiscard]] std::size_t getNumNets() const {
        return netPinStart.size() - 1;
    }
    [[nodiscard]] std::ranges::iota_view<std::uint32_t, std::uint32_t> getPinsOf(
        std::size_t net) const {
        return std::views::iota(netPinStart[net], netPinStart[net + 1]);
    }
    [[nodiscard]] BBox getNetBox(std::size_t net, std::span<const float> x,
                                 std::span<const float> y) const;
};

struct HeatMap {
    std::size_t nx = 0;
    std::size_t ny = 0;
    Point origin;
    double binSize = 1.0;
    std::vector<float> values;
    float peak = 0.0F;
    float mean = 0.0F;
    float p99 = 0.0F;

    [[nodiscard]] static HeatMap of(const BBox &die, std::size_t binsAcross);
    void measure();

    [[nodiscard]] float at(std::size_t ix, std::size_t iy) const {
        return values[iy * nx + ix];
    }
    [[nodiscard]] Point getBin(const Point &place) const {
        return Point((place.x - origin.x) / binSize, (place.y - origin.y) / binSize);
    }
};

[[nodiscard]] HeatMap getRoutingDemand(const NetlistPins &pins, std::span<const float> x,
                                       std::span<const float> y, const BBox &die,
                                       std::size_t binsAcross);

}  // namespace ktplace
