#include "io/kt_bookshelfReader.h"

#include "datamodel/kt_die.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"
#include "io/kt_inputReader.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <format>
#include <memory>
#include <oneapi/tbb/parallel_invoke.h>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ktplace {

namespace {

namespace fs = std::filesystem;

using NetWeights = std::unordered_map<std::string_view, double>;

struct Node {
    std::string_view name;
    double width = 0.0;
    double height = 0.0;
    bool isTerminal = false;
};

struct PlacedCell {
    std::size_t id = 0;
    Point position;
    bool isFixed = false;
};

fs::path getFile(const fs::path &directory, std::string_view extension) {
    const fs::path folder = fs::absolute(directory / "").lexically_normal().parent_path();
    return folder / (folder.filename().string() += extension);
}

std::string readRequired(const fs::path &directory, std::string_view extension) {
    const fs::path file = getFile(directory, extension);
    std::optional<std::string> text = readText(file);
    if (!text) {
        throw std::runtime_error(std::format("there is no {}", file.filename().string()));
    }
    return *std::move(text);
}

std::string readOptional(const fs::path &directory, std::string_view extension) {
    return readText(getFile(directory, extension)).value_or("");
}

std::string_view takeValue(std::string_view &line) {
    const std::string_view word = takeWord(line);
    return word == ":" ? takeWord(line) : word;
}

std::vector<Node> parseNodes(std::string_view text) {
    std::vector<Node> nodes;
    forEachEntry(text, '\n', [&](std::string_view line) {
        Node node{.name = takeWord(line)};
        if (node.name.empty()) {
            return;
        }
        std::string_view word = takeWord(line);
        if (!word.starts_with("terminal")) {
            node.width = getNumber(word);
            node.height = getNumber(takeWord(line));
            word = takeWord(line);
        }
        node.isTerminal = word.starts_with("terminal");
        nodes.push_back(node);
    });
    return nodes;
}

void addCells(ktDM &db, std::string_view text) {
    text.remove_prefix(std::min(text.find("NumTerminals"), text.size()));
    takeUntil(text, '\n');
    for (const std::vector<Node> &nodes : parseInPieces(text, "\n", parseNodes)) {
        for (const Node &node : nodes) {
            const std::size_t id = db.addCell(node.name, node.width, node.height, node.isTerminal);
            db.setCellFixed(id, node.isTerminal);
        }
    }
}

std::vector<PlacedCell> parsePlacement(std::string_view text, const Graph &graph) {
    std::vector<PlacedCell> placed;
    forEachEntry(text, '\n', [&](std::string_view line) {
        if (const std::optional<std::size_t> id = graph.getCellNamed(takeWord(line))) {
            const double x = getNumber(takeWord(line));
            const double y = getNumber(takeWord(line));
            placed.push_back(
                {.id = *id, .position = Point(x, y), .isFixed = line.contains("/FIXED")});
        }
    });
    return placed;
}

void setPositions(ktDM &db, std::string_view text) {
    const auto parse = [&db](std::string_view piece) {
        return parsePlacement(piece, db.getGraph());
    };
    for (const std::vector<PlacedCell> &cells : parseInPieces(text, "\n", parse)) {
        for (const PlacedCell &cell : cells) {
            Vertex &vertex = db.getGraph().getCell(cell.id);
            vertex.position = cell.position;
            vertex.isFixed = vertex.isFixed || cell.isFixed;
        }
    }
}

void addRow(ktDM &db, const RowInfo &row) {
    std::optional<std::size_t> id;
    for (const SubrowInfo &subrow : row.subrows) {
        if (subrow.numSites > 0.0) {
            id = id ? id : db.addRow(row.coordinate, row.height, row.sitewidth, row.sitespacing);
            db.addSubrow(*id, subrow.originX, subrow.numSites);
        }
    }
}

void addRows(ktDM &db, std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    RowInfo row;
    forEachEntry(text, '\n', [&](std::string_view line) {
        for (std::string_view key = takeWord(line); !key.empty(); key = takeWord(line)) {
            if (key == "corerow") {
                row = RowInfo{.sitewidth = 1.0, .sitespacing = 1.0, .subrows = {}};
            } else if (key == "coordinate") {
                row.coordinate = getNumber(takeValue(line));
            } else if (key == "height") {
                row.height = getNumber(takeValue(line));
            } else if (key == "sitewidth") {
                row.sitewidth = getNumber(takeValue(line));
            } else if (key == "sitespacing") {
                row.sitespacing = getNumber(takeValue(line));
            } else if (key == "subroworigin") {
                row.subrows.push_back({.originX = getNumber(takeValue(line))});
            } else if (key == "numsites") {
                row.subrows.back().numSites = getNumber(takeValue(line));
            } else if (key == "end") {
                addRow(db, row);
            }
        }
    });
}

NetWeights getNetWeights(std::string_view text) {
    NetWeights weights;
    forEachEntry(text, '\n', [&](std::string_view line) {
        const std::string_view name = takeWord(line);
        if (!name.empty() && name != "UCLA") {
            weights[name] = getNumber(takeWord(line));
        }
    });
    return weights;
}

ParsedNets parseNets(std::string_view text, const Graph &graph, const NetWeights &weights) {
    ParsedNets parsed;
    forEachEntry(text, '\n', [&](std::string_view line) {
        const std::string_view first = takeWord(line);
        if (first.starts_with("NetDegree")) {
            takeValue(line);
            const std::string_view name = takeWord(line);
            const auto weight = weights.find(name);
            parsed.nets.push_back(
                {.name = name, .weight = weight == weights.end() ? 1.0 : weight->second});
            return;
        }
        if (first.empty() || parsed.nets.empty()) {
            return;
        }
        const std::optional<std::size_t> cellId = graph.getCellNamed(first);
        if (!cellId) {
            ++parsed.numUnknownPins;
            return;
        }
        takeWord(line);
        const Vertex &cell = graph.getCell(*cellId);
        Point offset(0.5 * cell.width, 0.5 * cell.height);
        if (const std::string_view x = takeValue(line); !x.empty()) {
            offset.x += getNumber(x);
            offset.y += getNumber(takeWord(line));
        }
        parsed.addPin(*cellId, offset);
    });
    return parsed;
}

}  // namespace

bool isBookshelfDesign(const fs::path &directory) {
    const fs::path nodes = getFile(directory, ".nodes");
    return fs::exists(nodes) || fs::exists(nodes.string() + ".gz");
}

std::unique_ptr<ktDM> readBookshelf(const fs::path &directory) {
    auto db = std::make_unique<ktDM>();
    std::string nets;
    const auto readNets = [&] {
        nets = readRequired(directory, ".nets");
    };
    const auto readCellsAndRows = [&] {
        addCells(*db, readRequired(directory, ".nodes"));
        setPositions(*db, readOptional(directory, ".pl"));
        addRows(*db, readOptional(directory, ".scl"));
    };
    tbb::parallel_invoke(readNets, readCellsAndRows);

    const std::string weightText = readOptional(directory, ".wts");
    const NetWeights weights = getNetWeights(weightText);
    const auto parse = [&](std::string_view piece) {
        return parseNets(piece, db->getGraph(), weights);
    };
    addNets(db->getGraph(), parseInPieces(nets, "\nNetDegree", parse));
    return db;
}

}  // namespace ktplace
