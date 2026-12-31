#include "datamodel/kt_workingCopy.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_rowFence.h"
#include "util/kt_log.h"

#include <algorithm>
#include <string>

namespace ktplace::workingcopy {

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

std::vector<Point> MovableCellDesign::getPositions() const {
    return getMergedPositions(vertexX, vertexY, cells.id, cells.x, cells.y);
}

std::vector<std::size_t> MovableCellDesign::getSlotOfVertex() const {
    std::vector<std::size_t> slotOf(vertexX.size(), noSlot);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        slotOf[cells.id[i]] = i;
    }
    return slotOf;
}

void MovableCellDesign::offerFrame(const std::vector<double> &cellX,
                                   const std::vector<double> &cellY, const FrameInfo &info) const {
    std::vector<float> xs(vertexX.begin(), vertexX.end());
    std::vector<float> ys(vertexY.begin(), vertexY.end());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        xs[cells.id[i]] = static_cast<float>(cellX[i]);
        ys[cells.id[i]] = static_cast<float>(cellY[i]);
    }
    onFrame(xs, ys, info);
}

std::vector<Point> AllCellDesign::getPositions() const {
    std::vector<Point> positions;
    positions.reserve(cells.size());
    for (const Cell &cell : cells) {
        positions.push_back(cell.position);
    }
    return positions;
}

std::size_t AllCellDesign::getNumMovable() const {
    return static_cast<std::size_t>(std::ranges::count(cells, true, &Cell::isMovable));
}

void AllCellDesign::offerFrame(const std::vector<double> &cellX, const std::vector<double> &cellY,
                               const FrameInfo &info) const {
    const std::vector<float> xs(cellX.begin(), cellX.end());
    const std::vector<float> ys(cellY.begin(), cellY.end());
    onFrame(xs, ys, info);
}

void reportCopied(const ktDM &db, Component component, std::size_t movable) {
    ktlog.beginStep(std::string(toString(component)));
    ktlog.echo(
        "database built from ktDM {:08x}: {} cells ({} movable, {} fixed), {} nets, {} pins, {} "
        "rows",
        db.getChecksum(), db.getNumCells(), movable, db.getNumCells() - movable, db.getNumNets(),
        db.getNumPins(), db.getNumRows());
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

PackedLists<MovableCellPin> packMovableCellNets(const Graph &graph,
                                                const MovableCellDesign &cells) {
    return packNets(graph, [&, slotOf = cells.getSlotOfVertex()](const Pin &pin) {
        const Point origin = graph.getCell(pin.cellId).position;
        return MovableCellPin{
            .slot = slotOf[pin.cellId],
            .offset = pin.offset,
            .fixedPosition = Point(origin.x + pin.offset.x, origin.y + pin.offset.y)};
    });
}

MovableCellDesign copyMovableCellDesign(const ktDM &db) {
    MovableCellDesign out;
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
    out.nets = packMovableCellNets(graph, out);
    out.rows = copyFencedRows(db);
    out.die = db.getPlacementDieBox();
    return out;
}

AllCellDesign copyAllCellDesign(const ktDM &db) {
    AllCellDesign out;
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

}  // namespace ktplace::workingcopy
