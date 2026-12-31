#pragma once

#include "geometry/kt_geometry.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace ktplace {

enum class PinRole {
    Driver,
    Receiver,
};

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
    PinRole role = PinRole::Receiver;

    Point offset;
};

class Graph {
public:
    Graph();
    ~Graph();

    Graph(const Graph &) = delete;
    Graph &operator=(const Graph &) = delete;

    Graph(Graph &&) noexcept = default;
    Graph &operator=(Graph &&) noexcept = default;

    [[nodiscard]] std::size_t addCell(const std::string &name);
    [[nodiscard]] bool hasCell(const std::string &name) const;
    [[nodiscard]] std::size_t getCellId(const std::string &name) const;
    [[nodiscard]] Vertex &getCell(std::size_t id) {
        return cells.at(id);
    }
    [[nodiscard]] const Vertex &getCell(std::size_t id) const {
        return cells.at(id);
    }
    [[nodiscard]] std::size_t getNumCells() const noexcept {
        return cells.size();
    }

    [[nodiscard]] std::size_t addNet(const std::string &name, double weight = 1.0);
    [[nodiscard]] bool hasNet(const std::string &name) const;
    [[nodiscard]] std::size_t getNetId(const std::string &name) const;
    [[nodiscard]] const Net &getNet(std::size_t id) const {
        return nets.at(id);
    }
    [[nodiscard]] std::size_t getNumNets() const noexcept {
        return nets.size();
    }

    [[nodiscard]] std::size_t addPin(std::size_t cellId, std::size_t netId, PinRole role,
                                     const Point &offset);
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

    [[nodiscard]] const std::vector<std::size_t> &getCellPins(std::size_t cellId) const {
        return cellPinIds.at(cellId);
    }

    void clear();

private:
    void shiftPinIds(std::size_t first);

    std::vector<Vertex> cells;
    std::vector<Net> nets;
    std::vector<Pin> pins;

    std::unordered_map<std::string, std::size_t> cellByName;
    std::unordered_map<std::string, std::size_t> netByName;

    std::vector<std::size_t> firstPinOfNet{0};
    std::vector<std::vector<std::size_t>> cellPinIds;
};

}  // namespace ktplace
