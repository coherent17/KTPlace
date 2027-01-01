#pragma once

#include "datamodel/kt_dm.h"

#include <filesystem>
#include <memory>

namespace ktplace {

[[nodiscard]] bool isLefDefDesign(const std::filesystem::path &directory);

[[nodiscard]] std::unique_ptr<ktDM> readLefDef(const std::filesystem::path &directory);

}  // namespace ktplace
