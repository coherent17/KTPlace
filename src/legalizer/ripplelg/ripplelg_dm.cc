#include "legalizer/ripplelg/ripplelg_dm.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_placementAlgorithm.h"
#include "legalizer/ripplelg/ripplelg_legalizer.h"

#include <utility>

namespace ktplace::ripplelg {

void ripplelgDM::run() {
    RippleLegalizer legalizer(design);
    legalizer.legalize(options);
}

ripplelgDM buildRipplelgDM(const ktDM &db) {
    Design design = workingcopy::copyAllCellDesign(db);
    const std::size_t movable = design.getNumMovable();
    return makeAlgorithm<ripplelgDM>(db, std::move(design), movable);
}

}  // namespace ktplace::ripplelg
