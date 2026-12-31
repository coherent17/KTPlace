#pragma once

#include "datamodel/kt_solution.h"
#include "detailPlacer/fastdp/fastdp_options.h"

namespace ktplace {
class ktDM;
}

namespace ktplace::fastdp {

[[nodiscard]] Solution runFastdp(const ktDM &db, const FastdpOptions &options,
                                 const ProgressHooks &hooks = {});

}  // namespace ktplace::fastdp
