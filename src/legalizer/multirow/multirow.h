#pragma once

#include "datamodel/kt_solution.h"

#include <cstddef>
#include <vector>

namespace ktplace {
class ktDM;
}

namespace ktplace::multirow {

[[nodiscard]] Solution placeTallCells(const ktDM &db, std::vector<std::size_t> cells);

}  // namespace ktplace::multirow
