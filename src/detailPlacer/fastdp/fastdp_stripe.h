#pragma once

#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <experimental/simd>
#include <limits>
#include <span>
#include <vector>

namespace ktplace::fastdp {

inline constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
inline constexpr float unreached = std::numeric_limits<float>::infinity();
inline constexpr double eps = 1e-6;

using Edges = std::experimental::simd<float, std::experimental::simd_abi::deduce_t<float, 4>>;

[[nodiscard]] inline float getHalfPerimeter(const Edges &edges) {
    return -((edges[0] + edges[1]) + (edges[2] + edges[3]));
}

struct LocalIds {
    LocalIds(std::size_t numCells, std::size_t numNets)
        : cell(numCells, none), net(numNets, none) {}

    std::vector<std::uint32_t> cell;
    std::vector<std::uint32_t> net;
};

class NetNumbers {
public:
    explicit NetNumbers(std::size_t numNets) : numbers(numNets) {}

    void clear() {
        ++round;
    }
    void set(std::uint32_t net, std::size_t number) {
        numbers[net] = {.round = round, .number = static_cast<std::uint32_t>(number)};
    }
    [[nodiscard]] bool contains(std::uint32_t net) const {
        return numbers[net].round == round;
    }
    [[nodiscard]] std::uint32_t operator[](std::uint32_t net) const {
        return numbers[net].number;
    }

private:
    struct NumberOfRound {
        std::uint32_t round = 0;
        std::uint32_t number = 0;
    };

    std::vector<NumberOfRound> numbers;
    std::uint32_t round = 0;
};

class Stripe {
public:
    struct Cell {
        double x = 0.0;
        double width = 0.0;
        std::uint32_t id = 0;
        std::uint32_t segment = 0;
        std::uint32_t firstPin = 0;

        [[nodiscard]] double getRight() const {
            return x + width;
        }
    };
    struct PinOfCell {
        Edges offsets{};
        std::uint32_t net = 0;
    };
    struct RowOfSegments {
        double y = 0.0;
        std::uint32_t firstSegment = 0;
    };

    Stripe(const Graph &graph, const NetsByCell &netsByCell, const Solution &solution,
           std::vector<RowSegment> segmentsInStripe, LocalIds &localIds);

    [[nodiscard]] std::uint32_t getNumCells() const {
        return static_cast<std::uint32_t>(positions.size());
    }
    [[nodiscard]] std::size_t getNumNets() const {
        return nets.size() - 1;
    }
    [[nodiscard]] const Cell &getCell(std::uint32_t cell) const {
        return cells[cell];
    }
    [[nodiscard]] double getWidth(std::uint32_t cell) const {
        return cell == none ? 0.0 : cells[cell].width;
    }
    [[nodiscard]] double getY(std::uint32_t cell) const {
        return segments[cells[cell].segment].y;
    }
    [[nodiscard]] double getWidestCell() const {
        return widestCell;
    }
    [[nodiscard]] std::span<const PinOfCell> getPins(std::uint32_t cell) const {
        return std::span(pinsOfCells)
            .subspan(cells[cell].firstPin, cells[cell + 1].firstPin - cells[cell].firstPin);
    }

    [[nodiscard]] std::uint32_t getNumSegments() const {
        return static_cast<std::uint32_t>(segments.size());
    }
    [[nodiscard]] const RowSegment &getSegment(std::uint32_t segment) const {
        return segments[segment];
    }
    [[nodiscard]] double getFreeWidth(std::uint32_t segment) const {
        return freeWidths[segment];
    }
    [[nodiscard]] Interval getSpace(const RowSegment &segment, std::size_t first,
                                    std::size_t end) const {
        const std::vector<std::uint32_t> &row = segment.cells;
        return Interval(first == 0 ? segment.x.start : cells[row[first - 1]].getRight(),
                        end == row.size() ? segment.x.end : cells[row[end]].x);
    }
    [[nodiscard]] Interval getGap(const RowSegment &segment, std::size_t index) const {
        const Interval gap = getSpace(segment, index, index);
        return Interval(gap.start, std::max(gap.start, gap.end));
    }
    [[nodiscard]] std::size_t getIndexAt(const RowSegment &segment, double x) const;
    [[nodiscard]] std::size_t getNumRows() const {
        return rows.size() - 1;
    }
    [[nodiscard]] double getRowY(std::size_t row) const {
        return rows[row].y;
    }
    [[nodiscard]] std::uint32_t getFirstSegment(std::size_t row) const {
        return rows[row].firstSegment;
    }
    [[nodiscard]] std::size_t getRowAt(double y) const;
    [[nodiscard]] std::uint32_t getSegmentAt(std::size_t row, double x) const;

    [[nodiscard]] Point getOrigin() const {
        return origin;
    }
    [[nodiscard]] Edges getEdges(double x, double y) const {
        const auto right = static_cast<float>(x - origin.x);
        const auto top = static_cast<float>(y - origin.y);
        const std::array edges{right, -right, top, -top};
        return Edges(edges.data(), std::experimental::element_aligned);
    }
    [[nodiscard]] const Edges &getEdgesOfCell(std::uint32_t cell) const {
        return positions[cell];
    }
    [[nodiscard]] const Edges &getEdgesOfNet(std::uint32_t net) const {
        return nets[net].edges;
    }
    [[gnu::flatten]] [[nodiscard]] Edges getEdgesOfPlacedCells(std::uint32_t net) const;
    [[nodiscard]] Edges getEdgesOfOthers(std::uint32_t net, const Edges &ownPin) const {
        return all_of(ownPin > nets[net].edges) ? nets[net].edges : getEdgesOfPlacedCells(net);
    }

    void lift(std::uint32_t cell) {
        positions[cell] = Edges(unreached);
    }
    void putBack(std::uint32_t cell) {
        positions[cell] = getEdges(cells[cell].x, getY(cell));
    }
    void move(std::uint32_t cell, std::uint32_t segment, double x) {
        cells[cell].segment = segment;
        cells[cell].x = x;
        putBack(cell);
    }
    void setEdgesOfNet(std::uint32_t net, const Edges &edges) {
        nets[net].edges = edges;
    }
    void replaceCells(std::uint32_t segment, std::size_t first, std::size_t end,
                      std::span<const std::uint32_t> newCells);

    [[nodiscard]] std::vector<std::uint32_t> getCellIds(std::size_t segment) const;
    void store(Solution &solution) const;

private:
    struct Net {
        Edges outside{};
        Edges edges{};
        std::uint32_t firstPin = 0;
    };
    struct PinOfNet {
        Edges offsets{};
        std::uint32_t cell = 0;
    };

    void loadCells(const Graph &graph, const Solution &solution, LocalIds &localIds);
    void loadNets(const Graph &graph, const NetsByCell &netsByCell, const Solution &solution,
                  LocalIds &localIds);
    void groupPinsByNet();
    [[nodiscard]] Edges getArea(const Graph &graph) const;

    std::vector<RowSegment> segments;
    std::vector<double> freeWidths;
    std::vector<RowOfSegments> rows;
    Point origin;
    double widestCell = 0.0;

    std::vector<Cell> cells;
    std::vector<Edges> positions;
    std::vector<Net> nets;
    std::vector<PinOfCell> pinsOfCells;
    std::vector<PinOfNet> pinsOfNets;
};

}  // namespace ktplace::fastdp
