// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_multirow
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "legalizer/multirow/multirow.h"

#include <boost/test/unit_test.hpp>
#include <string>
#include <utility>
#include <vector>

using namespace ktplace;

namespace {

constexpr double rowHeight = 10.0;

void addRows(ktDM &db, int count, double width, double originX = 0.0) {
    for (int r = 0; r < count; ++r) {
        const std::size_t row = db.addRow(r * rowHeight, rowHeight, 1.0, 1.0);
        (void)db.addSubrow(row, originX, width);
    }
}

std::size_t addCell(ktDM &db, const std::string &name, double width, int rowsTall,
                    const Point &position) {
    const std::size_t id = db.addCell(name, width, rowsTall * rowHeight);
    db.setCellPosition(id, position);
    return id;
}

void fenceLeftHalf(ktDM &db) {
    ConstraintMgr fences;
    const int id = fences.addRegion("f0", {Point(0.0, 0.0), Point(50.0, 100.0)});
    (void)fences.assignByPrefix(id, "m", db.getGraph());
    db.setConstraints(std::move(fences));
}

void legalize(ktDM &db) {
    db.setSolution(multirow::runMultiRow(db, MultiRowOptions{}));
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_multirow)

BOOST_AUTO_TEST_CASE(a_mixed_height_cluster_becomes_legal) {
    ktDM db;
    addRows(db, 10, 100.0);
    for (int i = 0; i < 60; ++i) {
        (void)addCell(db, "c" + std::to_string(i), 4.0, 1 + i % 5, Point(40.3, 33.0));
    }
    legalize(db);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(legal_macros_stay_put_when_the_cells_are_legalized) {
    ktDM db;
    addRows(db, 10, 100.0);
    const std::size_t left = addCell(db, "left", 20.0, 5, Point(40.3, 21.0));
    const std::size_t right = addCell(db, "right", 20.0, 5, Point(45.0, 22.0));
    const std::size_t small = addCell(db, "small", 4.0, 1, Point(45.0, 30.0));
    BOOST_TEST(multirow::getMacros(db, MultiRowOptions{}) == (std::vector{left, right}),
               boost::test_tools::per_element());
    db.setSolution(multirow::legalizeMacros(db, MultiRowOptions{}));
    BOOST_TEST((db.getCellPosition(small) == Point(45.0, 30.0)));
    const Point leftBefore = db.getCellPosition(left);
    const Point rightBefore = db.getCellPosition(right);
    legalize(db);
    BOOST_TEST((db.getCellPosition(left) == leftBefore));
    BOOST_TEST((db.getCellPosition(right) == rightBefore));
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(a_macro_outside_the_fence_stays_outside) {
    ktDM db;
    addRows(db, 10, 100.0);
    const std::size_t macro = addCell(db, "o", 20.0, 5, Point(20.0, 20.0));
    fenceLeftHalf(db);
    legalize(db);
    BOOST_TEST(db.getCellPosition(macro).x >= 50.0);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(a_fenced_macro_ends_inside_its_fence) {
    ktDM db;
    addRows(db, 10, 100.0);
    const std::size_t macro = addCell(db, "m", 20.0, 5, Point(70.0, 20.0));
    fenceLeftHalf(db);
    legalize(db);
    BOOST_TEST(db.getCellPosition(macro).x + 20.0 <= 50.0);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(a_macro_halfway_between_two_rows_takes_the_lower_one) {
    ktDM db;
    addRows(db, 10, 100.0);
    const std::size_t macro = addCell(db, "m", 20.0, 5, Point(20.0, 25.0));
    legalize(db);
    BOOST_TEST(db.getCellPosition(macro).y == 20.0);
}

BOOST_AUTO_TEST_CASE(a_macro_lands_on_the_sites_of_its_row) {
    ktDM db;
    addRows(db, 10, 100.0, 0.5);
    const std::size_t macro = addCell(db, "m", 20.0, 5, Point(20.2, 20.0));
    legalize(db);
    BOOST_TEST(db.getCellPosition(macro).x == 20.5);
}

BOOST_AUTO_TEST_SUITE_END()
