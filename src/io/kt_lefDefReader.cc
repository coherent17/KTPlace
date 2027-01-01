#include "io/kt_lefDefReader.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"
#include "io/kt_inputReader.h"
#include "util/kt_log.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <oneapi/tbb/parallel_invoke.h>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

namespace fs = std::filesystem;

struct NameHash {
    using is_transparent = void;
    [[nodiscard]] std::size_t operator()(std::string_view name) const noexcept {
        return std::hash<std::string_view>{}(name);
    }
};

template <typename Value>
using ByName = std::unordered_map<std::string, Value, NameHash, std::equal_to<>>;

struct Macro {
    double width = 0.0;
    double height = 0.0;
    ByName<Point> pins;
};

struct Library {
    ByName<Macro> sites;
    ByName<Macro> macros;
};

std::vector<fs::path> getFiles(const fs::path &directory, std::string_view extension) {
    std::vector<fs::path> files;
    for (const fs::directory_entry &entry : fs::directory_iterator(directory)) {
        const std::string name = entry.path().filename().string();
        if (name.ends_with(extension) || name.ends_with(std::format("{}.gz", extension))) {
            files.push_back(entry.path());
        }
    }
    std::ranges::stable_sort(files);
    return files;
}

fs::path getDefFile(const fs::path &directory) {
    const std::vector<fs::path> files = getFiles(directory, ".def");
    const auto floorplan = std::ranges::find_if(files, [](const fs::path &file) {
        return file.filename().string().contains("floorplan");
    });
    return floorplan == files.end() ? files.front() : *floorplan;
}

void readLef(const fs::path &file, Library &library) {
    const std::string text = readText(file).value();
    std::string_view blockName;
    Macro *block = nullptr;
    Point *pin = nullptr;
    forEachEntry(text, '\n', [&](std::string_view line) {
        const std::string_view key = takeWord(line);
        const std::string_view value = takeWord(line);
        if ((key == "MACRO" || key == "SITE") && takeWord(line).empty()) {
            ByName<Macro> &blocks = key == "MACRO" ? library.macros : library.sites;
            block = &blocks[std::string(value)];
            blockName = value;
            pin = nullptr;
        } else if (block == nullptr) {
            return;
        } else if (key == "SIZE") {
            block->width = getNumber(value);
            takeWord(line);
            block->height = getNumber(takeWord(line));
        } else if (key == "PIN") {
            pin = &block->pins[std::string(value)];
        } else if (key == "RECT" && pin != nullptr) {
            *pin = Point(getNumber(value), getNumber(takeWord(line)));
        } else if (key == "END" && !value.empty()) {
            if (pin == nullptr && value == blockName) {
                block = nullptr;
            }
            pin = nullptr;
        }
    });
}

const Macro &getNamed(const ByName<Macro> &macros, std::string_view name) {
    const auto found = macros.find(name);
    if (found == macros.end()) {
        throw std::runtime_error(std::format("no LEF file defines {}", name));
    }
    return found->second;
}

std::string_view takeSection(std::string_view &text, std::string_view name) {
    const std::size_t length = std::min(text.find(std::format("\nEND {}", name)), text.size());
    const std::string_view section = text.substr(0, length);
    text.remove_prefix(length);
    return section;
}

std::optional<Point> takePoint(std::string_view &text) {
    takeUntil(text, '(');
    if (text.empty()) {
        return std::nullopt;
    }
    const double x = getNumber(takeWord(text));
    const double y = getNumber(takeWord(text));
    takeUntil(text, ')');
    return Point(x, y);
}

bool isPlacement(std::string_view word) {
    return word == "PLACED" || word == "FIXED" || word == "COVER";
}

Point getOriented(const Point &p, std::string_view orientation) {
    if (orientation == "S") {
        return Point(-p.x, -p.y);
    }
    if (orientation == "W") {
        return Point(-p.y, p.x);
    }
    if (orientation == "E") {
        return Point(p.y, -p.x);
    }
    if (orientation == "FN") {
        return Point(-p.x, p.y);
    }
    if (orientation == "FS") {
        return Point(p.x, -p.y);
    }
    if (orientation == "FW") {
        return Point(-p.y, -p.x);
    }
    if (orientation == "FE") {
        return Point(p.y, p.x);
    }
    return p;
}

class DefReader {
public:
    DefReader(ktDM &design, const Library &lefLibrary) : db(design), library(lefLibrary) {}

