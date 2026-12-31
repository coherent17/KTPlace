#include "globalPlacer/kraftwerk2/kraftwerk2_dm.h"

#include "datamodel/kt_dm.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_placer.h"
#include "util/kt_log.h"

#include <cstddef>

namespace ktplace::kraftwerk2 {

Solution runKraftwerk2(const ktDM &db, const Kraftwerk2Options &options,
                       const ProgressHooks &hooks) {
    Design design{workingcopy::copyMovableCellDesign(db), {}};
    for (std::size_t n = 0; n < db.getGraph().getNumNets(); ++n) {
        design.netWeight.push_back(db.getGraph().getNet(n).weight);
    }
    if (db.hasFences()) {
        ktlog.warning("Kraftwerk2 does not model fence regions; legalization enforces them");
    }
    workingcopy::reportStart(db, design.cells.size(), options);
    design.onFrame = hooks.onFrame;
    Kraftwerk2Placer placer(design);
    placer.place(options);
    return {.positions = design.getPositions()};
}

}  // namespace ktplace::kraftwerk2
