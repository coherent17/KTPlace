// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_multirow
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "legalizer/multirow/multirow.h"

#include <boost/test/unit_test.hpp>
#include <string>
#include <utility>

using namespace ktplace;

namespace {

constexpr double rowHeight = 10.0;

void addRows(ktDM &db, double originX = 0.0) {
    for (int r = 0; r < 10; ++r) {
        const std::size_t row = db.addRow(r * rowHeight, rowHeight, 1.0, 1.0);
        (void)db.addSubrow(row, originX, 100.0);
    }
}

std::size_t addCell(ktDM &db, const std::string &name, double width, int rowsTall,
                    const Point &position) {
    const std::size_t id = db.addCell(name, width, rowsTall * rowHeight);
    db.setCellPosition(id, position);
    return id;
}

void placeTallCells(ktDM &db) {
    db.setSolution(multirow::placeTallCells(db, db.getCellsTallerThan(1)));
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_multirow)

BOOST_AUTO_TEST_CASE(a_pile_of_tall_cells_becomes_legal_and_small_cells_stay) {
    ktDM db;
    addRows(db);
    for (int i = 0; i < 40; ++i) {
        (void)addCell(db, "c" + std::to_string(i), 4.0, 2 + i % 4, Point(40.3, 33.0));
    }
    placeTallCells(db);
    BOOST_TEST(db.getDefects().empty());

    const std::size_t small = addCell(db, "small", 4.0, 1, Point(45.5, 33.0));
    placeTallCells(db);
    BOOST_TEST((db.getCellPosition(small) == Point(45.5, 33.0)));
}

BOOST_AUTO_TEST_CASE(the_largest_cell_gets_the_place_it_wants) {
    ktDM db;
    addRows(db);
    const std::size_t narrow = addCell(db, "narrow", 4.0, 2, Point(40.0, 20.0));
    const std::size_t wide = addCell(db, "wide", 30.0, 5, Point(30.0, 20.0));
    placeTallCells(db);
    BOOST_TEST((db.getCellPosition(wide) == Point(30.0, 20.0)));
    BOOST_TEST((db.getCellPosition(narrow) != Point(40.0, 20.0)));
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(tall_cells_end_on_their_side_of_a_fence) {
    ktDM db;
    addRows(db);
    const std::size_t member = addCell(db, "m", 20.0, 5, Point(70.0, 20.0));
    const std::size_t other = addCell(db, "o", 20.0, 5, Point(20.0, 20.0));
    ConstraintMgr fences;
    const int region = fences.addRegion("f0", {Point(0.0, 0.0), Point(50.0, 100.0)});
    (void)fences.assignByPrefix(region, "m", db.getGraph());
    db.setConstraints(std::move(fences));
    placeTallCells(db);
    BOOST_TEST((db.getCellPosition(member) == Point(30.0, 20.0)));
    BOOST_TEST((db.getCellPosition(other) == Point(50.0, 20.0)));
}

BOOST_AUTO_TEST_CASE(a_cell_takes_the_nearest_site_and_the_lower_of_two_equally_near_rows) {
    ktDM db;
    addRows(db, 0.5);
    const std::size_t cell = addCell(db, "m", 20.0, 5, Point(20.2, 25.0));
    placeTallCells(db);
    BOOST_TEST((db.getCellPosition(cell) == Point(20.5, 20.0)));
}

BOOST_AUTO_TEST_CASE(a_cell_that_fits_nowhere_keeps_its_position) {
    ktDM db;
    addRows(db);
    const std::size_t cell = addCell(db, "m", 120.0, 2, Point(3.0, 4.0));
    placeTallCells(db);
    BOOST_TEST((db.getCellPosition(cell) == Point(3.0, 4.0)));
}

BOOST_AUTO_TEST_SUITE_END()
