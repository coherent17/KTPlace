#include "legalizer/multirow/multirow_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/multirow/multirow_legalizer.h"
#include "stage/kt_stageReport.h"

#include <utility>

namespace ktplace::multirow {

void multirowDM::run() {
    MultiRowLegalizer legalizer(design);
    legalizer.legalize(options);
}

multirowDM buildMultiRowDM(const ktDM &db) {
    Design design;
    layout::copyCellLayout(db, design);
    design.nets = layout::packNets(db.getGraph(), [](const Pin &pin) {
        return NetPin{.cellId = pin.cellId, .offset = pin.offset};
    });
    const std::size_t movable = design.getNumMovable();

    multirowDM dm(std::move(design), loadOptions<MultiRowOptions>());
    reportStageBuild(db, movable, dm.getOptions());
    return dm;
}

}  // namespace ktplace::multirow
