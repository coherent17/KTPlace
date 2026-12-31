#include "io/kt_lefDefReader.h"

#include "geometry/kt_geometry.h"
#include "util/kt_gzipFile.h"
#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <istream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

bool tryDouble(const std::string &s, double &out) {
    try {
        std::size_t used = 0;
        out = std::stod(s, &used);
        return used > 0;
    } catch (const std::exception &) {
        return false;
    }
}

Point getOriented(const Point &p, const std::string &orient) {
    const auto [x, y] = p;
    if (orient == "S") {
        return Point(-x, -y);
    }
    if (orient == "W") {
        return Point(-y, x);
    }
    if (orient == "E") {
        return Point(y, -x);
    }
    if (orient == "FN") {
        return Point(-x, y);
    }
    if (orient == "FS") {
        return Point(x, -y);
    }
    if (orient == "FW") {
        return Point(-y, -x);
    }
    if (orient == "FE") {
        return Point(y, x);
    }
    return Point(x, y);
}

BBox getOrientedBox(const BBox &shape, const std::string &orient) {
    BBox box = BBox::getEmpty();
    box.extend(getOriented(shape.lowerLeft, orient));
    box.extend(getOriented(shape.upperRight, orient));
    return box;
}

bool readPoint(const std::vector<std::string> &tokens, std::size_t &i, Point &p) {
    if (i < tokens.size() && tokens[i] == "(") {
        ++i;
    }
    if (i + 1 >= tokens.size() || !tryDouble(tokens[i], p.x) || !tryDouble(tokens[i + 1], p.y)) {
        return false;
    }
    i += 2;
    if (i < tokens.size() && tokens[i] == ")") {
        ++i;
    }
    return true;
}

void readStep(const std::vector<std::string> &tokens, std::size_t at, double &x, double &y) {
    tryDouble(tokens[at + 1], x);
    if (at + 2 < tokens.size()) {
        tryDouble(tokens[at + 2], y);
    }
}

std::vector<double> getNumbers(const std::vector<std::string> &tokens) {
    std::vector<double> numbers;
    for (std::size_t i = 1; i < tokens.size(); ++i) {
        if (double value = 0.0; tryDouble(tokens[i], value)) {
            numbers.push_back(value);
        }
    }
    return numbers;
}

void scanPinTokens(const std::vector<std::string> &tokens, bool &placed, Point &position,
                   std::string &orient, bool &shaped, BBox &shape) {
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (tokens[i] == "PLACED" || tokens[i] == "FIXED") {
            std::size_t at = i + 1;
            if (readPoint(tokens, at, position)) {
                placed = true;
                if (at < tokens.size() && tokens[at] != "+" && tokens[at] != ";") {
                    orient = tokens[at];
                }
            }
        } else if (tokens[i] == "LAYER" && !shaped) {
            std::size_t at = i + 2;
            Point a;
            Point b;
            if (readPoint(tokens, at, a) && readPoint(tokens, at, b)) {
                shaped = true;
                shape = BBox::getEmpty();
                shape.extend(a);
                shape.extend(b);
            }
        }
    }
}

}  // namespace

std::vector<std::string> LefDefReader::tokenize(const std::string &line) {
    std::vector<std::string> tokens;
    std::istringstream iss(line);
    std::string tok;
    while (iss >> tok) {
        tokens.push_back(tok);
    }
    return tokens;
}

std::string LefDefReader::sanitizeName(const std::string &name) {
    std::string out = name;
    if (!out.empty() && out[0] == '\\') {
        out.erase(0, 1);
    }
    for (char &i : out) {
        const char c = i;
        if (c == '/' || c == '.' || c == '[' || c == ']' || c == '\\' || c == '(' || c == ')' ||
            c == '{' || c == '}') {
            i = '_';
        }
    }
    return out;
}

LefDefReader::LefDefReader(std::unique_ptr<ktDM> database)
    : db(database ? std::move(database) : std::make_unique<ktDM>()) {}

LefDefReader::~LefDefReader() = default;

LefDefReader::LefDefReader(LefDefReader &&) noexcept = default;
LefDefReader &LefDefReader::operator=(LefDefReader &&) noexcept = default;

bool LefDefReader::isRecognised(const std::string &dirPath) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (fs::directory_iterator it(dirPath, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const fs::path &path = it->path();
        if (path.extension() == ".def" ||
            (path.extension() == ".gz" && path.stem().extension() == ".def")) {
            return true;
        }
    }
    return false;
}

