#include "globalPlacer/simpl/simpl_lookAheadLegalizer.h"

#include <algorithm>
#include <cmath>
#include <compare>
#include <cstdint>
#include <functional>
#include <numeric>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_invoke.h>
#include <oneapi/tbb/parallel_sort.h>
#include <optional>
#include <utility>

namespace ktplace::simpl {

namespace {

struct Block {
    BBox box;
    std::size_t level = 1;
    std::vector<std::uint32_t> pieces;
};

struct KeyedPiece {
    double centre = 0.0;
    std::uint32_t id = 0;

    [[nodiscard]] auto operator<=>(const KeyedPiece &) const = default;
};

struct Window {
    BinRect bins;
    BinRect reach;
    std::uint32_t id = 0;
};

double getPositionAt(const AxisProfile &room, const Interval &span, double area, double totalArea) {
    const double share = totalArea > 0.0 ? area / totalArea : 0.5;
    return room.getTotal() > 0.0 ? room.getCoordinateAt(share * room.getTotal())
                                 : span.start + share * span.getLength();
}

}  // namespace

class LookAheadLegalizer::Pass {
public:
    Pass(const LookAheadLegalizer &owner, const Solution &placement);

    void run();
    void writeTo(Solution &placement) const;

private:
    [[nodiscard]] std::size_t getBin(std::uint32_t piece) const;
    void addToBin(std::uint32_t piece);

    [[nodiscard]] bool isOverfilled(std::size_t bin) const;
    [[nodiscard]] std::vector<std::size_t> getOverfilledBins() const;
    [[nodiscard]] BinRect getGrownWindow(std::size_t bin) const;
    [[nodiscard]] BinRect getReach(const BinRect &window) const;
    void legalizeBatch();
    void legalizeWindow(const Window &window);

    void legalizeBlock(const Block &block);
    [[nodiscard]] std::optional<std::pair<Block, Block>> split(const Block &block);
    [[nodiscard]] std::vector<KeyedPiece> getSorted(const std::vector<std::uint32_t> &ids,
                                                    bool vertical) const;
    void spreadByArea(std::span<const KeyedPiece> sorted, double totalArea, const BBox &box,
                      bool vertical);

    const LookAheadLegalizer &legalizer;
    const SimplOptions &opts = legalizer.opts;
    const BinGrid &grid = legalizer.grid;
    const std::vector<Piece> &pieces = legalizer.pieces;

    std::vector<double> pieceX;
    std::vector<double> pieceY;
    std::vector<std::uint32_t> binOf;
    std::vector<std::uint32_t> windowOf;

    std::vector<double> occupied;
    std::vector<Point> largestSize;
    std::vector<std::vector<std::uint32_t>> piecesInBin;

    std::vector<Window> batch;
};

LookAheadLegalizer::LookAheadLegalizer(const ktDM &db, const std::vector<std::size_t> &cells,
                                       std::vector<FreeSpace::Row> freeRows, const BBox &area,
                                       const SimplOptions &options)
    : graph(db.getGraph()),
      opts(options),
      die(db.getPlacementDieBox()),
      freeSpace{.rows = std::move(freeRows)} {
    cutIntoPieces(db, cells);
    buildGrid(area);
}

void LookAheadLegalizer::cutIntoPieces(const ktDM &db, const std::vector<std::size_t> &cells) {
    const double rowHeight = db.getRowHeight();
    const double pieceSide = opts.macroPieceRows * rowHeight;
    pieces.reserve(cells.size());
    for (const std::size_t c : cells) {
        const Vertex &cell = graph.getCell(c);
        const bool isTall = getRowSpan(cell.height, rowHeight) > 1;
        const int columns = isTall ? static_cast<int>(std::ceil(cell.width / pieceSide)) : 1;
        const int rows = isTall ? static_cast<int>(std::ceil(cell.height / pieceSide)) : 1;
        const double width = cell.width / columns;
        const double height = cell.height / rows;
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                pieces.push_back({.cell = c,
                                  .offset = Point(column * width, row * height),
                                  .width = width,
                                  .height = height});
            }
        }
    }
}

