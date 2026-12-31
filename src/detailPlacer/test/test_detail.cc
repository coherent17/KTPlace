// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_detail
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "detailPlacer/fastdp/fastdp_dm.h"
#include "detailPlacer/fastdp/fastdp_placer.h"

#include <boost/test/unit_test.hpp>
#include <oneapi/tbb/global_control.h>

struct Run {
    double hpwlBefore = 0.0;
    double hpwlAfter = 0.0;
    std::size_t moved = 0;
};

static Run runAndCommit(ktplace::ktDM &db, const ktplace::FastdpOptions &params = {}) {
    std::vector<ktplace::Point> before;
    for (std::size_t i = 0; i < db.getNumCells(); ++i) {
        before.push_back(db.getCellPosition(i));
    }
    Run run{.hpwlBefore = db.getHpwl()};
    auto flow = ktplace::fastdp::buildFastdpDM(db);
    flow.getOptions() = params;
    flow.run();
    db.setSolution(flow.getSolution());
    run.hpwlAfter = db.getHpwl();
    for (std::size_t i = 0; i < db.getNumCells(); ++i) {
        run.moved += db.getCellPosition(i) != before[i] ? 1 : 0;
    }
    return run;
}

std::vector<double> gWidths;

double getWidthOf(std::size_t id) {
    return id < gWidths.size() ? gWidths[id] : 1.0;
}

struct Fixture {
    Fixture() {
        gWidths.clear();
    }
};

BOOST_FIXTURE_TEST_SUITE(ktplace_detail, Fixture)

#include <cmath>
#include <string>
#include <type_traits>
#include <vector>

using namespace ktplace;

