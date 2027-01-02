#include "cluster/cluster.h"

#include "cluster/cluster_options.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "solver/community/kt_community.h"
#include "util/kt_packedLists.h"
#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <numeric>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ktplace::cluster {

namespace {

constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();

PackedLists<solver::Neighbour> getConnections(const Graph &graph,
                                              std::span<const std::uint32_t> cells,
                                              std::span<const std::uint32_t> nodeOfCell,
                                              std::size_t largestNet) {
    const PinsByCell pinsByCell(graph);
    return {
        cells.size(), [&](std::size_t node, std::vector<solver::Neighbour> &neighbours) {
            const std::uint32_t c = cells[node];
            for (const std::uint32_t pin : pinsByCell.getPinIds(c)) {
                const std::span<const Pin> net = graph.getNetPins(graph.getPin(pin).netId);
                if (net.size() > largestNet) {
                    continue;
                }
                const double weight = 1.0 / static_cast<double>(net.size() - 1);
                for (const Pin &other : net) {
                    if (other.cellId != c && nodeOfCell[other.cellId] != none &&
                        graph.getCell(other.cellId).regionId == graph.getCell(c).regionId) {
                        neighbours.push_back({.node = nodeOfCell[other.cellId], .weight = weight});
                    }
                }
            }
        }};
}

}  // namespace

CellClusters::CellClusters(ktDM &database, const ClusterOptions &options)
    : db(database), clusterOf(db.getNumCells(), none), placeInCluster(db.getNumCells()) {
    const ScopedTimer timer("clustering", true);
    Graph netlist;
    addCells(getClusters(options), netlist);
    addNets(netlist);
    netlistOfCells = std::exchange(db.getGraph(), std::move(netlist));
    report(options);
}

CellClusters::~CellClusters() {
    db.getGraph() = std::move(netlistOfCells);
}

std::vector<std::vector<std::uint32_t>> CellClusters::getClusters(
    const ClusterOptions &options) const {
    const Graph &graph = db.getGraph();
    const double rowHeight = db.getRowHeight();
    std::vector<std::uint32_t> nodeOfCell(graph.getNumCells(), none);
    std::vector<std::uint32_t> cells;
    std::vector<double> areas;
    for (std::uint32_t c = 0; c < graph.getNumCells(); ++c) {
        const Vertex &cell = graph.getCell(c);
        if (cell.isMovable() && cell.getArea() > 0.0 && getRowSpan(cell.height, rowHeight) == 1) {
            nodeOfCell[c] = static_cast<std::uint32_t>(cells.size());
            cells.push_back(c);
            areas.push_back(cell.getArea());
        }
    }
    const auto numCells = static_cast<double>(cells.size());
    const double averageArea = std::accumulate(areas.begin(), areas.end(), 0.0) / numCells;
    const solver::CommunityLimits limits{
        .largestSize = options.areaLimit * options.cellsPerCluster * averageArea,
        .enoughCommunities = static_cast<std::size_t>(numCells / options.cellsPerCluster),
        .maxLevels = options.maxLevels,
        .resolution = options.resolution};
    const std::vector<std::uint32_t> communityOf = solver::getCommunities(
        {.nodeSizes = std::move(areas),
         .neighbours = getConnections(graph, cells, nodeOfCell, options.largestNet)},
        options.algorithm == "leiden" ? solver::CommunityMethod::Leiden
                                      : solver::CommunityMethod::Louvain,
        limits);
    std::vector<std::vector<std::uint32_t>> clusters;
    for (std::size_t node = 0; node < cells.size(); ++node) {
        clusters.resize(std::max<std::size_t>(clusters.size(), communityOf[node] + 1));
        clusters[communityOf[node]].push_back(cells[node]);
    }
    return clusters;
}

void CellClusters::addCells(std::span<const std::vector<std::uint32_t>> clusters, Graph &netlist) {
    for (const std::vector<std::uint32_t> &cells : clusters) {
        if (cells.size() > 1) {
            addCluster(cells, netlist);
        }
    }
    numClusters = netlist.getNumCells();
    for (std::size_t c = 0; c < clusterOf.size(); ++c) {
        if (clusterOf[c] == none) {
            const Vertex &cell = db.getGraph().getCell(c);
            clusterOf[c] = static_cast<std::uint32_t>(netlist.addCell(cell.name));
            netlist.getCell(clusterOf[c]) = cell;
        }
    }
}

void CellClusters::addCluster(std::span<const std::uint32_t> cells, Graph &netlist) {
    const Graph &graph = db.getGraph();
    const double rowHeight = db.getRowHeight();
    double area = 0.0;
    for (const std::uint32_t c : cells) {
        area += graph.getCell(c).getArea();
    }
    const Vertex &first = graph.getCell(cells.front());
    const std::size_t id = netlist.addCell(first.name);
    Vertex &cluster = netlist.getCell(id);
    cluster.height = std::max(rowHeight, std::sqrt(area));
    cluster.width = area / cluster.height;
    cluster.position = first.position;
    cluster.regionId = first.regionId;
    Point next;
    for (const std::uint32_t c : cells) {
        const double width = graph.getCell(c).width;
        if (next.x > 0.0 && next.x + width > cluster.width) {
            next = Point(0.0, next.y + rowHeight);
        }
        clusterOf[c] = static_cast<std::uint32_t>(id);
        placeInCluster[c] = next;
        next.x += width;
    }
}

void CellClusters::addNets(Graph &netlist) const {
    const Graph &graph = db.getGraph();
    std::vector<Pin> pins;
    for (std::size_t net = 0; net < graph.getNumNets(); ++net) {
        pins.clear();
        for (const Pin &pin : graph.getNetPins(net)) {
            const std::uint32_t cluster = clusterOf[pin.cellId];
            if (cluster >= numClusters) {
                pins.push_back({.cellId = cluster, .offset = pin.offset});
            } else if (!std::ranges::contains(pins, cluster, &Pin::cellId)) {
                const Vertex &box = netlist.getCell(cluster);
                pins.push_back(
                    {.cellId = cluster, .offset = Point(0.5 * box.width, 0.5 * box.height)});
            }
        }
        if (pins.size() > 1) {
            const std::size_t id = netlist.addNet("", graph.getNet(net).weight);
            for (const Pin &pin : pins) {
                netlist.addPin(pin.cellId, id, pin.offset);
            }
        }
    }
}

Solution CellClusters::getCellPositions(const Solution &clusters) const {
    Solution cells{.x = std::vector<double>(clusterOf.size()),
                   .y = std::vector<double>(clusterOf.size())};
    for (std::size_t c = 0; c < clusterOf.size(); ++c) {
        cells.x[c] = clusters.x[clusterOf[c]] + placeInCluster[c].x;
        cells.y[c] = clusters.y[clusterOf[c]] + placeInCluster[c].y;
    }
    return cells;
}

void CellClusters::report(const ClusterOptions &options) const {
    ReportTable table(std::format("Clusters ({})", options.algorithm));
    table.setHeaders({"", "cells", "clusters"});
    const auto addRow = [&table](const std::string &what, std::size_t before, std::size_t after) {
        table.addRow({what, std::to_string(before), std::to_string(after)});
    };
    const auto numMovable = static_cast<std::size_t>(
        std::ranges::count_if(netlistOfCells.getCells(), &Vertex::isMovable));
    addRow("movable", numMovable, db.getNumMovableCells());
    addRow("nets", netlistOfCells.getNumNets(), db.getNumNets());
    addRow("pins", netlistOfCells.getNumPins(), db.getNumPins());
    table.emit();
}

}  // namespace ktplace::cluster