void LookAheadLegalizer::buildGrid(const BBox &area) {
    const double bins = std::sqrt(static_cast<double>(pieces.size()) / opts.cellsPerBin);
    const std::size_t perAxis = opts.binsPerAxis > 0
                                    ? opts.binsPerAxis
                                    : static_cast<std::size_t>(std::clamp(bins, 16.0, 1024.0));
    grid.origin = area.lowerLeft;
    grid.nx = perAxis;
    grid.ny = perAxis;
    grid.dx = std::max(area.getWidth(), 1e-9) / static_cast<double>(perAxis);
    grid.dy = std::max(area.getHeight(), 1e-9) / static_cast<double>(perAxis);
    grid.avail.assign(grid.size(), 0.0);
    for (const FreeSpace::Row &row : freeSpace.rows) {
        for (const Interval &span : row.spans) {
            grid.visitOverlappedBins(
                BBox(Point(span.start, row.y.start), Point(span.end, row.y.end)),
                [this](std::size_t bin, double overlap) {
                    grid.avail[bin] += overlap;
                });
        }
    }
    const double dust = 1e-6 * grid.dx * grid.dy;
    for (double &available : grid.avail) {
        available = available < dust ? 0.0 : available;
    }
    grid.totalAvail = std::accumulate(grid.avail.begin(), grid.avail.end(), 0.0);
}

double LookAheadLegalizer::getExcessArea(const Solution &placement) const {
    std::vector<double> occupied(grid.size(), 0.0);
    for (const Piece &piece : pieces) {
        const Point centre(placement.x[piece.cell] + piece.offset.x + 0.5 * piece.width,
                           placement.y[piece.cell] + piece.offset.y + 0.5 * piece.height);
        occupied[grid.getBinOf(centre)] += piece.getArea();
    }
    double excess = 0.0;
    for (std::size_t bin = 0; bin < occupied.size(); ++bin) {
        excess += std::max(occupied[bin] - opts.getDensityLimit() * grid.avail[bin], 0.0);
    }
    return excess;
}

void LookAheadLegalizer::legalize(Solution &placement) const {
    Pass pass(*this, placement);
    pass.run();
    pass.writeTo(placement);
}

LookAheadLegalizer::Pass::Pass(const LookAheadLegalizer &owner, const Solution &placement)
    : legalizer(owner),
      pieceX(pieces.size()),
      pieceY(pieces.size()),
      binOf(pieces.size()),
      windowOf(pieces.size(), 0),
      occupied(grid.size(), 0.0),
      largestSize(grid.size()),
      piecesInBin(grid.size()) {
    for (std::uint32_t i = 0; i < pieces.size(); ++i) {
        pieceX[i] = placement.x[pieces[i].cell] + pieces[i].offset.x;
        pieceY[i] = placement.y[pieces[i].cell] + pieces[i].offset.y;
        addToBin(i);
    }
}

void LookAheadLegalizer::Pass::writeTo(Solution &placement) const {
    const Interval dieX = legalizer.die.getX();
    const Interval dieY = legalizer.die.getY();
    for (std::size_t first = 0, last = 0; first < pieces.size(); first = last) {
        const std::size_t c = pieces[first].cell;
        Point sum;
        for (; last < pieces.size() && pieces[last].cell == c; ++last) {
            sum.x += pieceX[last] - pieces[last].offset.x;
            sum.y += pieceY[last] - pieces[last].offset.y;
        }
        const Vertex &cell = legalizer.graph.getCell(c);
        const auto count = static_cast<double>(last - first);
        placement.x[c] =
            std::clamp(sum.x / count, dieX.start, std::max(dieX.start, dieX.end - cell.width));
        placement.y[c] =
            std::clamp(sum.y / count, dieY.start, std::max(dieY.start, dieY.end - cell.height));
    }
}

std::size_t LookAheadLegalizer::Pass::getBin(std::uint32_t piece) const {
    return grid.getBinOf(Point(pieceX[piece] + 0.5 * pieces[piece].width,
                               pieceY[piece] + 0.5 * pieces[piece].height));
}

