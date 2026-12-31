#include "legalizer/multirow/multirow_dm.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_placementAlgorithm.h"
#include "legalizer/multirow/multirow_legalizer.h"

#include <utility>

namespace ktplace::multirow {

void multirowDM::run() {
    MultiRowLegalizer legalizer(design);
    legalizer.legalize(options);
}

multirowDM buildMultiRowDM(const ktDM &db) {
    Design design = workingcopy::copyAllCellDesign(db);
    const std::size_t movable = design.getNumMovable();
    return makeAlgorithm<multirowDM>(db, std::move(design), movable);
}

}  // namespace ktplace::multirow
