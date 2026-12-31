#include "detailPlacer/fastdp/fastdp_dm.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_placementAlgorithm.h"
#include "detailPlacer/fastdp/fastdp_placer.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace ktplace::fastdp {

namespace {

double getSmallestRowHeight(const std::vector<Row> &rows) {
    double height = std::numeric_limits<double>::infinity();
    for (const Row &row : rows) {
        if (row.height > 0.0) {
            height = std::min(height, row.height);
        }
    }
    return std::isfinite(height) ? height : 1.0;
}

std::size_t copyCells(const Graph &graph, double macroHeight, Design &design) {
    const double rowHeight = getSmallestRowHeight(design.rows);
    std::size_t placeable = 0;
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        const bool fixed = cell.isFixed || cell.height > macroHeight;
        const bool tall = cell.height > rowHeight + eps;
        const BBox box = BBox::of(cell.position.x, cell.position.y, cell.width, cell.height);
        design.vertexX.push_back(cell.position.x);
        design.vertexY.push_back(cell.position.y);
        if (fixed || tall) {
            design.fixedBoxes.push_back(box);
        }
        const bool movable = !fixed && !cell.isTerminal;
        placeable += movable ? 1 : 0;
        if (movable && !tall) {
            design.cells.add(v, cell, cell.regionId);
            continue;
        }
        design.tallCells += movable ? 1 : 0;
        if (cell.width > 0.0 && cell.height > 0.0) {
            design.blockages.push_back(box);
        }
    }
    return placeable;
}

}  // namespace

void fastdpDM::run() {
    FastDetailedPlacer placer(design);
    placer.place(options);
}

fastdpDM buildFastdpDM(const ktDM &db) {
    Design design;
    design.rows = workingcopy::copyFencedRows(db);
    const std::size_t placeable = copyCells(db.getGraph(), db.getMacroHeight(), design);
    design.nets = workingcopy::packMovableCellNets(db.getGraph(), design);
    design.die = db.getPlacementDieBox();

    return makeAlgorithm<fastdpDM>(db, std::move(design), placeable);
}

}  // namespace ktplace::fastdp
