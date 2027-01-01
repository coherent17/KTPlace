#pragma once

#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace ktplace::fastdp {

inline constexpr double infinity = std::numeric_limits<double>::infinity();
inline constexpr std::uint32_t noId = std::numeric_limits<std::uint32_t>::max();
inline constexpr std::size_t numSides = 4;

using Reach = std::array<double, numSides>;
inline constexpr Reach unreached{infinity, infinity, infinity, infinity};

struct Move {
    std::size_t cell = 0;
    Point position;
};

struct NetOfCell {
    std::uint32_t net = 0;
    BBox offsets = BBox::getEmpty();
};

struct NetChange {
    std::uint32_t net = 0;
    bool movesBox = false;
    double delta = 0.0;
};

struct NetInWindow {
    std::uint32_t net = 0;
    std::uint32_t firstCell = 0;
    std::uint32_t lastCell = 0;
    Interval outside = {};
};

struct PinInWindow {
    std::uint32_t net = 0;
    Interval offset;
};

struct WindowNets {
    std::vector<NetInWindow> nets;
    std::vector<PinInWindow> pins;
    std::vector<std::size_t> firstPin{0};

    [[nodiscard]] std::span<const PinInWindow> getPinsOf(std::size_t index) const {
        return std::span(pins).subspan(firstPin[index], firstPin[index + 1] - firstPin[index]);
    }
    [[nodiscard]] std::vector<double> getBounds(std::size_t index, const Interval &window) const;
};

class Trial {
public:
    Trial(std::size_t numCells, std::size_t numNets)
        : moveOfCell(numCells, noId), indexOfNet(numNets, noId) {}

    void add(const Move &move);
    void setX(std::size_t move, double x) {
        moves[move].position.x = x;
    }
    void clear();

    [[nodiscard]] const std::vector<Move> &getMoves() const {
        return moves;
    }
    [[nodiscard]] const std::vector<NetChange> &getNetChanges() const {
        return changes;
    }

private:
    friend class NetBoxes;

    struct MovedPins {
        Reach reach = unreached;
        std::array<bool, numSides> hasOutermost{};
        std::array<bool, numSides> hasNext{};
    };

    std::vector<Move> moves;
    std::vector<std::uint32_t> moveOfCell;
    std::vector<NetChange> changes;
    std::vector<MovedPins> movedPins;
    std::vector<std::uint32_t> indexOfNet;
};

class NetBoxes {
public:
    NetBoxes(const Graph &netlist, Solution &positions);

    [[nodiscard]] std::span<const NetOfCell> getNetsOf(std::size_t cell) const {
        return std::span(netsOfCells).subspan(firstNet[cell], firstNet[cell + 1] - firstNet[cell]);
    }
    [[nodiscard]] BBox getBoxWithout(std::size_t net, std::size_t cell) const;
    [[nodiscard]] WindowNets getWindowNets(Trial &trial, std::size_t firstMove,
                                           std::size_t count) const;

    [[nodiscard]] double getDelta(const Move &move, std::span<const NetOfCell> ignored = {}) const;
    [[nodiscard]] double getDelta(Trial &trial) const;
    [[nodiscard]] double getDeltaNow(std::span<const NetChange> changes, const Trial &trial) const;
    void commit(std::span<const NetChange> changes, std::span<const Move> moves);
    void refresh();

private:
    struct OutermostCell {
        double reach = infinity;
        std::uint32_t cell = noId;
    };
    struct Side {
        OutermostCell outermost;
        OutermostCell next;
    };
    struct alignas(64) NetBox {
        std::array<Side, numSides> sides;
    };

    void listNets();
    void measure(std::size_t net);
    void compare(NetChange &change, const Trial::MovedPins &moved, const Trial &trial) const;
    [[nodiscard]] double recount(std::size_t net, const Trial &trial) const;
    [[nodiscard]] Point getPosition(const Pin &pin, const Trial &trial) const;

    const Graph &graph;
    Solution &solution;
    std::vector<NetOfCell> netsOfCells;
    std::vector<std::size_t> firstNet{0};
    std::vector<NetBox> boxes;
    std::vector<std::uint8_t> isStale;
    std::vector<std::uint32_t> staleNets;
};

}  // namespace ktplace::fastdp