std::unique_ptr<ktDM> LefDefReader::read(const std::string &dirPath) {
    if (!readFromDirectory(dirPath)) {
        return nullptr;
    }
    std::unique_ptr<ktDM> database = releaseDM();
    database->setConstraints(std::move(fences));
    return database;
}

bool LefDefReader::readFromDirectory(const std::string &dirPath) {
    namespace fs = std::filesystem;

    std::string defFile;
    std::vector<std::string> lefFiles;
    std::error_code ec;
    fs::directory_iterator it(dirPath, fs::directory_options::skip_permission_denied, ec);
    const fs::directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        const std::string lower = [&]() {
            std::string l = name;
            std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return l;
        }();
        if ((lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".def") == 0) ||
            (lower.size() >= 7 && lower.compare(lower.size() - 7, 7, ".def.gz") == 0)) {
            if (defFile.empty() || lower.find("floorplan") != std::string::npos) {
                defFile = it->path().string();
            }
        }
        if ((lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".lef") == 0) ||
            (lower.size() >= 7 && lower.compare(lower.size() - 7, 7, ".lef.gz") == 0)) {
            lefFiles.push_back(it->path().string());
        }
    }
    if (ec) {
        ktlog.warning("cannot scan the LEF/DEF directory {}", dirPath);
        return false;
    }
    if (defFile.empty()) {
        ktlog.warning("no .def file found in {}", dirPath);
        return false;
    }
    return readFromFiles(defFile, lefFiles);
}

bool LefDefReader::readFromFiles(const std::string &defFile,
                                 const std::vector<std::string> &lefFiles) {
    {
        ScopedTimer timer("lefdef-units");
        peekDefUnits(defFile);
    }

    if (!lefFiles.empty()) {
        ScopedTimer timer("lefdef-lef");
        for (const std::string &lef : lefFiles) {
            if (!parseLefFile(lef)) {
                return false;
            }
        }
    }

    ScopedTimer timer("lefdef-def");
    return parseDefFile(defFile);
}

void LefDefReader::peekDefUnits(const std::string &filePath) {
    GzipInputFile file(filePath);
    if (!file) {
        return;
    }
    unitsPerMicron = 1.0;
    std::string line;
    while (std::getline(file, line)) {
        if (line.find("UNITS") == std::string::npos && line.find("MICRONS") == std::string::npos) {
            continue;
        }
        const auto tokens = tokenize(line);
        for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
            if (tokens[i] == "MICRONS") {
                double v = 1.0;
                if (tryDouble(tokens[i + 1], v) && v > 0.0) {
                    unitsPerMicron = v;
                }
                return;
            }
        }
        return;
    }
}

class LefDefReader::LefParser {
public:
    explicit LefParser(LefDefReader &owner) : reader(owner) {}

    void parse(std::istream &file);

private:
    enum class Block { None, PropertyDefinitions, Site, Macro };

    void parseLine(const std::vector<std::string> &tokens);
    void enterBlock(const std::vector<std::string> &tokens);
    void parseSiteLine(const std::vector<std::string> &tokens);
    void parseMacroLine(const std::vector<std::string> &tokens);
    void endMacroBlock(const std::string &name);

    LefDefReader &reader;
    Block block = Block::None;
    std::string macroName;
    MacroRec macro;
    std::optional<std::string> pin;
};

void LefDefReader::LefParser::parse(std::istream &file) {
    std::string line;
    while (std::getline(file, line)) {
        if (const std::vector<std::string> tokens = tokenize(line); !tokens.empty()) {
            parseLine(tokens);
        }
    }
}

void LefDefReader::LefParser::parseLine(const std::vector<std::string> &tokens) {
    if (block != Block::PropertyDefinitions && tokens[0] == "PROPERTYDEFINITIONS") {
        block = Block::PropertyDefinitions;
        return;
    }
    switch (block) {
        case Block::None:
            enterBlock(tokens);
            break;
        case Block::PropertyDefinitions:
            if (tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "PROPERTYDEFINITIONS") {
                block = Block::None;
            }
            break;
        case Block::Site:
            parseSiteLine(tokens);
            break;
        case Block::Macro:
            parseMacroLine(tokens);
            break;
    }
}

