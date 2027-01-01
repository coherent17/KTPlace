#include "visualization/kt_png.h"

#include "visualization/kt_frame.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <oneapi/tbb/parallel_for.h>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <zlib.h>

namespace ktplace {

namespace {

using Bytes = std::vector<std::uint8_t>;

void putBigEndian(Bytes &out, std::size_t value) {
    for (const int shift : {24, 16, 8, 0}) {
        out.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

void putChunk(Bytes &out, std::string_view type, const Bytes &data) {
    putBigEndian(out, data.size());
    const std::size_t start = out.size();
    out.insert(out.end(), type.begin(), type.end());
    out.insert(out.end(), data.begin(), data.end());
    putBigEndian(out, crc32(0L, out.data() + start, static_cast<uInt>(out.size() - start)));
}

struct Band {
    std::size_t length = 0;
    uLong checksum = 0;
    std::optional<Bytes> deflated;
};

std::optional<Bytes> getDeflated(Bytes &raw, bool isLast) {
    constexpr int level = 6;
    constexpr int rawDeflate = -15;
    constexpr int memoryLevel = 8;
    z_stream stream{};
    if (deflateInit2(&stream, level, Z_DEFLATED, rawDeflate, memoryLevel, Z_DEFAULT_STRATEGY) !=
        Z_OK) {
        return std::nullopt;
    }
    Bytes out(deflateBound(&stream, static_cast<uLong>(raw.size())) + 64);
    stream.next_in = raw.data();
    stream.avail_in = static_cast<uInt>(raw.size());
    stream.next_out = out.data();
    stream.avail_out = static_cast<uInt>(out.size());
    const int status = deflate(&stream, isLast ? Z_FINISH : Z_FULL_FLUSH);
    const bool isDone = status == (isLast ? Z_STREAM_END : Z_OK) && stream.avail_in == 0;
    out.resize(stream.total_out);
    deflateEnd(&stream);
    return isDone ? std::optional(std::move(out)) : std::nullopt;
}

Bytes getScanlines(const Image &image, std::size_t first, std::size_t last) {
    static_assert(sizeof(Rgb) == 3);
    const auto width = static_cast<std::size_t>(image.width);
    Bytes raw;
    raw.reserve((last - first) * (width * sizeof(Rgb) + 1));
    for (std::size_t y = first; y < last; ++y) {
        const std::span line = std::as_bytes(std::span(image.pixels).subspan(y * width, width));
        raw.push_back(0);
        std::ranges::transform(line, std::back_inserter(raw), [](std::byte channel) {
            return std::to_integer<std::uint8_t>(channel);
        });
    }
    return raw;
}

}  // namespace

bool writePng(const std::string &path, const Image &image) {
    constexpr std::size_t maxBands = 64;
    if (image.pixels.empty()) {
        return false;
    }
    const auto numLines = static_cast<std::size_t>(image.height);
    std::vector<Band> bands(std::min(numLines, maxBands));
    tbb::parallel_for(std::size_t{0}, bands.size(), [&](std::size_t i) {
        Bytes raw =
            getScanlines(image, numLines * i / bands.size(), numLines * (i + 1) / bands.size());
        bands[i] = {.length = raw.size(),
                    .checksum = adler32(1L, raw.data(), static_cast<uInt>(raw.size())),
                    .deflated = getDeflated(raw, i + 1 == bands.size())};
    });
    if (!std::ranges::all_of(bands, [](const Band &band) {
            return band.deflated.has_value();
        })) {
        return false;
    }

    Bytes data{0x78, 0x9c};
    uLong checksum = adler32(0L, nullptr, 0);
    for (const Band &band : bands) {
        data.insert(data.end(), band.deflated->begin(), band.deflated->end());
        checksum = adler32_combine(checksum, band.checksum, static_cast<z_off_t>(band.length));
    }
    putBigEndian(data, checksum);

    Bytes header;
    putBigEndian(header, static_cast<std::size_t>(image.width));
    putBigEndian(header, numLines);
    header.insert(header.end(), {8, 2, 0, 0, 0});

    Bytes png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    putChunk(png, "IHDR", header);
    putChunk(png, "IDAT", data);
    putChunk(png, "IEND", {});

    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
    out.close();
    return out.good();
}

}  // namespace ktplace
