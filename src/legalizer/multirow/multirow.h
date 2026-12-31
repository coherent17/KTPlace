#pragma once

#include "datamodel/kt_solution.h"
#include "legalizer/multirow/multirow_options.h"

#include <cstddef>
#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::multirow {

[[nodiscard]] Solution runMultiRow(const ktDM &db, const MultiRowOptions &options,
                                   const ProgressHooks &hooks = {});

[[nodiscard]] std::vector<std::size_t> getMacros(const ktDM &db, const MultiRowOptions &options);
[[nodiscard]] Solution legalizeMacros(const ktDM &db, const MultiRowOptions &options);

}  // namespace ktplace::multirow