    void read(std::string_view text);

private:
    struct Component {
        std::string_view name;
        const Macro *macro = nullptr;
        Point position;
        bool isFixed = false;
    };

    struct PinSource {
        const Macro *macro = nullptr;
        Point origin;
    };

    void setDieArea(std::string_view statement);
    void addRow(std::string_view statement);
    [[nodiscard]] std::vector<Component> parseComponents(std::string_view text) const;
    void addComponents(std::string_view section);
    void addIoPin(std::string_view statement);
    [[nodiscard]] Point getPinOffset(std::size_t cellId, std::string_view pin) const;
    [[nodiscard]] ParsedNets parseNets(std::string_view text) const;
    void addRegion(std::string_view statement);
    void addGroup(std::string_view statement);

    ktDM &db;
    const Library &library;
    double unitsPerMicron = 1.0;
    std::vector<PinSource> pinSources;
    ConstraintMgr fences;
    std::size_t numFencedCells = 0;
};

void forEachItem(std::string_view section, const auto &visit) {
    forEachEntry(section, ';', [&](std::string_view statement) {
        if (takeWord(statement) == "-") {
            visit(statement);
        }
    });
}

void DefReader::read(std::string_view text) {
    while (!text.empty()) {
        std::string_view statement = takeUntil(text, ';');
        std::string_view key = takeWord(statement);
        if (key == "END") {
            takeWord(statement);
            key = takeWord(statement);
        }
        if (key == "UNITS") {
            takeWord(statement);
            takeWord(statement);
            unitsPerMicron = getNumber(takeWord(statement));
        } else if (key == "DIEAREA") {
            setDieArea(statement);
        } else if (key == "ROW") {
            addRow(statement);
        } else if (key == "PROPERTYDEFINITIONS") {
            takeSection(text, key);
        } else if (key == "COMPONENTS") {
            addComponents(takeSection(text, key));
        } else if (key == "PINS") {
            forEachItem(takeSection(text, key), std::bind_front(&DefReader::addIoPin, this));
        } else if (key == "NETS") {
            const auto parse = std::bind_front(&DefReader::parseNets, this);
            addNets(db.getGraph(), parseInPieces(takeSection(text, key), ";", parse));
        } else if (key == "REGIONS") {
            forEachItem(takeSection(text, key), std::bind_front(&DefReader::addRegion, this));
        } else if (key == "GROUPS") {
            forEachItem(takeSection(text, key), std::bind_front(&DefReader::addGroup, this));
        }
    }
    if (fences.getNumRegions() > 0) {
        ktlog.echo("regions: {} fence(s), {} instance(s) constrained", fences.getNumRegions(),
                   numFencedCells);
    }
    db.setConstraints(std::move(fences));
}

void DefReader::setDieArea(std::string_view statement) {
    BBox area = BBox::getEmpty();
    while (const std::optional<Point> corner = takePoint(statement)) {
        area.extend(*corner);
    }
    db.setDieArea(area);
}

void DefReader::addRow(std::string_view statement) {
    takeWord(statement);
    const Macro &site = getNamed(library.sites, takeWord(statement));
    const double x = getNumber(takeWord(statement));
    const double y = getNumber(takeWord(statement));
    double numSites = 1.0;
    double pitch = site.width * unitsPerMicron;
    for (std::string_view word = takeWord(statement); !word.empty(); word = takeWord(statement)) {
        if (word == "DO") {
            numSites = getNumber(takeWord(statement));
        } else if (word == "STEP") {
            pitch = getNumber(takeWord(statement));
        }
    }
    db.addSubrow(db.addRow(y, site.height * unitsPerMicron, pitch, pitch), x, numSites);
}

std::vector<DefReader::Component> DefReader::parseComponents(std::string_view text) const {
    std::vector<Component> components;
    forEachItem(text, [&](std::string_view statement) {
        Component component;
        component.name = takeWord(statement);
        component.macro = &getNamed(library.macros, takeWord(statement));
        for (std::string_view word = takeWord(statement); !word.empty();
             word = takeWord(statement)) {
            if (isPlacement(word)) {
                component.position = takePoint(statement).value();
                component.isFixed = word != "PLACED";
            }
        }
        components.push_back(component);
    });
    return components;
}

void DefReader::addComponents(std::string_view section) {
    const auto parse = std::bind_front(&DefReader::parseComponents, this);
    for (const std::vector<Component> &components : parseInPieces(section, ";", parse)) {
        for (const Component &component : components) {
            const Macro &macro = *component.macro;
            const std::size_t id = db.addCell(component.name, macro.width * unitsPerMicron,
                                              macro.height * unitsPerMicron);
            db.setCellPosition(id, component.position);
            db.setCellFixed(id, component.isFixed);
            pinSources.push_back({.macro = &macro, .origin = Point()});
        }
    }
}

