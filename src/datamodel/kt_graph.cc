#include "datamodel/kt_graph.h"

#include <algorithm>
#include <stdexcept>

namespace ktplace {

Graph::Graph() = default;
Graph::~Graph() = default;

std::size_t Graph::addCell(const std::string &name) {
    if (cellByName.find(name) != cellByName.end()) {
        throw std::runtime_error("Cell " + name + " already exists");
    }
    Vertex cell;
    cell.name = name;
    cells.push_back(std::move(cell));
    cellPinIds.emplace_back();
    cellByName[name] = cells.size() - 1;
    return cells.size() - 1;
}

bool Graph::hasCell(const std::string &name) const {
    return cellByName.find(name) != cellByName.end();
}

std::size_t Graph::getCellId(const std::string &name) const {
    const auto it = cellByName.find(name);
    if (it == cellByName.end()) {
        throw std::runtime_error("Vertex " + name + " not found");
    }
    return it->second;
}

std::size_t Graph::addNet(const std::string &name, double weight) {
    if (netByName.find(name) != netByName.end()) {
        throw std::runtime_error("Net " + name + " already exists");
    }
    Net net;
    net.name = name;
    net.weight = weight;
    nets.push_back(std::move(net));
    firstPinOfNet.push_back(pins.size());
    netByName[name] = nets.size() - 1;
    return nets.size() - 1;
}

bool Graph::hasNet(const std::string &name) const {
    return netByName.find(name) != netByName.end();
}

std::size_t Graph::getNetId(const std::string &name) const {
    const auto it = netByName.find(name);
    if (it == netByName.end()) {
        throw std::runtime_error("Net " + name + " not found");
    }
    return it->second;
}

std::size_t Graph::addPin(std::size_t cellId, std::size_t netId, PinRole role,
                          const Point &offset) {
    if (cellId >= cells.size()) {
        throw std::runtime_error("Vertex " + std::to_string(cellId) + " not found");
    }
    if (netId >= nets.size()) {
        throw std::runtime_error("Net " + std::to_string(netId) + " not found");
    }
    const std::size_t id = firstPinOfNet[netId + 1];
    if (id < pins.size()) {
        shiftPinIds(id);
    }
    pins.insert(pins.begin() + static_cast<std::ptrdiff_t>(id),
                Pin{.cellId = static_cast<std::uint32_t>(cellId),
                    .netId = static_cast<std::uint32_t>(netId),
                    .role = role,
                    .offset = offset});
    std::for_each(firstPinOfNet.begin() + static_cast<std::ptrdiff_t>(netId) + 1,
                  firstPinOfNet.end(), [](std::size_t &first) {
                      ++first;
                  });
    std::vector<std::size_t> &pinsOfCell = cellPinIds[cellId];
    pinsOfCell.insert(std::ranges::lower_bound(pinsOfCell, id), id);
    return id;
}

void Graph::shiftPinIds(std::size_t first) {
    for (std::vector<std::size_t> &ids : cellPinIds) {
        for (auto id = std::ranges::lower_bound(ids, first); id != ids.end(); ++id) {
            ++*id;
        }
    }
}

void Graph::clear() {
    cells.clear();
    nets.clear();
    pins.clear();
    cellByName.clear();
    netByName.clear();
    firstPinOfNet.assign(1, 0);
    cellPinIds.clear();
}

}  // namespace ktplace
