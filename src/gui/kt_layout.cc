#include "gui/kt_layout.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "geometry/kt_geometry.h"
#include "util/kt_glob.h"
#include "util/kt_parallel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr double macroAreaInTypicalCells = 16.0;
constexpr std::size_t demandBinsAcross = 256;
constexpr double cellsPerBin = 16.0;
constexpr float leastRoomInBin = 0.05F;

float getMedian(std::vector<float> values) {
    if (values.empty()) {
        return 1.0F;
    }
    const auto mid = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, mid);
    return *mid > 0.0F ? *mid : 1.0F;
}

void addCells(LayoutGeometry &geometry, const Graph &graph) {
    std::vector<float> movableWidths;
    std::vector<float> movableHeights;
    for (const Vertex &cell : graph.getCells()) {
        geometry.name.push_back(cell.name);
        geometry.width.push_back(static_cast<float>(cell.width));
        geometry.height.push_back(static_cast<float>(cell.height));
        geometry.fenceOf.push_back(cell.regionId);
        if (!cell.isFixed) {
            movableWidths.push_back(geometry.width.back());
            movableHeights.push_back(geometry.height.back());
        }
    }
    geometry.typicalWidth = getMedian(std::move(movableWidths));
    const double macroArea =
        macroAreaInTypicalCells * geometry.typicalWidth * getMedian(std::move(movableHeights));
    for (const Vertex &cell : graph.getCells()) {
        const bool isLarge = cell.getArea() > macroArea;
        const CellKind kind = cell.isTerminal && !isLarge ? CellKind::Pad
                              : cell.isFixed              ? CellKind::Macro
                              : isLarge                   ? CellKind::MovableMacro
                                                          : CellKind::Movable;
        geometry.kind.push_back(kind);
        ++geometry.kindCount[static_cast<std::size_t>(kind)];
    }
}

void addNets(LayoutGeometry &geometry, const Graph &graph) {
    geometry.pins = NetlistPins::of(graph);
    for (std::size_t net = 0; net < graph.getNumNets(); ++net) {
        geometry.netName.push_back(graph.getNet(net).name);
    }
    const PinsByCell pinsByCell(graph);
    geometry.cellNetStart.push_back(0);
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const std::size_t first = geometry.cellNet.size();
        for (const std::uint32_t pinId : pinsByCell.getPinIds(v)) {
            const std::uint32_t net = graph.getPin(pinId).netId;
            if (geometry.cellNet.size() == first || geometry.cellNet.back() != net) {
                geometry.cellNet.push_back(net);
            }
        }
        geometry.cellNetStart.push_back(static_cast<std::uint32_t>(geometry.cellNet.size()));
    }
}

void addRows(LayoutGeometry &geometry, const std::vector<RowInfo> &rows) {
    for (const RowInfo &row : rows) {
        geometry.rows.emplace_back(Point(row.getXlo(), row.coordinate),
                                   Point(row.getXhi(), row.coordinate + row.height));
    }
    std::ranges::stable_sort(geometry.rows, {}, [](const BBox &row) {
        return row.lowerLeft.y;
    });
}

HeatMap getEmptyMap(const LayoutGeometry &geometry) {
    const double binsAcross = std::sqrt(static_cast<double>(geometry.width.size()) / cellsPerBin);
    return HeatMap::of(geometry.die,
                       std::clamp<std::size_t>(static_cast<std::size_t>(binsAcross), 16, 256));
}

template <typename Add>
std::vector<float> getBinTotals(const HeatMap &map, std::size_t count, Add add) {
    constexpr std::size_t numParts = 16;
    std::vector<std::vector<float>> parts(numParts, std::vector<float>(map.values.size()));
    parallelFor(
        numParts,
        [&](std::size_t part) {
            const std::size_t end = (part + 1) * count / numParts;
            for (std::size_t i = part * count / numParts; i < end; ++i) {
                add(parts[part], static_cast<std::uint32_t>(i));
            }
        },
        1);
    for (const std::vector<float> &part : std::span(parts).subspan(1)) {
        std::ranges::transform(parts.front(), part, parts.front().begin(), std::plus{});
    }
    return std::move(parts.front());
}

void addArea(std::vector<float> &totals, const HeatMap &map, const BBox &box) {
    const Point first = map.getBin(box.lowerLeft);
    const Point last = map.getBin(box.upperRight);
    const Interval x(std::max(first.x, 0.0), std::min(last.x, static_cast<double>(map.nx)));
    const Interval y(std::max(first.y, 0.0), std::min(last.y, static_cast<double>(map.ny)));
    const auto getShare = [](const Interval &span, std::size_t bin) {
        const auto start = static_cast<double>(bin);
        return std::min(span.end, start + 1.0) - std::max(span.start, start);
    };
    for (auto iy = static_cast<std::size_t>(y.start); static_cast<double>(iy) < y.end; ++iy) {
        for (auto ix = static_cast<std::size_t>(x.start); static_cast<double>(ix) < x.end; ++ix) {
            totals[iy * map.nx + ix] += static_cast<float>(getShare(x, ix) * getShare(y, iy));
        }
    }
}

