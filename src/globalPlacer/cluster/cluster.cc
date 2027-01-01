#include "globalPlacer/cluster/cluster.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_die.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/cluster/cluster_options.h"
#include "solver/community/kt_community.h"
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

std::vector<solver::WeightedEdge> getConnections(const Graph &graph,
                                                 std::span<const std::uint32_t> nodeOfCell,
                                                 std::size_t largestNet) {
    std::vector<solver::WeightedEdge> connections;
    std::vector<std::uint32_t> cells;
    for (std::size_t net = 0; net < graph.getNumNets(); ++net) {
        const std::span<const Pin> pins = graph.getNetPins(net);
        if (pins.size() < 2 || pins.size() > largestNet) {
            continue;
        }
        cells.clear();
        for (const Pin &pin : pins) {
            if (nodeOfCell[pin.cellId] != none && !std::ranges::contains(cells, pin.cellId)) {
                cells.push_back(pin.cellId);
            }
        }
        const double weight = 1.0 / static_cast<double>(pins.size() - 1);
        for (std::size_t a = 0; a < cells.size(); ++a) {
            for (std::size_t b = a + 1; b < cells.size(); ++b) {
                if (graph.getCell(cells[a]).regionId == graph.getCell(cells[b]).regionId) {
                    connections.push_back({.from = nodeOfCell[cells[a]],
                                           .to = nodeOfCell[cells[b]],
                                           .weight = weight});
                }
            }
        }
    }
    return connections;
}

}  // namespace

ClusteredDesign::ClusteredDesign(const ktDM &database, const ClusterOptions &options)
    : db(database), clusterOf(db.getNumCells(), none), placeInCluster(db.getNumCells()) {
    const ScopedTimer timer("clustering", true);
    const std::vector<std::vector<std::uint32_t>> clusters = getClusters(options);
    addRows();
    addCells(clusters);
    addNets();
    report(options);
}

std::vector<std::vector<std::uint32_t>> ClusteredDesign::getClusters(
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
        std::move(areas), getConnections(graph, nodeOfCell, options.largestNet),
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

void ClusteredDesign::addRows() {
    design.setDieArea(db.getDie().getDieArea());
    for (const RowInfo &row : db.getRows()) {
        const std::size_t id =
            design.addRow(row.coordinate, row.height, row.sitewidth, row.sitespacing);
        for (const SubrowInfo &subrow : row.subrows) {
            design.addSubrow(id, subrow.originX, subrow.numSites);
        }
    }
    for (const Region &region : db.getConstraints().getRegions()) {
        design.addFence(region.name, region.rects);
    }
}

void ClusteredDesign::addCells(std::span<const std::vector<std::uint32_t>> clusters) {
    for (const std::vector<std::uint32_t> &cells : clusters) {
        if (cells.size() > 1) {
            addCluster(cells);
        }
    }
    numClusters = design.getNumCells();
    for (std::size_t c = 0; c < db.getNumCells(); ++c) {
        if (clusterOf[c] == none) {
            const Vertex &cell = db.getGraph().getCell(c);
            clusterOf[c] = static_cast<std::uint32_t>(design.getNumCells());
            design.getGraph().getCell(design.getGraph().addCell(cell.name)) = cell;
        }
    }
}

void ClusteredDesign::addCluster(std::span<const std::uint32_t> cells) {
    const Graph &graph = db.getGraph();
    const double rowHeight = db.getRowHeight();
    double area = 0.0;
    for (const std::uint32_t c : cells) {
        area += graph.getCell(c).getArea();
    }
    const double height = std::max(rowHeight, std::sqrt(area));
    const double width = area / height;
    Point next;
    for (const std::uint32_t c : cells) {
        if (next.x > 0.0 && next.x + graph.getCell(c).width > width) {
            next = Point(0.0, next.y + rowHeight);
        }
        clusterOf[c] = static_cast<std::uint32_t>(design.getNumCells());
        placeInCluster[c] = next;
        next.x += graph.getCell(c).width;
    }
    const Vertex &first = graph.getCell(cells.front());
    Vertex &cluster = design.getGraph().getCell(design.getGraph().addCell(first.name));
    cluster.width = width;
    cluster.height = height;
    cluster.position = first.position;
    cluster.regionId = first.regionId;
}

void ClusteredDesign::addNets() {
    const Graph &graph = db.getGraph();
    Graph &clustered = design.getGraph();
    std::vector<Pin> pins;
    for (std::size_t net = 0; net < graph.getNumNets(); ++net) {
        pins.clear();
        for (const Pin &pin : graph.getNetPins(net)) {
            const std::uint32_t cluster = clusterOf[pin.cellId];
            if (cluster >= numClusters) {
                pins.push_back({.cellId = cluster, .offset = pin.offset});
            } else if (!std::ranges::contains(pins, cluster, &Pin::cellId)) {
                const Vertex &box = clustered.getCell(cluster);
                pins.push_back(
                    {.cellId = cluster, .offset = Point(0.5 * box.width, 0.5 * box.height)});
            }
        }
        if (pins.size() > 1) {
            const std::size_t id = clustered.addNet("");
            for (const Pin &pin : pins) {
                clustered.addPin(pin.cellId, id, pin.offset);
            }
        }
    }
}

Solution ClusteredDesign::getCellPositions(const Solution &clusters) const {
    Solution cells = db.getSolution();
    for (std::size_t c = 0; c < clusterOf.size(); ++c) {
        cells.x[c] = clusters.x[clusterOf[c]] + placeInCluster[c].x;
        cells.y[c] = clusters.y[clusterOf[c]] + placeInCluster[c].y;
    }
    return cells;
}

void ClusteredDesign::report(const ClusterOptions &options) const {
    ReportTable table(std::format("Clusters ({})", options.algorithm));
    table.setHeaders({"", "cells", "clusters"});
    const auto addRow = [&](const std::string &what, std::size_t before, std::size_t after) {
        table.addRow({what, std::to_string(before), std::to_string(after)});
    };
    addRow("movable", db.getNumMovableCells(), design.getNumMovableCells());
    addRow("nets", db.getNumNets(), design.getNumNets());
    addRow("pins", db.getNumPins(), design.getNumPins());
    table.emit();
}

}  // namespace ktplace::cluster
