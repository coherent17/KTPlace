#include "gui/kt_layout.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "util/kt_glob.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr double macroAreaInTypicalCells = 16.0;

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

RoutingDemand LayoutFrame::getDemand(std::size_t binsAcross) const {
    return getRoutingDemand(geometry->pins, x, y, geometry->die, binsAcross);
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
