#include "legalizer/ripplelg/ripplelg_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/ripplelg/ripplelg_legalizer.h"


namespace ktplace::ripplelg {

Solution runRipplelg(const ktDM &db, const RipplelgOptions &options, const ProgressHooks &hooks) {
    Design design = workingcopy::copyAllCellDesign(db);
    workingcopy::reportStart(db, design.getNumMovable(), options);
    design.onFrame = hooks.onFrame;
    RippleLegalizer legalizer(design);
    legalizer.legalize(options);
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::ripplelg
