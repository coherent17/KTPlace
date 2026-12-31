#pragma once

#include <string_view>

namespace ktplace {

[[nodiscard]] bool isGlobMatch(std::string_view pattern, std::string_view text);

}  // namespace ktplace