void LefDefReader::LefParser::enterBlock(const std::vector<std::string> &tokens) {
    if (tokens.size() < 2) {
        return;
    }
    if (tokens[0] == "SITE") {
        block = Block::Site;
    } else if (tokens[0] == "MACRO") {
        block = Block::Macro;
        macroName = sanitizeName(tokens[1]);
        macro = MacroRec();
        pin.reset();
    }
}

void LefDefReader::LefParser::parseSiteLine(const std::vector<std::string> &tokens) {
    if (tokens[0] == "SIZE" && tokens.size() >= 4) {
        tryDouble(tokens[1], reader.siteWidthMicrons);
        tryDouble(tokens[3], reader.siteHeightMicrons);
    } else if (tokens[0] == "END") {
        block = Block::None;
    }
}

void LefDefReader::LefParser::parseMacroLine(const std::vector<std::string> &tokens) {
    if (tokens[0] == "SIZE" && tokens.size() >= 4) {
        tryDouble(tokens[1], macro.widthMicrons);
        tryDouble(tokens[3], macro.heightMicrons);
    } else if (tokens[0] == "PIN" && tokens.size() >= 2) {
        pin = sanitizeName(tokens[1]);
    } else if (tokens[0] == "DIRECTION" && pin && tokens.size() >= 2) {
        macro.pinIsInput[*pin] = tokens[1] != "OUTPUT";
    } else if (tokens[0] == "RECT" && pin && tokens.size() >= 5) {
        Point corner;
        tryDouble(tokens[1], corner.x);
        tryDouble(tokens[2], corner.y);
        macro.pinOffset[*pin] = corner;
    } else if (tokens[0] == "END" && tokens.size() >= 2) {
        endMacroBlock(sanitizeName(tokens[1]));
    }
}

void LefDefReader::LefParser::endMacroBlock(const std::string &name) {
    if (pin == name) {
        pin.reset();
    } else if (name == macroName) {
        reader.macros[macroName] = std::move(macro);
        block = Block::None;
    }
}

bool LefDefReader::parseLefFile(const std::string &filePath) {
    GzipInputFile file(filePath);
    if (!file) {
        ktlog.warning("cannot open the LEF file {}", filePath);
        return false;
    }
    LefParser(*this).parse(file);
    return true;
}

class LefDefReader::DefParser {
public:
    explicit DefParser(LefDefReader &owner) : reader(owner), db(*owner.db) {}

    void parse(std::istream &in);

private:
    enum class Section { None, Components, Pins, Nets, Regions, Groups };
    using Tokens = std::vector<std::string>;

    struct Component {
        std::string name;
        std::string macro;
        Point position;
        bool isPlaced = false;
        bool isFixed = false;
    };

    struct IoPin {
        std::string name;
        Point position;
        std::string orient = "N";
        BBox shape;
        bool isPlaced = false;
        bool isShaped = false;
    };

    struct RowSegment {
        double numSites = 0.0;
        double stepX = 0.0;
        double stepY = 0.0;
    };

    struct NetPin {
        std::string cell;
        Point offset;
        bool isInput = false;
    };

    LefDefReader &reader;
    ktDM &db;
    Section section = Section::None;
    std::optional<Component> component;
    std::optional<IoPin> ioPin;
    std::unordered_map<std::string, Point> ioPinOffset;
    Tokens statement;
    Tokens netTokens;
    std::vector<std::pair<std::string, std::string>> groupPatterns;
    std::size_t numRegions = 0;

    void parseLine(const Tokens &tokens);
    [[nodiscard]] bool changeSection(const Tokens &tokens);
    void enter(Section next);
    void addRow(const Tokens &tokens);
    [[nodiscard]] static std::vector<RowSegment> getRowSegments(const Tokens &tokens,
                                                                const RowSegment &whole);
    void setDieArea(const Tokens &tokens);
    void parseComponent(const Tokens &tokens);
    void addComponent();
    void parsePin(const Tokens &tokens);
    void addIoPin();
    void parseStatements(const Tokens &tokens);
    void addRegion();
    void addGroup();
    void addNets();
    void addNet(std::string name, const std::vector<NetPinRef> &pins);
    [[nodiscard]] NetPin getNetPin(const NetPinRef &ref) const;
    void assignGroups();
};

void LefDefReader::DefParser::parse(std::istream &in) {
    std::string line;
    while (std::getline(in, line)) {
        if (const Tokens tokens = tokenize(line); !tokens.empty()) {
            parseLine(tokens);
        }
    }
    addComponent();
    addIoPin();
    addNets();
    assignGroups();
}

