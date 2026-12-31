#pragma once

#include "datamodel/kt_dm.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/simpl/simpl_grid.h"
#include "globalPlacer/simpl/simpl_options.h"

#include <cstddef>
#include <span>
#include <vector>

namespace ktplace::simpl {

struct Piece {
    Point offset;
    double width = 0.0;
    double height = 0.0;

    [[nodiscard]] double getArea() const {
        return width * height;
    }
    [[nodiscard]] double getSize(bool vertical) const {
        return vertical ? width : height;
    }
};

class LookAheadLegalizer {
public:
    LookAheadLegalizer(const ktDM &db, std::vector<std::size_t> cells,
                       std::vector<FreeSpace::Row> freeRows, const BBox &area,
                       const SimplOptions &options);

    void legalize(Solution &placement) const;

    [[nodiscard]] double getExcessArea(const Solution &placement) const;
    [[nodiscard]] const BinGrid &getGrid() const {
        return grid;
    }

private:
    class Pass;

    void cutIntoPieces(const ktDM &db);
    void buildGrid(const BBox &area);

    [[nodiscard]] std::span<const Piece> getPiecesOf(std::size_t index) const {
        return std::span(pieces).subspan(firstPiece[index],
                                         firstPiece[index + 1] - firstPiece[index]);
    }

    const Graph &graph;
    const SimplOptions &opts;
    BBox die;
    std::vector<std::size_t> cells;
    std::vector<std::size_t> firstPiece;
    std::vector<Piece> pieces;
    FreeSpace freeSpace;
    BinGrid grid;
};

}  // namespace ktplace::simpl
