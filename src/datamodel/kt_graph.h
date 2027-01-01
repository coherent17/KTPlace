#pragma once

#include "geometry/kt_geometry.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ktplace {

class Vertex {
public:
    std::string name;

    double width = 0.0;
    double height = 0.0;
    Point position;

    bool isTerminal = false;
    bool isFixed = false;
    bool isIoPin = false;

    int regionId = -1;

    [[nodiscard]] bool isMovable() const noexcept {
        return !isFixed && !isTerminal;
    }
    [[nodiscard]] double getArea() const noexcept {
        return width * height;
    }
    [[nodiscard]] BBox getBox() const {
        return BBox::of(position.x, position.y, width, height);
    }
};

class Net {
public:
    std::string name;
    double weight = 1.0;
};

class Pin {
public:
    std::uint32_t cellId = 0;
    std::uint32_t netId = 0;
    Point offset;
};

class Graph {
public:
    std::size_t addCell(std::string_view name);
    [[nodiscard]] std::optional<std::size_t> getCellNamed(std::string_view name) const;
    [[nodiscard]] std::size_t getCellId(std::string_view name) const;
    [[nodiscard]] std::vector<std::uint32_t> getCellsNamed(
        const std::vector<std::string> &patterns) const;
    [[nodiscard]] Vertex &getCell(std::size_t id) {
        return cells.at(id);
    }
    [[nodiscard]] const Vertex &getCell(std::size_t id) const {
        return cells.at(id);
    }
    [[nodiscard]] std::span<Vertex> getCells() noexcept {
        return cells;
    }
    [[nodiscard]] std::span<const Vertex> getCells() const noexcept {
        return cells;
    }
    [[nodiscard]] std::size_t getNumCells() const noexcept {
        return cells.size();
    }

    std::size_t addNet(std::string_view name, double weight = 1.0);
    [[nodiscard]] std::size_t getNetId(std::string_view name) const;
    [[nodiscard]] std::vector<std::uint32_t> getNetsNamed(
        const std::vector<std::string> &patterns) const;
    [[nodiscard]] const Net &getNet(std::size_t id) const {
        return nets.at(id);
    }
    [[nodiscard]] std::size_t getNumNets() const noexcept {
        return nets.size();
    }

    std::size_t addPin(std::size_t cellId, std::size_t netId, const Point &offset);
    [[nodiscard]] const std::vector<Pin> &getPins() const noexcept {
        return pins;
    }
    [[nodiscard]] const Pin &getPin(std::size_t id) const {
        return pins.at(id);
    }
    [[nodiscard]] std::size_t getNumPins() const noexcept {
        return pins.size();
    }

    [[nodiscard]] std::size_t getFirstPin(std::size_t netId) const {
        return firstPinOfNet.at(netId);
    }
    [[nodiscard]] std::span<const Pin> getNetPins(std::size_t netId) const {
        const std::size_t first = firstPinOfNet[netId];
        return std::span(pins).subspan(first, firstPinOfNet.at(netId + 1) - first);
    }

private:
    static constexpr std::uint32_t noCell = static_cast<std::uint32_t>(-1);

    struct NameSlot {
        std::uint32_t hash = 0;
        std::uint32_t cellId = noCell;
    };

    [[nodiscard]] std::size_t getSlotOf(std::string_view name, std::uint32_t hash) const;
    void growNameSlots();

    std::vector<Vertex> cells;
    std::vector<Net> nets;
    std::vector<Pin> pins;

    std::vector<std::size_t> firstPinOfNet{0};
    std::vector<NameSlot> nameSlots = std::vector<NameSlot>(16);
};

struct NetOfCell {
    std::uint32_t netId = 0;
    BBox pins = BBox::getEmpty();
};

class NetsByCell {
public:
    explicit NetsByCell(const Graph &graph);

    [[nodiscard]] std::span<const NetOfCell> getNets(std::size_t cellId) const {
        const std::size_t first = firstOfCell[cellId];
        return std::span(nets).subspan(first, firstOfCell.at(cellId + 1) - first);
    }

private:
    std::vector<std::size_t> firstOfCell{0};
    std::vector<NetOfCell> nets;
};

class PinsByCell {
public:
    explicit PinsByCell(const Graph &graph);

    [[nodiscard]] std::span<const std::uint32_t> getPinIds(std::size_t cellId) const {
        const std::size_t first = firstOfCell[cellId];
        return std::span(pinIds).subspan(first, firstOfCell.at(cellId + 1) - first);
    }

private:
    std::vector<std::uint32_t> firstOfCell;
    std::vector<std::uint32_t> pinIds;
};

}  // namespace ktplace