void LefDefReader::DefParser::parseLine(const Tokens &tokens) {
    if (tokens[0] == "ROW" && tokens.size() >= 13) {
        addRow(tokens);
        return;
    }
    if (tokens[0] == "DIEAREA") {
        setDieArea(tokens);
        return;
    }
    if (section == Section::Regions || section == Section::Groups) {
        parseStatements(tokens);
        return;
    }
    if (changeSection(tokens)) {
        return;
    }
    if (section == Section::Components) {
        parseComponent(tokens);
    } else if (section == Section::Pins) {
        parsePin(tokens);
    } else if (section == Section::Nets) {
        netTokens.insert(netTokens.end(), tokens.begin(), tokens.end());
    }
}

bool LefDefReader::DefParser::changeSection(const Tokens &tokens) {
    constexpr std::array<std::pair<std::string_view, Section>, 5> sections{{
        {"REGIONS", Section::Regions},
        {"GROUPS", Section::Groups},
        {"COMPONENTS", Section::Components},
        {"PINS", Section::Pins},
        {"NETS", Section::Nets},
    }};
    for (const auto &[keyword, next] : sections) {
        if (tokens[0] == keyword) {
            enter(next);
            return true;
        }
        if (tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == keyword && section == next) {
            enter(Section::None);
            return true;
        }
    }
    if (tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "DESIGN") {
        enter(Section::None);
        return true;
    }
    return false;
}

void LefDefReader::DefParser::enter(Section next) {
    addComponent();
    addIoPin();
    statement.clear();
    if (next == Section::Nets) {
        netTokens.clear();
    }
    section = next;
}

void LefDefReader::DefParser::addRow(const Tokens &tokens) {
    Point origin;
    RowSegment whole{.numSites = 0.0, .stepX = 200.0, .stepY = 0.0};
    tryDouble(tokens[3], origin.x);
    tryDouble(tokens[4], origin.y);
    tryDouble(tokens[7], whole.numSites);
    for (std::size_t i = 8; i + 1 < tokens.size(); ++i) {
        if (tokens[i] == "STEP") {
            readStep(tokens, i, whole.stepX, whole.stepY);
        }
    }
    const double siteHeight = reader.siteHeightMicrons * reader.unitsPerMicron;
    const double siteWidth =
        whole.stepX > 0.0 ? whole.stepX : reader.siteWidthMicrons * reader.unitsPerMicron;
    const double pitch = siteWidth > 0.0 ? siteWidth : 1.0;

    const std::vector<RowSegment> segments = getRowSegments(tokens, whole);
    const double step = segments.front().stepY > 0.0 ? segments.front().stepY : whole.stepY;
    const std::size_t rowId = db.addRow(origin.y, step > 0.0 ? step : siteHeight, pitch, pitch);
    double x = origin.x;
    for (const RowSegment &segment : segments) {
        if (segment.numSites > 0.0) {
            (void)db.addSubrow(rowId, x, segment.numSites);
            x += segment.numSites * pitch;
        }
    }
}

std::vector<LefDefReader::DefParser::RowSegment> LefDefReader::DefParser::getRowSegments(
    const Tokens &tokens, const RowSegment &whole) {
    std::vector<RowSegment> segments;
    for (std::size_t i = 6; i + 1 < tokens.size(); ++i) {
        if (tokens[i] != "DO") {
            continue;
        }
        RowSegment segment{.numSites = 0.0, .stepX = whole.stepX, .stepY = whole.stepY};
        tryDouble(tokens[i + 1], segment.numSites);
        for (std::size_t j = i; j + 1 < tokens.size(); ++j) {
            if (tokens[j] == "STEP") {
                readStep(tokens, j, segment.stepX, segment.stepY);
                i = j;
                break;
            }
        }
        segments.push_back(segment);
    }
    if (segments.empty()) {
        segments.push_back(whole);
    }
    return segments;
}

void LefDefReader::DefParser::setDieArea(const Tokens &tokens) {
    const std::vector<double> box = getNumbers(tokens);
    if (box.size() < 4) {
        return;
    }
    const Point low(box[0], box[1]);
    Point high(box[2], box[3]);
    if (high.x <= low.x || high.y <= low.y) {
        high = Point(std::max(high.x, low.x + 1.0), std::max(high.y, low.y + 1.0));
    }
    db.setDieArea(BBox(low, high));
}