void LookAheadLegalizer::Pass::addToBin(std::uint32_t piece) {
    const std::size_t bin = getBin(piece);
    Point &largest = largestSize[bin];
    largest.x = std::max(largest.x, pieces[piece].width);
    largest.y = std::max(largest.y, pieces[piece].height);
    occupied[bin] += pieces[piece].getArea();
    piecesInBin[bin].push_back(piece);
    binOf[piece] = static_cast<std::uint32_t>(bin);
}

void LookAheadLegalizer::Pass::run() {
    std::uint32_t numWindows = 0;
    for (const std::size_t bin : getOverfilledBins()) {
        for (bool isPlanned = false; !isPlanned && isOverfilled(bin);) {
            const BinRect bins = getGrownWindow(bin);
            const BinRect reach = getReach(bins);
            isPlanned = std::ranges::none_of(batch, [&](const Window &planned) {
                return reach.isOverlapping(planned.reach);
            });
            if (isPlanned) {
                batch.push_back({.bins = bins, .reach = reach, .id = ++numWindows});
            } else {
                legalizeBatch();
            }
        }
    }
    legalizeBatch();
}

bool LookAheadLegalizer::Pass::isOverfilled(std::size_t bin) const {
    return occupied[bin] > opts.overfillTolerance * opts.getDensityLimit() * grid.avail[bin];
}

std::vector<std::size_t> LookAheadLegalizer::Pass::getOverfilledBins() const {
    std::vector<std::size_t> bins;
    for (std::size_t bin = 0; bin < grid.size(); ++bin) {
        if (isOverfilled(bin)) {
            bins.push_back(bin);
        }
    }
    std::ranges::stable_sort(bins, std::ranges::greater{}, [&](std::size_t bin) {
        return occupied[bin] - opts.getDensityLimit() * grid.avail[bin];
    });
    return bins;
}

BinRect LookAheadLegalizer::Pass::getGrownWindow(std::size_t bin) const {
    const std::size_t column = bin % grid.nx;
    const std::size_t row = bin / grid.nx;
    BinRect window{.x0 = column, .x1 = column, .y0 = row, .y1 = row};
    double area = occupied[bin];
    double room = grid.avail[bin];
    for (std::size_t side = 0;
         area > opts.getDensityLimit() * room && window.getBins() < grid.size();
         side = (side + 1) % 4) {
        BinRect added = window;
        if (side == 0 && window.x0 > 0) {
            added.x0 = added.x1 = --window.x0;
        } else if (side == 1 && window.y0 > 0) {
            added.y0 = added.y1 = --window.y0;
        } else if (side == 2 && window.x1 + 1 < grid.nx) {
            added.x0 = added.x1 = ++window.x1;
        } else if (side == 3 && window.y1 + 1 < grid.ny) {
            added.y0 = added.y1 = ++window.y1;
        } else {
            continue;
        }
        area += grid.sum(occupied, added);
        room += grid.sum(grid.avail, added);
    }
    return window;
}

BinRect LookAheadLegalizer::Pass::getReach(const BinRect &window) const {
    Point size;
    grid.visitBins(window, [&](std::size_t bin) {
        size.x = std::max(size.x, largestSize[bin].x);
        size.y = std::max(size.y, largestSize[bin].y);
    });
    const std::size_t marginX = 1 + static_cast<std::size_t>(0.5 * size.x / grid.dx);
    const std::size_t marginY = 1 + static_cast<std::size_t>(0.5 * size.y / grid.dy);
    return {.x0 = window.x0 - std::min(window.x0, marginX),
            .x1 = std::min(window.x1 + marginX, grid.nx - 1),
            .y0 = window.y0 - std::min(window.y0, marginY),
            .y1 = std::min(window.y1 + marginY, grid.ny - 1)};
}

void LookAheadLegalizer::Pass::legalizeBatch() {
    tbb::parallel_for(std::size_t{0}, batch.size(), [this](std::size_t w) {
        legalizeWindow(batch[w]);
    });
    batch.clear();
}

