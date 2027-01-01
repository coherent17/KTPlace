// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_abcdplace
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "detailPlacer/abcdplace/abcdplace.h"

#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <oneapi/tbb/global_control.h>
#include <random>
#include <string>
#include <utility>

using namespace ktplace;

namespace {

constexpr double rowHeight = 10.0;
constexpr AbcdplaceOptions onlyReordering{.maxMatchings = 0, .searchRows = 0.0};
constexpr AbcdplaceOptions onlyMatching{.window = 1, .searchRows = 0.0};
constexpr AbcdplaceOptions onlySwapping{.window = 1, .maxMatchings = 0};

void addRows(ktDM &db, int count, double numSites) {
    for (int r = 0; r < count; ++r) {
        db.addSubrow(db.addRow(r * rowHeight, rowHeight, 1.0, 1.0), 0.0, numSites);
    }
}

void addCell(ktDM &db, const std::string &name, double x, int row, double width) {
    db.setCellPosition(db.addCell(name, width, rowHeight), Point(x, row * rowHeight));
}

void addPulledCell(ktDM &db, const std::string &name, double x, int row, double width,
                   const Point &pulledTo) {
    addCell(db, name, x, row, width);
    const std::string pad = name + "_pad";
    db.setCellPosition(db.addCell(pad, 0.0, 0.0, true), pulledTo);
    db.addNet(name);
    db.addPin(name, name, Point(0.0, 0.0));
    db.addPin(pad, name, Point(0.0, 0.0));
}

void buildCrowdedDesign(ktDM &db) {
    constexpr int numRows = 30;
    addRows(db, numRows, 200.0);
    addCell(db, "macro", 90.0, 10, 20.0);
    db.setCellFixed("macro", true);
    std::mt19937 random(1);
    int numCells = 0;
    for (int row = 0; row < numRows; ++row) {
        double x = 0.0;
        while (x < 190.0) {
            const double width = 1.0 + random() % 3;
            x += random() % 3;
            if (row != 10 || x + width <= 90.0 || x >= 110.0) {
                addCell(db, std::to_string(numCells++), x, row, width);
            }
            x += width;
        }
    }
    for (int n = 0; n < 2 * numCells; ++n) {
        const std::string net = "n" + std::to_string(n);
        db.addNet(net);
        const int first = static_cast<int>(random() % numCells);
        for (unsigned pin = 0; pin < 2 + random() % 4; ++pin) {
            const int cell = static_cast<int>((first + random() % 300) % numCells);
            db.addPin(std::to_string(cell), net, Point(0.5, 5.0));
        }
    }
}

void place(ktDM &db, const AbcdplaceOptions &options = {}) {
    db.setSolution(abcdplace::runAbcdplace(db, options));
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_abcdplace)

BOOST_AUTO_TEST_CASE(an_empty_database_does_not_crash) {
    ktDM db;
    BOOST_CHECK_NO_THROW(place(db));
}

BOOST_AUTO_TEST_CASE(reordering_finds_the_best_order_of_neighbours) {
    ktDM db;
    addRows(db, 1, 30.0);
    addPulledCell(db, "c", 10.0, 0, 3.0, Point(30.0, 0.0));
    addPulledCell(db, "b", 13.0, 0, 2.0, Point(13.0, 0.0));
    addPulledCell(db, "a", 15.0, 0, 1.0, Point(0.0, 0.0));
    place(db, onlyReordering);
    BOOST_TEST(db.getCellPosition("a").x == 10.0);
    BOOST_TEST(db.getCellPosition("b").x == 11.0);
    BOOST_TEST(db.getCellPosition("c").x == 13.0);
}

BOOST_AUTO_TEST_CASE(matching_exchanges_cells_of_one_size) {
    ktDM db;
    addRows(db, 4, 30.0);
    addPulledCell(db, "a", 2.0, 0, 2.0, Point(20.0, 30.0));
    addPulledCell(db, "b", 20.0, 3, 2.0, Point(2.0, 0.0));
    addPulledCell(db, "wider", 6.0, 0, 3.0, Point(20.0, 30.0));
    place(db, onlyMatching);
    BOOST_TEST((db.getCellPosition("a") == Point(20.0, 30.0)));
    BOOST_TEST((db.getCellPosition("b") == Point(2.0, 0.0)));
    BOOST_TEST((db.getCellPosition("wider") == Point(6.0, 0.0)));
}

BOOST_AUTO_TEST_CASE(swapping_uses_free_space_and_the_places_of_other_cells) {
    ktDM db;
    addRows(db, 9, 30.0);
    addPulledCell(db, "lonely", 1.0, 0, 2.0, Point(7.0, 80.0));
    addPulledCell(db, "narrow", 21.0, 0, 2.0, Point(12.0, 40.0));
    addPulledCell(db, "wide", 12.0, 4, 4.0, Point(21.0, 0.0));
    place(db, onlySwapping);
    BOOST_TEST((db.getCellPosition("lonely") == Point(7.0, 80.0)));
    BOOST_TEST((db.getCellPosition("narrow") == Point(12.0, 40.0)));
    BOOST_TEST((db.getCellPosition("wide") == Point(21.0, 0.0)));
}

BOOST_AUTO_TEST_CASE(cells_stay_on_their_side_of_a_fence) {
    ktDM db;
    addRows(db, 4, 40.0);
    addPulledCell(db, "member", 21.0, 0, 2.0, Point(2.0, 30.0));
    addPulledCell(db, "other", 2.0, 3, 2.0, Point(21.0, 0.0));
    ConstraintMgr fences;
    const int region = fences.addRegion("fence", {Point(20.0, 0.0), Point(40.0, 40.0)});
    fences.assignByPrefix(region, "member", db.getGraph());
    db.setConstraints(std::move(fences));
    place(db);
    BOOST_TEST(db.getDefects().empty());
    BOOST_TEST(db.getCellPosition("member").x == 20.0);
    BOOST_TEST(db.getCellPosition("other").x == 18.0);
}

BOOST_AUTO_TEST_CASE(a_crowded_design_gets_shorter_and_stays_legal_with_any_thread_count) {
    std::uint32_t checksum = 0;
    for (const std::size_t threads : {1, 8}) {
        const tbb::global_control limit(tbb::global_control::max_allowed_parallelism, threads);
        ktDM db;
        buildCrowdedDesign(db);
        BOOST_REQUIRE(db.getDefects().empty());
        const double before = db.getHpwl();
        place(db);
        BOOST_TEST(db.getDefects().empty());
        BOOST_TEST(db.getHpwl() < 0.8 * before);
        BOOST_TEST((checksum == 0 || checksum == db.getChecksum()));
        checksum = db.getChecksum();
    }
}

BOOST_AUTO_TEST_SUITE_END()
