#pragma once

#include "gui/kt_layout.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

class LayoutView;

class SelectionPanel {
public:
    explicit SelectionPanel(LayoutView &layoutView) : view(layoutView) {}

    void draw();

private:
    struct NetRow {
        std::uint32_t net = 0;
        std::size_t pins = 0;
        double hpwl = 0.0;
    };

    void update();
    void describeCell(const LayoutFrame &frame, std::uint32_t cell);
    void describeCells(const LayoutFrame &frame, std::span<const std::uint32_t> cells);
    void describeNets(const LayoutFrame &frame, std::span<const std::uint32_t> nets);
    void findLongestNets(const LayoutFrame &frame);
    void drawNets();

    LayoutView &view;
    std::size_t described = 0;
    std::size_t framesSeen = 0;
    std::vector<std::uint32_t> longest;
    std::string title;
    std::vector<std::pair<std::string, std::string>> properties;
    std::vector<NetRow> rows;
};

}  // namespace ktplace::gui
