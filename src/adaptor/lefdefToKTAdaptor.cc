#include "adaptor/lefdefToKTAdaptor.h"

#include "geometry/kt_geometry.h"
#include "util/kt_gzipFile.h"
#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace ktplace {

namespace {

class InputTextFile {
public:
    explicit InputTextFile(const std::string &path) : in(path) {}

    std::istream &getStream() {
        return in;
    }
    explicit operator bool() const {
        return static_cast<bool>(in);
    }

private:
    GzipInputFile in;
};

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

std::vector<std::string> LefDefInputAdapter::tokenize(const std::string &line) {
    std::vector<std::string> tokens;
    std::istringstream iss(line);
    std::string tok;
    while (iss >> tok) {
        tokens.push_back(tok);
    }
    return tokens;
}

std::string LefDefInputAdapter::sanitizeName(const std::string &name) {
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

LefDefInputAdapter::LefDefInputAdapter(std::unique_ptr<ktDM> database)
    : db(database ? std::move(database) : std::make_unique<ktDM>()) {}

LefDefInputAdapter::~LefDefInputAdapter() = default;

LefDefInputAdapter::LefDefInputAdapter(LefDefInputAdapter &&) noexcept = default;
LefDefInputAdapter &LefDefInputAdapter::operator=(LefDefInputAdapter &&) noexcept = default;

bool LefDefInputAdapter::isRecognised(const std::string &dirPath) const {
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

std::unique_ptr<ktDM> LefDefInputAdapter::read(const std::string &dirPath) {
    if (!readFromDirectory(dirPath)) {
        return nullptr;
    }
    std::unique_ptr<ktDM> database = releaseDM();
    database->setConstraints(std::move(fences));
    return database;
}

bool LefDefInputAdapter::readFromDirectory(const std::string &dirPath) {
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

bool LefDefInputAdapter::readFromFiles(const std::string &defFile,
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

void LefDefInputAdapter::peekDefUnits(const std::string &filePath) {
    InputTextFile file(filePath);
    if (!file) {
        return;
    }
    unitsPerMicron = 1.0;
    std::string line;
    while (std::getline(file.getStream(), line)) {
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

bool LefDefInputAdapter::parseLefFile(const std::string &filePath) {
    InputTextFile file(filePath);
    if (!file) {
        ktlog.warning("cannot open the LEF file {}", filePath);
        return false;
    }

    std::string line;
    bool inMacro = false;
    std::string macro;
    MacroRec rec;
    bool inPin = false;
    std::string pin;
    bool inSite = false;
    bool inPropDefs = false;
    std::string site;

    while (std::getline(file.getStream(), line)) {
        const auto tokens = tokenize(line);
        if (tokens.empty()) {
            continue;
        }

        if (inPropDefs) {
            if (tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "PROPERTYDEFINITIONS") {
                inPropDefs = false;
            }
            continue;
        }
        if (tokens[0] == "PROPERTYDEFINITIONS") {
            inPropDefs = true;
            continue;
        }

        if (!inMacro && !inSite) {
            if (tokens[0] == "MACRO" && tokens.size() >= 2) {
                inMacro = true;
                inPin = false;
                macro = sanitizeName(tokens[1]);
                rec = MacroRec();
            } else if (tokens[0] == "SITE" && tokens.size() >= 2) {
                inSite = true;
                site = tokens[1];
            } else if (tokens[0] == "UNITS") {
            }
            continue;
        }

        if (inSite) {
            if (tokens[0] == "SIZE" && tokens.size() >= 4) {
                double w = 0.0, h = 0.0;
                if (tryDouble(tokens[1], w)) {
                    siteWidthMicrons = w;
                }
                if (tryDouble(tokens[3], h)) {
                    siteHeightMicrons = h;
                }
            } else if (tokens[0] == "END") {
                inSite = false;
                site.clear();
            }
            continue;
        }

        if (tokens[0] == "SIZE" && tokens.size() >= 4) {
            double w = 1.0, h = 1.0;
            if (tryDouble(tokens[1], w)) {
                rec.widthMicrons = w;
            }
            if (tryDouble(tokens[3], h)) {
                rec.heightMicrons = h;
            }
        } else if (tokens[0] == "PIN" && tokens.size() >= 2) {
            inPin = true;
            pin = sanitizeName(tokens[1]);
            rec.pinExists[pin] = true;
        } else if (tokens[0] == "DIRECTION" && inPin && tokens.size() >= 2) {
            const std::string &d = tokens[1];
            rec.pinIsInput[pin] = (d != "OUTPUT");
        } else if (tokens[0] == "RECT" && inPin && tokens.size() >= 5) {
            double x1 = 0.0, y1 = 0.0;
            tryDouble(tokens[1], x1);
            tryDouble(tokens[2], y1);
            rec.pinOffset[pin] = Point(x1, y1);
        } else if (tokens[0] == "END") {
            if (tokens.size() >= 2) {
                if (inPin && sanitizeName(tokens[1]) == pin) {
                    inPin = false;
                    pin.clear();
                } else if (sanitizeName(tokens[1]) == macro || tokens[1] == macro) {
                    macros[macro] = rec;
                    inMacro = false;
                }
            }
        }
    }
    return true;
}

bool LefDefInputAdapter::parseDefFile(const std::string &filePath) {
    InputTextFile file(filePath);
    if (!file) {
        ktlog.warning("cannot open the DEF file {}", filePath);
        return false;
    }

    std::string line;
    int section = 0;

    std::vector<std::string> regionTokens;
    std::vector<std::string> groupTokens;
    std::size_t numRegions = 0;
    std::size_t numGroupedCells = 0;
    std::vector<std::pair<std::string, std::string>> pendingGroups;

    std::string compName;
    std::string macroName;
    bool compSeen = false;
    bool compPlaced = false;
    bool compFixed = false;
    double compX = 0.0, compY = 0.0;

    std::string pinName;
    bool pinSeen = false;
    bool pinPlaced = false;
    Point pinPosition;
    std::string pinOrient = "N";
    bool pinShaped = false;
    BBox pinShape;
    std::unordered_map<std::string, Point> ioPinOffset;

    std::vector<std::string> netTokens;

    const auto flushComponent = [&]() {
        if (!compSeen) {
            return;
        }
        compSeen = false;
        const std::string cname = sanitizeName(compName);
        auto mIt = macros.find(sanitizeName(macroName));
        double w = unitsPerMicron, h = unitsPerMicron;
        if (mIt != macros.end()) {
            w = mIt->second.widthMicrons * unitsPerMicron;
            h = mIt->second.heightMicrons * unitsPerMicron;
        }
        (void)db->addCell(cname, w, h, false);
        if (compPlaced) {
            db->setCellPosition(cname, Point(compX, compY));
        }
        if (compFixed) {
            db->setCellFixed(cname, true);
        }
        instMacro[cname] = sanitizeName(macroName);
    };

    const auto flushPin = [&]() {
        if (!pinSeen) {
            return;
        }
        pinSeen = false;
        const std::string pname = sanitizeName(pinName);
        double w = std::max(unitsPerMicron, 1.0);
        double h = std::max(unitsPerMicron, 1.0);
        double lowX = 0.0;
        double lowY = 0.0;
        if (const auto mIt = macros.find(pname); mIt != macros.end()) {
            w = mIt->second.widthMicrons * unitsPerMicron;
            h = mIt->second.heightMicrons * unitsPerMicron;
        } else if (pinShaped) {
            const BBox shape = getOrientedBox(pinShape, pinOrient);
            lowX = shape.lowerLeft.x;
            lowY = shape.lowerLeft.y;
            w = shape.getWidth();
            h = shape.getHeight();
        }
        (void)db->addCell(pname, w, h, true);
        db->markIoPin(pname);
        if (pinPlaced) {
            db->setCellPosition(pname, Point(pinPosition.x + lowX, pinPosition.y + lowY));
        }
        ioPinOffset[pname] = Point(-lowX, -lowY);
    };

    while (std::getline(file.getStream(), line)) {
        const auto tokens = tokenize(line);
        if (tokens.empty()) {
            continue;
        }

        if (tokens[0] == "ROW" && tokens.size() >= 13) {
            double x = 0.0, y = 0.0, numX = 0.0, dx = 200.0, dy = 0.0;
            tryDouble(tokens[3], x);
            tryDouble(tokens[4], y);
            if (tokens.size() > 7) {
                tryDouble(tokens[7], numX);
            }
            for (std::size_t i = 8; i + 1 < tokens.size(); ++i) {
                if (tokens[i] == "STEP") {
                    tryDouble(tokens[i + 1], dx);
                    if (i + 2 < tokens.size()) {
                        tryDouble(tokens[i + 2], dy);
                    }
                }
            }
            double rowH = dy > 0.0 ? dy : siteHeightMicrons * unitsPerMicron;
            double siteW = dx > 0.0 ? dx : siteWidthMicrons * unitsPerMicron;
            if (siteW <= 0.0) {
                siteW = 1.0;
            }
            struct Seg {
                double numX, dx, dy;
            };
            std::vector<Seg> segs;
            for (std::size_t i = 6; i + 1 < tokens.size(); ++i) {
                if (tokens[i] != "DO") {
                    continue;
                }
                Seg seg{.numX = 0.0, .dx = dx, .dy = dy};
                tryDouble(tokens[i + 1], seg.numX);
                for (std::size_t j = i; j + 1 < tokens.size(); ++j) {
                    if (tokens[j] != "STEP") {
                        continue;
                    }
                    tryDouble(tokens[j + 1], seg.dx);
                    if (j + 2 < tokens.size()) {
                        tryDouble(tokens[j + 2], seg.dy);
                    }
                    i = j;
                    break;
                }
                segs.push_back(seg);
            }
            if (segs.empty()) {
                segs.push_back(Seg{.numX = numX, .dx = dx, .dy = dy});
            }
            const double h = segs.front().dy > 0.0 ? segs.front().dy : rowH;
            const std::size_t rowId = db->addRow(y, h, siteW, siteW);
            double ox = x;
            for (const Seg &sg : segs) {
                if (sg.numX > 0.0) {
                    (void)db->addSubrow(rowId, ox, sg.numX);
                    ox += sg.numX * siteW;
                }
            }
            continue;
        }
        if (tokens[0] == "DIEAREA") {
            std::vector<double> box;
            for (std::size_t i = 1; i < tokens.size() && box.size() < 4; ++i) {
                double value = 0.0;
                if (tryDouble(tokens[i], value)) {
                    box.push_back(value);
                }
            }
            if (box.size() < 4) {
                continue;
            }
            double x0 = box[0];
            double y0 = box[1];
            double x1 = box[2];
            double y1 = box[3];
            if (x1 <= x0 || y1 <= y0) {
                x1 = std::max(x1, x0 + 1.0);
                y1 = std::max(y1, y0 + 1.0);
            }
            db->setDieArea(BBox(Point(x0, y0), Point(x1, y1)));
            continue;
        }

        if (section == 4) {
            for (const std::string &tok : tokens) {
                if (tok != ";") {
                    regionTokens.push_back(tok);
                    continue;
                }
                if (regionTokens.size() >= 2) {
                    const std::string name = regionTokens[1];
                    std::vector<double> coords;
                    coords.reserve(regionTokens.size());
                    for (std::size_t i = 1; i < regionTokens.size(); ++i) {
                        double value = 0.0;
                        if (tryDouble(regionTokens[i], value)) {
                            coords.push_back(value);
                        }
                    }
                    std::vector<Point> polygon;
                    polygon.reserve(coords.size() / 2);
                    for (std::size_t i = 0; i + 1 < coords.size(); i += 2) {
                        polygon.push_back(Point(coords[i], coords[i + 1]));
                    }
                    if (fences.addRegion(name, std::move(polygon)) != constraintMgr::noRegion) {
                        ++numRegions;
                    }
                }
                regionTokens.clear();
            }
            if (tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "REGIONS") {
                regionTokens.clear();
                section = 0;
            }
            continue;
        }

        if (section == 5) {
            for (const std::string &tok : tokens) {
                if (tok == ";") {
                    if (groupTokens.size() >= 2) {
                        const std::string regionName = sanitizeName(groupTokens[0]);
                        for (std::size_t i = 1; i < groupTokens.size(); ++i) {
                            std::string pattern = groupTokens[i];
                            if (!pattern.empty() && pattern.back() == '*') {
                                pattern.pop_back();
                            }
                            if (!pattern.empty()) {
                                pendingGroups.emplace_back(regionName, sanitizeName(pattern));
                            }
                        }
                    }
                    groupTokens.clear();
                } else if (tok != "-" && tok != "+" && tok != "REGION") {
                    groupTokens.push_back(tok);
                }
            }
            if (tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "GROUPS") {
                groupTokens.clear();
                section = 0;
            }
            continue;
        }

        if (tokens[0] == "REGIONS") {
            section = 4;
            regionTokens.clear();
            continue;
        }
        if (tokens[0] == "GROUPS") {
            section = 5;
            groupTokens.clear();
            continue;
        }
        if (tokens[0] == "COMPONENTS") {
            section = 1;
            continue;
        }
        if (section == 1 && tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "COMPONENTS") {
            flushComponent();
            flushPin();
            section = 0;
            continue;
        }
        if (tokens[0] == "PINS") {
            flushComponent();
            flushPin();
            section = 2;
            continue;
        }
        if (section == 2 && tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "PINS") {
            flushPin();
            section = 0;
            continue;
        }
        if (tokens[0] == "NETS") {
            flushPin();
            netTokens.clear();
            section = 3;
            continue;
        }
        if (section == 3 && tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "NETS") {
            section = 0;
            continue;
        }
        if (tokens[0] == "END" && tokens.size() >= 2 && tokens[1] == "DESIGN") {
            flushComponent();
            flushPin();
            section = 0;
            continue;
        }

        if (section == 1) {
            if (tokens[0] == "-" && tokens.size() >= 3) {
                flushComponent();
                compName = tokens[1];
                macroName = tokens[2];
                compSeen = true;
                compPlaced = false;
                compFixed = false;
                compX = 0.0;
                compY = 0.0;
                for (std::size_t i = 3; i < tokens.size(); ++i) {
                    if (tokens[i] == "PLACED" || tokens[i] == "FIXED") {
                        std::size_t c = i + 1;
                        if (c < tokens.size() && tokens[c] == "(") {
                            ++c;
                        }
                        double tx = 0.0, ty = 0.0;
                        if (c + 1 < tokens.size() && tryDouble(tokens[c], tx) &&
                            tryDouble(tokens[c + 1], ty)) {
                            compPlaced = true;
                            compFixed = (tokens[i] == "FIXED");
                            compX = tx;
                            compY = ty;
                        }
                    } else if (tokens[i] == "UNPLACED") {
                        compPlaced = false;
                    }
                }
            } else if (tokens[0] == "+") {
                if (tokens.size() >= 2 && tokens[1] == "PLACED" && tokens.size() >= 6) {
                    compPlaced = true;
                    tryDouble(tokens[3], compX);
                    tryDouble(tokens[4], compY);
                } else if (tokens.size() >= 2 && tokens[1] == "FIXED" && tokens.size() >= 6) {
                    compPlaced = true;
                    compFixed = true;
                    tryDouble(tokens[3], compX);
                    tryDouble(tokens[4], compY);
                } else if (tokens.size() >= 2 && tokens[1] == "UNPLACED") {
                    compPlaced = false;
                }
            }
            continue;
        }

        if (section == 2) {
            if (tokens[0] == "-" && tokens.size() >= 2) {
                flushPin();
                pinName = tokens[1];
                pinSeen = true;
                pinPlaced = false;
                pinPosition = Point();
                pinOrient = "N";
                pinShaped = false;
            }
            if (pinSeen) {
                scanPinTokens(tokens, pinPlaced, pinPosition, pinOrient, pinShaped, pinShape);
            }
            continue;
        }

        if (section == 3) {
            netTokens.insert(netTokens.end(), tokens.begin(), tokens.end());
            continue;
        }
    }

    flushComponent();
    flushPin();

    std::string netName;
    std::vector<NetPinRef> pins;
    bool haveNet = false;
    bool inGroup = false;
    std::vector<std::string> group;

    const auto resolveGroup = [&]() {
        if (group.empty()) {
            return;
        }
        NetPinRef ref;
        if (!group.empty() && group[0] == "PIN") {
            ref.ioPin = sanitizeName(group[1]);
        } else if (group.size() >= 2) {
            ref.inst = sanitizeName(group[0]);
            ref.pin = sanitizeName(group[1]);
        }
        group.clear();
        pins.push_back(std::move(ref));
    };

    const auto flushNet = [&]() {
        if (!haveNet) {
            return;
        }
        haveNet = false;
        std::string name = netName;
        netName.clear();
        if (name.empty()) {
            return;
        }
        while (db->hasCell(name)) {
            name += "__NET";
        }
        if (!db->hasNet(name)) {
            (void)db->addNet(name, 1.0);
        }
        for (const NetPinRef &ref : pins) {
            std::string cell;
            Point offset;
            bool isInput = false;
            if (!ref.inst.empty()) {
                cell = ref.inst;
                auto it = instMacro.find(cell);
                if (it != instMacro.end()) {
                    auto mIt = macros.find(it->second);
                    if (mIt != macros.end()) {
                        const MacroRec &mr = mIt->second;
                        auto pOff = mr.pinOffset.find(ref.pin);
                        if (pOff != mr.pinOffset.end()) {
                            offset = Point(pOff->second.x * unitsPerMicron,
                                           pOff->second.y * unitsPerMicron);
                        }
                        auto pIn = mr.pinIsInput.find(ref.pin);
                        if (pIn != mr.pinIsInput.end()) {
                            isInput = pIn->second;
                        }
                    }
                }
            } else {
                cell = ref.ioPin;
                if (const auto off = ioPinOffset.find(cell); off != ioPinOffset.end()) {
                    offset = off->second;
                }
            }
            if (cell.empty() || !db->hasCell(cell)) {
                continue;
            }
            try {
                (void)db->addPin(cell, name, offset, isInput);
            } catch (const std::exception &e) {
                ktlog.warning("DEF net '{}' pin '{}' skipped: {}", name, cell, e.what());
            }
        }
        pins.clear();
    };

    for (const std::string &tok : netTokens) {
        if (tok == "-") {
            flushNet();
            haveNet = true;
            inGroup = false;
        } else if (tok == ";") {
            flushNet();
            inGroup = false;
        } else if (tok == "(") {
            inGroup = true;
            group.clear();
        } else if (tok == ")") {
            inGroup = false;
            resolveGroup();
        } else if (tok == "+") {
        } else if (inGroup) {
            group.push_back(tok);
        } else if (haveNet) {
            if (!netName.empty()) {
                netName += "_";
            }
            netName += tok;
        }
    }
    flushNet();

    for (const auto &[regionName, pattern] : pendingGroups) {
        int regionId = constraintMgr::noRegion;
        for (std::size_t i = 0; i < fences.getNumRegions(); ++i) {
            if (fences.getRegion(static_cast<int>(i))->name == regionName) {
                regionId = static_cast<int>(i);
                break;
            }
        }
        if (regionId == constraintMgr::noRegion) {
            continue;
        }
        const std::size_t assigned = fences.assignByPrefix(regionId, pattern, db->getGraph());
        numGroupedCells += assigned;
    }

    if (numRegions > 0) {
        ktlog.echo("regions: {} fence(s), {} instance(s) constrained", numRegions, numGroupedCells);
    }

    return true;
}

}  // namespace ktplace
