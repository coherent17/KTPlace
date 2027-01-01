#include "visualization/kt_gif.h"

#include "visualization/kt_frame.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

constexpr int bitsPerPixel = 8;
constexpr std::size_t maxColours = std::size_t{1} << bitsPerPixel;
constexpr int maxCodeBits = 12;
constexpr std::uint32_t maxCodes = 1U << maxCodeBits;

class BitWriter {
public:
    void put(std::uint32_t code, int bits) {
        pending |= static_cast<std::uint64_t>(code) << pendingBits;
        pendingBits += bits;
        while (pendingBits >= 8) {
            bytes.push_back(static_cast<std::uint8_t>(pending));
            pending >>= 8;
            pendingBits -= 8;
        }
    }

    [[nodiscard]] std::vector<std::uint8_t> finish() {
        if (pendingBits > 0) {
            bytes.push_back(static_cast<std::uint8_t>(pending));
        }
        return std::move(bytes);
    }

private:
    std::vector<std::uint8_t> bytes;
    std::uint64_t pending = 0;
    int pendingBits = 0;
};

class CodeTable {
public:
    CodeTable() {
        clear();
    }
    void clear() {
        std::ranges::fill(entries, empty);
    }
    [[nodiscard]] std::uint32_t &at(std::uint32_t prefix, std::uint32_t pixel) {
        const std::uint32_t key = (prefix << 8) | pixel;
        std::uint32_t slot = (key * 2654435761U) >> (32 - slotBits);
        while (entries[slot] != empty && (entries[slot] >> maxCodeBits) != key) {
            slot = (slot + 1) & (entries.size() - 1);
        }
        return entries[slot];
    }
    [[nodiscard]] static bool isFree(std::uint32_t entry) {
        return entry == empty;
    }
    [[nodiscard]] static std::uint32_t getCode(std::uint32_t entry) {
        return entry & (maxCodes - 1);
    }
    [[nodiscard]] static std::uint32_t pack(std::uint32_t prefix, std::uint32_t pixel,
                                            std::uint32_t code) {
        return (((prefix << 8) | pixel) << maxCodeBits) | code;
    }

private:
    static constexpr int slotBits = 14;
    static constexpr std::uint32_t empty = 0xffffffffU;
    std::vector<std::uint32_t> entries = std::vector<std::uint32_t>(std::size_t{1} << slotBits);
};

std::vector<std::uint8_t> getSubBlocks(std::span<const std::uint8_t> data) {
    constexpr std::size_t maxBlock = 255;
    std::vector<std::uint8_t> out;
    out.reserve(data.size() + data.size() / maxBlock + 2);
    while (!data.empty()) {
        const auto block = data.first(std::min(maxBlock, data.size()));
        out.push_back(static_cast<std::uint8_t>(block.size()));
        out.insert(out.end(), block.begin(), block.end());
        data = data.subspan(block.size());
    }
    out.push_back(0);
    return out;
}

void putBytes(std::ofstream &out, std::initializer_list<int> values) {
    for (const int value : values) {
        out.put(static_cast<char>(value));
    }
}

void putSize(std::ofstream &out, int value) {
    putBytes(out, {value & 0xff, value >> 8});
}

}  // namespace

std::vector<std::uint8_t> getGifCompressed(std::span<const std::uint8_t> pixels) {
    constexpr std::uint32_t clearCode = maxColours;
    constexpr std::uint32_t endCode = clearCode + 1;
    if (pixels.empty()) {
        return {};
    }

    BitWriter out;
    CodeTable table;
    std::uint32_t next = endCode + 1;
    int codeBits = bitsPerPixel + 1;
    out.put(clearCode, codeBits);

    std::uint32_t prefix = pixels.front();
    for (const std::uint8_t pixel : pixels.subspan(1)) {
        std::uint32_t &entry = table.at(prefix, pixel);
        if (!CodeTable::isFree(entry)) {
            prefix = CodeTable::getCode(entry);
            continue;
        }
        out.put(prefix, codeBits);
        if (next < maxCodes) {
            entry = CodeTable::pack(prefix, pixel, next++);
            if (next > (1U << codeBits) && codeBits < maxCodeBits) {
                ++codeBits;
            }
        } else {
            out.put(clearCode, codeBits);
            table.clear();
            next = endCode + 1;
            codeBits = bitsPerPixel + 1;
        }
        prefix = pixel;
    }
    out.put(prefix, codeBits);
    out.put(endCode, codeBits);
    return getSubBlocks(out.finish());
}

GifWriter::GifWriter(const std::string &path, int imageWidth, int imageHeight,
                     std::span<const Rgb> palette)
    : out(path, std::ios::binary), width(imageWidth), height(imageHeight) {
    out << "GIF89a";
    putSize(out, width);
    putSize(out, height);
    putBytes(out, {0xf0 | (bitsPerPixel - 1), 0, 0});
    for (std::size_t i = 0; i < maxColours; ++i) {
        const Rgb colour = i < palette.size() ? palette[i] : Rgb{};
        putBytes(out, {colour.r, colour.g, colour.b});
    }
    putBytes(out, {0x21, 0xff, 0x0b});
    out << "NETSCAPE2.0";
    putBytes(out, {0x03, 0x01, 0, 0, 0});
}

void GifWriter::addFrame(std::span<const std::uint8_t> compressedPixels, int delayCs) {
    constexpr int keepImage = 1 << 2;
    constexpr int hasTransparentPixel = 1;
    putBytes(out, {0x21, 0xf9, 0x04, keepImage | hasTransparentPixel});
    putSize(out, delayCs);
    putBytes(out, {unchangedPixel, 0, 0x2c, 0, 0, 0, 0});
    putSize(out, width);
    putSize(out, height);
    putBytes(out, {0, bitsPerPixel});
    out.write(reinterpret_cast<const char *>(compressedPixels.data()),
              static_cast<std::streamsize>(compressedPixels.size()));
}

bool GifWriter::finish() {
    out.put(0x3b);
    out.close();
    return out.good();
}

}  // namespace ktplace
