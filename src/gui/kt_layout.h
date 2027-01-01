#pragma once

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "geometry/kt_geometry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ktplace::gui {

enum class CellKind : std::uint8_t { Movable, Macro, Pad, MovableMacro };

inline constexpr std::array cellKinds{CellKind::Movable, CellKind::Macro, CellKind::Pad,
                                      CellKind::MovableMacro};

enum class Heat : std::uint8_t { None, CellDensity, PinDensity, RoutingDemand };

inline constexpr std::array heats{Heat::None, Heat::CellDensity, Heat::PinDensity,
                                  Heat::RoutingDemand};

struct LayoutGeometry {
    std::vector<std::string> name;
    std::vector<float> width;
    std::vector<float> height;
    std::vector<CellKind> kind;
    std::vector<std::uint32_t> cellNetStart;
    std::vector<std::uint32_t> cellNet;
    std::vector<std::string> netName;
    NetlistPins pins;
    std::vector<BBox> rows;
    BBox die;
    float typicalWidth = 1.0F;
    double utilisation = 0.0;
    std::array<std::size_t, cellKinds.size()> kindCount{};

    [[nodiscard]] static std::shared_ptr<const LayoutGeometry> of(const ktDM &db);

    [[nodiscard]] std::span<const std::uint32_t> getNetsOf(std::uint32_t cell) const {
        return std::span(cellNet).subspan(cellNetStart[cell],
                                          cellNetStart[cell + 1] - cellNetStart[cell]);
    }
    [[nodiscard]] std::vector<std::uint32_t> getNetsOf(std::span<const std::uint32_t> cells) const;
    [[nodiscard]] std::size_t getCount(CellKind wanted) const {
        return kindCount[static_cast<std::size_t>(wanted)];
    }
};

struct LayoutFences {
    std::vector<Region> regions;
    std::vector<std::int32_t> regionOfCell;

    [[nodiscard]] static std::shared_ptr<const LayoutFences> of(const ktDM &db);
};

struct LayoutFrame {
    std::shared_ptr<const LayoutGeometry> geometry;
    std::shared_ptr<const LayoutFences> fences;
    std::vector<float> x;
    std::vector<float> y;
    double hpwl = 0.0;
    std::string stage;
    bool isCommitted = false;
    double stageSeconds = 0.0;

    [[nodiscard]] static LayoutFrame getCommitted(std::shared_ptr<const LayoutGeometry> geometry,
                                                  std::shared_ptr<const LayoutFences> fences,
                                                  const ktDM &db, std::string stage);
    [[nodiscard]] bool isDrawable() const;
    [[nodiscard]] BBox getCellBounds(std::uint32_t cell) const;
    [[nodiscard]] BBox getCellsBounds(std::span<const std::uint32_t> cells) const;
    [[nodiscard]] BBox getNetBounds(std::uint32_t net) const;
    [[nodiscard]] BBox getNetsBounds(std::span<const std::uint32_t> nets) const;
    [[nodiscard]] HeatMap getHeatMap(Heat heat) const;
};

}  // namespace ktplace::gui
