#include "legalizer/tetris/tetris_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/tetris/tetris_legalizer.h"


namespace ktplace::tetris {

Solution runTetris(const ktDM &db, const TetrisOptions &options, const ProgressHooks &hooks) {
    Design design = workingcopy::copyMovableCellDesign(db);
    workingcopy::reportStart(db, design.cells.size(), options);
    design.onFrame = hooks.onFrame;
    TetrisLegalizer legalizer(design);
    legalizer.legalize(options);
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::tetris
