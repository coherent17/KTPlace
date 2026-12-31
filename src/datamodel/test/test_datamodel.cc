#define BOOST_TEST_MODULE ktplace_datamodel
#define BOOST_TEST_DYN_LINK
#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstdint>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ktplace;

namespace ktplace {
std::ostream &operator<<(std::ostream &os, PinRole value) {
    return os << (value == PinRole::Driver ? "Driver" : "Receiver");
}
}  // namespace ktplace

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

std::size_t addPin(ktDM &db, const std::string &cell, const std::string &net, double x, double y,
                   bool isInput) {
    const std::size_t before = db.getNumPins();
    const std::size_t id = db.addPin(cell, net, Point(x, y), isInput);
    const std::size_t after = db.getNumPins();
    BOOST_TEST(id < after);
    BOOST_TEST(after == before + 1);
    return id;
}

std::size_t addSubrow(ktDM &db, std::size_t row, double x, double numSites) {
    const std::size_t before = db.getRows()[row].subrows.size();
    const std::size_t id = db.addSubrow(row, x, numSites);
    BOOST_TEST(id == before);
    BOOST_TEST(db.getRows()[row].subrows.size() == before + 1);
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
    addPin(db, "c0", "n0", 0.0, 0.0, true);
    addPin(db, "c1", "n0", 0.0, 0.0, false);

    BOOST_TEST(db.getNumNets() == 1);
    BOOST_TEST(db.getNumPins() == 2);
    BOOST_TEST(db.getGraph().getNumPins() == 2);
    BOOST_TEST(db.getGraph().getNetPins(db.getNetId("n0")).size() == 2);
}

BOOST_AUTO_TEST_CASE(net_and_cell_pin_lists_are_consistent) {
    ktDM db;
    addCell(db, "c0", 1.0, 1.0);
    addNet(db, "n0");
    const std::size_t pin = addPin(db, "c0", "n0", 0.0, 0.0, true);
    BOOST_TEST(db.getGraph().getCellPins(db.getCellId("c0")).size() == 1);
    BOOST_TEST(db.getGraph().getFirstPin(db.getNetId("n0")) == pin);
}

BOOST_AUTO_TEST_CASE(the_pins_of_a_net_stay_together_in_any_order_they_are_added) {
    ktDM db;
    addCell(db, "c0", 1.0, 1.0);
    addCell(db, "c1", 1.0, 1.0);
    addNet(db, "n0");
    addNet(db, "n1");
    addPin(db, "c1", "n1", 3.0, 0.0, true);
    addPin(db, "c0", "n0", 1.0, 0.0, true);
    addPin(db, "c0", "n1", 4.0, 0.0, true);
    addPin(db, "c1", "n0", 2.0, 0.0, true);

    const Graph &graph = db.getGraph();
    for (std::size_t n = 0; n < 2; ++n) {
        BOOST_TEST(graph.getNetPins(n).size() == 2u);
        for (const Pin &pin : graph.getNetPins(n)) {
            BOOST_TEST(pin.netId == n);
        }
    }
    double x = 0.0;
    for (const Pin &pin : graph.getPins()) {
        BOOST_TEST(pin.offset.x == ++x);
    }
    for (std::size_t c = 0; c < 2; ++c) {
        const std::vector<std::size_t> &pins = graph.getCellPins(c);
        BOOST_TEST(pins.size() == 2u);
        BOOST_TEST(std::ranges::is_sorted(pins));
        for (const std::size_t pin : pins) {
            BOOST_TEST(graph.getPin(pin).cellId == c);
        }
    }
}

