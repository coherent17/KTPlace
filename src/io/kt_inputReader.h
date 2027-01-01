#pragma once

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"
#include "util/kt_parallel.h"

#include <cstddef>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace ktplace {

struct InputFormat {
    std::string_view name;
    bool (*isRecognised)(const std::filesystem::path &directory) = nullptr;
    std::unique_ptr<ktDM> (*read)(const std::filesystem::path &directory) = nullptr;
};

[[nodiscard]] const InputFormat *getInputFormat(const std::filesystem::path &directory);

[[nodiscard]] std::optional<std::string> readText(const std::filesystem::path &file);

std::string_view takeUntil(std::string_view &text, char end);
std::string_view takeWord(std::string_view &text);
[[nodiscard]] double getNumber(std::string_view word);

template <typename Visit>
void forEachEntry(std::string_view text, char end, const Visit &visit) {
    while (!text.empty()) {
        const std::string_view entry = takeUntil(text, end);
        try {
            visit(entry);
        } catch (const std::exception &error) {
            throw std::runtime_error(
                std::format("{} in \"{}\"", error.what(), entry.substr(0, 99)));
        }
    }
}

[[nodiscard]] std::vector<std::string_view> splitBefore(std::string_view text,
                                                        std::string_view mark);

template <typename Parse>
[[nodiscard]] auto parseInPieces(std::string_view text, std::string_view mark, const Parse &parse) {
    const std::vector<std::string_view> pieces = splitBefore(text, mark);
    std::vector<std::invoke_result_t<Parse, std::string_view>> parsed(pieces.size());
    const auto parsePiece = [&](std::size_t i) {
        parsed[i] = parse(pieces[i]);
    };
    parallelFor(pieces.size(), parsePiece, 1);
    return parsed;
}

struct ParsedNets {
    struct Net {
        std::string_view name;
        double weight = 1.0;
        std::size_t numPins = 0;
    };

    std::vector<Net> nets;
    std::vector<Pin> pins;
    std::size_t numUnknownPins = 0;

    void addPin(std::size_t cellId, const Point &offset);
};

void addNets(Graph &graph, const std::vector<ParsedNets> &pieces);

}  // namespace ktplace
