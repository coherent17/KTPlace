#include "legalizer/multirow/multirow.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

namespace ktplace::multirow {

namespace {

constexpr double tolerance = 1e-9;

struct Place {
    double cost = std::numeric_limits<double>::infinity();
    std::size_t bottomRow = 0;
    double x = 0.0;
};

class TallCellPlacer {
public:
    explicit TallCellPlacer(const ktDM &database);

    [[nodiscard]] std::size_t place(const std::vector<std::size_t> &cells);

    [[nodiscard]] const Solution &getSolution() const {
        return solution;
    }

private:
    [[nodiscard]] std::size_t getSpan(std::size_t cell) const {
        return getRowSpan(graph.getCell(cell).height, rowHeight);
    }
    [[nodiscard]] std::vector<Interval> getFreeX(std::size_t cell, std::size_t bottomRow) const;
    [[nodiscard]] Place getNearestPlace(std::size_t cell) const;
    void put(std::size_t cell, const Place &place);

    const ktDM &db;
    const Graph &graph = db.getGraph();
    const double rowHeight = db.getRowHeight();
    std::vector<Row> rows = db.getFencedRows();
    Solution solution = db.getSolution();
};

TallCellPlacer::TallCellPlacer(const ktDM &database) : db(database) {
    const std::vector<BBox> obstacles = db.getFixedCellAndIoPinBoxes();
    for (Row &row : rows) {
        row.subrows = getFreeSubrows(row, obstacles, tolerance);
    }
}

std::vector<Interval> TallCellPlacer::getFreeX(std::size_t cell, std::size_t bottomRow) const {
    const std::size_t span = getSpan(cell);
    if (!isStacked(rows, bottomRow, span)) {
        return {};
    }
    const int region = db.getRegionOf(cell);
    const auto getOpen = [&](const Row &row) {
        std::vector<Interval> open;
        for (const Subrow &subrow : row.subrows) {
            if (subrow.region == region) {
                open.push_back(subrow.x);
            }
        }
        return open;
    };
    std::vector<Interval> free = getOpen(rows[bottomRow]);
    for (std::size_t r = bottomRow + 1; r < bottomRow + span && !free.empty(); ++r) {
        free = getIntersections(free, getOpen(rows[r]));
    }
    return free;
}

Place TallCellPlacer::getNearestPlace(std::size_t cell) const {
    const Point wanted = solution.getPosition(cell);
    Place best;
    const auto above = std::ranges::lower_bound(rows, wanted.y, {}, &Row::coordinate);
    visitNearestRows(
        rows.size(), static_cast<std::size_t>(above - rows.begin()), TieBreak::Below,
        [&](std::size_t r) {
            return std::abs(rows[r].coordinate - wanted.y);
        },
        [&](double dy) {
            return dy * dy < best.cost;
        },
        [&](std::size_t r) {
            const double dy = rows[r].coordinate - wanted.y;
            for (const Interval &gap : getFreeX(cell, r)) {
                if (const std::optional<double> x =
                        rows[r].sites.getFittingSite(wanted.x, graph.getCell(cell).width, gap)) {
                    const double dx = *x - wanted.x;
                    if (const double cost = dx * dx + dy * dy; cost < best.cost) {
                        best = {.cost = cost, .bottomRow = r, .x = *x};
                    }
                }
            }
        });
    return best;
}

void TallCellPlacer::put(std::size_t cell, const Place &place) {
    solution.x[cell] = place.x;
    solution.y[cell] = rows[place.bottomRow].coordinate;
    const std::vector<BBox> taken{BBox::of(solution.x[cell], solution.y[cell],
                                           graph.getCell(cell).width, graph.getCell(cell).height)};
    for (std::size_t r = place.bottomRow; r < place.bottomRow + getSpan(cell); ++r) {
        rows[r].subrows = getFreeSubrows(rows[r], taken, tolerance);
    }
}

std::size_t TallCellPlacer::place(const std::vector<std::size_t> &cells) {
    std::size_t placed = 0;
    for (const std::size_t cell : cells) {
        const Place nearest = getNearestPlace(cell);
        if (std::isfinite(nearest.cost)) {
            put(cell, nearest);
            ++placed;
        }
    }
    return placed;
}

}  // namespace

Solution placeTallCells(const ktDM &db, std::vector<std::size_t> cells) {
    const ScopedTimer timer("multirow");
    std::ranges::stable_sort(cells, std::ranges::greater{}, [&](std::size_t c) {
        return db.getGraph().getCell(c).getArea();
    });
    TallCellPlacer placer(db);
    const std::size_t placed = placer.place(cells);
    if (!cells.empty()) {
        ktlog.echo("{} of {} cell(s) taller than a row placed", placed, cells.size());
    }
    if (placed < cells.size()) {
        ktlog.warning("{} tall cell(s) found no free place and kept their position",
                      cells.size() - placed);
    }
    return placer.getSolution();
}

}  // namespace ktplace::multirow
