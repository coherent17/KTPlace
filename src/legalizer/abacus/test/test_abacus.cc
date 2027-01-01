// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_abacus
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "legalizer/abacus/abacus.h"

#include <boost/test/unit_test.hpp>
#include <string>
#include <utility>

using namespace ktplace;

namespace {

constexpr double rowHeight = 10.0;

void addRows(ktDM &db) {
    for (int r = 0; r < 10; ++r) {
        const std::size_t row = db.addRow(r * rowHeight, rowHeight, 1.0, 1.0);
        (void)db.addSubrow(row, 0.0, 100.0);
    }
}

void addCells(ktDM &db, const std::string &prefix, int count, const Point &position) {
    for (int i = 0; i < count; ++i) {
        const std::size_t id = db.addCell(prefix + std::to_string(i), 1.0, rowHeight);
        db.setCellPosition(id, position);
    }
}

void fenceMembers(ktDM &db, const BBox &box) {
    ConstraintMgr fences;
    const int region = fences.addRegion("f0", {box.lowerLeft, box.upperRight});
    (void)fences.assignByPrefix(region, "m", db.getGraph());
    db.setConstraints(std::move(fences));
}

void legalize(ktDM &db) {
    db.setSolution(abacus::runAbacus(db, AbacusOptions{}));
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_abacus)

BOOST_AUTO_TEST_CASE(a_pile_of_cells_becomes_legal) {
    ktDM db;
    addRows(db);
    addCells(db, "c", 50, Point(50.0, 50.0));
    legalize(db);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(every_cell_ends_on_its_side_of_a_fence) {
    ktDM db;
    addRows(db);
    addCells(db, "m", 40, Point(90.0, 85.0));
    addCells(db, "o", 30, Point(30.0, 30.0));
    fenceMembers(db, BBox(Point(20.0, 20.0), Point(50.0, 60.0)));
    legalize(db);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(a_fence_without_a_spare_site_is_filled) {
    ktDM db;
    addRows(db);
    addCells(db, "m", 12, Point(95.0, 40.0));
    fenceMembers(db, BBox(Point(10.0, 40.0), Point(22.0, 50.0)));
    legalize(db);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(a_cell_goes_to_the_nearest_row_in_either_direction) {
    for (const auto &[y, nearest] : {std::pair(39.0, 40.0), std::pair(31.0, 30.0)}) {
        ktDM db;
        addRows(db);
        addCells(db, "c", 1, Point(30.0, y));
        legalize(db);
        BOOST_TEST(db.getCellPosition("c0").y == nearest);
    }
}

BOOST_AUTO_TEST_CASE(frames_follow_their_option) {
    for (const std::size_t between : {0, 5}) {
        ktDM db;
        addRows(db);
        addCells(db, "c", 30, Point(30.0, 30.0));
        AbacusOptions options;
        options.frames = between;
        std::size_t offered = 0;
        (void)abacus::runAbacus(db, options, {.onFrame = [&](const Solution &, const FrameInfo &) {
                                    ++offered;
                                }});
        BOOST_TEST(offered == 2 + between);
    }
}

BOOST_AUTO_TEST_SUITE_END()
