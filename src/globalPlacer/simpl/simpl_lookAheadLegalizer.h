#pragma once

#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/simpl/simpl_grid.h"
#include "globalPlacer/simpl/simpl_options.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ktplace::simpl {

struct Block;
struct KeyedCell;
struct Stripe;

struct LookAheadLegalizer {
    const BinGrid &grid;
    const FreeSpace &freeSpace;
    const std::vector<BBox> &obstacles;
    const Graph &graph;
    const std::vector<std::size_t> &movable;
    const SimplOptions &opts;
    double densityLimit;
    BBox die;

    void legalize(Solution &placement) const;

private:
    [[nodiscard]] std::size_t getBin(const Solution &placement, std::size_t c) const;
    [[nodiscard]] double getDensity(const std::vector<double> &occ, const BinRect &r) const;
    [[nodiscard]] std::vector<BinRect> getOverfilledClusters(const std::vector<double> &occ) const;
    [[nodiscard]] BinRect getGrown(BinRect r, const std::vector<double> &occ) const;
    void legalizeBlock(Block &block, Solution &placement) const;
    [[nodiscard]] std::vector<KeyedCell> getSorted(const std::vector<std::uint32_t> &cells,
                                                   const std::vector<double> &pos,
                                                   bool vertical) const;
    [[nodiscard]] std::optional<std::pair<Block, Block>> split(const Block &block,
                                                               Solution &placement) const;
    [[nodiscard]] std::vector<Stripe> getStripes(const Block &block, double cellArea) const;
    void scaleIntoStripes(std::span<const KeyedCell> cells, double cellArea, const Block &block,
                          bool fromTheEnd, std::vector<double> &pos) const;
    void clampToDie(Solution &placement) const;
};

}  // namespace ktplace::simpl
