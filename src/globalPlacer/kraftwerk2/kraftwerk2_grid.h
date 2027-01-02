#pragma once

#include "geometry/kt_geometry.h"
#include "util/kt_parallel.h"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <vector>

namespace ktplace::kraftwerk2 {

struct BinGrid {
    BBox region;
    std::size_t nx = 1;
    std::size_t ny = 1;
    double binWidth = 1.0;
    double binHeight = 1.0;

    BinGrid(const BBox &area, std::size_t columns, std::size_t rows)
        : region(area),
          nx(columns),
          ny(rows),
          binWidth(area.getWidth() / static_cast<double>(columns)),
          binHeight(area.getHeight() / static_cast<double>(rows)) {}

    [[nodiscard]] std::size_t size() const noexcept {
        return nx * ny;
    }
    [[nodiscard]] double getBinArea() const noexcept {
        return binWidth * binHeight;
    }

    [[nodiscard]] std::size_t getIndex(double v, double origin, double size,
                                       std::size_t count) const {
        return std::min(count - 1, static_cast<std::size_t>(std::max(0.0, (v - origin) / size)));
    }

    void visitNeighbours(std::size_t bin, auto &&visit) const {
        const std::size_t column = bin % nx;
        const std::size_t row = bin / nx;
        for (std::size_t j = row > 0 ? row - 1 : 0; j <= std::min(ny - 1, row + 1); ++j) {
            for (std::size_t i = column > 0 ? column - 1 : 0; i <= std::min(nx - 1, column + 1);
                 ++i) {
                visit(j * nx + i);
            }
        }
    }

    template <typename Add>
    void rasterizeRow(const BBox &clipped, std::size_t j, Add add) const {
        const double by0 = region.lowerLeft.y + static_cast<double>(j) * binHeight;
        const double h =
            std::min(clipped.upperRight.y, by0 + binHeight) - std::max(clipped.lowerLeft.y, by0);
        if (!(h > 0.0)) {
            return;
        }
        const std::size_t i0 = getIndex(clipped.lowerLeft.x, region.lowerLeft.x, binWidth, nx);
        const std::size_t i1 = getIndex(clipped.upperRight.x, region.lowerLeft.x, binWidth, nx);
        for (std::size_t i = i0; i <= i1; ++i) {
            const double bx0 = region.lowerLeft.x + static_cast<double>(i) * binWidth;
            const double w =
                std::min(clipped.upperRight.x, bx0 + binWidth) - std::max(clipped.lowerLeft.x, bx0);
            if (w > 0.0) {
                add(j * nx + i, w * h);
            }
        }
    }

    template <typename Add>
    void rasterize(const BBox &box, Add add) const {
        const BBox clipped = region.getIntersection(box);
        if (!(clipped.upperRight.x > clipped.lowerLeft.x) ||
            !(clipped.upperRight.y > clipped.lowerLeft.y)) {
            return;
        }
        const std::size_t j0 = getIndex(clipped.lowerLeft.y, region.lowerLeft.y, binHeight, ny);
        const std::size_t j1 = getIndex(clipped.upperRight.y, region.lowerLeft.y, binHeight, ny);
        for (std::size_t j = j0; j <= j1; ++j) {
            rasterizeRow(clipped, j, add);
        }
    }

    template <typename BoxOf, typename WeightOf>
    void accumulate(std::size_t count, BoxOf boxOf, WeightOf weightOf,
                    std::vector<double> &grid) const {
        std::vector<BBox> clipped(count, BBox(Point(0.0, 0.0), Point(0.0, 0.0)));
        std::vector<std::size_t> firstRow(count, 0);
        std::vector<std::size_t> lastRow(count, 0);
        std::vector<char> inside(count, 0);
        parallelFor(count, [&](std::size_t b) {
            clipped[b] = region.getIntersection(boxOf(b));
            if (clipped[b].upperRight.x > clipped[b].lowerLeft.x &&
                clipped[b].upperRight.y > clipped[b].lowerLeft.y) {
                inside[b] = 1;
                firstRow[b] = getIndex(clipped[b].lowerLeft.y, region.lowerLeft.y, binHeight, ny);
                lastRow[b] = getIndex(clipped[b].upperRight.y, region.lowerLeft.y, binHeight, ny);
            }
        });
        std::vector<std::size_t> rowStart(ny + 1, 0);
        for (std::size_t b = 0; b < count; ++b) {
            if (inside[b] != 0) {
                for (std::size_t j = firstRow[b]; j <= lastRow[b]; ++j) {
                    ++rowStart[j + 1];
                }
            }
        }
        std::partial_sum(rowStart.begin(), rowStart.end(), rowStart.begin());
        std::vector<std::size_t> members(rowStart.back());
        std::vector<std::size_t> cursor(rowStart.begin(), rowStart.end() - 1);
        for (std::size_t b = 0; b < count; ++b) {
            if (inside[b] != 0) {
                for (std::size_t j = firstRow[b]; j <= lastRow[b]; ++j) {
                    members[cursor[j]++] = b;
                }
            }
        }
        tbb::parallel_for(tbb::blocked_range<std::size_t>(0, ny, 1),
                          [&](const tbb::blocked_range<std::size_t> &range) {
                              for (std::size_t j = range.begin(); j < range.end(); ++j) {
                                  for (std::size_t e = rowStart[j]; e < rowStart[j + 1]; ++e) {
                                      const std::size_t b = members[e];
                                      const double weight = weightOf(b);
                                      rasterizeRow(clipped[b], j,
                                                   [&](std::size_t bin, double area) {
                                                       grid[bin] += weight * area;
                                                   });
                                  }
                              }
                          });
    }
};

}  // namespace ktplace::kraftwerk2
