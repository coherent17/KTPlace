#pragma once

#include "datamodel/kt_dm.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/cluster/cluster_options.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ktplace::cluster {

class ClusteredDesign {
public:
    ClusteredDesign(const ktDM &database, const ClusterOptions &options);

    [[nodiscard]] const ktDM &getDesign() const {
        return design;
    }
    [[nodiscard]] Solution getCellPositions(const Solution &clusters) const;

private:
    [[nodiscard]] std::vector<std::vector<std::uint32_t>> getClusters(
        const ClusterOptions &options) const;
    void addRows();
    void addCells(std::span<const std::vector<std::uint32_t>> clusters);
    void addCluster(std::span<const std::uint32_t> cells);
    void addNets();
    void report(const ClusterOptions &options) const;

    const ktDM &db;
    ktDM design;
    std::size_t numClusters = 0;
    std::vector<std::uint32_t> clusterOf;
    std::vector<Point> placeInCluster;
};

}  // namespace ktplace::cluster
