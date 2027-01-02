#pragma once

#include "datamodel/kt_solution.h"

#include <cstddef>
#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::multirow {

[[nodiscard]] Solution placeMacros(const ktDM &db, const std::vector<std::size_t> &macros);
[[nodiscard]] Solution placeMultiRowCells(const ktDM &db, const std::vector<std::size_t> &cells);

}  // namespace ktplace::multirow