void LefDefReader::DefParser::parseComponent(const Tokens &tokens) {
    if (tokens[0] == "-" && tokens.size() >= 3) {
        addComponent();
        component.emplace();
        component->name = tokens[1];
        component->macro = tokens[2];
        for (std::size_t i = 3; i < tokens.size(); ++i) {
            if (tokens[i] == "PLACED" || tokens[i] == "FIXED") {
                std::size_t at = i + 1;
                Point position;
                if (readPoint(tokens, at, position)) {
                    component->isPlaced = true;
                    component->isFixed = tokens[i] == "FIXED";
                    component->position = position;
                }
            } else if (tokens[i] == "UNPLACED") {
                component->isPlaced = false;
            }
        }
        return;
    }
    if (tokens[0] != "+" || tokens.size() < 2 || !component) {
        return;
    }
    if (tokens[1] == "UNPLACED") {
        component->isPlaced = false;
    } else if ((tokens[1] == "PLACED" || tokens[1] == "FIXED") && tokens.size() >= 6) {
        component->isPlaced = true;
        component->isFixed = component->isFixed || tokens[1] == "FIXED";
        tryDouble(tokens[3], component->position.x);
        tryDouble(tokens[4], component->position.y);
    }
}

void LefDefReader::DefParser::addComponent() {
    if (!component) {
        return;
    }
    const std::string name = sanitizeName(component->name);
    const std::string macro = sanitizeName(component->macro);
    double width = reader.unitsPerMicron;
    double height = reader.unitsPerMicron;
    if (const auto found = reader.macros.find(macro); found != reader.macros.end()) {
        width = found->second.widthMicrons * reader.unitsPerMicron;
        height = found->second.heightMicrons * reader.unitsPerMicron;
    }
    (void)db.addCell(name, width, height, false);
    if (component->isPlaced) {
        db.setCellPosition(name, component->position);
    }
    if (component->isFixed) {
        db.setCellFixed(name, true);
    }
    reader.instMacro[name] = macro;
    component.reset();
}

void LefDefReader::DefParser::parsePin(const Tokens &tokens) {
    if (tokens[0] == "-" && tokens.size() >= 2) {
        addIoPin();
        ioPin.emplace().name = tokens[1];
    }
    if (ioPin) {
        scanPinTokens(tokens, ioPin->isPlaced, ioPin->position, ioPin->orient, ioPin->isShaped,
                      ioPin->shape);
    }
}

void LefDefReader::DefParser::addIoPin() {
    if (!ioPin) {
        return;
    }
    const std::string name = sanitizeName(ioPin->name);
    double width = std::max(reader.unitsPerMicron, 1.0);
    double height = std::max(reader.unitsPerMicron, 1.0);
    Point low;
    if (const auto found = reader.macros.find(name); found != reader.macros.end()) {
        width = found->second.widthMicrons * reader.unitsPerMicron;
        height = found->second.heightMicrons * reader.unitsPerMicron;
    } else if (ioPin->isShaped) {
        const BBox shape = getOrientedBox(ioPin->shape, ioPin->orient);
        low = shape.lowerLeft;
        width = shape.getWidth();
        height = shape.getHeight();
    }
    (void)db.addCell(name, width, height, true);
    db.markIoPin(name);
    if (ioPin->isPlaced) {
        db.setCellPosition(name, Point(ioPin->position.x + low.x, ioPin->position.y + low.y));
    }
    ioPinOffset[name] = Point(-low.x, -low.y);
    ioPin.reset();
}

void LefDefReader::DefParser::parseStatements(const Tokens &tokens) {
    const bool isRegions = section == Section::Regions;
    for (const std::string &token : tokens) {
        if (token == ";") {
            isRegions ? addRegion() : addGroup();
            statement.clear();
        } else if (isRegions || (token != "-" && token != "+" && token != "REGION")) {
            statement.push_back(token);
        }
    }
    if (tokens[0] == "END" && tokens.size() >= 2 &&
        tokens[1] == (isRegions ? "REGIONS" : "GROUPS")) {
        enter(Section::None);
    }
}

void LefDefReader::DefParser::addRegion() {
    if (statement.size() < 2) {
        return;
    }
    const std::vector<double> numbers = getNumbers(statement);
    std::vector<Point> polygon;
    for (std::size_t i = 0; i + 1 < numbers.size(); i += 2) {
        polygon.emplace_back(numbers[i], numbers[i + 1]);
    }
    if (reader.fences.addRegion(statement[1], std::move(polygon)) != ConstraintMgr::noRegion) {
        ++numRegions;
    }
}

