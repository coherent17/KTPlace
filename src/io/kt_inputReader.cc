#include "io/kt_inputReader.h"

#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"
#include "io/kt_bookshelfReader.h"
#include "io/kt_lefDefReader.h"
#include "util/kt_gzipFile.h"
#include "util/kt_log.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ktplace {

namespace {

constexpr std::array formats{
    InputFormat{.name = "bookshelf", .isRecognised = isBookshelfDesign, .read = readBookshelf},
    InputFormat{.name = "lefdef", .isRecognised = isLefDefDesign, .read = readLefDef},
};

bool isSpace(char c) {
    return c == ' ' || (c >= '\t' && c <= '\r');
}

void blankComments(std::string &text) {
    for (std::size_t at = text.find('#'); at != std::string::npos; at = text.find('#', at + 1)) {
        if (at == 0 || isSpace(text[at - 1])) {
            const std::size_t end = std::min(text.find('\n', at), text.size());
            text.replace(at, end - at, end - at, ' ');
        }
    }
}

}  // namespace

const InputFormat *getInputFormat(const std::filesystem::path &directory) {
    const auto *const found = std::ranges::find_if(formats, [&](const InputFormat &format) {
        return format.isRecognised(directory);
    });
    return found == formats.end() ? nullptr : found;
}

std::optional<std::string> readText(const std::filesystem::path &file) {
    std::optional<std::string> text = readGzipFile(file.string());
    if (text) {
        blankComments(*text);
    }
    return text;
}

std::string_view takeUntil(std::string_view &text, char end) {
    const std::size_t length = std::min(text.find(end), text.size());
    const std::string_view taken = text.substr(0, length);
    text.remove_prefix(std::min(length + 1, text.size()));
    return taken;
}

std::string_view takeWord(std::string_view &text) {
    const auto *const first = std::ranges::find_if_not(text, isSpace);
    const auto *const last = std::find_if(first, text.end(), isSpace);
    text = std::string_view(last, text.end());
    return {first, last};
}

double getNumber(std::string_view word) {
    const std::string_view digits = word.starts_with('+') ? word.substr(1) : word;
    double number = 0.0;
    const auto [end, error] = std::from_chars(digits.begin(), digits.end(), number);
    if (error != std::errc() || end != digits.end()) {
        throw std::runtime_error(std::format("\"{}\" is not a number", word));
    }
    return number;
}

std::vector<std::string_view> splitBefore(std::string_view text, std::string_view mark) {
    constexpr std::size_t pieceSize = std::size_t{1} << 20;
    std::vector<std::string_view> pieces;
    while (!text.empty()) {
        const std::size_t length = std::min(text.find(mark, pieceSize), text.size());
        pieces.push_back(text.substr(0, length));
        text.remove_prefix(length);
    }
    return pieces;
}

void ParsedNets::addPin(std::size_t cellId, const Point &offset) {
    pins.push_back({.cellId = static_cast<std::uint32_t>(cellId), .offset = offset});
    ++nets.back().numPins;
}

void addNets(Graph &graph, const std::vector<ParsedNets> &pieces) {
    std::size_t numUnknownPins = 0;
    for (const ParsedNets &piece : pieces) {
        auto pin = piece.pins.begin();
        for (const ParsedNets::Net &net : piece.nets) {
            const std::size_t id = graph.getNumNets();
            graph.addNet(net.name.empty() ? std::format("n{}", id) : std::string(net.name),
                         net.weight);
            for (const auto last = pin + static_cast<std::ptrdiff_t>(net.numPins); pin != last;
                 ++pin) {
                graph.addPin(pin->cellId, id, pin->offset);
            }
        }
        numUnknownPins += piece.numUnknownPins;
    }
    if (numUnknownPins > 0) {
        ktlog.warning("{} net pin(s) name a cell the design does not have and are left out",
                      numUnknownPins);
    }
}

}  // namespace ktplace
