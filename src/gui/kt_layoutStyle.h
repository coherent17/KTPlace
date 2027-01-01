#pragma once

#include "gui/kt_layout.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ktplace::gui {

struct Color {
    float red = 0.0F;
    float green = 0.0F;
    float blue = 0.0F;
    float alpha = 1.0F;

    [[nodiscard]] static constexpr Color of(std::uint32_t rgb, float alpha = 1.0F) {
        const auto getChannel = [rgb](unsigned shift) {
            return static_cast<float>((rgb >> shift) & 0xffU) / 255.0F;
        };
        return {
            .red = getChannel(16), .green = getChannel(8), .blue = getChannel(0), .alpha = alpha};
    }

    friend bool operator==(const Color &, const Color &) = default;
};

enum class Layer : std::uint8_t {
    Rows,
    Fences,
    FixedMacros,
    StandardCells,
    MovableMacros,
    Pads,
    ShortNets,
    LongNets,
    Connectivity,
    Selection,
};

inline constexpr std::array layers{
    Layer::Rows, Layer::Fences,    Layer::FixedMacros, Layer::StandardCells, Layer::MovableMacros,
    Layer::Pads, Layer::ShortNets, Layer::LongNets,    Layer::Connectivity,  Layer::Selection,
};

inline constexpr std::array heatColors{Color::of(0x1b2a49), Color::of(0x2f7f8f),
                                       Color::of(0xf2c14e), Color::of(0xe4572e)};

struct LayerLook {
    Color color;
    bool isShown = true;

    friend bool operator==(const LayerLook &, const LayerLook &) = default;
};

[[nodiscard]] std::string_view getTitle(Layer layer);
[[nodiscard]] std::string_view getKey(Layer layer);
[[nodiscard]] Layer getLayerOf(CellKind kind);

[[nodiscard]] std::string_view getTitle(Heat heat);
[[nodiscard]] std::string_view getKey(Heat heat);

class LayoutStyle {
public:
    LayoutStyle();

    [[nodiscard]] const LayerLook &operator[](Layer layer) const {
        return looks[static_cast<std::size_t>(layer)];
    }
    [[nodiscard]] LayerLook &operator[](Layer layer) {
        return looks[static_cast<std::size_t>(layer)];
    }
    [[nodiscard]] bool showsNets() const {
        return (*this)[Layer::ShortNets].isShown || (*this)[Layer::LongNets].isShown;
    }

    friend bool operator==(const LayoutStyle &, const LayoutStyle &) = default;

    Heat heat = Heat::None;

private:
    std::array<LayerLook, layers.size()> looks;
};

}  // namespace ktplace::gui
