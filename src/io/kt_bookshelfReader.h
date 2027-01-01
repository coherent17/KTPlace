#pragma once

#include "datamodel/kt_dm.h"

#include <filesystem>
#include <memory>

namespace ktplace {

[[nodiscard]] bool isBookshelfDesign(const std::filesystem::path &directory);

[[nodiscard]] std::unique_ptr<ktDM> readBookshelf(const std::filesystem::path &directory);

}  // namespace ktplace
