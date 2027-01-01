#pragma once

#include <optional>
#include <string>

namespace ktplace {

[[nodiscard]] std::optional<std::string> readGzipFile(const std::string &path);

}
