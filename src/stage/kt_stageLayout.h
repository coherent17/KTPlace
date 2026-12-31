#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"
#include "stage/kt_stage.h"
#include "util/kt_packedLists.h"

#include <cstddef>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace ktplace {

class ktDM;

namespace layout {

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

struct SlotPin {
    std::size_t slot = noSlot;
    Point offset;
    Point fixedPosition;
};

struct CellPin {
    std::size_t cellId = 0;
    Point offset;
};

struct SlotLayout {
    Cells cells;
    PackedLists<SlotPin> nets;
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

struct CellLayout {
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

[[nodiscard]] std::vector<Row> copyRows(const std::vector<RowInfo> &rows);
[[nodiscard]] std::vector<Row> copyFencedRows(const ktDM &db);

[[nodiscard]] bool isStacked(std::span<const Row> rows, std::size_t bottom, std::size_t count);
[[nodiscard]] std::vector<Interval> getBlockedX(const Interval &band, std::span<const BBox> boxes,
                                                double tolerance);
[[nodiscard]] std::vector<Subrow> getFreeSubrows(const Row &row, std::span<const BBox> blockages,
                                                 double tolerance);

[[nodiscard]] PackedLists<SlotPin> packSlotNets(const Graph &graph, const SlotLayout &cells);
[[nodiscard]] SlotLayout copySlotLayout(const ktDM &db);
[[nodiscard]] CellLayout copyCellLayout(const ktDM &db);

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

enum class TieBreak { Above, Below };

template <typename GetDistance, typename IsWorthTrying, typename Visit>
void visitNearestRows(std::size_t numRows, std::size_t firstAbove, TieBreak tieBreak,
                      GetDistance getDistance, IsWorthTrying isWorthTrying, Visit visit) {
    std::size_t above = firstAbove;
    std::size_t below = firstAbove;
    while (above < numRows || below > 0) {
        const bool goUp =
            above < numRows &&
            (below == 0 || getDistance(above) < getDistance(below - 1) ||
             (tieBreak == TieBreak::Above && getDistance(above) == getDistance(below - 1)));
        const std::size_t row = goUp ? above : below - 1;
        if (!isWorthTrying(getDistance(row))) {
            (goUp ? above : below) = goUp ? numRows : 0;
            continue;
        }
        visit(row);
        goUp ? ++above : --below;
    }
}

}  // namespace layout
}  // namespace ktplace
