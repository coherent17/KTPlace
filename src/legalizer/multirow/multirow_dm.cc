#include "legalizer/multirow/multirow_dm.h"

#include "datamodel/kt_dm.h"
#include "legalizer/multirow/multirow_legalizer.h"
#include "util/kt_log.h"


namespace ktplace::multirow {

Solution runMultiRow(const ktDM &db, const MultiRowOptions &options, const ProgressHooks &hooks) {
    Design design = workingcopy::copyAllCellDesign(db);
    workingcopy::reportStart(db, design.getNumMovable(), options);
    ktlog.echo("multi-row legalization ({} cell(s) taller than a row)", db.getMultiRowCells());
    design.onFrame = hooks.onFrame;
    MultiRowLegalizer legalizer(design);
    legalizer.legalize(options);
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::multirow