void DefReader::addIoPin(std::string_view statement) {
    const std::string_view name = takeWord(statement);
    Point position;
    std::string_view orientation;
    std::optional<BBox> shape;
    for (std::string_view word = takeWord(statement); !word.empty(); word = takeWord(statement)) {
        if (isPlacement(word)) {
            position = takePoint(statement).value();
            orientation = takeWord(statement);
        } else if (word == "LAYER" && !shape) {
            const Point corner = takePoint(statement).value();
            shape = BBox(corner, corner);
            shape->extend(takePoint(statement).value());
        }
    }
    BBox box = BBox::getEmpty();
    box.extend(getOriented(shape.value_or(BBox()).lowerLeft, orientation));
    box.extend(getOriented(shape.value_or(BBox()).upperRight, orientation));
    Vertex &pin = db.getGraph().getCell(db.addCell(name, box.getWidth(), box.getHeight(), true));
    pin.isIoPin = true;
    pin.position = Point(position.x + box.lowerLeft.x, position.y + box.lowerLeft.y);
    pinSources.push_back({.macro = nullptr, .origin = Point(-box.lowerLeft.x, -box.lowerLeft.y)});
}

Point DefReader::getPinOffset(std::size_t cellId, std::string_view pin) const {
    const auto &[macro, origin] = pinSources[cellId];
    if (macro == nullptr) {
        return origin;
    }
    const auto found = macro->pins.find(pin);
    return found == macro->pins.end()
               ? Point()
               : Point(found->second.x * unitsPerMicron, found->second.y * unitsPerMicron);
}

ParsedNets DefReader::parseNets(std::string_view text) const {
    ParsedNets parsed;
    forEachItem(text, [&](std::string_view statement) {
        parsed.nets.push_back({.name = takeWord(statement)});
        while (takeWord(statement) == "(") {
            const std::string_view owner = takeWord(statement);
            const std::string_view pin = takeWord(statement);
            takeUntil(statement, ')');
            if (const auto cellId = db.getGraph().getCellNamed(owner == "PIN" ? pin : owner)) {
                parsed.addPin(*cellId, getPinOffset(*cellId, pin));
            } else {
                ++parsed.numUnknownPins;
            }
        }
    });
    return parsed;
}

void DefReader::addRegion(std::string_view statement) {
    const std::string_view name = takeWord(statement);
    std::vector<Point> corners;
    while (const std::optional<Point> corner = takePoint(statement)) {
        corners.push_back(*corner);
    }
    fences.addRegion(std::string(name), corners);
}

void DefReader::addGroup(std::string_view statement) {
    takeWord(statement);
    std::vector<std::string_view> members;
    std::string_view word = takeWord(statement);
    for (; !word.empty() && word != "+"; word = takeWord(statement)) {
        members.push_back(word);
    }
    if (takeWord(statement) != "REGION") {
        return;
    }
    const std::vector<Region> &regions = fences.getRegions();
    const auto region = std::ranges::find(regions, takeWord(statement), &Region::name);
    if (region == regions.end()) {
        return;
    }
    const auto regionId = static_cast<int>(std::distance(regions.begin(), region));
    Graph &graph = db.getGraph();
    for (const std::string_view member : members) {
        if (member.ends_with('*')) {
            numFencedCells +=
                fences.assignByPrefix(regionId, member.substr(0, member.size() - 1), graph);
        } else if (const std::optional<std::size_t> cellId = graph.getCellNamed(member)) {
            graph.getCell(*cellId).regionId = regionId;
            ++numFencedCells;
        }
    }
}

}  // namespace

bool isLefDefDesign(const fs::path &directory) {
    return !getFiles(directory, ".def").empty();
}

std::unique_ptr<ktDM> readLefDef(const fs::path &directory) {
    std::string def;
    Library library;
    const auto readDef = [&] {
        def = readText(getDefFile(directory)).value();
    };
    const auto readLibrary = [&] {
        for (const fs::path &file : getFiles(directory, ".lef")) {
            readLef(file, library);
        }
    };
    tbb::parallel_invoke(readDef, readLibrary);
    auto db = std::make_unique<ktDM>();
    DefReader(*db, library).read(def);
    return db;
}

}  // namespace ktplace