void LefDefReader::DefParser::addGroup() {
    if (statement.size() < 2) {
        return;
    }
    const std::string region = sanitizeName(statement[0]);
    for (std::size_t i = 1; i < statement.size(); ++i) {
        std::string pattern = statement[i];
        if (pattern.ends_with('*')) {
            pattern.pop_back();
        }
        if (!pattern.empty()) {
            groupPatterns.emplace_back(region, sanitizeName(pattern));
        }
    }
}

void LefDefReader::DefParser::addNets() {
    std::string name;
    std::vector<NetPinRef> pins;
    Tokens group;
    bool isInNet = false;
    bool isInGroup = false;
    const auto finishNet = [&] {
        if (isInNet && !name.empty()) {
            addNet(name, pins);
            pins.clear();
        }
        name.clear();
        isInNet = false;
        isInGroup = false;
    };
    for (const std::string &token : netTokens) {
        if (token == "-") {
            finishNet();
            isInNet = true;
        } else if (token == ";") {
            finishNet();
        } else if (token == "(") {
            isInGroup = true;
            group.clear();
        } else if (token == ")") {
            isInGroup = false;
            if (group.size() >= 2) {
                const std::string second = sanitizeName(group[1]);
                pins.push_back(
                    group[0] == "PIN"
                        ? NetPinRef{.inst = {}, .pin = {}, .ioPin = second}
                        : NetPinRef{.inst = sanitizeName(group[0]), .pin = second, .ioPin = {}});
            }
            group.clear();
        } else if (token == "+") {
            continue;
        } else if (isInGroup) {
            group.push_back(token);
        } else if (isInNet) {
            name += name.empty() ? token : "_" + token;
        }
    }
    finishNet();
}

void LefDefReader::DefParser::addNet(std::string name, const std::vector<NetPinRef> &pins) {
    while (db.hasCell(name)) {
        name += "__NET";
    }
    if (!db.hasNet(name)) {
        (void)db.addNet(name, 1.0);
    }
    for (const NetPinRef &ref : pins) {
        const NetPin pin = getNetPin(ref);
        if (pin.cell.empty() || !db.hasCell(pin.cell)) {
            continue;
        }
        try {
            (void)db.addPin(pin.cell, name, pin.offset, pin.isInput);
        } catch (const std::exception &e) {
            ktlog.warning("DEF net '{}' pin '{}' skipped: {}", name, pin.cell, e.what());
        }
    }
}

LefDefReader::DefParser::NetPin LefDefReader::DefParser::getNetPin(const NetPinRef &ref) const {
    if (ref.inst.empty()) {
        const auto found = ioPinOffset.find(ref.ioPin);
        return {.cell = ref.ioPin, .offset = found != ioPinOffset.end() ? found->second : Point()};
    }
    NetPin pin;
    pin.cell = ref.inst;
    const auto instance = reader.instMacro.find(ref.inst);
    if (instance == reader.instMacro.end()) {
        return pin;
    }
    const auto macro = reader.macros.find(instance->second);
    if (macro == reader.macros.end()) {
        return pin;
    }
    const MacroRec &record = macro->second;
    if (const auto at = record.pinOffset.find(ref.pin); at != record.pinOffset.end()) {
        pin.offset =
            Point(at->second.x * reader.unitsPerMicron, at->second.y * reader.unitsPerMicron);
    }
    if (const auto input = record.pinIsInput.find(ref.pin); input != record.pinIsInput.end()) {
        pin.isInput = input->second;
    }
    return pin;
}

void LefDefReader::DefParser::assignGroups() {
    std::size_t numCells = 0;
    for (const auto &[name, pattern] : groupPatterns) {
        for (int id = 0; id < static_cast<int>(reader.fences.getNumRegions()); ++id) {
            if (reader.fences.getRegion(id)->name == name) {
                numCells += reader.fences.assignByPrefix(id, pattern, db.getGraph());
                break;
            }
        }
    }
    if (numRegions > 0) {
        ktlog.echo("regions: {} fence(s), {} instance(s) constrained", numRegions, numCells);
    }
}

bool LefDefReader::parseDefFile(const std::string &filePath) {
    GzipInputFile file(filePath);
    if (!file) {
        ktlog.warning("cannot open the DEF file {}", filePath);
        return false;
    }
    DefParser(*this).parse(file);
    return true;
}

}  // namespace ktplace
