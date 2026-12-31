#pragma once

#include "datamodel/kt_dm.h"
#include "datamodel/kt_optionDb.h"
#include "util/kt_log.h"

#include <cstddef>
#include <string>
#include <utility>

namespace ktplace {

template <ComponentOptionSet Options>
void reportStageBuild(const ktDM &db, std::size_t movable, const Options &options) {
    ktlog.beginStep(std::string(toString(Options::component)));
    ktlog.echo(
        "database built from ktDM {:08x}: {} cells ({} movable, {} fixed), {} nets, {} pins, {} "
        "rows",
        db.getChecksum(), db.getNumCells(), movable, db.getNumCells() - movable, db.getNumNets(),
        db.getNumPins(), db.getNumRows());
    reportOptions(options);
}

template <typename Model, typename Design>
[[nodiscard]] Model makeStageModel(const ktDM &db, Design design, std::size_t movable) {
    Model model(std::move(design), loadOptions<typename Model::OptionSet>());
    reportStageBuild(db, movable, model.getOptions());
    return model;
}

}  // namespace ktplace