void LookAheadLegalizer::Pass::legalizeWindow(const Window &window) {
    Block block{.box = grid.getBox(window.bins), .level = 1, .pieces = {}};
    grid.visitBins(window.bins, [&](std::size_t bin) {
        for (const std::uint32_t piece : piecesInBin[bin]) {
            if (binOf[piece] == bin && windowOf[piece] != window.id) {
                windowOf[piece] = window.id;
                block.pieces.push_back(piece);
            }
        }
    });
    legalizeBlock(block);
    for (const std::uint32_t piece : block.pieces) {
        if (getBin(piece) != binOf[piece]) {
            occupied[binOf[piece]] -= pieces[piece].getArea();
            addToBin(piece);
        }
    }
}

void LookAheadLegalizer::Pass::legalizeBlock(const Block &block) {
    constexpr std::size_t smallestParallelBlock = 512;
    const auto halves = split(block);
    if (!halves) {
        return;
    }
    if (block.pieces.size() < smallestParallelBlock) {
        legalizeBlock(halves->first);
        legalizeBlock(halves->second);
        return;
    }
    tbb::parallel_invoke(
        [&] {
            legalizeBlock(halves->first);
        },
        [&] {
            legalizeBlock(halves->second);
        });
}

std::optional<std::pair<Block, Block>> LookAheadLegalizer::Pass::split(const Block &block) {
    if (block.level >= opts.maxLevel || block.pieces.size() <= opts.minCellsToSplit) {
        return std::nullopt;
    }
    const bool vertical = block.box.getWidth() >= block.box.getHeight();
    const std::vector<KeyedPiece> sorted = getSorted(block.pieces, vertical);
    const double totalArea = std::accumulate(sorted.begin(), sorted.end(), 0.0,
                                             [this](double sum, const KeyedPiece &piece) {
                                                 return sum + pieces[piece.id].getArea();
                                             });
    std::size_t numLow = 0;
    double lowArea = 0.0;
    while (numLow + 1 < sorted.size() && (numLow == 0 || lowArea < 0.5 * totalArea)) {
        lowArea += pieces[sorted[numLow++].id].getArea();
    }

    const Interval span = vertical ? block.box.getX() : block.box.getY();
    const double cutline = getPositionAt(legalizer.freeSpace.getProfile(block.box, vertical), span,
                                         lowArea, totalArea);
    const auto getHalf = [&](std::span<const KeyedPiece> members, bool isLow) {
        Block half{.box = block.box, .level = block.level + 1, .pieces = {}};
        Point &corner = isLow ? half.box.upperRight : half.box.lowerLeft;
        (vertical ? corner.x : corner.y) = cutline;
        half.pieces.reserve(members.size());
        for (const KeyedPiece &piece : members) {
            half.pieces.push_back(piece.id);
        }
        spreadByArea(members, isLow ? lowArea : totalArea - lowArea, half.box, vertical);
        return half;
    };
    Block low = getHalf(std::span(sorted).first(numLow), true);
    Block high = getHalf(std::span(sorted).subspan(numLow), false);
    return std::pair(std::move(low), std::move(high));
}

std::vector<KeyedPiece> LookAheadLegalizer::Pass::getSorted(const std::vector<std::uint32_t> &ids,
                                                            bool vertical) const {
    const std::vector<double> &position = vertical ? pieceX : pieceY;
    std::vector<KeyedPiece> sorted;
    sorted.reserve(ids.size());
    for (const std::uint32_t id : ids) {
        sorted.push_back({.centre = position[id] + 0.5 * pieces[id].getSize(vertical), .id = id});
    }
    tbb::parallel_sort(sorted.begin(), sorted.end(), std::less{});
    return sorted;
}

void LookAheadLegalizer::Pass::spreadByArea(std::span<const KeyedPiece> sorted, double totalArea,
                                            const BBox &box, bool vertical) {
    const AxisProfile room = legalizer.freeSpace.getProfile(box, vertical);
    const Interval span = vertical ? box.getX() : box.getY();
    std::vector<double> &position = vertical ? pieceX : pieceY;
    double before = 0.0;
    for (const KeyedPiece &keyed : sorted) {
        const double area = pieces[keyed.id].getArea();
        const double size = pieces[keyed.id].getSize(vertical);
        const double centre = getPositionAt(room, span, before + 0.5 * area, totalArea);
        before += area;
        position[keyed.id] =
            std::clamp(centre - 0.5 * size, span.start, std::max(span.start, span.end - size));
    }
}

}  // namespace ktplace::simpl
