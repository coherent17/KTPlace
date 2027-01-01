// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_eplace
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_dm.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "globalPlacer/eplace/eplace.h"
#include "globalPlacer/eplace/eplace_density.h"
#include "globalPlacer/eplace/eplace_wirelength.h"

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <oneapi/tbb/global_control.h>
#include <string>
#include <utility>
#include <vector>

using namespace ktplace;
using namespace ktplace::eplace;

namespace {

constexpr double side = 120.0;
constexpr double rowHeight = 4.0;
constexpr double cellWidth = 2.0;
constexpr int meshColumns = 30;
constexpr int meshRows = 20;

const BBox fence(Point(20.0, 20.0), Point(60.0, 60.0));

std::string getMeshCell(int column, int row) {
    return "c" + std::to_string(row * meshColumns + column);
}

void connect(ktDM &db, const std::string &a, const std::string &b) {
    const std::string net = "n" + std::to_string(db.getNumNets());
    db.addNet(net);
    db.addPin(a, net, Point(1.0, 2.0));
    db.addPin(b, net, Point(0.5, 0.5));
}

void addRows(ktDM &db) {
    for (int r = 0; r < static_cast<int>(side / rowHeight); ++r) {
        db.addSubrow(db.addRow(r * rowHeight, rowHeight, 1.0, 1.0), 0.0, side);
    }
}

void addMesh(ktDM &db) {
    addRows(db);
    for (int r = 0; r < meshRows; ++r) {
        for (int c = 0; c < meshColumns; ++c) {
            db.addCell(getMeshCell(c, r), cellWidth, rowHeight);
        }
    }
    for (int r = 0; r < meshRows; ++r) {
        for (int c = 0; c < meshColumns; ++c) {
            if (c + 1 < meshColumns) {
                connect(db, getMeshCell(c, r), getMeshCell(c + 1, r));
            }
            if (r + 1 < meshRows) {
                connect(db, getMeshCell(c, r), getMeshCell(c, r + 1));
            }
        }
    }
    const std::vector<std::pair<Point, std::string>> pads{
        {Point(0.0, 0.0), getMeshCell(0, 0)},
        {Point(side, 0.0), getMeshCell(meshColumns - 1, 0)},
        {Point(0.0, side), getMeshCell(0, meshRows - 1)},
        {Point(side, side), getMeshCell(meshColumns - 1, meshRows - 1)}};
    for (const auto &[position, cell] : pads) {
        const std::string name = "pad of " + cell;
        db.setCellPosition(db.addCell(name, 0.0, 0.0, true), position);
        db.setCellFixed(name, true);
        connect(db, name, cell);
    }
}

double getOverlapArea(const ktDM &db, const Solution &solution, std::size_t a, std::size_t b) {
    const auto getBox = [&](std::size_t cell) {
        const Vertex &shape = db.getGraph().getCell(cell);
        return BBox::of(solution.x[cell], solution.y[cell], shape.width, shape.height);
    };
    const BBox common = getBox(a).getIntersection(getBox(b));
    return std::max(0.0, common.getWidth()) * std::max(0.0, common.getHeight());
}

double getOverlapShare(const ktDM &db, const Solution &solution) {
    const std::vector<std::size_t> cells = db.getMovableCells();
    double overlap = 0.0;
    double area = 0.0;
    for (std::size_t a = 0; a < cells.size(); ++a) {
        area += db.getGraph().getCell(cells[a]).getArea();
        for (std::size_t b = a + 1; b < cells.size(); ++b) {
            overlap += getOverlapArea(db, solution, cells[a], cells[b]);
        }
    }
    return overlap / area;
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_eplace)

BOOST_AUTO_TEST_CASE(the_wirelength_pulls_only_the_outermost_pins_when_hardly_smoothed) {
    ktDM db;
    for (const char *name : {"left", "middle", "right"}) {
        db.addCell(name, 1.0, 1.0);
    }
    db.addNet("net", 2.0);
    for (const char *name : {"left", "middle", "right"}) {
        db.addPin(name, "net", Point(0.5, 0.5));
    }
    const std::vector<std::uint32_t> cellOfObject{0, noCell, 1, 2};
    SmoothWirelength wirelength(db.getGraph(), db.getSolution(), cellOfObject);
    wirelength.update(std::vector{0.0F, 7.0F, 9.0F, 9.0F, 50.0F, 7.0F, 100.0F, 7.0F, 0.0F, 0.0F},
                      1.0);
    const auto closely = boost::test_tools::tolerance(1e-5F);
    BOOST_TEST(wirelength.getHpwl() == 100.0);
    BOOST_TEST(wirelength.getPull(0)[0] == -2.0F, closely);
    BOOST_TEST(wirelength.getPull(1)[0] == 0.0F);
    BOOST_TEST(std::abs(wirelength.getPull(2)[0]) < 1e-5F);
    BOOST_TEST(wirelength.getPull(3)[0] == 2.0F, closely);
    BOOST_TEST(std::abs(wirelength.getPull(3)[1]) < 1e-5F);
}

BOOST_AUTO_TEST_CASE(a_fixed_pin_pulls_from_where_it_is) {
    ktDM db;
    db.addCell("pad", 1.0, 1.0, true);
    db.setCellPosition(0, Point(30.0, 40.0));
    db.addCell("cell", 1.0, 1.0);
    db.addNet("net");
    db.addPin("pad", "net", Point(0.5, 0.5));
    db.addPin("cell", "net", Point(0.5, 0.5));
    SmoothWirelength wirelength(db.getGraph(), db.getSolution(), std::vector<std::uint32_t>{1});
    wirelength.update(std::vector{50.0F, 20.0F, 0.0F, 0.0F}, 1.0);
    BOOST_TEST(wirelength.getHpwl() == 40.0);
    BOOST_TEST(wirelength.getPull(0)[0] == 1.0F, boost::test_tools::tolerance(1e-5F));
    BOOST_TEST(wirelength.getPull(0)[1] == -1.0F, boost::test_tools::tolerance(1e-5F));
}

BOOST_AUTO_TEST_CASE(a_crowd_overflows_and_pushes_outward) {
    const BBox area(Point(0.0, 0.0), Point(64.0, 64.0));
    DensityField field(area, 32, 1.0, 1.0);
    field.addFreeBox(area);
    field.setObjects(std::vector(5, ChargedBox{.size = Point(8.0, 8.0), .charge = 64.0}), 0, {});

    field.update(std::vector{28.0F, 28.0F, 28.0F, 28.0F, 28.0F, 28.0F, 20.0F, 28.0F, 36.0F, 28.0F});
    BOOST_TEST(field.getExcessArea() == 128.0, boost::test_tools::tolerance(1e-5));
    BOOST_TEST(field.getPush(3, 20.0F, 28.0F)[0] > 0.0F);
    BOOST_TEST(field.getPush(4, 36.0F, 28.0F)[0] < 0.0F);

    field.update(std::vector{0.0F, 0.0F, 20.0F, 0.0F, 40.0F, 0.0F, 0.0F, 30.0F, 20.0F, 30.0F});
    BOOST_TEST(field.getExcessArea() == 0.0);
}

BOOST_AUTO_TEST_CASE(coarse_and_fine_bins_push_a_cell_alike) {
    const BBox area(Point(0.0, 0.0), Point(256.0, 256.0));
    const auto getField = [&area](std::size_t bins) {
        DensityField field(area, bins, 0.8, std::numbers::sqrt2);
        field.addFreeBox(area);
        return field;
    };
    const Point size(10.0, 10.0);
    DensityField coarse = getField(32);
    DensityField fine = getField(64);
    BOOST_TEST(coarse.getCharge(size) == 100.0);
    BOOST_TEST(fine.getCharge(size) == 80.0, boost::test_tools::tolerance(1e-5));
    for (DensityField *field : {&coarse, &fine}) {
        const ChargedBox cell{.size = size, .charge = fine.getCharge(size)};
        field->setObjects(std::vector(2, cell), 0, {});
        field->update(std::vector{43.0F, 123.0F, 203.0F, 123.0F});
    }
    BOOST_TEST(fine.getPush(0, 43.0F, 123.0F)[0] == coarse.getPush(0, 43.0F, 123.0F)[0],
               boost::test_tools::tolerance(0.02F));
}

BOOST_AUTO_TEST_CASE(a_mesh_spreads_inside_the_die) {
    ktDM db;
    addMesh(db);
    const Solution solution = runEplace(db, {});
    BOOST_TEST(getOverlapShare(db, solution) < 0.3);
    for (const std::size_t c : db.getMovableCells()) {
        BOOST_TEST(db.getPlacementDieBox().contains(solution.getPosition(c)));
    }
    for (std::size_t c = 0; c < db.getNumCells(); ++c) {
        if (!db.getGraph().getCell(c).isMovable()) {
            BOOST_TEST((solution.getPosition(c) == db.getCellPosition(c)));
        }
    }
}

BOOST_AUTO_TEST_CASE(a_mesh_spreads_with_the_settings_of_the_paper) {
    ktDM db;
    addMesh(db);
    EplaceOptions options;
    options.start = "quadratic";
    options.targetDensity = 1.0;
    options.targetOverflow = 0.1;
    options.firstWeight = 1.0;
    options.weightGrowth = 1.1;
    options.lateGrowth = 1.1;
    options.hpwlStep = 350000.0;
    options.coarseUntil = 0.0;
    options.smallestCharge = 1.0;
    options.fillersPerCell = 0.0;
    BOOST_TEST(getOverlapShare(db, runEplace(db, options)) < 0.3);
}

BOOST_AUTO_TEST_CASE(the_thread_count_does_not_change_the_placement) {
    ktDM db;
    addMesh(db);
    const Solution parallel = runEplace(db, {});
    const tbb::global_control oneThread(tbb::global_control::max_allowed_parallelism, 1);
    BOOST_TEST((runEplace(db, {}) == parallel));
}

BOOST_AUTO_TEST_CASE(fenced_cells_stay_inside_and_the_others_keep_out) {
    ktDM db;
    addMesh(db);
    const int region = db.addFence("fence", {fence});
    db.addCellsToFence(region, db.getGraph().getCellsNamed({"c1*"}));
    const Solution solution = runEplace(db, {});
    double outsiders = 0.0;
    double intruders = 0.0;
    for (const std::size_t c : db.getMovableCells()) {
        const Point center(solution.x[c] + cellWidth / 2.0, solution.y[c] + rowHeight / 2.0);
        if (db.getRegionOf(c) == region) {
            BOOST_TEST(fence.contains(center));
        } else {
            outsiders += 1.0;
            intruders += fence.contains(center) ? 1.0 : 0.0;
        }
    }
    BOOST_TEST(intruders < EplaceOptions{}.targetOverflow * outsiders);
}

BOOST_AUTO_TEST_CASE(cells_move_out_of_a_macro_that_became_fixed) {
    ktDM db;
    addMesh(db);
    db.setSolution(runEplace(db, {}));
    const double hpwl = db.getHpwl();
    const std::size_t macro = db.addCell("macro", 30.0, 32.0);
    db.setCellPosition(macro, Point(40.0, 40.0));
    db.setCellFixed(macro, true);
    const auto getCovered = [&](const Solution &solution) {
        double covered = 0.0;
        for (const std::size_t c : db.getMovableCells()) {
            covered += getOverlapArea(db, solution, c, macro);
        }
        return covered;
    };
    const double before = getCovered(db.getSolution());
    const Solution resumed = resumeEplace(db, {});
    BOOST_TEST(getCovered(resumed) < 0.2 * before);
    BOOST_TEST(db.getHpwl(resumed) < 1.5 * hpwl);
}

BOOST_AUTO_TEST_SUITE_END()
