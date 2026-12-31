#include "globalPlacer/ntuplace1/ntuplace1_dm.h"

#include "datamodel/kt_die.h"
#include "datamodel/kt_dm.h"
#include "globalPlacer/ntuplace1/ntuplace1_placer.h"
#include "stage/kt_stageLayout.h"
#include "stage/kt_stageReport.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

namespace ktplace::ntuplace1 {

namespace {

constexpr std::uint32_t noIndex = 0xFFFFFFFFu;

void collectCells(const Graph &graph, Design &design) {
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &vert = graph.getCell(v);
        design.vertexX.push_back(vert.position.x);
        design.vertexY.push_back(vert.position.y);
        if (vert.isFixed || vert.isTerminal) {
            if (vert.width > 0.0 && vert.height > 0.0) {
                design.fixedRects.push_back(
                    BBox::of(vert.position.x, vert.position.y, vert.width, vert.height));
            }
            continue;
        }
        Cells &cells = design.cells;
        cells.id.push_back(v);
        cells.width.push_back(vert.width);
        cells.height.push_back(vert.height);
        cells.area.push_back(vert.width * vert.height);
        cells.region.push_back(vert.regionId);
        cells.x.push_back(vert.position.x);
        cells.y.push_back(vert.position.y);
    }
}

void collectHyperNets(const Graph &graph, Design &design) {
    const Cells &cells = design.cells;
    std::vector<std::uint32_t> indexOf(graph.getNumCells(), noIndex);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        indexOf[cells.id[i]] = static_cast<std::uint32_t>(i);
    }
    design.cellNets.assign(cells.size(), {});
    std::vector<std::size_t> lastNet(cells.size(), std::numeric_limits<std::size_t>::max());
    for (std::size_t v = 0; v < graph.getNumNets(); ++v) {
        HyperNet n;
        for (const std::size_t pinId : graph.getNetPins(v)) {
            const Pin &e = graph.getPin(pinId);
            if (indexOf[e.cellId] != noIndex) {
                const std::uint32_t c = indexOf[e.cellId];
                if (lastNet[c] != v) {
                    lastNet[c] = v;
                    n.cells.push_back(c);
                }
                continue;
            }
            const Vertex &pin = graph.getCell(e.cellId);
            const double px = pin.position.x + e.offset.x;
            const double py = pin.position.y + e.offset.y;
            n.fixedPinBox.extend(px, py);
            ++n.fixedPins;
        }
        if (n.cells.empty() || n.cells.size() + n.fixedPins < 2) {
            continue;
        }
        const auto id = static_cast<std::uint32_t>(design.hyperNets.size());
        for (const std::uint32_t c : n.cells) {
            design.cellNets[c].push_back(id);
        }
        design.hyperNets.push_back(std::move(n));
    }
}

void collectRows(const std::vector<RowInfo> &rows, Design &design) {
    design.rowBox = BBox::getEmpty();
    for (const RowInfo &r : rows) {
        for (const SubrowInfo &s : r.subrows) {
            const BBox rr(Point(s.getXlo(), r.coordinate),
                          Point(s.getXhi(r.getPitch()), r.coordinate + r.height));
            if (rr.upperRight.x <= rr.lowerLeft.x) {
                continue;
            }
            design.rowRects.push_back(rr);
            design.rowBox.extend(rr);
        }
    }
    if (design.rowRects.empty()) {
        design.rowBox = design.die;
    }
    std::stable_sort(design.rowRects.begin(), design.rowRects.end(),
                     [](const BBox &a, const BBox &b) {
                         return a.lowerLeft.y < b.lowerLeft.y;
                     });
    design.maxRowH = 0.0;
    for (const BBox &r : design.rowRects) {
        design.maxRowH = std::max(design.maxRowH, r.getHeight());
    }
}

}  // namespace

std::vector<Point> Design::getPositions() const {
    return layout::getMergedPositions(vertexX, vertexY, cells.id, cells.x, cells.y);
}

void ntuplace1DM::run() {
    RatioPlacer placer(design);
    placer.place(options);
}

ntuplace1DM buildNtuplace1DM(const ktDM &db) {
    Design design;
    const Graph &graph = db.getGraph();
    collectCells(graph, design);
    collectHyperNets(graph, design);
    design.die = db.getPlacementDieBox();
    collectRows(db.getRows(), design);
    design.fences = db.getConstraints();
    const std::size_t movable = design.cells.size();

    ntuplace1DM dm(std::move(design), loadOptions<Ntuplace1Options>());
    reportStageBuild(db, movable, dm.getOptions());
    return dm;
}

}  // namespace ktplace::ntuplace1
