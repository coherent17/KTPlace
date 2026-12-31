#include "legalizer/ripplelg/ripplelg_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/ripplelg/ripplelg_legalizer.h"
#include "stage/kt_stageReport.h"

#include <utility>

namespace ktplace::ripplelg {

void ripplelgDM::run() {
    RippleLegalizer legalizer(design);
    legalizer.legalize(options);
}

ripplelgDM buildRipplelgDM(const ktDM &db) {
    Design design;
    layout::copyCellLayout(db, design);
    design.nets = layout::packNets(db.getGraph(), [](const Pin &pin) {
        return NetPin{.cellId = pin.cellId, .offset = pin.offset};
    });
    const std::size_t movable = design.getNumMovable();

    ripplelgDM dm(std::move(design), loadOptions<RipplelgOptions>());
    reportStageBuild(db, movable, dm.getOptions());
    return dm;
}

}  // namespace ktplace::ripplelg
