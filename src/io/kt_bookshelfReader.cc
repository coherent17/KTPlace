#include "io/kt_bookshelfReader.h"

#include "util/kt_gzipFile.h"
#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <sstream>
#include <unordered_map>

namespace ktplace {

namespace {
bool isEqualIgnoringCase(const std::string &a, const char *b) {
    if (a.size() != std::strlen(b)) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::vector<std::string> getLines(std::istream &file) {
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(file, line)) {
        lines.push_back(std::move(line));
    }
    return lines;
}

std::string getCompressedOrPlain(const std::string &path) {
    std::error_code error;
    return std::filesystem::exists(path + ".gz", error) ? path + ".gz" : path;
}

std::size_t skipColons(const std::vector<std::string> &tokens, std::size_t at) {
    while (at < tokens.size() && tokens[at] == ":") {
        ++at;
    }
    return at;
}

struct NodeRec {
    std::string name;
    double width = 0.0;
    double height = 0.0;
    bool terminal = false;
    bool valid = false;
};

bool isNetsHeader(const std::string &line) {
    return line.starts_with("UCLA") || line.starts_with("NumNets") || line.starts_with("NumPins");
}

struct SubrowRec {
    double originX = 0.0;
    double numSites = 0.0;
};

struct RowRec {
    double coordinate = 0.0;
    double height = 0.0;
    double siteWidth = 1.0;
    double siteSpacing = 1.0;
    std::vector<SubrowRec> subrows;
};

double getNumSites(const std::vector<std::string> &tokens) {
    for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (isEqualIgnoringCase(tokens[i], "numsites")) {
            const std::size_t at = skipColons(tokens, i + 1);
            return at < tokens.size() ? std::stod(tokens[at]) : 0.0;
        }
    }
    return 0.0;
}

}  // namespace

struct BookshelfReader::PinRec {
    std::string cellName;
    Point offset;
    bool isInput = false;
};

struct BookshelfReader::NetRec {
    std::string name;
    std::size_t degree = 0;
    std::vector<std::size_t> pinLines;
    std::vector<PinRec> pins;
};

std::string BookshelfReader::stripComments(const std::string &line) {
    std::string result = line;
    size_t commentPos = result.find('#');
    if (commentPos != std::string::npos) {
        result = result.substr(0, commentPos);
    }
    result.erase(0, result.find_first_not_of(" \t\r\n"));
    result.erase(result.find_last_not_of(" \t\r\n") + 1);
    return result;
}

std::vector<std::string> BookshelfReader::tokenize(const std::string &line) {
    std::vector<std::string> tokens;
    std::istringstream iss(line);
    std::string token;
    while (iss >> token) {
        tokens.push_back(token);
    }
    return tokens;
}

BookshelfReader::BookshelfReader(std::unique_ptr<ktDM> database)
    : db(database ? std::move(database) : std::make_unique<ktDM>()) {}

BookshelfReader::~BookshelfReader() = default;

BookshelfReader::BookshelfReader(BookshelfReader &&) noexcept = default;
BookshelfReader &BookshelfReader::operator=(BookshelfReader &&) noexcept = default;