BOOST_AUTO_TEST_CASE(rejects_pins_on_unknown_vertices) {
    ktDM db;
    addCell(db, "c0", 1.0, 1.0);
    addNet(db, "n0");
    BOOST_CHECK_THROW(addPin(db, "ghost", "n0", 0.0, 0.0, true), std::runtime_error);
    BOOST_CHECK_THROW(addPin(db, "c0", "ghost", 0.0, 0.0, true), std::runtime_error);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(GraphOps)

BOOST_AUTO_TEST_CASE(a_pin_joins_a_cell_to_a_net) {
    Graph g;
    const std::size_t cell = g.addCell("c0");
    const std::size_t net = g.addNet("n0");
    const std::size_t pin = g.addPin(cell, net, PinRole::Driver, Point(1.5, 2.5));

    BOOST_TEST(g.getCellId("c0") == cell);
    BOOST_TEST(g.getNetId("n0") == net);
    BOOST_TEST(g.getPin(pin).cellId == cell);
    BOOST_TEST(g.getPin(pin).netId == net);
    BOOST_TEST(g.getPin(pin).role == PinRole::Driver);
    BOOST_TEST(g.getPin(pin).offset.x == 1.5);
    BOOST_TEST(g.getCellPins(cell).size() == 1);
    BOOST_TEST(g.getNetPins(net).size() == 1);
}

BOOST_AUTO_TEST_CASE(cell_and_net_ids_are_separate_spaces) {
    Graph g;
    (void)g.addCell("c0");
    (void)g.addNet("n0");
    BOOST_TEST(g.getNumCells() == 1);
    BOOST_TEST(g.getNumNets() == 1);
    BOOST_TEST(g.getCellId("c0") == 0);
    BOOST_TEST(g.getNetId("n0") == 0);
}

BOOST_AUTO_TEST_CASE(clear_resets_the_id_counters) {
    Graph g;
    (void)g.addCell("c0");
    (void)g.addNet("n0");
    g.clear();
    BOOST_TEST(g.addCell("again") == 0);
    BOOST_TEST(g.addNet("again") == 0);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_CASE(the_checksum_follows_the_placement) {
    const auto build = [](ktDM &db) {
        addCell(db, "c0", 2.0, 1.0);
        addCell(db, "c1", 3.0, 1.0);
        addNet(db, "n0");
        addPin(db, "c0", "n0", 0.5, 0.5, true);
        addPin(db, "c1", "n0", 0.0, 0.0, false);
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

BOOST_AUTO_TEST_CASE(ktDM_clear_resets_everything) {
    ktDM db;
    addCell(db, "c0", 1.0, 1.0);
    addNet(db, "n0");
    addPin(db, "c0", "n0", 0.0, 0.0, true);
    const std::size_t row = db.addRow(0.0, 1.0, 1.0, 1.0);
    addSubrow(db, row, 0.0, 10.0);

    db.clear();

    BOOST_TEST(db.getNumCells() == 0);
    BOOST_TEST(db.getNumNets() == 0);
    BOOST_TEST(db.getNumPins() == 0);
    BOOST_TEST(db.getNumRows() == 0);
    BOOST_TEST(db.getRows().empty());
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
    (void)db.addSubrow(row, 0.0, 100.0);
    const std::size_t cell = db.addCell("m0", 1.0, 10.0);
    (void)cell;
    ConstraintMgr mgr;
    const int id = mgr.addRegion("f0", {Point(20.0, 0.0), Point(50.0, 10.0)});
    (void)mgr.assignByPrefix(id, "m", db.getGraph());
    db.setConstraints(std::move(mgr));

    const std::vector<Row> rows = db.getFencedRows();
    BOOST_TEST_REQUIRE(rows.size() == 1u);
    BOOST_TEST_REQUIRE(rows[0].subrows.size() == 3u);
    BOOST_TEST(rows[0].subrows[0].region == noRegion);
    BOOST_TEST(rows[0].subrows[1].x.start == 20.0);
    BOOST_TEST(rows[0].subrows[1].x.end == 50.0);
    BOOST_TEST(rows[0].subrows[1].region == id);
    BOOST_TEST(rows[0].subrows[2].region == noRegion);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(routing_demand)

BOOST_AUTO_TEST_CASE(a_net_spreads_one_unit_evenly_over_its_bounding_box) {
    const std::vector<std::uint32_t> netPinStart{0, 2};
    const std::vector<std::uint32_t> pinCell{0, 1};
    const std::vector<float> offsets{0.0F, 0.0F};
    const std::vector<float> x{0.5F, 3.5F};
    const std::vector<float> y{0.5F, 1.5F};
    const RoutingDemand map = getRoutingDemand(netPinStart, pinCell, offsets, offsets, x, y,
                                               BBox(Point(0.0, 0.0), Point(4.0, 2.0)), 2);
    BOOST_REQUIRE_EQUAL(map.nx, 2U);
    BOOST_REQUIRE_EQUAL(map.ny, 1U);
    BOOST_TEST(map.at(0, 0) == 0.5F, boost::test_tools::tolerance(1e-6F));
    BOOST_TEST(map.at(1, 0) == 0.5F, boost::test_tools::tolerance(1e-6F));
    BOOST_TEST(map.nets == 1U);
}

BOOST_AUTO_TEST_CASE(a_net_on_one_line_still_adds_its_whole_unit) {
    const std::vector<std::uint32_t> netPinStart{0, 2, 3};
    const std::vector<std::uint32_t> pinCell{0, 1, 0};
    const std::vector<float> offsets{0.0F, 0.0F, 0.0F};
    const std::vector<float> x{1.0F, 1.0F};
    const std::vector<float> y{0.2F, 3.8F};
    const RoutingDemand map = getRoutingDemand(netPinStart, pinCell, offsets, offsets, x, y,
                                               BBox(Point(0.0, 0.0), Point(4.0, 4.0)), 4);
    double total = 0.0;
    for (const float value : map.demand) {
        total += value;
    }
    BOOST_TEST(map.nets == 1U);
    BOOST_TEST(total == 1.0, boost::test_tools::tolerance(1e-4));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(legality)

namespace {

struct TwoRows {
    TwoRows() {
        for (const double y : {0.0, 10.0}) {
            (void)db.addSubrow(db.addRow(y, 10.0, 1.0, 1.0), 0.0, 200.0);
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
    (void)db.addSubrow(db.addRow(0.0, 10.0, 1.0, 1.0), 300.0, 50.0);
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
