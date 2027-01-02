#define BOOST_TEST_MODULE ktplace_datamodel
#define BOOST_TEST_DYN_LINK
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"

#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstddef>
#include <format>
#include <numeric>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ktplace;

std::size_t addCell(ktDM &db, const std::string &name, double x, double y,
                    bool isTerminal = false) {
    const std::size_t id = db.addCell(name, x, y, isTerminal);
    BOOST_TEST(id == db.getCellId(name));
    return id;
}

std::size_t addNet(ktDM &db, const std::string &name, double weight = 1.0) {
    const std::size_t id = db.addNet(name, weight);
    const std::size_t looked = db.getNetId(name);
    BOOST_TEST(id == looked);
    return id;
}

std::size_t addPin(ktDM &db, const std::string &cell, const std::string &net, double x, double y) {
    const std::size_t before = db.getNumPins();
    const std::size_t id = db.addPin(cell, net, Point(x, y));
    const std::size_t after = db.getNumPins();
    BOOST_TEST(id < after);
    BOOST_TEST(after == before + 1);
    return id;
}

BOOST_AUTO_TEST_SUITE(ktDM_cells)

BOOST_AUTO_TEST_CASE(rejects_unknown_cell) {
    ktDM db;
    BOOST_CHECK_THROW((void)db.getCellId("missing"), std::runtime_error);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(ktDM_nets)

BOOST_AUTO_TEST_CASE(two_pin_net_creates_two_edges) {
    ktDM db;
    addCell(db, "c0", 1.0, 1.0);
    addCell(db, "c1", 1.0, 1.0);
    addNet(db, "n0");
    addPin(db, "c0", "n0", 0.0, 0.0);
    addPin(db, "c1", "n0", 0.0, 0.0);

    BOOST_TEST(db.getNumNets() == 1);
    BOOST_TEST(db.getNumPins() == 2);
    BOOST_TEST(db.getGraph().getNumPins() == 2);
    BOOST_TEST(db.getGraph().getNetPins(db.getNetId("n0")).size() == 2);
}

BOOST_AUTO_TEST_CASE(net_and_cell_pin_lists_are_consistent) {
    ktDM db;
    addCell(db, "c0", 1.0, 1.0);
    addNet(db, "n0");
    const std::size_t pin = addPin(db, "c0", "n0", 0.0, 0.0);
    BOOST_TEST(PinsByCell(db.getGraph()).getPinIds(db.getCellId("c0")).size() == 1);
    BOOST_TEST(db.getGraph().getFirstPin(db.getNetId("n0")) == pin);
}

BOOST_AUTO_TEST_CASE(a_net_is_listed_once_for_a_cell_with_two_pins_on_it) {
    ktDM db;
    db.addCell("a", 4.0, 1.0);
    db.addNet("n");
    db.addPin("a", "n", Point(1.0, 0.0));
    db.addPin("a", "n", Point(3.0, 1.0));
    const NetsByCell netsByCell(db.getGraph());
    const auto nets = netsByCell.getNets(0);
    BOOST_REQUIRE(nets.size() == 1);
    BOOST_TEST((nets[0].pins == BBox(Point(1.0, 0.0), Point(3.0, 1.0))));
}

BOOST_AUTO_TEST_CASE(rejects_pins_on_unknown_vertices) {
    ktDM db;
    addCell(db, "c0", 1.0, 1.0);
    addNet(db, "n0");
    BOOST_CHECK_THROW(addPin(db, "ghost", "n0", 0.0, 0.0), std::runtime_error);
    BOOST_CHECK_THROW(addPin(db, "c0", "ghost", 0.0, 0.0), std::runtime_error);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(GraphOps)

BOOST_AUTO_TEST_CASE(a_pin_joins_a_cell_to_a_net) {
    Graph g;
    const std::size_t cell = g.addCell("c0");
    const std::size_t net = g.addNet("n0");
    const std::size_t pin = g.addPin(cell, net, Point(1.5, 2.5));

    BOOST_TEST(g.getCellId("c0") == cell);
    BOOST_TEST(g.getNetId("n0") == net);
    BOOST_TEST(g.getPin(pin).cellId == cell);
    BOOST_TEST(g.getPin(pin).netId == net);
    BOOST_TEST(g.getPin(pin).offset.x == 1.5);
    BOOST_TEST(PinsByCell(g).getPinIds(cell).size() == 1);
    BOOST_TEST(g.getNetPins(net).size() == 1);
}

BOOST_AUTO_TEST_CASE(cell_and_net_ids_are_separate_spaces) {
    Graph g;
    g.addCell("c0");
    g.addNet("n0");
    BOOST_TEST(g.getNumCells() == 1);
    BOOST_TEST(g.getNumNets() == 1);
    BOOST_TEST(g.getCellId("c0") == 0);
    BOOST_TEST(g.getNetId("n0") == 0);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_CASE(the_checksum_follows_the_placement) {
    const auto build = [](ktDM &db) {
        addCell(db, "c0", 2.0, 1.0);
        addCell(db, "c1", 3.0, 1.0);
        addNet(db, "n0");
        addPin(db, "c0", "n0", 0.5, 0.5);
        addPin(db, "c1", "n0", 0.0, 0.0);
        db.setCellPosition("c0", Point(4.0, 0.0));
    };
    ktDM a;
    ktDM b;
    build(a);
    build(b);
    BOOST_TEST(a.getChecksum() == b.getChecksum());
    b.setCellPosition("c1", Point(1.0, 0.0));
    BOOST_TEST(a.getChecksum() != b.getChecksum());
    a.setCellPosition("c1", Point(1.0, 0.0));
    BOOST_TEST(a.getChecksum() == b.getChecksum());
}

BOOST_AUTO_TEST_SUITE(row_fences)

BOOST_AUTO_TEST_CASE(a_fence_covering_the_row_becomes_member_space) {
    const std::vector<Subrow> p = splitRowByFences(
        Interval(0.0, 100.0), Interval(0.0, 10.0), SiteGrid{},
        {FenceRect{.box = BBox(Point(20.0, 0.0), Point(50.0, 10.0)), .region = 0}});
    BOOST_TEST_REQUIRE(p.size() == 3u);
    BOOST_TEST(p[0].x.start == 0.0);
    BOOST_TEST(p[0].x.end == 20.0);
    BOOST_TEST(p[0].region == noRegion);
    BOOST_TEST(p[1].x.start == 20.0);
    BOOST_TEST(p[1].x.end == 50.0);
    BOOST_TEST(p[1].region == 0);
    BOOST_TEST(p[2].x.start == 50.0);
    BOOST_TEST(p[2].x.end == 100.0);
    BOOST_TEST(p[2].region == noRegion);
}

BOOST_AUTO_TEST_CASE(a_fence_reaching_partly_into_the_row_blocks_it_for_everyone) {
    const std::vector<Subrow> p = splitRowByFences(
        Interval(0.0, 100.0), Interval(0.0, 10.0), SiteGrid{},
        {FenceRect{.box = BBox(Point(60.0, 5.0), Point(70.0, 20.0)), .region = 0}});
    BOOST_TEST_REQUIRE(p.size() == 2u);
    BOOST_TEST(p[0].x.end == 60.0);
    BOOST_TEST(p[1].x.start == 70.0);
    BOOST_TEST(p[0].region == noRegion);
    BOOST_TEST(p[1].region == noRegion);
}

BOOST_AUTO_TEST_CASE(fence_edges_off_the_site_grid_are_snapped_inward) {
    const std::vector<Subrow> p = splitRowByFences(
        Interval(0.0, 100.0), Interval(0.0, 10.0), SiteGrid{},
        {FenceRect{.box = BBox(Point(20.5, 0.0), Point(49.5, 10.0)), .region = 3}});
    BOOST_TEST_REQUIRE(p.size() == 3u);
    BOOST_TEST(p[0].x.end == 20.0);
    BOOST_TEST(p[1].x.start == 21.0);
    BOOST_TEST(p[1].x.end == 49.0);
    BOOST_TEST(p[1].region == 3);
    BOOST_TEST(p[2].x.start == 50.0);
}

BOOST_AUTO_TEST_CASE(adjacent_rectangles_of_one_region_merge_and_rows_without_fences_pass_through) {
    const std::vector<Subrow> p = splitRowByFences(
        Interval(0.0, 100.0), Interval(0.0, 10.0), SiteGrid{},
        {FenceRect{.box = BBox(Point(10.0, 0.0), Point(30.0, 10.0)), .region = 1},
         FenceRect{.box = BBox(Point(30.0, 0.0), Point(40.0, 50.0)), .region = 1}});
    BOOST_TEST_REQUIRE(p.size() == 3u);
    BOOST_TEST(p[1].x.start == 10.0);
    BOOST_TEST(p[1].x.end == 40.0);
    BOOST_TEST(p[1].region == 1);
    const std::vector<Subrow> q = splitRowByFences(
        Interval(0.0, 100.0), Interval(200.0, 210.0), SiteGrid{},
        {FenceRect{.box = BBox(Point(10.0, 0.0), Point(30.0, 10.0)), .region = 1}});
    BOOST_TEST_REQUIRE(q.size() == 1u);
    BOOST_TEST(q[0].x.start == 0.0);
    BOOST_TEST(q[0].x.end == 100.0);
    BOOST_TEST(q[0].region == noRegion);
}

BOOST_AUTO_TEST_CASE(fenced_rows_label_each_piece_with_its_region) {
    ktDM db;
    const std::size_t row = db.addRow(0.0, 10.0, 1.0, 1.0);
    db.addSubrow(row, 0.0, 100.0);
    const std::size_t cell = db.addCell("m0", 1.0, 10.0);
    (void)cell;
    const int id = db.addFence("f0", {BBox(Point(20.0, 0.0), Point(50.0, 10.0))});
    db.addCellsToFence(id, db.getGraph().getCellsNamed({"m*"}));

    const std::vector<Row> rows = db.getFencedRows();
    BOOST_TEST_REQUIRE(rows.size() == 1u);
    BOOST_TEST_REQUIRE(rows[0].subrows.size() == 3u);
    BOOST_TEST(rows[0].subrows[0].region == noRegion);
    BOOST_TEST(rows[0].subrows[1].x.start == 20.0);
    BOOST_TEST(rows[0].subrows[1].x.end == 50.0);
    BOOST_TEST(rows[0].subrows[1].region == id);
    BOOST_TEST(rows[0].subrows[2].region == noRegion);
}

BOOST_AUTO_TEST_CASE(row_segments_hold_the_cells_between_the_obstacles) {
    ktDM db;
    db.addSubrow(db.addRow(0.0, 10.0, 1.0, 1.0), 0.0, 30.0);
    db.addSubrow(db.addRow(10.0, 10.0, 1.0, 1.0), 0.0, 30.0);
    const auto add = [&db](const char *name, double x, double y) {
        db.setCellPosition(db.addCell(name, 2.0, 10.0), Point(x, y));
        return static_cast<std::uint32_t>(db.getCellId(name));
    };
    db.setCellFixed(add("fixed", 10.0, 0.0), true);
    const std::uint32_t right = add("right", 20.0, 0.0);
    const std::uint32_t left = add("left", 14.0, 0.0);
    (void)add("offRow", 4.0, 5.0);
    Vertex &ioPin = db.getGraph().getCell(add("ioPin", 20.0, 10.0));
    ioPin.isTerminal = true;
    ioPin.isIoPin = true;
    const std::vector<RowSegment> segments = db.getRowSegments();
    BOOST_REQUIRE(segments.size() == 5);
    BOOST_TEST((segments[1].x == Interval(6.0, 10.0)));
    BOOST_TEST((segments[2].x == Interval(12.0, 30.0)));
    BOOST_TEST((segments[2].cells == std::vector{left, right}));
    BOOST_TEST(segments[3].y == 10.0);
    BOOST_TEST(segments[3].cells.empty());
}

BOOST_AUTO_TEST_CASE(cells_and_nets_are_found_by_name_and_by_pattern) {
    ktDM db;
    for (const char *name : {"u1/a", "u1/b", "u2/a", "u2/reg[3]"}) {
        db.addCell(name, 1.0, 1.0);
    }
    for (const char *name : {"clk", "data", "clk_2"}) {
        db.addNet(name);
    }
    using Ids = std::vector<std::uint32_t>;
    const Graph &graph = db.getGraph();
    BOOST_TEST((graph.getCellsNamed({"u1/*"}) == Ids{0, 1}));
    BOOST_TEST((graph.getCellsNamed({"u2/a", "u?/a"}) == Ids{0, 2}));
    BOOST_TEST((graph.getCellsNamed({"u2/reg[3]", "u3/a"}) == Ids{3}));
    BOOST_TEST((graph.getNetsNamed({"clk*"}) == Ids{0, 2}));
}

BOOST_AUTO_TEST_CASE(a_movable_cell_is_in_the_fence_that_it_was_added_to_last) {
    ktDM db;
    (void)db.addSubrow(db.addRow(0.0, 10.0, 1.0, 1.0), 0.0, 100.0);
    for (const char *name : {"a", "b", "fixed"}) {
        db.addCell(name, 4.0, 10.0);
    }
    db.setCellPosition("fixed", Point(20.0, 0.0));
    db.setCellFixed("fixed", true);
    const int left = db.addFence("left", {BBox::of(0.0, 0.0, 30.0, 10.0)});
    const int right = db.addFence("right", {BBox::of(60.0, 0.0, 30.0, 10.0)});
    BOOST_TEST(db.addCellsToFence(left, db.getGraph().getCellsNamed({"*"})) == 2);
    BOOST_TEST(db.addCellsToFence(right, db.getGraph().getCellsNamed({"b"})) == 1);
    BOOST_TEST(db.getRegionOf(db.getCellId("a")) == left);
    BOOST_TEST(db.getRegionOf(db.getCellId("b")) == right);
    BOOST_TEST(db.getRegionOf(db.getCellId("fixed")) == noRegion);
    BOOST_TEST((db.getFreeRowAreaByRegion() == std::vector{400.0, 260.0, 300.0}));
}

BOOST_AUTO_TEST_CASE(the_free_row_area_counts_overlapping_fixed_cells_once) {
    ktDM db;
    (void)db.addSubrow(db.addRow(0.0, 10.0, 1.0, 1.0), 0.0, 100.0);
    (void)db.addCell("movable", 4.0, 10.0);
    for (const double x : {20.0, 30.0, 90.0}) {
        const std::size_t cell = db.addCell(std::format("fixed{}", x), 20.0, 20.0);
        db.setCellPosition(cell, Point(x, 0.0));
        db.setCellFixed(cell, true);
    }
    BOOST_TEST(db.getFreeRowArea() == 600.0);
    BOOST_TEST(db.getMovableArea() == 40.0);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(routing_demand)

BOOST_AUTO_TEST_CASE(a_net_spreads_one_unit_evenly_over_its_bounding_box) {
    const NetlistPins pins{
        .netPinStart = {0, 2}, .pinCell = {0, 1}, .pinDx = {0.0F, 0.0F}, .pinDy = {0.0F, 0.0F}};
    const std::vector<float> x{0.5F, 3.0F};
    const std::vector<float> y{0.5F, 1.5F};
    const HeatMap map = getRoutingDemand(pins, x, y, BBox(Point(0.0, 0.0), Point(4.0, 2.0)), 4);
    BOOST_REQUIRE_EQUAL(map.nx, 4U);
    BOOST_REQUIRE_EQUAL(map.ny, 2U);
    const std::vector<float> expected{0.1F, 0.2F, 0.2F, 0.0F, 0.1F, 0.2F, 0.2F, 0.0F};
    for (std::size_t bin = 0; bin < expected.size(); ++bin) {
        BOOST_TEST(std::abs(map.values[bin] - expected[bin]) < 1e-6F);
    }
}

BOOST_AUTO_TEST_CASE(a_net_on_one_line_adds_its_whole_unit_and_a_lone_pin_adds_nothing) {
    const NetlistPins pins{.netPinStart = {0, 2, 3},
                           .pinCell = {0, 1, 0},
                           .pinDx = {0.0F, 0.0F, 0.0F},
                           .pinDy = {0.0F, 0.0F, 0.0F}};
    const std::vector<float> x{1.0F, 1.0F};
    const std::vector<float> y{0.2F, 3.8F};
    const HeatMap map = getRoutingDemand(pins, x, y, BBox(Point(0.0, 0.0), Point(4.0, 4.0)), 4);
    BOOST_TEST(std::accumulate(map.values.begin(), map.values.end(), 0.0) == 1.0,
               boost::test_tools::tolerance(1e-4));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(legality)

namespace {

struct TwoRows {
    TwoRows() {
        for (const double y : {0.0, 10.0}) {
            db.addSubrow(db.addRow(y, 10.0, 1.0, 1.0), 0.0, 200.0);
        }
    }

    void add(const std::string &name, double width, double height, const Point &position) {
        db.setCellPosition(db.addCell(name, width, height), position);
    }

    [[nodiscard]] std::string getOnlyDefect() const {
        const std::vector<ktDM::Defect> defects = db.getDefects();
        return defects.size() == 1 && defects.front().count == 1 ? defects.front().what
                                                                 : std::to_string(defects.size());
    }

    ktDM db;
};

}  // namespace

BOOST_FIXTURE_TEST_CASE(overlap_with_the_far_end_of_a_wide_cell_is_a_defect, TwoRows) {
    add("wide", 100.0, 10.0, Point(0.0, 0.0));
    add("small", 1.0, 10.0, Point(90.0, 0.0));
    BOOST_TEST(getOnlyDefect() == "overlapping cell pairs");
    db.setCellPosition("small", Point(100.0, 0.0));
    BOOST_TEST(db.getDefects().empty());
}

BOOST_FIXTURE_TEST_CASE(a_cell_must_stand_on_a_row_and_a_site, TwoRows) {
    add("tall", 4.0, 20.0, Point(10.0, 0.0));
    add("small", 4.0, 10.0, Point(20.0, 10.0));
    BOOST_TEST(db.getDefects().empty());
    db.setCellPosition("small", Point(20.5, 10.0));
    BOOST_TEST(getOnlyDefect() == "cells off their site");
    db.setCellPosition("small", Point(20.0, 4.0));
    BOOST_TEST(getOnlyDefect() == "cells off their row");
}

BOOST_FIXTURE_TEST_CASE(rows_at_one_height_are_joined, TwoRows) {
    db.addSubrow(db.addRow(0.0, 10.0, 1.0, 1.0), 300.0, 50.0);
    const std::vector<Row> rows = db.getFencedRows();
    BOOST_TEST_REQUIRE(rows.size() == 2u);
    BOOST_TEST_REQUIRE(rows.front().subrows.size() == 2u);
    BOOST_TEST(rows.front().subrows.back().x.start == 300.0);
    add("small", 4.0, 10.0, Point(320.0, 0.0));
    BOOST_TEST(db.getDefects().empty());
}

BOOST_AUTO_TEST_CASE(sites_follow_the_origin_and_pitch_of_their_row) {
    const SiteGrid sites{.origin = 0.5, .pitch = 2.0};
    BOOST_TEST(sites.getSiteAtOrAfter(3.0) == 4.5);
    BOOST_TEST(sites.getSiteAtOrBefore(4.0) == 2.5);
    BOOST_TEST(sites.getNearestSite(3.6) == 4.5);
    BOOST_TEST(sites.getRoom(Interval(1.0, 9.0)) == 6.0);
    BOOST_TEST(sites.getFittingSite(100.0, 3.0, Interval(1.0, 9.0)).value() == 4.5);
    BOOST_TEST(!sites.getFittingSite(100.0, 9.0, Interval(1.0, 9.0)).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
