#include "legalizer/tetris/tetris_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/tetris/tetris_legalizer.h"
#include "stage/kt_stageReport.h"

#include <utility>

namespace ktplace::tetris {

namespace {

Nets packNets(const Graph &graph, const Design &design) {
    return layout::packNets(graph, [&, slotOf = design.getSlotOfVertex()](const Pin &pin) {
        const Point origin = graph.getCell(pin.cellId).position;
        return NetPin{.slot = slotOf[pin.cellId],
                      .offset = pin.offset,
                      .fixedPosition = Point(origin.x + pin.offset.x, origin.y + pin.offset.y)};
    });
}

}  // namespace

void tetrisDM::run() {
    TetrisLegalizer legalizer(design);
    legalizer.legalize(options);
}

tetrisDM buildTetrisDM(const ktDM &db) {
    Design design;
    layout::copySlotLayout(db, design);
    design.nets = packNets(db.getGraph(), design);
    const std::size_t movable = design.cells.size();

    tetrisDM dm(std::move(design), loadOptions<TetrisOptions>());
    reportStageBuild(db, movable, dm.getOptions());
    return dm;
}

}  // namespace ktplace::tetris