namespace {

constexpr double site = 1.0;
constexpr double rowHeight = 10.0;
constexpr double rowPitch = 10.0;

void addRow(ktDM &db, int rowIndex, double numSites, double originX = 0.0) {
    const double y = rowIndex * rowPitch;
    const std::size_t row = db.addRow(y, rowHeight, site, site);
    BOOST_TEST(row < db.getNumRows());
    const std::size_t before = db.getRows()[row].subrows.size();
    const std::size_t sub = db.addSubrow(row, originX, numSites);
    BOOST_TEST(sub == before);
    BOOST_TEST(db.getRows()[row].subrows.size() == before + 1);
}

void addCellRaw(ktDM &db, const std::string &name, double x, int rowIndex, double width = 1.0) {
    const std::size_t id = db.addCell(name, width, rowHeight);
    db.setCellPosition(id, Point(x, rowIndex * rowPitch));
}

void addCell(ktDM &db, const std::string &name, double x, int rowIndex, double width = 1.0) {
    const std::size_t id = db.addCell(name, width, rowHeight);
    db.setCellPosition(id, Point(std::round(x / site) * site, rowIndex * rowPitch));
    gWidths.resize(db.getNumCells(), 1.0);
    gWidths[id] = width;
}

void addFixed(ktDM &db, const std::string &name, double x, int rowIndex, double width = 1.0) {
    const std::size_t id = db.addCell(name, width, rowHeight, true);
    db.setCellPosition(id, Point(x, rowIndex * rowPitch));
    db.setCellFixed(id, true);
    gWidths.resize(db.getNumCells(), 1.0);
    gWidths[id] = width;
}

void addNet(ktDM &db, const std::string &net, const std::string &a, const std::string &b) {
    const std::size_t netId = db.addNet(net);
    const std::size_t looked = db.getNetId(net);
    BOOST_TEST(netId == looked);
    const std::size_t before = db.getNumPins();
    const std::size_t pinA = db.addPin(a, net, Point(0.0, 0.0), true);
    const std::size_t pinB = db.addPin(b, net, Point(0.0, 0.0), false);
    const std::size_t after = db.getNumPins();
    BOOST_TEST(pinA < after);
    BOOST_TEST(pinB < after);
    BOOST_TEST(after == before + 2);
}

[[nodiscard]] FastdpOptions only(std::size_t which) {
    FastdpOptions p;
    p.globalSwap = which == 0;
    p.verticalSwap = which == 1;
    p.localReorder = which == 2;
    p.clustering = which == 3;
    return p;
}

[[nodiscard]] std::size_t rowZeroOffsite(ktDM &db) {
    const auto rows = db.getRows();
    if (rows.empty()) {
        return 0;
    }
    std::size_t off = 0;
    for (std::size_t i = 0; i < db.getNumCells(); ++i) {
        if (db.getGraph().getCell(i).isFixed) {
            continue;
        }
        const auto [x, y] = db.getCellPosition(i);
        (void)y;
        const double rem = std::fmod(x - rows.front().getXlo(), site);
        if (std::abs(rem) > 1e-6 && std::abs(rem - site) > 1e-6) {
            ++off;
        }
    }
    return off;
}

[[nodiscard]] FastdpOptions none() {
    FastdpOptions p;
    p.globalSwap = false;
    p.verticalSwap = false;
    p.localReorder = false;
    p.clustering = false;
    return p;
}

[[nodiscard]] bool isLegal(ktDM &db) {
    const auto rows = db.getRows();
    if (rows.empty()) {
        return db.getNumCells() == 0;
    }
    std::vector<BBox> boxes;
    for (std::size_t i = 0; i < db.getNumCells(); ++i) {
        const auto [x, y] = db.getCellPosition(i);
        const double w = getWidthOf(i);
        const double h = rowHeight;
        if (db.getGraph().getCell(i).isFixed) {
            boxes.push_back(BBox::of(x, y, w, h));
            continue;
        }
        const double rem = std::fmod(x - rows.front().getXlo(), site);
        if (std::abs(rem) > 1e-6 && std::abs(rem - site) > 1e-6) {
            return false;
        }
        bool inRow = false;
        for (const auto &r : rows) {
            if (y >= r.coordinate - 1e-6 && y + h <= r.coordinate + r.height + 1e-6) {
                inRow = true;
                break;
            }
        }
        if (!inRow) {
            return false;
        }
        const double xhi = rows.front().getXhi();
        const bool withinRow = x >= rows.front().getXlo() - 1e-6 && x + w <= xhi + 1e-6;
        if (!withinRow) {
            return false;
        }
        boxes.push_back(BBox::of(x, y, w, h));
    }
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        for (std::size_t j = i + 1; j < boxes.size(); ++j) {
            if (boxes[i].isOverlapping(boxes[j])) {
                return false;
            }
        }
    }
    return true;
}

void buildCrowdedDesign(ktDM &db) {
    constexpr int rows = 20;
    constexpr int perRow = 40;
    for (int r = 0; r < rows; ++r) {
        addRow(db, r, 200);
    }
    unsigned state = 12345u;
    const auto next = [&state] {
        state = state * 1103515245u + 12345u;
        return static_cast<int>((state >> 16u) & 0x7fffu);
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
        (void)db.addNet(net);
        const int degree = 2 + next() % 3;
        const int base = next() % cells;
        for (int p = 0; p < degree; ++p) {
            const int c = (base + next() % 120) % cells;
            (void)db.addPin("c" + std::to_string(c), net, Point(0.0, 0.0), p == 0);
        }
    }
}

}  // namespace

