// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_fastdp
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_dm.h"
#include "detailPlacer/fastdp/fastdp.h"

#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <oneapi/tbb/global_control.h>
#include <string>

using namespace ktplace;

namespace {

constexpr double rowHeight = 10.0;

void addRows(ktDM &db, int count, double numSites) {
    for (int r = 0; r < count; ++r) {
        const std::size_t row = db.addRow(r * rowHeight, rowHeight, 1.0, 1.0);
        db.addSubrow(row, 0.0, numSites);
    }
}

void addCell(ktDM &db, const std::string &name, double x, int row, double width = 1.0) {
    db.setCellPosition(db.addCell(name, width, rowHeight), Point(x, row * rowHeight));
}

void addFixed(ktDM &db, const std::string &name, double x, int row, double width) {
    addCell(db, name, x, row, width);
    db.setCellFixed(name, true);
}

void addNet(ktDM &db, const std::string &a, const std::string &b) {
    const std::string net = "n" + std::to_string(db.getNumNets());
    db.addNet(net);
    db.addPin(a, net, Point(0.0, 0.0));
    db.addPin(b, net, Point(0.0, 0.0));
}

void addChain(ktDM &db, int count, double firstX, double step) {
    for (int c = 0; c < count; ++c) {
        addCell(db, "c" + std::to_string(c), firstX + c * step, 0);
        if (c > 0) {
            addNet(db, "c" + std::to_string(c - 1), "c" + std::to_string(c));
        }
    }
}

void fenceMembers(ktDM &db, const BBox &box) {
    const int region = db.addFence("f0", {box});
    db.addCellsToFence(region, db.getGraph().getCellsNamed({"m*"}));
}

void buildCrowdedDesign(ktDM &db) {
    constexpr int rows = 20;
    constexpr int perRow = 40;
    addRows(db, rows, 200.0);
    unsigned state = 12345U;
    const auto next = [&state] {
        state = state * 1103515245U + 12345U;
        return static_cast<int>((state >> 16U) & 0x7fffU);
    };
    for (int r = 0; r < rows; ++r) {
        double x = 0.0;
        for (int c = 0; c < perRow; ++c) {
            const double width = 1.0 + next() % 4;
            x += next() % 2;
            addCell(db, "c" + std::to_string(r * perRow + c), x, r, width);
            x += width;
        }
    }
    constexpr int cells = rows * perRow;
    for (int k = 0; k < 2 * cells; ++k) {
        const std::string net = "n" + std::to_string(k);
        db.addNet(net);
        const int degree = 2 + next() % 3;
        const int base = next() % cells;
        for (int p = 0; p < degree; ++p) {
            const int c = (base + next() % 120) % cells;
            db.addPin("c" + std::to_string(c), net, Point(0.0, 0.0));
        }
    }
}

struct Outcome {
    double hpwlBefore = 0.0;
    double hpwlAfter = 0.0;
    bool isChanged = false;
};

Outcome place(ktDM &db, const FastdpOptions &options = {}) {
    const Solution before = db.getSolution();
    const double hpwlBefore = db.getHpwl();
    db.setSolution(fastdp::runFastdp(db, options));
    return {.hpwlBefore = hpwlBefore,
            .hpwlAfter = db.getHpwl(),
            .isChanged = db.getSolution() != before};
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_fastdp)

BOOST_AUTO_TEST_CASE(an_empty_database_does_not_crash) {
    ktDM db;
    BOOST_CHECK_NO_THROW(place(db));
}

BOOST_AUTO_TEST_CASE(overlapping_cells_become_legal_when_they_fit) {
    ktDM db;
    addRows(db, 1, 20.0);
    addCell(db, "a", 5.0, 0);
    addCell(db, "b", 5.0, 0);
    addCell(db, "c", 6.0, 0);
    (void)place(db);
    BOOST_TEST(db.getDefects().empty());

    addCell(db, "tooWide", 5.0, 0, 19.0);
    (void)place(db);
    BOOST_TEST(!db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(an_already_optimal_placement_is_not_made_worse) {
    ktDM db;
    addRows(db, 1, 40.0);
    addChain(db, 8, 0.0, 1.0);
    const Outcome result = place(db);
    BOOST_TEST(result.hpwlAfter <= result.hpwlBefore);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(cells_keep_off_fixed_cells) {
    ktDM db;
    addRows(db, 1, 40.0);
    addChain(db, 6, 20.0, 2.0);
    addFixed(db, "macro", 10.0, 0, 4.0);
    addNet(db, "c0", "macro");
    (void)place(db);
    BOOST_TEST(db.getDefects().empty());
    BOOST_TEST((db.getCellPosition("macro") == Point(10.0, 0.0)));
}

BOOST_AUTO_TEST_CASE(global_swap_brings_a_cell_back_to_the_row_of_its_net) {
    ktDM db;
    addRows(db, 2, 40.0);
    addCell(db, "a", 2.0, 0);
    addCell(db, "c", 29.0, 0);
    addCell(db, "b", 30.0, 1);
    addNet(db, "a", "b");
    addNet(db, "b", "c");
    const Outcome result = place(db);
    BOOST_TEST(result.hpwlAfter < result.hpwlBefore);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(global_swap_looks_beside_a_blocked_best_place) {
    ktDM db;
    addRows(db, 1, 60.0);
    addCell(db, "a", 2.0, 0);
    addFixed(db, "macro", 20.0, 0, 20.0);
    addFixed(db, "pad", 25.0, 0, 0.0);
    addNet(db, "a", "pad");
    (void)place(db);
    BOOST_TEST((db.getCellPosition("a") == Point(19.0, 0.0)));
}

BOOST_AUTO_TEST_CASE(local_reordering_undoes_a_backwards_order) {
    ktDM db;
    addRows(db, 1, 40.0);
    addCell(db, "p", 2.0, 0);
    addCell(db, "r", 5.0, 0);
    addCell(db, "q", 8.0, 0);
    addNet(db, "p", "r");
    addNet(db, "p", "q");
    const Outcome result = place(db);
    BOOST_TEST(result.hpwlAfter < result.hpwlBefore);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(local_reordering_keeps_off_a_fixed_cell_that_ends_between_two_sites) {
    ktDM db;
    addRows(db, 1, 40.0);
    addFixed(db, "macro", 8.0, 0, 6.4);
    addChain(db, 3, 14.6, 4.0);
    (void)place(db);
    for (const std::string cell : {"c0", "c1", "c2"}) {
        const Point position = db.getCellPosition(cell);
        BOOST_TEST((position.x + 1.0 <= 8.0 || position.x >= 14.4));
        BOOST_TEST(position.y == 0.0);
    }
}

BOOST_AUTO_TEST_CASE(any_local_reordering_window_is_usable) {
    for (const std::size_t window : {0, 1, 64}) {
        ktDM db;
        addRows(db, 1, 60.0);
        addChain(db, 10, 0.0, 2.0);
        FastdpOptions options;
        options.reorderWindow = window;
        BOOST_CHECK_NO_THROW(place(db, options));
        BOOST_TEST(db.getDefects().empty());
    }
}

BOOST_AUTO_TEST_CASE(clustering_puts_cells_on_sites_and_resolves_overlap) {
    ktDM apart;
    addRows(apart, 1, 40.0);
    addChain(apart, 3, 2.4, 2.0);
    addNet(apart, "c0", "c2");
    BOOST_TEST(place(apart).isChanged);
    BOOST_TEST(apart.getDefects().empty());

    ktDM overlapping;
    addRows(overlapping, 1, 40.0);
    addCell(overlapping, "c0", 2.0, 0, 2.0);
    addCell(overlapping, "c1", 2.5, 0, 2.0);
    addNet(overlapping, "c0", "c1");
    BOOST_TEST(place(overlapping).isChanged);
    BOOST_TEST(overlapping.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(a_cell_without_nets_stays_where_it_is) {
    ktDM db;
    addRows(db, 1, 40.0);
    addCell(db, "lonely", 7.0, 0);
    addCell(db, "n1", 1.0, 0);
    addCell(db, "n2", 2.0, 0);
    (void)place(db);
    BOOST_TEST((db.getCellPosition("lonely") == Point(7.0, 0.0)));
}

BOOST_AUTO_TEST_CASE(cells_stay_inside_the_pieces_of_a_split_row) {
    ktDM db;
    const std::size_t row = db.addRow(0.0, rowHeight, 1.0, 1.0);
    db.addSubrow(row, 0.0, 6.0);
    db.addSubrow(row, 20.0, 5.0);
    addCell(db, "a", 0.0, 0);
    addCell(db, "b", 5.0, 0);
    addFixed(db, "pad", 3.0, 0, 1.0);
    addCell(db, "c", 21.0, 0);
    (void)place(db);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(cells_stay_on_their_side_of_a_fence) {
    ktDM pulledOut;
    addRows(pulledOut, 4, 100.0);
    addCell(pulledOut, "m0", 5.0, 0);
    addCell(pulledOut, "m1", 8.0, 1);
    addCell(pulledOut, "o0", 40.0, 0);
    addFixed(pulledOut, "padR", 99.0, 3, 1.0);
    addFixed(pulledOut, "padL", 2.0, 3, 1.0);
    addNet(pulledOut, "m0", "padR");
    addNet(pulledOut, "m1", "padR");
    addNet(pulledOut, "o0", "padL");
    fenceMembers(pulledOut, BBox(Point(0.0, 0.0), Point(20.0, 20.0)));
    (void)place(pulledOut);
    BOOST_TEST(pulledOut.getDefects().empty());

    ktDM swapped;
    addRows(swapped, 4, 100.0);
    addCell(swapped, "m0", 10.0, 1);
    addCell(swapped, "o0", 10.0, 2);
    addCell(swapped, "up", 10.0, 3);
    addCell(swapped, "dn", 10.0, 0);
    addNet(swapped, "m0", "up");
    addNet(swapped, "o0", "dn");
    fenceMembers(swapped, BBox(Point(0.0, 10.0), Point(30.0, 20.0)));
    (void)place(swapped);
    BOOST_TEST(swapped.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(a_crowded_design_gets_shorter_and_a_second_run_never_makes_it_longer) {
    ktDM db;
    buildCrowdedDesign(db);
    const Outcome first = place(db);
    BOOST_TEST(first.hpwlAfter < first.hpwlBefore);
    BOOST_TEST(db.getDefects().empty());
    const Outcome second = place(db);
    BOOST_TEST(second.hpwlAfter <= second.hpwlBefore);
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(a_wide_cell_swapped_to_the_end_of_a_row_stays_inside_the_row) {
    for (const bool isExact : {false, true}) {
        ktDM db;
        addRows(db, 2, 20.0);
        for (int c = 0; c < 5; ++c) {
            addCell(db, "c" + std::to_string(c), 10.0 + 2.0 * c, 0, 2.0);
        }
        addCell(db, "wide", 0.0, 1, 4.0);
        addFixed(db, "macro", 6.0, 1, 13.0);
        addFixed(db, "pad", 19.0, 1, 1.0);
        for (int net = 0; net < 3; ++net) {
            addNet(db, "wide", "pad");
        }
        FastdpOptions options;
        options.allowedLoss = 0.0;
        options.exactGain = isExact;
        (void)place(db, options);
        BOOST_TEST((db.getCellPosition("wide") == Point(16.0, 0.0)));
        BOOST_TEST(db.getDefects().empty());
    }
}

BOOST_AUTO_TEST_CASE(every_addition_to_the_paper_can_be_switched_off_by_itself) {
    for (const double allowedLoss : {0.0, 1.0}) {
        for (const bool isSearchingAround : {false, true}) {
            for (const bool isExact : {false, true}) {
                ktDM db;
                buildCrowdedDesign(db);
                FastdpOptions options;
                options.allowedLoss = allowedLoss;
                options.searchAround = isSearchingAround;
                options.exactGain = isExact;
                const Outcome result = place(db, options);
                BOOST_TEST(result.hpwlAfter < result.hpwlBefore);
                BOOST_TEST(db.getDefects().empty());
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(the_placement_does_not_depend_on_the_thread_count) {
    const auto getPlacement = [](std::size_t threads) {
        const tbb::global_control limit(tbb::global_control::max_allowed_parallelism, threads);
        ktDM db;
        buildCrowdedDesign(db);
        FastdpOptions options;
        options.stripeRows = 4;
        return fastdp::runFastdp(db, options);
    };
    BOOST_TEST((getPlacement(1) == getPlacement(8)));
}

BOOST_AUTO_TEST_SUITE_END()