bool BookshelfReader::isRecognised(const std::string &dirPath) const {
    const std::string stem = std::filesystem::path(dirPath).filename().string();
    if (stem.empty()) {
        return false;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    return fs::exists((fs::path(dirPath) / (stem + ".nodes")), ec) ||
           fs::exists((fs::path(dirPath) / (stem + ".nodes.gz")), ec);
}

std::unique_ptr<ktDM> BookshelfReader::read(const std::string &dirPath) {
    return readFromDirectory(dirPath) ? releaseDM() : nullptr;
}

bool BookshelfReader::readFromDirectory(const std::string &dirPath) {
    const std::string baseName = std::filesystem::path(dirPath).filename().string();
    const std::string stem = dirPath + "/" + baseName;
    return readFromFiles(getCompressedOrPlain(stem + ".nodes"),
                         getCompressedOrPlain(stem + ".nets"), getCompressedOrPlain(stem + ".pl"),
                         getCompressedOrPlain(stem + ".scl"), getCompressedOrPlain(stem + ".wts"));
}

bool BookshelfReader::readFromFiles(const std::string &nodesFile, const std::string &netsFile,
                                    const std::string &plFile, const std::string &sclFile,
                                    const std::string &wtsFile) {
    db->clear();

    {
        ScopedTimer timer("bookshelf-nodes");
        if (!parseNodesFile(nodesFile)) {
            ktlog.warning("cannot parse the nodes file: {}", nodesFile);
            return false;
        }
    }

    if (!wtsFile.empty()) {
        ScopedTimer timer("bookshelf-wts");
        parseWtsFile(wtsFile);
    }

    {
        ScopedTimer timer("bookshelf-nets");
        if (!parseNetsFile(netsFile)) {
            ktlog.warning("cannot parse the nets file: {}", netsFile);
            return false;
        }
    }

    if (!plFile.empty()) {
        ScopedTimer timer("bookshelf-pl");
        parsePlacementFile(plFile);
    }

    if (!sclFile.empty()) {
        ScopedTimer timer("bookshelf-scl");
        parseSclFile(sclFile);
    }

    return true;
}

bool BookshelfReader::parseNodesFile(const std::string &filePath) {
    GzipInputFile file(filePath);
    if (!file) {
        ktlog.warning("cannot open the nodes file: {}", filePath);
        return false;
    }

    const std::vector<std::string> lines = getLines(file);

    std::size_t bodyStart = 0;
    while (bodyStart < lines.size()) {
        std::string stripped = stripComments(lines[bodyStart]);
        if (stripped.find("NumTerminals") != std::string::npos) {
            ++bodyStart;
            break;
        }
        ++bodyStart;
    }

    const std::size_t nNodes = lines.size() - bodyStart;
    if (nNodes == 0) {
        return true;
    }

    std::vector<NodeRec> recs(nNodes);
    tbb::parallel_for(
        tbb::blocked_range<std::size_t>(0, nNodes), [&](const tbb::blocked_range<std::size_t> &r) {
            for (std::size_t i = r.begin(); i != r.end(); ++i) {
                std::string stripped = stripComments(lines[bodyStart + i]);
                if (stripped.empty())
                    continue;

                std::vector<std::string> tokens = tokenize(stripped);
                if (tokens.size() < 3) {
                    ktlog.warning("cannot parse node line {}: {}", bodyStart + i + 1, stripped);
                    continue;
                }

                NodeRec &rec = recs[i];
                try {
                    rec.width = std::stod(tokens[1]);
                    rec.height = std::stod(tokens[2]);
                    rec.terminal = (tokens.size() >= 4 && tokens[3] == "terminal");
                    rec.name = std::move(tokens[0]);
                    rec.valid = true;
                } catch (const std::exception &e) {
                    ktlog.warning("cannot parse node line {}: {} ({})", bodyStart + i + 1, stripped,
                                  e.what());
                }
            }
        });

    for (NodeRec &rec : recs) {
        if (!rec.valid)
            continue;
        try {
            const std::size_t id = db->addCell(rec.name, rec.width, rec.height, rec.terminal);
            if (rec.terminal) {
                db->setCellFixed(id, true);
            }
        } catch (const std::exception &e) {
            ktlog.warning("cannot add cell {}: {}", rec.name, e.what());
        }
    }

    return true;
}

bool BookshelfReader::parseNetsFile(const std::string &filePath) {
    GzipInputFile file(filePath);
    if (!file) {
        ktlog.warning("cannot open the nets file: {}", filePath);
        return false;
    }
    const std::vector<std::string> lines = getLines(file);
    std::vector<NetRec> nets = findNets(lines);
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, nets.size()),
                      [&](const tbb::blocked_range<std::size_t> &range) {
                          for (std::size_t n = range.begin(); n != range.end(); ++n) {
                              parsePins(lines, nets[n]);
                          }
                      });
    for (std::size_t n = 0; n < nets.size(); ++n) {
        if (nets[n].name.empty()) {
            nets[n].name = "n" + std::to_string(n);
        }
        addNet(nets[n]);
    }
    return true;
}

std::vector<BookshelfReader::NetRec> BookshelfReader::findNets(
    const std::vector<std::string> &lines) {
    std::vector<NetRec> nets;
    bool inHeader = true;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string stripped = stripComments(lines[i]);
        if (stripped.empty() || (inHeader && isNetsHeader(stripped))) {
            continue;
        }
        inHeader = false;
        if (!stripped.starts_with("NetDegree")) {
            if (!nets.empty() && nets.back().pinLines.size() < nets.back().degree) {
                nets.back().pinLines.push_back(i);
            }
            continue;
        }
        const std::vector<std::string> tokens = tokenize(stripped);
        const std::size_t at = skipColons(tokens, 1);
        if (at >= tokens.size()) {
            ktlog.warning("malformed NetDegree line {}: {}", i + 1, stripped);
            continue;
        }
        NetRec &net = nets.emplace_back();
        net.degree = std::stoull(tokens[at]);
        net.name = at + 1 < tokens.size() ? tokens[at + 1] : "";
    }
    return nets;
}

void BookshelfReader::parsePins(const std::vector<std::string> &lines, NetRec &net) {
    net.pins.reserve(net.pinLines.size());
    for (const std::size_t i : net.pinLines) {
        const std::string stripped = stripComments(lines[i]);
        std::vector<std::string> tokens = tokenize(stripped);
        if (tokens.size() < 2) {
            continue;
        }
        PinRec pin;
        try {
            pin.isInput = tokens[1] == "I";
            if (tokens.size() >= 5 && tokens[2] == ":") {
                pin.offset = Point(std::stod(tokens[3]), std::stod(tokens[4]));
            }
        } catch (const std::exception &e) {
            ktlog.warning("cannot parse pin line {}: {} ({})", i + 1, stripped, e.what());
            continue;
        }
        pin.cellName = std::move(tokens[0]);
        net.pins.push_back(std::move(pin));
    }
}

