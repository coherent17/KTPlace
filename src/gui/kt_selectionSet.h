#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ktplace::gui {

class SelectionSet {
public:
    void selectCells(std::vector<std::uint32_t> chosen);
    void addCells(std::span<const std::uint32_t> chosen);
    void toggleCell(std::uint32_t cell);
    void markNets(std::vector<std::uint32_t> chosen);
    void clear();

    [[nodiscard]] const std::vector<std::uint32_t> &getCells() const {
        return cells;
    }
    [[nodiscard]] const std::vector<std::uint32_t> &getNets() const {
        return nets;
    }
    [[nodiscard]] bool empty() const {
        return cells.empty() && nets.empty();
    }
    [[nodiscard]] std::size_t getVersion() const {
        return version;
    }

private:
    std::vector<std::uint32_t> cells;
    std::vector<std::uint32_t> nets;
    std::size_t version = 0;
};

}  // namespace ktplace::gui
