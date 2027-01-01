#include "datamodel/kt_graph.h"

#include "util/kt_glob.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <numeric>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

std::uint32_t getHash(std::string_view name) {
    return static_cast<std::uint32_t>(std::hash<std::string_view>{}(name));
}

}  // namespace

std::size_t Graph::addCell(std::string_view name) {
    if (2 * cells.size() >= nameSlots.size()) {
        growNameSlots();
    }
    const std::size_t id = cells.size();
    const std::uint32_t hash = getHash(name);
    NameSlot &slot = nameSlots[getSlotOf(name, hash)];
    if (slot.cellId != noCell) {
        throw std::runtime_error(std::format("cell {} already exists", name));
    }
    slot = {.hash = hash, .cellId = static_cast<std::uint32_t>(id)};
    cells.emplace_back().name = name;
    return id;
}

std::size_t Graph::getSlotOf(std::string_view name, std::uint32_t hash) const {
    const std::size_t mask = nameSlots.size() - 1;
    std::size_t at = hash & mask;
    while (nameSlots[at].cellId != noCell &&
           (nameSlots[at].hash != hash || cells[nameSlots[at].cellId].name != name)) {
        at = (at + 1) & mask;
    }
    return at;
}

void Graph::growNameSlots() {
    const std::vector<NameSlot> previous =
        std::exchange(nameSlots, std::vector<NameSlot>(2 * nameSlots.size()));
    const std::size_t mask = nameSlots.size() - 1;
    for (const NameSlot &slot : previous) {
        if (slot.cellId != noCell) {
            std::size_t at = slot.hash & mask;
            while (nameSlots[at].cellId != noCell) {
                at = (at + 1) & mask;
            }
            nameSlots[at] = slot;
        }
    }
}

std::optional<std::size_t> Graph::getCellNamed(std::string_view name) const {
    const std::uint32_t cellId = nameSlots[getSlotOf(name, getHash(name))].cellId;
    return cellId == noCell ? std::nullopt : std::optional<std::size_t>(cellId);
}

std::size_t Graph::getCellId(std::string_view name) const {
    if (const std::optional<std::size_t> id = getCellNamed(name)) {
        return *id;
    }
    throw std::runtime_error(std::format("there is no cell {}", name));
}

std::vector<std::uint32_t> Graph::getCellsNamed(const std::vector<std::string> &patterns) const {
    return getMatches(cells | std::views::transform(&Vertex::name), patterns);
}

std::size_t Graph::addNet(std::string_view name, double weight) {
    nets.push_back({.name = std::string(name), .weight = weight});
    firstPinOfNet.push_back(pins.size());
    return nets.size() - 1;
}

std::size_t Graph::getNetId(std::string_view name) const {
    const auto newestFirst = nets | std::views::reverse;
    const auto found = std::ranges::find(newestFirst, name, &Net::name);
    if (found == newestFirst.end()) {
        throw std::runtime_error(std::format("there is no net {}", name));
    }
    return static_cast<std::size_t>(std::distance(found, newestFirst.end())) - 1;
}

std::vector<std::uint32_t> Graph::getNetsNamed(const std::vector<std::string> &patterns) const {
    return getMatches(nets | std::views::transform(&Net::name), patterns);
}

std::size_t Graph::addPin(std::size_t cellId, std::size_t netId, const Point &offset) {
    if (netId + 1 != nets.size()) {
        throw std::logic_error("the pins of a net are added before the next net");
    }
    if (cellId >= cells.size()) {
        throw std::logic_error("a pin needs a cell of the design");
    }
    const std::size_t id = pins.size();
    pins.push_back({.cellId = static_cast<std::uint32_t>(cellId),
                    .netId = static_cast<std::uint32_t>(netId),
                    .offset = offset});
    ++firstPinOfNet.back();
    return id;
}

PinsByCell::PinsByCell(const Graph &graph)
    : firstOfCell(graph.getNumCells() + 1, 0), pinIds(graph.getNumPins()) {
    for (const Pin &pin : graph.getPins()) {
        ++firstOfCell[pin.cellId + 1];
    }
    std::partial_sum(firstOfCell.begin(), firstOfCell.end(), firstOfCell.begin());
    std::vector<std::uint32_t> next(firstOfCell.begin(), firstOfCell.end() - 1);
    for (std::uint32_t id = 0; id < pinIds.size(); ++id) {
        pinIds[next[graph.getPin(id).cellId]++] = id;
    }
}

NetsByCell::NetsByCell(const Graph &graph) {
    firstOfCell.reserve(graph.getNumCells() + 1);
    nets.reserve(graph.getNumPins());
    const PinsByCell pinsByCell(graph);
    for (std::size_t cell = 0; cell < graph.getNumCells(); ++cell) {
        for (const std::uint32_t id : pinsByCell.getPinIds(cell)) {
            const Pin &pin = graph.getPin(id);
            if (nets.size() == firstOfCell.back() || nets.back().netId != pin.netId) {
                nets.push_back({.netId = pin.netId});
            }
            nets.back().pins.extend(pin.offset);
        }
        firstOfCell.push_back(nets.size());
    }
}

}  // namespace ktplace