void BookshelfReader::addNet(const NetRec &net) {
    if (!db->hasNet(net.name)) {
        const auto weight = netWeights.find(net.name);
        (void)db->addNet(net.name, weight != netWeights.end() ? weight->second : 1.0);
    }
    for (const PinRec &pin : net.pins) {
        try {
            const Vertex &cell = db->getGraph().getCell(db->getCellId(pin.cellName));
            (void)db->addPin(
                pin.cellName, net.name,
                Point(pin.offset.x + 0.5 * cell.width, pin.offset.y + 0.5 * cell.height),
                pin.isInput);
        } catch (const std::exception &e) {
            ktlog.warning("cannot add pin: {}", e.what());
        }
    }
}

bool BookshelfReader::parsePlacementFile(const std::string &filePath) {
    GzipInputFile file(filePath);
    if (!file) {
        return true;
    }

    bool inHeader = true;
    std::string line;
    while (std::getline(file, line)) {
        std::string stripped = stripComments(line);
        if (stripped.empty())
            continue;

        if (inHeader) {
            if (stripped.find("UCLA") != std::string::npos) {
                continue;
            }
            inHeader = false;
        }

        parsePlacementLine(stripped);
    }

    return true;
}

bool BookshelfReader::parsePlacementLine(const std::string &line) {
    std::vector<std::string> tokens = tokenize(line);
    if (tokens.size() < 3) {
        return false;
    }

    std::string cellName = tokens[0];
    double x = std::stod(tokens[1]);
    double y = std::stod(tokens[2]);

    bool fixed = false;
    for (const std::string &token : tokens) {
        if (token == "/FIXED") {
            fixed = true;
        }
    }

    try {
        db->setCellPosition(cellName, Point(x, y));
        if (fixed) {
            db->setCellFixed(cellName, true);
        }
    } catch (const std::exception &e) {
        return false;
    }

    return true;
}

bool BookshelfReader::parseSclFile(const std::string &filePath) {
    GzipInputFile file(filePath);
    if (!file) {
        return true;
    }

    std::string line;
    std::vector<std::string> currentRowTokens;
    bool inRow = false;

    while (std::getline(file, line)) {
        std::string stripped = stripComments(line);
        if (stripped.empty())
            continue;

        if (stripped.find("CoreRow") != std::string::npos) {
            inRow = true;
            currentRowTokens.clear();
            continue;
        }

        if (stripped == "End") {
            if (inRow) {
                parseSclRow(currentRowTokens);
                inRow = false;
            }
            continue;
        }

        if (inRow) {
            currentRowTokens.push_back(stripped);
        }
    }

    return true;
}

void BookshelfReader::parseSclRow(const std::vector<std::string> &lines) {
    RowRec row;
    for (const std::string &line : lines) {
        const std::vector<std::string> tokens = tokenize(line);
        const std::size_t at = skipColons(tokens, 1);
        if (at >= tokens.size()) {
            continue;
        }
        try {
            const std::string &key = tokens[0];
            if (isEqualIgnoringCase(key, "coordinate")) {
                row.coordinate = std::stod(tokens[at]);
            } else if (isEqualIgnoringCase(key, "height")) {
                row.height = std::stod(tokens[at]);
            } else if (isEqualIgnoringCase(key, "sitewidth")) {
                row.siteWidth = std::stod(tokens[at]);
            } else if (isEqualIgnoringCase(key, "sitespacing")) {
                row.siteSpacing = std::stod(tokens[at]);
            } else if (isEqualIgnoringCase(key, "subroworigin")) {
                const double numSites = getNumSites(tokens);
                if (numSites > 0.0) {
                    row.subrows.push_back({.originX = std::stod(tokens[at]), .numSites = numSites});
                }
            }
        } catch (const std::exception &e) {
            ktlog.warning("cannot parse row line: {} ({})", line, e.what());
        }
    }
    if (row.subrows.empty()) {
        return;
    }
    const std::size_t rowId =
        db->addRow(row.coordinate, row.height, row.siteWidth, row.siteSpacing);
    for (const SubrowRec &subrow : row.subrows) {
        (void)db->addSubrow(rowId, subrow.originX, subrow.numSites);
    }
}

bool BookshelfReader::parseWtsFile(const std::string &filePath) {
    GzipInputFile file(filePath);
    if (!file) {
        return true;
    }

    std::string line;
    bool inHeader = true;
    while (std::getline(file, line)) {
        std::string stripped = stripComments(line);
        if (stripped.empty())
            continue;

        if (inHeader) {
            if (stripped.find("UCLA") != std::string::npos) {
                continue;
            }
            inHeader = false;
        }

        std::vector<std::string> tokens = tokenize(stripped);
        if (tokens.size() < 2)
            continue;

        try {
            std::string netName = tokens[0];
            double weight = std::stod(tokens[1]);
            netWeights[netName] = weight;
        } catch (const std::exception &) {
        }
    }

    return true;
}

}  // namespace ktplace
