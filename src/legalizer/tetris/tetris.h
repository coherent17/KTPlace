#pragma once

#include "datamodel/kt_solution.h"
#include "legalizer/tetris/tetris_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::tetris {

[[nodiscard]] Solution runTetris(const ktDM &db, const TetrisOptions &options,
                                 const ProgressHooks &hooks = {});

}  // namespace ktplace::tetris
