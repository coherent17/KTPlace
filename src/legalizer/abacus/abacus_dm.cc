#include "legalizer/abacus/abacus_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/abacus/abacus_legalizer.h"
#include "stage/kt_stageReport.h"

#include <utility>

namespace ktplace::abacus {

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

void abacusDM::run() {
    AbacusLegalizer legalizer(design);
    legalizer.legalize(options);
}

abacusDM buildAbacusDM(const ktDM &db) {
    Design design;
    layout::copySlotLayout(db, design);
    design.nets = packNets(db.getGraph(), design);
    const std::size_t movable = design.cells.size();

    abacusDM dm(std::move(design), loadOptions<AbacusOptions>());
    reportStageBuild(db, movable, dm.getOptions());
    return dm;
}

}  // namespace ktplace::abacus
