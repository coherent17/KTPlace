#include "legalizer/abacus/abacus_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/abacus/abacus_legalizer.h"


namespace ktplace::abacus {

Solution runAbacus(const ktDM &db, const AbacusOptions &options, const ProgressHooks &hooks) {
    Design design = workingcopy::copyMovableCellDesign(db);
    workingcopy::reportStart(db, design.cells.size(), options);
    design.onFrame = hooks.onFrame;
    AbacusLegalizer legalizer(design);
    legalizer.legalize(options);
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::abacus
