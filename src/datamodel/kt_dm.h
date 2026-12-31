#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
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

    void setConstraints(ConstraintMgr fences);

    [[nodiscard]] Solution getSolution() const;
    void setSolution(const Solution &solution);

    void markIoPin(const std::string &name);
    [[nodiscard]] std::size_t addCell(const std::string &name, double width, double height,
                                      bool isTerminal = false);
    [[nodiscard]] bool hasCell(const std::string &name) const;
    [[nodiscard]] std::size_t getCellId(const std::string &name) const;
    [[nodiscard]] std::size_t getNumCells() const;
    [[nodiscard]] std::size_t getNumTerminals() const;
    [[nodiscard]] std::size_t getNumMovableCells() const;
    [[nodiscard]] std::vector<std::size_t> getMovableCells() const;
    [[nodiscard]] std::vector<BBox> getFixedCellBoxes() const;
    [[nodiscard]] std::vector<BBox> getFixedCellAndIoPinBoxes() const;

    [[nodiscard]] std::size_t addNet(const std::string &name, double weight = 1.0);
    [[nodiscard]] bool hasNet(const std::string &name) const;
    [[nodiscard]] std::size_t getNetId(const std::string &name) const;
    [[nodiscard]] std::size_t getNumNets() const;

    [[nodiscard]] std::size_t addPin(const std::string &cellName, const std::string &netName,
                                     const Point &offset, bool isInput);
    [[nodiscard]] std::size_t getNumPins() const;

    void setCellPosition(std::size_t cellId, const Point &position);
    void setCellPosition(const std::string &cellName, const Point &position);
    [[nodiscard]] Point getCellPosition(std::size_t cellId) const;
    [[nodiscard]] Point getCellPosition(const std::string &cellName) const;

    void setCellFixed(std::size_t cellId, bool fixed);
    void setCellFixed(const std::string &cellName, bool fixed);

    [[nodiscard]] std::size_t addRow(double coordinate, double height, double sitewidth,
                                     double sitespacing);
    [[nodiscard]] std::size_t addSubrow(std::size_t rowId, double originX, double numSites);
    [[nodiscard]] std::size_t getNumRows() const;
    [[nodiscard]] const std::vector<RowInfo> &getRows() const;

    [[nodiscard]] const DieInfo &getDie() const {
        return dieInfo;
    }

    void setDieArea(const BBox &box);

    [[nodiscard]] BBox getPlacementDieBox() const;

    [[nodiscard]] std::size_t getMultiRowCells() const;
    [[nodiscard]] double getRowHeight() const;
    [[nodiscard]] double getMacroHeight() const;
    [[nodiscard]] std::vector<Row> getFencedRows() const;
    [[nodiscard]] int getRegionOf(std::size_t cellId) const;

    [[nodiscard]] Graph &getGraph() {
        return graph;
    }
    [[nodiscard]] const Graph &getGraph() const {
        return graph;
    }

    void clear();

    struct Utilisation {
        double cellArea = 0.0;
        double fixedArea = 0.0;
        double rowArea = 0.0;
        double rowHeight = 0.0;
        std::size_t multiRow = 0;
        std::size_t cells = 0;
    };

    void report() const;
    void reportStatistics() const;
    void reportUtilisation() const;

    [[nodiscard]] std::uint32_t getChecksum() const;

private:
    [[nodiscard]] std::pair<std::size_t, std::size_t> getStats() const;
    [[nodiscard]] Utilisation measureUtilisation() const;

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
};

struct RoutingDemand {
    std::size_t nx = 0;
    std::size_t ny = 0;
    Point origin;
    double binW = 1.0;
    double binH = 1.0;
    std::vector<float> demand;
    std::size_t nets = 0;
    float peak = 0.0F;
    std::size_t peakBin = 0;
    float mean = 0.0F;
    float p99 = 0.0F;
    double hotShare = 0.0;

    [[nodiscard]] float at(std::size_t ix, std::size_t iy) const {
        return demand[iy * nx + ix];
    }
};

[[nodiscard]] RoutingDemand getRoutingDemand(std::span<const std::uint32_t> netPinStart,
                                             std::span<const std::uint32_t> pinCell,
                                             std::span<const float> pinDx,
                                             std::span<const float> pinDy, std::span<const float> x,
                                             std::span<const float> y, const BBox &die,
                                             std::size_t binsAcross);

}  // namespace ktplace