HeatMap getCellDensity(const LayoutFrame &frame) {
    const LayoutGeometry &geometry = *frame.geometry;
    HeatMap map = getEmptyMap(geometry);
    const auto getCovered = [&](bool wantsFixed) {
        return getBinTotals(
            map, frame.x.size(), [&](std::vector<float> &totals, std::uint32_t cell) {
                const CellKind kind = geometry.kind[cell];
                if (kind != CellKind::Pad && (kind == CellKind::Macro) == wantsFixed) {
                    addArea(totals, map, frame.getCellBounds(cell));
                }
            });
    };
    std::vector<float> room(map.values.size());
    addArea(room, map, geometry.die);
    const std::vector<float> blocked = getCovered(true);
    std::ranges::transform(room, blocked, room.begin(), std::minus{});
    map.values = getCovered(false);
    std::ranges::transform(map.values, room, map.values.begin(), [](float used, float open) {
        return open > leastRoomInBin ? used / open : 0.0F;
    });
    map.measure();
    return map;
}

HeatMap getPinDensity(const LayoutFrame &frame) {
    const NetlistPins &pins = frame.geometry->pins;
    HeatMap map = getEmptyMap(*frame.geometry);
    map.values =
        getBinTotals(map, pins.pinCell.size(), [&](std::vector<float> &totals, std::uint32_t pin) {
            const std::uint32_t cell = pins.pinCell[pin];
            const Point bin =
                map.getBin(Point(frame.x[cell] + pins.pinDx[pin], frame.y[cell] + pins.pinDy[pin]));
            if (bin.x >= 0.0 && bin.y >= 0.0 && bin.x < static_cast<double>(map.nx) &&
                bin.y < static_cast<double>(map.ny)) {
                totals[static_cast<std::size_t>(bin.y) * map.nx +
                       static_cast<std::size_t>(bin.x)] += 1.0F;
            }
        });
    map.measure();
    return map;
}

}  // namespace

std::shared_ptr<const LayoutGeometry> LayoutGeometry::of(const ktDM &db) {
    auto geometry = std::make_shared<LayoutGeometry>();
    addCells(*geometry, db.getGraph());
    addNets(*geometry, db.getGraph());
    addRows(*geometry, db.getRows());
    geometry->fences = db.getConstraints().getRegions();
    geometry->die = db.getPlacementDieBox();
    const double freeArea = db.getFreeRowArea();
    geometry->utilisation = freeArea > 0.0 ? db.getMovableArea() / freeArea : 0.0;
    return geometry;
}

std::vector<std::uint32_t> LayoutGeometry::getNetsOf(std::span<const std::uint32_t> cells) const {
    std::vector<bool> isReached(netName.size());
    for (const std::uint32_t cell : cells) {
        for (const std::uint32_t net : getNetsOf(cell)) {
            isReached[net] = true;
        }
    }
    std::vector<std::uint32_t> nets;
    for (std::uint32_t net = 0; net < isReached.size(); ++net) {
        if (isReached[net]) {
            nets.push_back(net);
        }
    }
    return nets;
}

LayoutFrame LayoutFrame::getCommitted(std::shared_ptr<const LayoutGeometry> geometry,
                                      const ktDM &db, std::string stage) {
    LayoutFrame frame;
    for (const Vertex &cell : db.getGraph().getCells()) {
        frame.x.push_back(static_cast<float>(cell.position.x));
        frame.y.push_back(static_cast<float>(cell.position.y));
    }
    frame.geometry = std::move(geometry);
    frame.hpwl = db.getHpwl();
    frame.stage = std::move(stage);
    frame.isCommitted = true;
    return frame;
}

bool LayoutFrame::isDrawable() const {
    return geometry && x.size() == geometry->width.size() && y.size() == x.size();
}

BBox LayoutFrame::getCellBounds(std::uint32_t cell) const {
    return BBox::of(x[cell], y[cell], geometry->width[cell], geometry->height[cell]);
}

BBox LayoutFrame::getCellsBounds(std::span<const std::uint32_t> cells) const {
    BBox box = BBox::getEmpty();
    for (const std::uint32_t cell : cells) {
        box.extend(getCellBounds(cell));
    }
    return box;
}

BBox LayoutFrame::getNetBounds(std::uint32_t net) const {
    return geometry->pins.getNetBox(net, x, y);
}

BBox LayoutFrame::getNetsBounds(std::span<const std::uint32_t> nets) const {
    BBox box = BBox::getEmpty();
    for (const std::uint32_t net : nets) {
        box.extend(getNetBounds(net));
    }
    return box;
}

HeatMap LayoutFrame::getHeatMap(Heat heat) const {
    switch (heat) {
        case Heat::CellDensity:
            return getCellDensity(*this);
        case Heat::PinDensity:
            return getPinDensity(*this);
        case Heat::RoutingDemand:
            return getRoutingDemand(geometry->pins, x, y, geometry->die, demandBinsAcross);
        case Heat::None:
            break;
    }
    return {};
}

std::vector<std::uint32_t> matchNames(const std::vector<std::string> &names,
                                      std::span<const std::string> patterns) {
    std::vector<std::uint32_t> found;
    for (std::uint32_t id = 0; id < names.size(); ++id) {
        if (std::ranges::any_of(patterns, [&name = names[id]](const std::string &pattern) {
                return isGlobMatch(pattern, name);
            })) {
            found.push_back(id);
        }
    }
    return found;
}

}  // namespace ktplace::gui
