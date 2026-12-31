#include "visualization/kt_gif.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <fstream>
#include <initializer_list>
#include <string_view>
#include <utility>

namespace ktplace {

namespace {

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

class ByteWriter {
public:
    void put(std::initializer_list<int> values) {
        for (const int value : values) {
            bytes.push_back(static_cast<char>(value));
        }
    }
    void put16(int value) {
        put({value & 0xff, (value >> 8) & 0xff});
    }
    void put(std::string_view text) {
        bytes.append(text);
    }
    void put(std::span<const std::uint8_t> data) {
        bytes.append(data.begin(), data.end());
    }
    [[nodiscard]] const std::string &getBytes() const {
        return bytes;
    }

private:
    std::string bytes;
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

}  // namespace

int GifScreen::getBitsPerPixel() const {
    return std::max(2, static_cast<int>(std::bit_width(palette.size() - 1)));
}

std::vector<std::uint8_t> gifCompress(std::span<const std::uint8_t> pixels, int bitsPerPixel) {
    if (pixels.empty()) {
        return {};
    }
    const std::uint32_t clearCode = 1U << bitsPerPixel;
    const std::uint32_t endCode = clearCode + 1;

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

bool writeGif(const std::string &path, const GifScreen &screen,
              std::span<const std::vector<std::uint8_t>> compressedFrames,
              const GifTiming &timing) {
    if (compressedFrames.empty() || screen.palette.empty() || screen.palette.size() > 256) {
        return false;
    }
    const int bitsPerPixel = screen.getBitsPerPixel();

    ByteWriter header;
    header.put("GIF89a");
    header.put16(screen.width);
    header.put16(screen.height);
    header.put({0xf0 | (bitsPerPixel - 1), 0, 0});
    for (std::size_t i = 0; i < std::size_t{1} << bitsPerPixel; ++i) {
        const Rgb colour = i < screen.palette.size() ? screen.palette[i] : Rgb{};
        header.put({colour.r, colour.g, colour.b});
    }
    if (compressedFrames.size() > 1) {
        header.put({0x21, 0xff, 0x0b});
        header.put("NETSCAPE2.0");
        header.put({0x03, 0x01, 0, 0, 0});
    }

    const auto getFrameHeader = [&](int delayCs) {
        ByteWriter frameHeader;
        frameHeader.put({0x21, 0xf9, 0x04, 1 << 3});
        frameHeader.put16(delayCs);
        frameHeader.put({0, 0, 0x2c, 0, 0, 0, 0});
        frameHeader.put16(screen.width);
        frameHeader.put16(screen.height);
        frameHeader.put({0, bitsPerPixel});
        return frameHeader.getBytes();
    };

    std::ofstream out(path, std::ios::binary);
    out << header.getBytes();
    for (const std::vector<std::uint8_t> &frame : compressedFrames) {
        const bool isLast = &frame == &compressedFrames.back();
        out << getFrameHeader(isLast ? timing.lastDelayCs : timing.delayCs);
        out.write(reinterpret_cast<const char *>(frame.data()),
                  static_cast<std::streamsize>(frame.size()));
    }
    out.put(0x3b);
    out.close();
    return out.good();
}

}  // namespace ktplace
