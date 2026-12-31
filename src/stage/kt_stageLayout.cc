#include "stage/kt_stageLayout.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_rowFence.h"

#include <algorithm>
#include <cmath>

namespace ktplace::layout {

namespace {

int getKnownRegion(int region, std::size_t numRegions) {
    return region >= 0 && static_cast<std::size_t>(region) < numRegions ? region : noRegion;
}

BBox getBox(const Vertex &cell) {
    return BBox::of(cell.position.x, cell.position.y, cell.width, cell.height);
}

Row copyRowFrame(const RowInfo &row) {
    return {.coordinate = row.coordinate,
            .height = row.height,
            .sitePitch = row.getPitch(),
            .subrows = {}};
}

}  // namespace

void Cells::add(std::size_t vertexId, const Vertex &cell, int regionId) {
    id.push_back(vertexId);
    x.push_back(cell.position.x);
    y.push_back(cell.position.y);
    width.push_back(cell.width);
    height.push_back(cell.height);
    region.push_back(regionId);
}

std::vector<Point> getMergedPositions(std::span<const double> vertexX,
                                      std::span<const double> vertexY,
                                      std::span<const std::size_t> movedVertices,
                                      std::span<const double> movedX,
                                      std::span<const double> movedY) {
    std::vector<Point> positions;
    positions.reserve(vertexX.size());
    for (std::size_t v = 0; v < vertexX.size(); ++v) {
        positions.emplace_back(vertexX[v], vertexY[v]);
    }
    for (std::size_t i = 0; i < movedVertices.size(); ++i) {
        positions[movedVertices[i]] = Point(movedX[i], movedY[i]);
    }
    return positions;
}

std::vector<Point> SlotLayout::getPositions() const {
    return getMergedPositions(vertexX, vertexY, cells.id, cells.x, cells.y);
}

std::vector<std::size_t> SlotLayout::getSlotOfVertex() const {
    std::vector<std::size_t> slotOf(vertexX.size(), noSlot);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        slotOf[cells.id[i]] = i;
    }
    return slotOf;
}

void SlotLayout::offerFrame(const std::vector<double> &cellX, const std::vector<double> &cellY,
                            const FrameInfo &info) const {
    std::vector<float> xs(vertexX.begin(), vertexX.end());
    std::vector<float> ys(vertexY.begin(), vertexY.end());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        xs[cells.id[i]] = static_cast<float>(cellX[i]);
        ys[cells.id[i]] = static_cast<float>(cellY[i]);
    }
    onFrame(xs, ys, info);
}

std::vector<Point> CellLayout::getPositions() const {
    std::vector<Point> positions;
    positions.reserve(cells.size());
    for (const Cell &cell : cells) {
        positions.push_back(cell.position);
    }
    return positions;
}

std::size_t CellLayout::getNumMovable() const {
    return static_cast<std::size_t>(std::ranges::count(cells, true, &Cell::isMovable));
}

void CellLayout::offerFrame(const std::vector<double> &cellX, const std::vector<double> &cellY,
                            const FrameInfo &info) const {
    const std::vector<float> xs(cellX.begin(), cellX.end());
    const std::vector<float> ys(cellY.begin(), cellY.end());
    onFrame(xs, ys, info);
}

std::vector<Row> copyRows(const std::vector<RowInfo> &rows) {
    std::vector<Row> out;
    out.reserve(rows.size());
    for (const RowInfo &source : rows) {
        Row &row = out.emplace_back(copyRowFrame(source));
        row.subrows.reserve(source.subrows.size());
        for (const SubrowInfo &subrow : source.subrows) {
            row.subrows.push_back(
                {.x = Interval(subrow.getXlo(), subrow.getXhi(source.getPitch()))});
        }
    }
    return out;
}

std::vector<Row> copyFencedRows(const ktDM &db) {
    const std::vector<std::vector<RowPiece>> pieces = db.getFencedSubrows();
    std::vector<Row> out;
    out.reserve(pieces.size());
    for (std::size_t r = 0; r < pieces.size(); ++r) {
        Row &row = out.emplace_back(copyRowFrame(db.getRows()[r]));
        row.subrows.reserve(pieces[r].size());
        for (const RowPiece &piece : pieces[r]) {
            row.subrows.push_back({.x = piece.x, .region = piece.region});
        }
    }
    std::ranges::stable_sort(out, {}, &Row::coordinate);
    return out;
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

PackedLists<SlotPin> packSlotNets(const Graph &graph, const SlotLayout &cells) {
    return packNets(graph, [&, slotOf = cells.getSlotOfVertex()](const Pin &pin) {
        const Point origin = graph.getCell(pin.cellId).position;
        return SlotPin{.slot = slotOf[pin.cellId],
                       .offset = pin.offset,
                       .fixedPosition = Point(origin.x + pin.offset.x, origin.y + pin.offset.y)};
    });
}

SlotLayout copySlotLayout(const ktDM &db) {
    SlotLayout out;
    const Graph &graph = db.getGraph();
    const std::size_t numRegions = db.getConstraints().getNumRegions();
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        out.vertexX.push_back(cell.position.x);
        out.vertexY.push_back(cell.position.y);
        if (cell.isFixed) {
            out.fixedBoxes.push_back(getBox(cell));
        } else if (!cell.isTerminal) {
            out.cells.add(v, cell, getKnownRegion(cell.regionId, numRegions));
        }
    }
    out.nets = packSlotNets(graph, out);
    out.rows = copyFencedRows(db);
    out.die = db.getPlacementDieBox();
    return out;
}

CellLayout copyCellLayout(const ktDM &db) {
    CellLayout out;
    const Graph &graph = db.getGraph();
    const std::size_t numRegions = db.getConstraints().getNumRegions();
    out.cells.reserve(graph.getNumCells());
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        const bool isMovable = !cell.isFixed && !cell.isTerminal;
        out.cells.push_back({.position = cell.position,
                             .width = cell.width,
                             .height = cell.height,
                             .region = getKnownRegion(cell.regionId, numRegions),
                             .isMovable = isMovable});
        if (!isMovable && cell.width > 0.0 && cell.height > 0.0) {
            out.blockages.push_back(getBox(cell));
        }
    }
    out.nets = packNets(graph, [](const Pin &pin) {
        return CellPin{.cellId = pin.cellId, .offset = pin.offset};
    });
    out.rows = copyFencedRows(db);
    out.die = db.getPlacementDieBox();
    return out;
}

}  // namespace ktplace::layout
