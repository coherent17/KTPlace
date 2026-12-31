#include "legalizer/tetris/tetris_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/tetris/tetris_legalizer.h"
#include "stage/kt_stageReport.h"

#include <utility>

namespace ktplace::tetris {

void tetrisDM::run() {
    TetrisLegalizer legalizer(design);
    legalizer.legalize(options);
}

tetrisDM buildTetrisDM(const ktDM &db) {
    Design design = layout::copySlotLayout(db);
    const std::size_t movable = design.cells.size();
    return makeStageModel<tetrisDM>(db, std::move(design), movable);
}

}  // namespace ktplace::tetris
