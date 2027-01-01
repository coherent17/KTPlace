#include "gui/kt_layoutStyle.h"

#include "gui/kt_layout.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace ktplace::gui {

namespace {

struct LayerInfo {
    std::string_view title;
    std::string_view key;
    std::uint32_t color;
    bool isShown;
};

constexpr std::array<LayerInfo, layers.size()> infos{{
    {"Placement rows", "rows", 0x2a2f3c, true},
    {"Fence regions", "fences", 0xa78bfa, true},
    {"Fixed macros", "macros", 0x64708c, true},
    {"Standard cells", "cells", 0x5b93f5, true},
    {"Movable macros", "blocks", 0xf0a95c, true},
    {"I/O pads", "pads", 0xa3aec2, true},
    {"Short nets", "short_nets", 0x4fe3c8, false},
    {"Long nets", "long_nets", 0xff7ab8, false},
    {"Routing demand", "demand", 0xf9734a, false},
    {"Selection", "selection", 0xffd34e, true},
}};

const LayerInfo &getInfo(Layer layer) {
    return infos[static_cast<std::size_t>(layer)];
}

}  // namespace

std::string_view getTitle(Layer layer) {
    return getInfo(layer).title;
}

std::string_view getKey(Layer layer) {
    return getInfo(layer).key;
}

std::optional<Layer> getLayerNamed(std::string_view key) {
    const auto found = std::ranges::find(layers, key, getKey);
    return found == layers.end() ? std::nullopt : std::optional(*found);
}

Layer getLayerOf(CellKind kind) {
    switch (kind) {
        case CellKind::Macro:
            return Layer::FixedMacros;
        case CellKind::MovableMacro:
            return Layer::MovableMacros;
        case CellKind::Pad:
            return Layer::Pads;
        case CellKind::Movable:
            break;
    }
    return Layer::StandardCells;
}

LayoutStyle::LayoutStyle() {
    for (const Layer layer : layers) {
        (*this)[layer] = {.color = Color::of(getInfo(layer).color),
                          .isShown = getInfo(layer).isShown};
    }
}

}  // namespace ktplace::gui
