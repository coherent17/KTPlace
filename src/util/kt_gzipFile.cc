#include "util/kt_gzipFile.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <zlib.h>

namespace ktplace {

std::optional<std::string> readGzipFile(const std::string &path) {
    constexpr std::size_t smallestRead = std::size_t{1} << 20;
    constexpr std::size_t largestRead = std::size_t{1} << 30;
    gzFile file = gzopen((path + ".gz").c_str(), "rb");
    if (file == nullptr) {
        file = gzopen(path.c_str(), "rb");
    }
    if (file == nullptr) {
        return std::nullopt;
    }
    (void)gzbuffer(file, smallestRead);
    std::string text;
    int got = 0;
    do {
        const std::size_t size = text.size();
        const std::size_t wanted = std::clamp(size, smallestRead, largestRead);
        text.resize_and_overwrite(size + wanted, [&](char *data, std::size_t) {
            got = gzread(file, data + size, static_cast<unsigned>(wanted));
            return size + static_cast<std::size_t>(std::max(got, 0));
        });
    } while (got > 0);
    if (gzclose(file) != Z_OK || got < 0) {
        throw std::runtime_error(std::format("{} is damaged or cut short", path));
    }
    return text;
}

}  // namespace ktplace
