#include "gui/kt_selectionSet.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

std::vector<std::uint32_t> getSorted(std::vector<std::uint32_t> ids) {
    std::ranges::sort(ids);
    const auto repeated = std::ranges::unique(ids);
    ids.erase(repeated.begin(), repeated.end());
    return ids;
}

}  // namespace

void SelectionSet::selectCells(std::vector<std::uint32_t> chosen) {
    cells = getSorted(std::move(chosen));
    ++version;
}

void SelectionSet::addCells(std::span<const std::uint32_t> chosen) {
    cells.insert(cells.end(), chosen.begin(), chosen.end());
    selectCells(std::move(cells));
}

void SelectionSet::toggleCell(std::uint32_t cell) {
    if (const auto at = std::ranges::lower_bound(cells, cell); at != cells.end() && *at == cell) {
        cells.erase(at);
    } else {
        cells.insert(at, cell);
    }
    ++version;
}

void SelectionSet::markNets(std::vector<std::uint32_t> chosen) {
    nets = getSorted(std::move(chosen));
    ++version;
}

void SelectionSet::clear() {
    cells.clear();
    nets.clear();
    ++version;
}

}  // namespace ktplace::gui
