#pragma once

#include "cluster/cluster_options.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ktplace::cluster {

class CellClusters {
public:
    CellClusters(ktDM &database, const ClusterOptions &options);
    ~CellClusters();

    CellClusters(const CellClusters &) = delete;
    CellClusters &operator=(const CellClusters &) = delete;

    [[nodiscard]] Solution getCellPositions(const Solution &clusters) const;

private:
    [[nodiscard]] std::vector<std::vector<std::uint32_t>> getClusters(
        const ClusterOptions &options) const;
    void addCells(std::span<const std::vector<std::uint32_t>> clusters, Graph &netlist);
    void addCluster(std::span<const std::uint32_t> cells, Graph &netlist);
    void addNets(Graph &netlist) const;
    void report(const ClusterOptions &options) const;

    ktDM &db;
    Graph netlistOfCells;
    std::size_t numClusters = 0;
    std::vector<std::uint32_t> clusterOf;
    std::vector<Point> placeInCluster;
};

}  // namespace ktplace::cluster
