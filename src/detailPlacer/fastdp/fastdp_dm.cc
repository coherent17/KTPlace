#include "detailPlacer/fastdp/fastdp_dm.h"

#include "datamodel/kt_dm.h"
#include "detailPlacer/fastdp/fastdp_placer.h"

#include <algorithm>
#include <cmath>
#include <limits>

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

void copyCells(const Graph &graph, double macroHeight, Design &design) {
    const double rowHeight = getSmallestRowHeight(design.rows);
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
        if (movable && !tall) {
            design.cells.add(v, cell, cell.regionId);
            continue;
        }
        design.tallCells += movable ? 1 : 0;
        if (cell.width > 0.0 && cell.height > 0.0) {
            design.blockages.push_back(box);
        }
    }
}

}  // namespace

Design buildDesign(const ktDM &db) {
    Design design;
    design.rows = workingcopy::copyFencedRows(db);
    copyCells(db.getGraph(), db.getMacroHeight(), design);
    design.nets = workingcopy::packMovableCellNets(db.getGraph(), design);
    design.die = db.getPlacementDieBox();
    return design;
}

Solution runFastdp(const ktDM &db, const FastdpOptions &options, const ProgressHooks &hooks) {
    Design design = buildDesign(db);
    workingcopy::reportStart(db, design.cells.size() + design.tallCells, options);
    design.onFrame = hooks.onFrame;
    FastDetailedPlacer placer(design);
    placer.place(options);
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::fastdp
