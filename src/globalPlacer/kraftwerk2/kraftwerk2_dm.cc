#include "globalPlacer/kraftwerk2/kraftwerk2_dm.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_placementAlgorithm.h"
#include "globalPlacer/kraftwerk2/kraftwerk2_placer.h"
#include "util/kt_log.h"

#include <cstddef>
#include <utility>

namespace ktplace::kraftwerk2 {

void kraftwerk2DM::run() {
    Kraftwerk2Placer placer(design);
    placer.place(options);
}

kraftwerk2DM buildKraftwerk2DM(const ktDM &db) {
    Design design{workingcopy::copyMovableCellDesign(db), {}};
    for (std::size_t n = 0; n < db.getGraph().getNumNets(); ++n) {
        design.netWeight.push_back(db.getGraph().getNet(n).weight);
    }
    if (db.hasFences()) {
        ktlog.warning("Kraftwerk2 does not model fence regions; legalization enforces them");
    }
    const std::size_t movable = design.cells.size();
    return makeAlgorithm<kraftwerk2DM>(db, std::move(design), movable);
}

}  // namespace ktplace::kraftwerk2
