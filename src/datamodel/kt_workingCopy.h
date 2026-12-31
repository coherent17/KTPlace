#pragma once

#include "datamodel/kt_configMgr.h"
#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "util/kt_packedLists.h"

#include <cstddef>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace ktplace {

class ktDM;

namespace workingcopy {

inline constexpr int noRegion = constraintMgr::noRegion;
inline constexpr std::size_t noSlot = std::numeric_limits<std::size_t>::max();

struct Subrow {
    Interval x;
    int region = noRegion;
};

struct Row {
    double coordinate = 0.0;
    double height = 0.0;
    double sitePitch = 0.0;
    std::vector<Subrow> subrows;

    [[nodiscard]] double getPitch() const noexcept {
        return sitePitch;
    }
};

struct Cells {
    std::vector<std::size_t> id;
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> width;
    std::vector<double> height;
    std::vector<int> region;

    [[nodiscard]] std::size_t size() const noexcept {
        return id.size();
    }
    void add(std::size_t vertexId, const Vertex &cell, int regionId);
};

struct Cell {
    Point position;
    double width = 0.0;
    double height = 0.0;
    int region = noRegion;
    bool isMovable = false;
};

struct MovableCellPin {
    std::size_t slot = noSlot;
    Point offset;
    Point fixedPosition;
};

struct CellPin {
    std::size_t cellId = 0;
    Point offset;
};

struct MovableCellDesign {
    Cells cells;
    PackedLists<MovableCellPin> nets;
    std::vector<BBox> fixedBoxes;
    std::vector<Row> rows;
    std::vector<double> vertexX;
    std::vector<double> vertexY;
    BBox die;
    FrameHook onFrame;

    [[nodiscard]] std::vector<Point> getPositions() const;
    [[nodiscard]] std::vector<std::size_t> getSlotOfVertex() const;
    void offerFrame(const std::vector<double> &cellX, const std::vector<double> &cellY,
                    const FrameInfo &info) const;
};

struct AllCellDesign {
    std::vector<Cell> cells;
    PackedLists<CellPin> nets;
    std::vector<BBox> blockages;
    std::vector<Row> rows;
    BBox die;
    FrameHook onFrame;

    [[nodiscard]] std::vector<Point> getPositions() const;
    [[nodiscard]] std::size_t getNumMovable() const;
    void offerFrame(const std::vector<double> &cellX, const std::vector<double> &cellY,
                    const FrameInfo &info) const;
};

[[nodiscard]] std::vector<Point> getMergedPositions(std::span<const double> vertexX,
                                                    std::span<const double> vertexY,
                                                    std::span<const std::size_t> movedVertices,
                                                    std::span<const double> movedX,
                                                    std::span<const double> movedY);

void reportCopied(const ktDM &db, Component component, std::size_t movable);

template <ComponentOptionSet Options>
void reportStart(const ktDM &db, std::size_t movable, const Options &options) {
    reportCopied(db, Options::component, movable);
    reportOptions(options);
}

[[nodiscard]] std::vector<Row> copyFencedRows(const ktDM &db);

[[nodiscard]] PackedLists<MovableCellPin> packMovableCellNets(const Graph &graph,
                                                              const MovableCellDesign &cells);
[[nodiscard]] MovableCellDesign copyMovableCellDesign(const ktDM &db);
[[nodiscard]] AllCellDesign copyAllCellDesign(const ktDM &db);

template <typename MakePin>
[[nodiscard]] auto packNets(const Graph &graph, MakePin makePin) {
    using NetPin = std::invoke_result_t<MakePin, const Pin &>;
    PackedLists<NetPin> nets;
    std::vector<NetPin> pins;
    for (std::size_t n = 0; n < graph.getNumNets(); ++n) {
        pins.clear();
        for (const std::size_t pinId : graph.getNetPins(n)) {
            pins.push_back(makePin(graph.getPin(pinId)));
        }
        nets.add(pins);
    }
    return nets;
}

}  // namespace workingcopy
}  // namespace ktplace
