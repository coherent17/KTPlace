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
    Design design = layout::copyCellLayout(db);
    const std::size_t movable = design.getNumMovable();
    return makeStageModel<multirowDM>(db, std::move(design), movable);
}

}  // namespace ktplace::multirow
