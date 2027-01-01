#include "detailPlacer/fastdp/fastdp_netBoxes.h"

#include "util/kt_parallel.h"

#include <algorithm>
#include <numeric>

namespace ktplace::fastdp {

namespace {

Reach getReach(const BBox &offsets, const Point &position) {
    return {position.x + offsets.lowerLeft.x, -(position.x + offsets.upperRight.x),
            position.y + offsets.lowerLeft.y, -(position.y + offsets.upperRight.y)};
}

}  // namespace

std::vector<double> WindowNets::getBounds(std::size_t index, const Interval &window) const {
    std::vector<double> bounds;
    for (const auto &[net, offset] : getPinsOf(index)) {
        const auto &[id, firstCell, lastCell, outside] = nets[net];
        double start = outside.start;
        double end = outside.end;
        if (index > firstCell) {
            start = std::min(start, window.start);
            end = std::max(end, window.start);
        }
        if (index < lastCell) {
            start = std::min(start, window.end);
            end = std::max(end, window.end);
        }
        if (start <= end) {
            bounds.push_back(start - offset.start);
            bounds.push_back(end - offset.end);
        }
    }
    return bounds;
}

void Trial::add(const Move &move) {
    moveOfCell[move.cell] = static_cast<std::uint32_t>(moves.size());
    moves.push_back(move);
}

void Trial::clear() {
    for (const Move &move : moves) {
        moveOfCell[move.cell] = noId;
    }
    moves.clear();
}

NetBoxes::NetBoxes(const Graph &netlist, Solution &positions)
    : graph(netlist),
      solution(positions),
      boxes(netlist.getNumNets()),
      isStale(netlist.getNumNets(), 1),
      staleNets(netlist.getNumNets()) {
    listNets();
    std::iota(staleNets.begin(), staleNets.end(), 0U);
    refresh();
}

void NetBoxes::listNets() {
    netsOfCells.reserve(graph.getNumPins());
    firstNet.reserve(graph.getNumCells() + 1);
    const PinsByCell pins(graph);
    for (std::size_t cell = 0; cell < graph.getNumCells(); ++cell) {
        for (const std::uint32_t id : pins.getPinIds(cell)) {
            const Pin &pin = graph.getPin(id);
            if (netsOfCells.size() == firstNet.back() || netsOfCells.back().net != pin.netId) {
                netsOfCells.push_back({.net = pin.netId});
            }
            netsOfCells.back().offsets.extend(pin.offset);
        }
        firstNet.push_back(netsOfCells.size());
    }
}

Point NetBoxes::getPosition(const Pin &pin, const Trial &trial) const {
    const std::uint32_t move = trial.moveOfCell[pin.cellId];
    const Point corner =
        move == noId ? solution.getPosition(pin.cellId) : trial.moves[move].position;
    return Point(corner.x + pin.offset.x, corner.y + pin.offset.y);
}

void NetBoxes::measure(std::size_t net) {
    NetBox box;
    for (const Pin &pin : graph.getNetPins(net)) {
        const Reach reach =
            getReach(BBox(pin.offset, pin.offset), solution.getPosition(pin.cellId));
        for (std::size_t side = 0; side < numSides; ++side) {
            auto &[outermost, next] = box.sides[side];
            const OutermostCell own{.reach = reach[side], .cell = pin.cellId};
            if (own.cell == outermost.cell) {
                outermost.reach = std::min(outermost.reach, own.reach);
            } else if (own.reach < outermost.reach) {
                next = outermost;
                outermost = own;
            } else if (own.reach < next.reach) {
                next = own;
            }
        }
    }
    boxes[net] = box;
}

void NetBoxes::refresh() {
    parallelFor(
        staleNets.size(),
        [this](std::size_t k) {
            measure(staleNets[k]);
            isStale[staleNets[k]] = 0;
        },
        256);
    staleNets.clear();
}

BBox NetBoxes::getBoxWithout(std::size_t net, std::size_t cell) const {
    const auto getReachOf = [&box = boxes[net], cell](std::size_t side) {
        const auto &[outermost, next] = box.sides[side];
        return outermost.cell == cell ? next.reach : outermost.reach;
    };
    return BBox(Point(getReachOf(0), getReachOf(2)), Point(-getReachOf(1), -getReachOf(3)));
}

WindowNets NetBoxes::getWindowNets(Trial &trial, std::size_t firstMove, std::size_t count) const {
    WindowNets window;
    for (std::uint32_t k = 0; k < count; ++k) {
        for (const NetOfCell &own : getNetsOf(trial.moves[firstMove + k].cell)) {
            std::uint32_t &index = trial.indexOfNet[own.net];
            if (index == noId) {
                index = static_cast<std::uint32_t>(window.nets.size());
                window.nets.push_back({.net = own.net, .firstCell = k});
            }
            window.nets[index].lastCell = k;
            window.pins.push_back({.net = index, .offset = own.offsets.getX()});
        }
        window.firstPin.push_back(window.pins.size());
    }
    for (NetInWindow &net : window.nets) {
        trial.indexOfNet[net.net] = noId;
        if (net.firstCell == net.lastCell) {
            net.outside =
                getBoxWithout(net.net, trial.moves[firstMove + net.firstCell].cell).getX();
            continue;
        }
        const auto &[left, right, below, above] = boxes[net.net].sides;
        if (trial.moveOfCell[left.outermost.cell] == noId &&
            trial.moveOfCell[right.outermost.cell] == noId) {
            net.outside = Interval(left.outermost.reach, -right.outermost.reach);
            continue;
        }
        BBox outside = BBox::getEmpty();
        for (const Pin &pin : graph.getNetPins(net.net)) {
            const std::size_t move = trial.moveOfCell[pin.cellId];
            if (move < firstMove || move >= firstMove + count) {
                outside.extend(getPosition(pin, trial));
            }
        }
        net.outside = outside.getX();
    }
    return window;
}

double NetBoxes::getDelta(const Move &move, std::span<const NetOfCell> ignored) const {
    double delta = 0.0;
    for (const auto &[net, offsets] : getNetsOf(move.cell)) {
        if (std::ranges::contains(ignored, net, &NetOfCell::net)) {
            continue;
        }
        const Reach reach = getReach(offsets, move.position);
        for (std::size_t side = 0; side < numSides; ++side) {
            const auto &[outermost, next] = boxes[net].sides[side];
            const double others = outermost.cell == move.cell ? next.reach : outermost.reach;
            delta += outermost.reach - std::min(others, reach[side]);
        }
    }
    return delta;
}

double NetBoxes::getDelta(Trial &trial) const {
    trial.changes.clear();
    trial.movedPins.clear();
    for (const auto &[cell, position] : trial.moves) {
        if (position == solution.getPosition(cell)) {
            continue;
        }
        for (const auto &[net, offsets] : getNetsOf(cell)) {
            std::uint32_t &index = trial.indexOfNet[net];
            if (index == noId) {
                index = static_cast<std::uint32_t>(trial.changes.size());
                trial.changes.push_back({.net = net});
                trial.movedPins.emplace_back();
            }
            Trial::MovedPins &moved = trial.movedPins[index];
            const Reach reach = getReach(offsets, position);
            for (std::size_t side = 0; side < numSides; ++side) {
                const auto &[outermost, next] = boxes[net].sides[side];
                moved.reach[side] = std::min(moved.reach[side], reach[side]);
                moved.hasOutermost[side] |= outermost.cell == cell;
                moved.hasNext[side] |= next.cell == cell;
            }
        }
    }
    double delta = 0.0;
    for (std::size_t k = 0; k < trial.changes.size(); ++k) {
        compare(trial.changes[k], trial.movedPins[k], trial);
        delta += trial.changes[k].delta;
        trial.indexOfNet[trial.changes[k].net] = noId;
    }
    return delta;
}

void NetBoxes::compare(NetChange &change, const Trial::MovedPins &moved, const Trial &trial) const {
    bool isKnown = true;
    for (std::size_t side = 0; side < numSides; ++side) {
        const auto &[outermost, next] = boxes[change.net].sides[side];
        const bool loses = moved.hasOutermost[side];
        change.movesBox |= loses || moved.hasNext[side] || moved.reach[side] < next.reach;
        isKnown &= !loses || !moved.hasNext[side] || moved.reach[side] <= next.reach;
        change.delta +=
            outermost.reach - std::min(loses ? next.reach : outermost.reach, moved.reach[side]);
    }
    if (!isKnown) {
        change.delta = recount(change.net, trial);
    }
}

double NetBoxes::recount(std::size_t net, const Trial &trial) const {
    BBox before = BBox::getEmpty();
    BBox after = BBox::getEmpty();
    for (const Pin &pin : graph.getNetPins(net)) {
        const Point position = solution.getPosition(pin.cellId);
        before.extend(position.x + pin.offset.x, position.y + pin.offset.y);
        after.extend(getPosition(pin, trial));
    }
    return after.getHalfPerimeter() - before.getHalfPerimeter();
}

double NetBoxes::getDeltaNow(std::span<const NetChange> changes, const Trial &trial) const {
    double delta = 0.0;
    for (const NetChange &change : changes) {
        delta += isStale[change.net] != 0 ? recount(change.net, trial) : change.delta;
    }
    return delta;
}

void NetBoxes::commit(std::span<const NetChange> changes, std::span<const Move> moves) {
    for (const NetChange &change : changes) {
        if (change.movesBox && isStale[change.net] == 0) {
            isStale[change.net] = 1;
            staleNets.push_back(change.net);
        }
    }
    for (const Move &move : moves) {
        solution.x[move.cell] = move.position.x;
        solution.y[move.cell] = move.position.y;
    }
}

}  // namespace ktplace::fastdp
