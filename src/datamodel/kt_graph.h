#pragma once

#include "geometry/kt_geometry.h"

#include <cstddef>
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
    std::size_t id = 0;
    std::string name;

    double width = 0.0;
    double height = 0.0;
    Point position;

    bool isTerminal = false;
    bool isFixed = false;
    bool isIoPin = false;

    int regionId = -1;
};

class Net {
public:
    std::size_t id = 0;
    std::string name;
    double weight = 1.0;
};

class Pin {
public:
    std::size_t id = 0;
    std::size_t cellId = 0;
    std::size_t netId = 0;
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
    [[nodiscard]] Vertex &getCell(std::size_t id);
    [[nodiscard]] const Vertex &getCell(std::size_t id) const;
    [[nodiscard]] std::size_t getNumCells() const;

    [[nodiscard]] std::size_t addNet(const std::string &name, double weight = 1.0);
    [[nodiscard]] bool hasNet(const std::string &name) const;
    [[nodiscard]] std::size_t getNetId(const std::string &name) const;
    [[nodiscard]] const Net &getNet(std::size_t id) const;
    [[nodiscard]] std::size_t getNumNets() const;

    [[nodiscard]] std::size_t addPin(std::size_t cellId, std::size_t netId, PinRole role,
                                     const Point &offset);
    [[nodiscard]] const std::vector<Pin> &getPins() const;
    [[nodiscard]] const Pin &getPin(std::size_t id) const;
    [[nodiscard]] std::size_t getNumPins() const;

    [[nodiscard]] const std::vector<std::size_t> &getNetPins(std::size_t netId) const;

    [[nodiscard]] const std::vector<std::size_t> &getCellPins(std::size_t cellId) const;

    void clear();

private:
    std::vector<Vertex> cells;
    std::vector<Net> nets;
    std::vector<Pin> pins;

    std::unordered_map<std::string, std::size_t> cellByName;
    std::unordered_map<std::string, std::size_t> netByName;

    std::vector<std::vector<std::size_t>> netPinIds;
    std::vector<std::vector<std::size_t>> cellPinIds;

    static const std::vector<std::size_t> noPins;
};

}  // namespace ktplace
