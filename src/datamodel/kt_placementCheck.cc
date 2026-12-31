#include "datamodel/kt_placementCheck.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_reduce.h>
#include <vector>

namespace ktplace {

namespace {

BBox getFootprint(const Vertex &cell) {
    return BBox::of(cell.position.x, cell.position.y, cell.width, cell.height);
}

class OverlapGrid {
public:
    OverlapGrid(const Graph &cellGraph, const BBox &die)
        : graph(cellGraph),
          origin(die.lowerLeft),
          binsPerAxis(std::clamp<std::size_t>(
              static_cast<std::size_t>(std::sqrt(static_cast<double>(cellGraph.getNumCells()))),
              1, 1024)),
          binWidth(std::max(die.getWidth(), 1.0) / static_cast<double>(binsPerAxis)),
          binHeight(std::max(die.getHeight(), 1.0) / static_cast<double>(binsPerAxis)) {
        firstOfBin.assign(binsPerAxis * binsPerAxis + 1, 0);
        forEachEntry([this](std::size_t bin, std::size_t) {
            ++firstOfBin[bin + 1];
        });
        std::partial_sum(firstOfBin.begin(), firstOfBin.end(), firstOfBin.begin());
        cellsOfBin.resize(firstOfBin.back());
        std::vector<std::size_t> cursor(firstOfBin.begin(), firstOfBin.end() - 1);
        forEachEntry([&](std::size_t bin, std::size_t cell) {
            cellsOfBin[cursor[bin]++] = cell;
        });
    }

    [[nodiscard]] std::size_t getPairs() const {
        return tbb::parallel_reduce(
            tbb::blocked_range<std::size_t>(0, binsPerAxis * binsPerAxis, 256), std::size_t{0},
            [this](const tbb::blocked_range<std::size_t> &bins, std::size_t pairs) {
                for (std::size_t bin = bins.begin(); bin < bins.end(); ++bin) {
                    pairs += getPairsIn(bin);
                }
                return pairs;
            },
            std::plus<>{});
    }

private:
    static constexpr double tolerance = 1e-9;

    const Graph &graph;
    Point origin;
    std::size_t binsPerAxis;
    double binWidth;
    double binHeight;
    std::vector<std::size_t> firstOfBin;
    std::vector<std::size_t> cellsOfBin;

    [[nodiscard]] std::size_t getClamped(double bin) const {
        return static_cast<std::size_t>(
            std::clamp(bin, 0.0, static_cast<double>(binsPerAxis - 1)));
    }
    [[nodiscard]] std::size_t getColumn(double x) const {
        return getClamped(std::floor((x - origin.x) / binWidth));
    }
    [[nodiscard]] std::size_t getRow(double y) const {
        return getClamped(std::floor((y - origin.y) / binHeight));
    }

    template <typename Visit>
    void forEachEntry(Visit visit) const {
        for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
            if (graph.getCell(v).isIoPin) {
                continue;
            }
            const BBox box = getFootprint(graph.getCell(v));
            for (std::size_t row = getRow(box.lowerLeft.y); row <= getRow(box.upperRight.y);
                 ++row) {
                for (std::size_t column = getColumn(box.lowerLeft.x);
                     column <= getColumn(box.upperRight.x); ++column) {
                    visit(row * binsPerAxis + column, v);
                }
            }
        }
    }

    [[nodiscard]] bool isOverlapOwnedBy(std::size_t bin, const Vertex &a, const Vertex &b) const {
        if (a.isFixed && b.isFixed) {
            return false;
        }
        const BBox boxA = getFootprint(a);
        const BBox boxB = getFootprint(b);
        const bool overlaps = boxA.lowerLeft.x < boxB.upperRight.x - tolerance &&
                              boxB.lowerLeft.x < boxA.upperRight.x - tolerance &&
                              boxA.lowerLeft.y < boxB.upperRight.y - tolerance &&
                              boxB.lowerLeft.y < boxA.upperRight.y - tolerance;
        return overlaps && bin == getRow(std::max(boxA.lowerLeft.y, boxB.lowerLeft.y)) *
                                          binsPerAxis +
                                      getColumn(std::max(boxA.lowerLeft.x, boxB.lowerLeft.x));
    }

    [[nodiscard]] std::size_t getPairsIn(std::size_t bin) const {
        std::size_t pairs = 0;
        for (std::size_t i = firstOfBin[bin]; i < firstOfBin[bin + 1]; ++i) {
            const Vertex &cell = graph.getCell(cellsOfBin[i]);
            for (std::size_t j = i + 1; j < firstOfBin[bin + 1]; ++j) {
                pairs += isOverlapOwnedBy(bin, cell, graph.getCell(cellsOfBin[j])) ? 1 : 0;
            }
        }
        return pairs;
    }
};

}  // namespace

std::size_t getCellsOutside(const Graph &graph, const BBox &die) {
    constexpr double tolerance = 1e-6;
    std::size_t outside = 0;
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const BBox box = getFootprint(graph.getCell(v));
        const bool inside = box.lowerLeft.x >= die.lowerLeft.x - tolerance &&
                            box.lowerLeft.y >= die.lowerLeft.y - tolerance &&
                            box.upperRight.x <= die.upperRight.x + tolerance &&
                            box.upperRight.y <= die.upperRight.y + tolerance;
        outside += inside ? 0 : 1;
    }
    return outside;
}

FenceDefects getFenceDefects(const Graph &graph, const constraintMgr &fences) {
    FenceDefects defects;
    if (fences.getNumRegions() == 0) {
        return defects;
    }
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        const BBox box = getFootprint(cell);
        if (cell.regionId != constraintMgr::noRegion) {
            defects.outsideOwn += fences.containsBox(cell.regionId, box) ? 0 : 1;
        } else if (!cell.isFixed && !cell.isTerminal) {
            defects.insideForeign += fences.overlapsAnyRegion(box) ? 1 : 0;
        }
    }
    return defects;
}

std::size_t getOverlappingPairs(const Graph &graph, const BBox &die) {
    return OverlapGrid(graph, die).getPairs();
}

}  // namespace ktplace
