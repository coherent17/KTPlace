#pragma once

#include "globalPlacer/simpl/simpl_design.h"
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
    const std::vector<double> &width;
    const std::vector<double> &height;
    const std::vector<double> &area;
    const SimplOptions &opts;
    double densityLimit;
    BBox die;

    void legalize(std::vector<double> &x, std::vector<double> &y) const;

private:
    [[nodiscard]] std::size_t getNumMovable() const {
        return width.size();
    }
    [[nodiscard]] double getCentre(const std::vector<double> &pos, std::uint32_t i,
                                   bool vertical) const;
    [[nodiscard]] double getDensity(const std::vector<double> &occ, const BinRect &r) const;
    [[nodiscard]] std::vector<BinRect> getOverfilledClusters(const std::vector<double> &occ) const;
    [[nodiscard]] BinRect getGrown(BinRect r, const std::vector<double> &occ) const;
    void legalizeBlock(Block &block, std::vector<double> &x, std::vector<double> &y) const;
    [[nodiscard]] std::vector<KeyedCell> getSorted(const std::vector<std::uint32_t> &cells,
                                                   const std::vector<double> &pos,
                                                   bool vertical) const;
    [[nodiscard]] std::optional<std::pair<Block, Block>> split(const Block &block,
                                                               std::vector<double> &x,
                                                               std::vector<double> &y) const;
    [[nodiscard]] std::vector<Stripe> getStripes(const Block &block, double cellArea) const;
    void scaleIntoStripes(std::span<const KeyedCell> cells, double cellArea, const Block &block,
                          bool fromTheEnd, std::vector<double> &pos) const;
    void clampToDie(std::vector<double> &x, std::vector<double> &y) const;
};

}  // namespace ktplace::simpl
