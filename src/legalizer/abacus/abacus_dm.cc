#include "legalizer/abacus/abacus_dm.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_placementAlgorithm.h"
#include "legalizer/abacus/abacus_legalizer.h"

#include <utility>

namespace ktplace::abacus {

void abacusDM::run() {
    AbacusLegalizer legalizer(design);
    legalizer.legalize(options);
}

abacusDM buildAbacusDM(const ktDM &db) {
    Design design = workingcopy::copyMovableCellDesign(db);
    const std::size_t movable = design.cells.size();
    return makeAlgorithm<abacusDM>(db, std::move(design), movable);
}

}  // namespace ktplace::abacus