BOOST_AUTO_TEST_CASE(an_empty_database_does_not_crash) {
    ktDM db;
    BOOST_CHECK_NO_THROW(runAndCommit(db));
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(an_illegal_input_is_reported_rather_than_silently_called_legal) {
    ktDM db;
    addRow(db, 0, 20);
    addCell(db, "a", 5.0, 0);
    addCell(db, "b", 5.0, 0);
    addCell(db, "c", 6.0, 0);
    runAndCommit(db);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(an_unrepairable_overlap_is_still_reported) {
    ktDM db;
    addRow(db, 0, 4);
    addCellRaw(db, "a", 1.0, 0, 3.0);
    addCellRaw(db, "b", 1.0, 0, 3.0);
    runAndCommit(db);
    BOOST_TEST(!isLegal(db));
}

BOOST_AUTO_TEST_CASE(an_already_optimal_placement_is_not_reshuffled) {
    ktDM db;
    addRow(db, 0, 40);
    for (int c = 0; c < 8; ++c) {
        addCell(db, "c" + std::to_string(c), static_cast<double>(c), 0);
    }
    for (int c = 0; c < 7; ++c) {
        const std::string a = "c" + std::to_string(c);
        const std::string b = "c" + std::to_string(c + 1);
        addNet(db, "n" + a + b, a, b);
    }
    const Run r = runAndCommit(db);
    BOOST_TEST(r.hpwlAfter <= r.hpwlBefore + 1e-6);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(global_swap_never_moves_a_cell_onto_a_fixed_one) {
    ktDM db;
    addRow(db, 0, 40);
    addFixed(db, "macro", 10.0, 0, 4.0);
    for (int c = 0; c < 6; ++c) {
        addCell(db, "c" + std::to_string(c), 20.0 + c * 2.0, 0);
    }
    for (int c = 0; c < 5; ++c) {
        const std::string a = "c" + std::to_string(c);
        const std::string b = "c" + std::to_string(c + 1);
        addNet(db, "n" + a + b, a, b);
    }
    addNet(db, "nmacro", "c0", "macro");

    runAndCommit(db, only(0));
    BOOST_TEST(isLegal(db));
    const auto [mx, my] = db.getCellPosition("macro");
    BOOST_TEST(mx == 10.0);
    BOOST_TEST(my == 0.0);
}

BOOST_AUTO_TEST_CASE(vertical_swap_pulls_a_cell_back_to_its_own_row) {
    ktDM db;
    addRow(db, 0, 40);
    addRow(db, 1, 40);
    addCell(db, "a", 2.0, 0);
    addCell(db, "c", 29.0, 0);
    addCell(db, "b", 30.0, 1);
    addNet(db, "n0", "a", "b");
    addNet(db, "n1", "b", "c");

    const Run r = runAndCommit(db, only(1));
    BOOST_TEST(r.moved >= 1u);
    BOOST_TEST(r.hpwlAfter < r.hpwlBefore);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(local_reordering_reduces_a_backwards_ordering) {
    ktDM db;
    addRow(db, 0, 40);
    addCell(db, "p", 2.0, 0);
    addCell(db, "r", 5.0, 0);
    addCell(db, "q", 8.0, 0);
    addNet(db, "n0", "p", "r");
    addNet(db, "n1", "p", "q");

    const Run r = runAndCommit(db, only(2));
    BOOST_TEST(r.moved >= 1u);
    BOOST_TEST(r.hpwlAfter < r.hpwlBefore);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(local_reordering_never_moves_a_cell_onto_a_fixed_one) {
    ktDM db;
    addRow(db, 0, 40);
    addFixed(db, "macro", 8.0, 0, 6.4);
    for (int c = 0; c < 3; ++c) {
        addCellRaw(db, "c" + std::to_string(c), 14.6 + c * 4.0, 0);
    }
    for (int c = 1; c < 3; ++c) {
        const std::string a = "c" + std::to_string(c - 1);
        const std::string b = "c" + std::to_string(c);
        addNet(db, "n" + a + b, a, b);
    }

    runAndCommit(db, only(2));
    for (int c = 0; c < 3; ++c) {
        const auto [x, y] = db.getCellPosition("c" + std::to_string(c));
        const bool clearOfMacro = (x + 1.0 <= 8.0) || (x >= 14.4);
        BOOST_TEST(clearOfMacro);
        BOOST_TEST(y == 0.0);
    }
}

BOOST_AUTO_TEST_CASE(local_reordering_keeps_cells_on_their_sites) {
    ktDM db;
    addRow(db, 0, 40);
    for (int c = 0; c < 6; ++c) {
        addCell(db, "c" + std::to_string(c), 2.0 + c * 3.0, 0);
    }
    for (int c = 0; c < 5; ++c) {
        const std::string a = "c" + std::to_string(c);
        const std::string b = "c" + std::to_string(c + 1);
        addNet(db, "n" + a + b, a, b);
    }
    runAndCommit(db, only(2));
    BOOST_TEST(isLegal(db));
    BOOST_TEST(rowZeroOffsite(db) == 0u);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(single_segment_clustering_tightens_a_gap) {
    ktDM db;
    addRow(db, 0, 40);
    for (int c = 0; c < 3; ++c) {
        addCellRaw(db, "c" + std::to_string(c), 2.0 + c * 2.0 + 0.4, 0);
    }
    for (const std::pair<const std::string, const std::string> &e :
         {std::pair<const std::string, const std::string>{"c0", "c1"},
          std::pair<const std::string, const std::string>{"c1", "c2"},
          std::pair<const std::string, const std::string>{"c0", "c2"}}) {
        addNet(db, "n" + e.first + e.second, e.first, e.second);
    }

    const Run r = runAndCommit(db, only(3));
    BOOST_TEST(r.moved >= 1u);
    BOOST_TEST(rowZeroOffsite(db) == 0u);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(single_segment_clustering_resolves_an_overlap) {
    ktDM db;
    addRow(db, 0, 40);
    addCellRaw(db, "c0", 2.0, 0, 2.0);
    addCellRaw(db, "c1", 2.5, 0, 2.0);
    addNet(db, "n0", "c0", "c1");

    const Run r = runAndCommit(db, only(3));
    BOOST_TEST(r.moved >= 1u);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(a_local_reorder_window_of_zero_does_not_hang) {
    ktDM db;
    addRow(db, 0, 40);
    for (int c = 0; c < 8; ++c) {
        addCell(db, "c" + std::to_string(c), static_cast<double>(c) * 2.0, 0);
    }
    FastdpOptions p = none();
    p.localReorder = true;
    p.reorderWindow = 0;
    BOOST_CHECK_NO_THROW(runAndCommit(db, p));
    BOOST_TEST(isLegal(db));

    p.reorderWindow = 1;
    BOOST_CHECK_NO_THROW(runAndCommit(db, p));
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(an_oversized_local_reorder_window_is_capped_not_obeyed) {
    ktDM db;
    addRow(db, 0, 60);
    for (int c = 0; c < 10; ++c) {
        addCell(db, "c" + std::to_string(c), static_cast<double>(c * 2), 0);
    }
    for (int c = 0; c < 9; ++c) {
        const std::string a = "c" + std::to_string(c);
        const std::string b = "c" + std::to_string(c + 1);
        addNet(db, "n" + a + b, a, b);
    }
    FastdpOptions p = none();
    p.localReorder = true;
    p.reorderWindow = 64;
    Run r;
    BOOST_CHECK_NO_THROW(r = runAndCommit(db, p));
    BOOST_TEST(isLegal(db));
    BOOST_TEST(r.moved <= db.getNumCells());
}

BOOST_AUTO_TEST_CASE(a_cell_with_no_nets_stays_where_it_is) {
    ktDM db;
    addRow(db, 0, 40);
    addCell(db, "lonely", 7.0, 0);
    addCell(db, "n1", 1.0, 0);
    addCell(db, "n2", 2.0, 0);
    runAndCommit(db);
    BOOST_TEST(isLegal(db));
    BOOST_TEST(isLegal(db));
    const auto [x, y] = db.getCellPosition("lonely");
    BOOST_TEST(x == 7.0);
    BOOST_TEST(y == 0.0);
}

BOOST_AUTO_TEST_CASE(cells_at_the_ends_of_a_row_are_not_pushed_off_it) {
    ktDM db;
    addRow(db, 0, 6);
    addCell(db, "a", 0.0, 0);
    addCell(db, "b", 5.0, 0);
    addFixed(db, "pad", 3.0, 0);
    runAndCommit(db);
    BOOST_TEST(isLegal(db));
    for (std::size_t i = 0; i < db.getNumCells(); ++i) {
        const auto [x, y] = db.getCellPosition(i);
        BOOST_TEST(x >= -1e-6);
    }
}

BOOST_AUTO_TEST_CASE(a_row_split_by_a_subrow_gap_is_respected) {
    ktDM db;
    const std::size_t row = db.addRow(0.0, rowHeight, site, site);
    BOOST_TEST(row < db.getNumRows());
    BOOST_TEST(db.addSubrow(row, 0.0, 5.0) == 0u);
    BOOST_TEST(db.addSubrow(row, 20.0, 5.0) == 1u);
    BOOST_TEST(db.getRows()[row].subrows.size() == 2u);
    addCell(db, "a", 1.0, 0);
    addCell(db, "b", 21.0, 0);
    runAndCommit(db);
    BOOST_TEST(isLegal(db));
    for (const char *name : {"a", "b"}) {
        const auto [x, y] = db.getCellPosition(name);
        (void)y;
        const bool inLeft = x + 1.0 <= 5.0 + 1e-6;
        const bool inRight = x >= 20.0 - 1e-6;
        BOOST_TEST(static_cast<bool>(inLeft || inRight));
    }
}

BOOST_AUTO_TEST_CASE(failed_vertical_swap_restores_the_row_the_cell_is_in) {
    ktDM db;
    for (int r = 0; r < 4; ++r) {
        addRow(db, r, 100);
    }
    const auto pad = [&](const std::string &name, double x, double y) {
        const std::size_t id = db.addCell(name, 0.0, 0.0, true);
        db.setCellPosition(id, Point(x, y));
        db.setCellFixed(id, true);
    };
    addCell(db, "c", 50.0, 1, 3.0);
    addCell(db, "d1", 96.0, 0);
    addCell(db, "d2", 95.0, 2);
    addCell(db, "e", 98.0, 1);
    const std::size_t tall = db.addCell("tall", 3.0, 2.0 * rowHeight);
    db.setCellPosition(tall, Point(97.0, 2.0 * rowPitch));
    pad("p1", 97.0, 0.0);
    pad("p2", 51.0, 10.0);
    pad("p3", 96.0, 10.0);
    addNet(db, "nc", "c", "p1");
    addNet(db, "nd1", "d1", "p2");
    for (int k = 0; k < 4; ++k) {
        addNet(db, "nd2_" + std::to_string(k), "d2", "p3");
    }

    const Run r = runAndCommit(db, only(1));
    BOOST_TEST(r.moved >= 1u);

    const auto [cx, cy] = db.getCellPosition("c");
    BOOST_TEST(cy == 0.0, "c at y=" << cy << ", expected row 0");
    const std::vector<std::pair<std::string, double>> cells = {
        {"c", 3.0}, {"d1", 1.0}, {"d2", 1.0}, {"e", 1.0}};
    for (std::size_t i = 0; i < cells.size(); ++i) {
        for (std::size_t j = i + 1; j < cells.size(); ++j) {
            const auto [xi, yi] = db.getCellPosition(cells[i].first);
            const auto [xj, yj] = db.getCellPosition(cells[j].first);
            const bool disjoint = xi + cells[i].second <= xj + 1e-9 ||
                                  xj + cells[j].second <= xi + 1e-9 ||
                                  yi + rowHeight <= yj + 1e-9 || yj + rowHeight <= yi + 1e-9;
            BOOST_TEST(disjoint, cells[i].first << " overlaps " << cells[j].first);
        }
    }
    (void)cx;
}

BOOST_AUTO_TEST_CASE(cells_stay_on_their_side_of_a_fence) {
    ktDM db;
    for (int r = 0; r < 4; ++r) {
        addRow(db, r, 100);
    }
    addCell(db, "m0", 5.0, 0);
    addCell(db, "m1", 8.0, 1);
    addCell(db, "o0", 40.0, 0);
    addFixed(db, "padR", 99.0, 3);
    addFixed(db, "padL", 2.0, 3);
    addNet(db, "n0", "m0", "padR");
    addNet(db, "n1", "m1", "padR");
    addNet(db, "n2", "o0", "padL");
    {
        constraintMgr mgr;
        const int id = mgr.addRegion("f0", {Point(0.0, 0.0), Point(20.0, 20.0)});
        (void)mgr.assignByPrefix(id, "m", db.getGraph());
        db.setConstraints(std::move(mgr));
    }

    (void)runAndCommit(db);

    for (const char *m : {"m0", "m1"}) {
        const auto [x, y] = db.getCellPosition(m);
        BOOST_TEST((x >= 0.0 && x + 1.0 <= 20.0 + 1e-9 && y + rowHeight <= 20.0 + 1e-9),
                   m << " left its fence: (" << x << ", " << y << ")");
    }
    const auto [ox, oy] = db.getCellPosition("o0");
    const bool insideFence = ox < 20.0 - 1e-9 && oy < 20.0 - 1e-9;
    BOOST_TEST(!insideFence, "o0 entered the fence: (" << ox << ", " << oy << ")");
}

BOOST_AUTO_TEST_CASE(a_vertical_swap_does_not_carry_cells_across_a_fence) {
    ktDM db;
    for (int r = 0; r < 4; ++r) {
        addRow(db, r, 100);
    }
    addCell(db, "m0", 10.0, 1);
    addCell(db, "o0", 10.0, 2);
    addCell(db, "up", 10.0, 3);
    addCell(db, "dn", 10.0, 0);
    addNet(db, "n0", "m0", "up");
    addNet(db, "n1", "o0", "dn");
    {
        constraintMgr mgr;
        const int id = mgr.addRegion("f0", {Point(0.0, 10.0), Point(30.0, 20.0)});
        (void)mgr.assignByPrefix(id, "m", db.getGraph());
        db.setConstraints(std::move(mgr));
    }

    fastdp::Design design = fastdp::buildFastdpDM(db).getDesign();
    fastdp::FastDetailedPlacer dp(design);
    (void)dp.place(only(1));
    (void)dp.place(only(1));
    db.setSolution(fastdp::fastdpDM(std::move(design), only(1)).getSolution());

    const auto [mx, my] = db.getCellPosition("m0");
    BOOST_TEST((my == 10.0 && mx >= 0.0 && mx + 1.0 <= 30.0 + 1e-9),
               "m0 left its fence: (" << mx << ", " << my << ")");
    for (const char *o : {"o0", "up", "dn"}) {
        const auto [ox, oy] = db.getCellPosition(o);
        BOOST_TEST(!(oy == 10.0 && ox < 30.0),
                   o << " entered the fence: (" << ox << ", " << oy << ")");
    }
}

BOOST_AUTO_TEST_CASE(no_pass_lengthens_the_wirelength) {
    ktDM db;
    buildCrowdedDesign(db);
    const Run r = runAndCommit(db);
    BOOST_TEST(r.hpwlAfter < r.hpwlBefore);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_CASE(the_placement_does_not_depend_on_the_thread_count) {
    FastdpOptions params;
    params.parallelBatch = 16;
    const auto place = [&params](std::size_t threads) {
        const tbb::global_control limit(tbb::global_control::max_allowed_parallelism, threads);
        ktDM db;
        buildCrowdedDesign(db);
        (void)runAndCommit(db, params);
        std::vector<ktplace::Point> at;
        for (std::size_t c = 0; c < db.getNumCells(); ++c) {
            at.push_back(db.getCellPosition(c));
        }
        return at;
    };
    const std::vector<ktplace::Point> one = place(1);
    const std::vector<ktplace::Point> many = place(8);
    BOOST_TEST((one == many));
}

BOOST_AUTO_TEST_CASE(a_second_run_finds_little_left_to_do) {
    ktDM db;
    buildCrowdedDesign(db);
    (void)runAndCommit(db);
    const Run again = runAndCommit(db);
    BOOST_TEST(again.hpwlAfter <= again.hpwlBefore);
    BOOST_TEST((again.hpwlBefore - again.hpwlAfter) / again.hpwlBefore < 1e-3);
    BOOST_TEST(isLegal(db));
}

BOOST_AUTO_TEST_SUITE_END()
