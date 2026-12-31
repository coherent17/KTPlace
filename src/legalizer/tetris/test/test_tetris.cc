// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_tetris
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "legalizer/tetris/tetris.h"

#include <boost/test/unit_test.hpp>
#include <string>
#include <utility>

using namespace ktplace;

namespace {

constexpr double rowHeight = 10.0;

void addRows(ktDM &db, int count, double width) {
    for (int r = 0; r < count; ++r) {
        const std::size_t row = db.addRow(r * rowHeight, rowHeight, 1.0, 1.0);
        (void)db.addSubrow(row, 0.0, width);
    }
}

std::size_t addCell(ktDM &db, const std::string &name, double width, const Point &position) {
    const std::size_t id = db.addCell(name, width, rowHeight);
    db.setCellPosition(id, position);
    return id;
}

void addCells(ktDM &db, const std::string &prefix, int count, const Point &position) {
    for (int i = 0; i < count; ++i) {
        (void)addCell(db, prefix + std::to_string(i), 1.0, position);
    }
}

void legalize(ktDM &db, const TetrisOptions &options = {}) {
    db.setSolution(tetris::runTetris(db, options));
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_tetris)

BOOST_AUTO_TEST_CASE(a_pile_of_cells_on_a_fixed_macro_becomes_legal) {
    ktDM db;
    addRows(db, 10, 100.0);
    const std::size_t macro = db.addCell("macro", 20.0, 3.0 * rowHeight);
    db.setCellPosition(macro, Point(40.0, 30.0));
    db.setCellFixed(macro, true);
    addCells(db, "c", 60, Point(50.3, 47.0));
    legalize(db);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(wider_cells_go_first_and_take_the_left_most_vacant_site) {
    ktDM db;
    addRows(db, 1, 40.0);
    const std::size_t narrow = addCell(db, "narrow", 1.0, Point(10.0, 0.0));
    const std::size_t wide = addCell(db, "wide", 4.0, Point(10.0, 0.0));
    legalize(db);
    BOOST_TEST(db.getCellPosition(wide).x == 6.0);
    BOOST_TEST(db.getCellPosition(narrow).x == 10.0);
}

BOOST_AUTO_TEST_CASE(placed_cells_never_move) {
    ktDM db;
    addRows(db, 1, 40.0);
    const std::size_t first = addCell(db, "first", 2.0, Point(10.0, 0.0));
    const std::size_t second = addCell(db, "second", 2.0, Point(10.5, 0.0));
    legalize(db, TetrisOptions{.widthFactor = 0.0});
    BOOST_TEST(db.getCellPosition(first).x == 8.0);
    BOOST_TEST(db.getCellPosition(second).x == 10.0);
}

BOOST_AUTO_TEST_CASE(cells_past_every_boundary_take_the_nearest_free_sites) {
    ktDM db;
    addRows(db, 1, 20.0);
    addCells(db, "c", 10, Point(19.0, 0.0));
    legalize(db);
    BOOST_TEST(db.getDefects().empty());
    for (std::size_t c = 0; c < db.getNumCells(); ++c) {
        BOOST_TEST(db.getCellPosition(c).x >= 10.0, "cell " << c << " was sent too far left");
    }
}

BOOST_AUTO_TEST_CASE(a_full_row_leaves_the_extra_cell_where_it_was) {
    ktDM db;
    addRows(db, 1, 10.0);
    addCells(db, "c", 11, Point(3.5, 0.0));
    legalize(db);
    BOOST_TEST(db.getCellPosition("c10").x == 3.5);
    BOOST_TEST_REQUIRE(db.getDefects().size() == 2u);
    BOOST_TEST(db.getDefects().back().what == "cells off their site");
    BOOST_TEST(db.getDefects().back().count == 1u);
}

BOOST_AUTO_TEST_CASE(y_weight_trades_rows_against_sliding) {
    const auto getRowOfLast = [](double yWeight) {
        ktDM db;
        addRows(db, 3, 40.0);
        addCells(db, "c", 12, Point(10.0, 10.0));
        legalize(db, TetrisOptions{.yWeight = yWeight});
        return db.getCellPosition("c11").y;
    };
    BOOST_TEST(getRowOfLast(1000.0) == 10.0);
    BOOST_TEST(getRowOfLast(0.001) != 10.0);
}

BOOST_AUTO_TEST_CASE(every_cell_ends_on_its_side_of_a_fence) {
    ktDM db;
    addRows(db, 10, 100.0);
    addCells(db, "m", 20, Point(90.0, 85.0));
    addCells(db, "o", 20, Point(30.0, 30.0));
    ConstraintMgr fences;
    const int region = fences.addRegion("f0", {Point(20.0, 20.0), Point(50.0, 60.0)});
    (void)fences.assignByPrefix(region, "m", db.getGraph());
    db.setConstraints(std::move(fences));
    legalize(db);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(frames_follow_their_option) {
    for (const std::size_t between : {0, 5}) {
        ktDM db;
        addRows(db, 10, 100.0);
        addCells(db, "c", 30, Point(30.0, 30.0));
        TetrisOptions options;
        options.frames = between;
        std::size_t offered = 0;
        (void)tetris::runTetris(db, options, {.onFrame = [&](const Solution &, const FrameInfo &) {
                                    ++offered;
                                }});
        BOOST_TEST(offered == 2 + between);
    }
}

BOOST_AUTO_TEST_SUITE_END()
