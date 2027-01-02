#include "detailPlacer/fastdp/fastdp_stripe.h"

#include <algorithm>
#include <array>
#include <utility>

namespace ktplace::fastdp {

namespace {

constexpr std::uint32_t fixedNet = none - 1;

Edges getEdgesOf(const BBox &box) {
    const std::array edges{
        static_cast<float>(box.lowerLeft.x), -static_cast<float>(box.upperRight.x),
        static_cast<float>(box.lowerLeft.y), -static_cast<float>(box.upperRight.y)};
    return Edges(edges.data(), std::experimental::element_aligned);
}

}  // namespace

Stripe::Stripe(const Graph &graph, const NetsByCell &netsByCell, const Solution &solution,
               std::vector<RowSegment> segmentsInStripe, LocalIds &localIds)
    : segments(std::move(segmentsInStripe)) {
    loadCells(graph, solution, localIds);
    loadNets(graph, netsByCell, solution, localIds);
    groupPinsByNet();
}

void Stripe::loadCells(const Graph &graph, const Solution &solution, LocalIds &localIds) {
    if (!segments.empty()) {
        origin = Point(std::ranges::min(segments, {},
                                        [](const RowSegment &segment) {
                                            return segment.x.start;
                                        })
                           .x.start,
                       segments.front().y);
    }
    for (std::uint32_t s = 0; s < segments.size(); ++s) {
        RowSegment &segment = segments[s];
        if (rows.empty() || rows.back().y != segment.y) {
            rows.push_back({.y = segment.y, .firstSegment = s});
        }
        double freeWidth = segment.sites.getRoom(segment.x);
        for (std::uint32_t &cell : segment.cells) {
            const std::uint32_t id = std::exchange(cell, static_cast<std::uint32_t>(cells.size()));
            const double width = graph.getCell(id).width;
            localIds.cell[id] = cell;
            cells.push_back({.x = solution.x[id], .width = width, .id = id, .segment = s});
            positions.push_back(getEdges(solution.x[id], segment.y));
            widestCell = std::max(widestCell, width);
            freeWidth -= width;
        }
        freeWidths.push_back(freeWidth);
    }
    rows.push_back({.firstSegment = getNumSegments()});
}

Edges Stripe::getArea(const Graph &graph) const {
    Edges area(unreached);
    for (const RowSegment &segment : segments) {
        area = min(area,
                   min(getEdges(segment.x.start, segment.y), getEdges(segment.x.end, segment.y)));
    }
    for (const Cell &cell : cells) {
        area =
            min(area, getEdges(cell.x, segments[cell.segment].y + graph.getCell(cell.id).height));
    }
    return area;
}

void Stripe::loadNets(const Graph &graph, const NetsByCell &netsByCell, const Solution &solution,
                      LocalIds &localIds) {
    const Edges area = getArea(graph);
    std::vector<std::uint32_t> visited;
    for (Cell &cell : cells) {
        cell.firstPin = static_cast<std::uint32_t>(pinsOfCells.size());
        for (const auto &[id, pins] : netsByCell.getNets(cell.id)) {
            std::uint32_t &net = localIds.net[id];
            if (net == none) {
                visited.push_back(id);
                Edges outside(unreached);
                for (const Pin &pin : graph.getNetPins(id)) {
                    if (localIds.cell[pin.cellId] == none) {
                        outside = min(outside, getEdges(solution.x[pin.cellId] + pin.offset.x,
                                                        solution.y[pin.cellId] + pin.offset.y));
                    }
                }
                outside = max(outside, area);
                net = all_of(outside == area) ? fixedNet : static_cast<std::uint32_t>(nets.size());
                if (net != fixedNet) {
                    nets.push_back({.outside = outside});
                }
            }
            if (net != fixedNet) {
                pinsOfCells.push_back({.offsets = getEdgesOf(pins), .net = net});
            }
        }
    }
    for (const std::uint32_t id : visited) {
        localIds.net[id] = none;
    }
    for (const Cell &cell : cells) {
        localIds.cell[cell.id] = none;
    }
    cells.push_back({.firstPin = static_cast<std::uint32_t>(pinsOfCells.size())});
    nets.emplace_back();
}

void Stripe::groupPinsByNet() {
    for (const PinOfCell &pin : pinsOfCells) {
        ++nets[pin.net + 1].firstPin;
    }
    std::vector<std::uint32_t> next{0};
    for (std::size_t net = 1; net < nets.size(); ++net) {
        nets[net].firstPin += nets[net - 1].firstPin;
        next.push_back(nets[net].firstPin);
    }
    pinsOfNets.resize(pinsOfCells.size());
    for (std::uint32_t cell = 0; cell < getNumCells(); ++cell) {
        for (const auto &[offsets, net] : getPins(cell)) {
            pinsOfNets[next[net]++] = {.offsets = offsets, .cell = cell};
        }
    }
    for (std::uint32_t net = 0; net < getNumNets(); ++net) {
        nets[net].edges = getEdgesOfPlacedCells(net);
    }
}

std::size_t Stripe::getIndexAt(const RowSegment &segment, double x) const {
    const auto place =
        std::ranges::lower_bound(segment.cells, x - eps, {}, [this](std::uint32_t cell) {
            return cells[cell].x;
        });
    return static_cast<std::size_t>(place - segment.cells.begin());
}

std::size_t Stripe::getRowAt(double y) const {
    const auto row = std::ranges::lower_bound(std::span(rows).first(getNumRows()), y - eps, {},
                                              &RowOfSegments::y);
    return static_cast<std::size_t>(row - std::span(rows).begin());
}

std::uint32_t Stripe::getSegmentAt(std::size_t row, double x) const {
    std::uint32_t segment = rows[row].firstSegment;
    while (segment + 1 < rows[row + 1].firstSegment && segments[segment].x.end <= x) {
        ++segment;
    }
    return segment;
}

Edges Stripe::getEdgesOfPlacedCells(std::uint32_t net) const {
    Edges edges = nets[net].outside;
    for (std::uint32_t p = nets[net].firstPin; p < nets[net + 1].firstPin; ++p) {
        edges = min(edges, positions[pinsOfNets[p].cell] + pinsOfNets[p].offsets);
    }
    return edges;
}

void Stripe::replaceCells(std::uint32_t segment, std::size_t first, std::size_t end,
                          std::span<const std::uint32_t> newCells) {
    std::vector<std::uint32_t> &row = segments[segment].cells;
    for (const std::uint32_t cell : std::span(row).subspan(first, end - first)) {
        freeWidths[segment] += cells[cell].width;
    }
    for (const std::uint32_t cell : newCells) {
        freeWidths[segment] -= cells[cell].width;
    }
    const auto place = row.erase(row.begin() + static_cast<std::ptrdiff_t>(first),
                                 row.begin() + static_cast<std::ptrdiff_t>(end));
    row.insert(place, newCells.begin(), newCells.end());
}

std::vector<std::uint32_t> Stripe::getCellIds(std::size_t segment) const {
    std::vector<std::uint32_t> ids = segments[segment].cells;
    for (std::uint32_t &cell : ids) {
        cell = cells[cell].id;
    }
    return ids;
}

void Stripe::store(Solution &solution) const {
    for (std::uint32_t cell = 0; cell < getNumCells(); ++cell) {
        solution.x[cells[cell].id] = cells[cell].x;
        solution.y[cells[cell].id] = getY(cell);
    }
}

}  // namespace ktplace::fastdp
