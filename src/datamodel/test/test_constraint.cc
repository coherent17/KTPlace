// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_constraint
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"

#include <boost/test/unit_test.hpp>
#include <string>
#include <vector>

using namespace ktplace;

namespace {

std::vector<Point> getRect(double loX, double loY, double hiX, double hiY) {
    return {Point(loX, loY), Point(hiX, hiY)};
}

constraintMgr getSingleFence() {
    constraintMgr mgr;
    mgr.addRegion("er0", getRect(0.0, 0.0, 100.0, 100.0));
    return mgr;
}

}  // namespace

BOOST_AUTO_TEST_CASE(a_fence_becomes_region_zero) {
    constraintMgr mgr;
    BOOST_TEST(mgr.getNumRegions() == 0u);
    BOOST_TEST(mgr.getRegion(0) == nullptr);

    const int id = mgr.addRegion("er0", getRect(0.0, 0.0, 100.0, 200.0));
    BOOST_TEST(id == 0);
    BOOST_TEST(mgr.getNumRegions() == 1u);

    const Region *r = mgr.getRegion(0);
    BOOST_REQUIRE(r != nullptr);
    BOOST_TEST(r->name == "er0");
    BOOST_TEST(r->rects.size() == 1u);
    BOOST_TEST(r->area == 20000.0);
    BOOST_TEST(r->bounds.lowerLeft.x == 0.0);
    BOOST_TEST(r->bounds.lowerLeft.y == 0.0);
    BOOST_TEST(r->bounds.upperRight.x == 100.0);
    BOOST_TEST(r->bounds.upperRight.y == 200.0);
}

BOOST_AUTO_TEST_CASE(corners_are_normalised_whichever_way_round_they_arrive) {
    constraintMgr mgr;
    mgr.addRegion("er0", {Point(100.0, 200.0), Point(0.0, 0.0)});

    const Region *r = mgr.getRegion(0);
    BOOST_REQUIRE(r != nullptr);
    BOOST_TEST(r->area == 20000.0);
    BOOST_TEST(r->rects.front().lowerLeft.x == 0.0);
    BOOST_TEST(r->rects.front().lowerLeft.y == 0.0);
    BOOST_TEST(r->rects.front().upperRight.x == 100.0);
    BOOST_TEST(r->rects.front().upperRight.y == 200.0);
}

BOOST_AUTO_TEST_CASE(an_odd_trailing_corner_is_dropped_not_misread) {
    constraintMgr mgr;
    mgr.addRegion("er0", {Point(0.0, 0.0), Point(10.0, 10.0), Point(20.0, 20.0)});

    const Region *r = mgr.getRegion(0);
    BOOST_REQUIRE(r != nullptr);
    BOOST_TEST(r->rects.size() == 1u);
    BOOST_TEST(r->area == 100.0);
}

BOOST_AUTO_TEST_CASE(a_region_with_no_usable_rectangle_is_rejected) {
    constraintMgr mgr;
    BOOST_TEST(mgr.addRegion("empty", {}) == constraintMgr::noRegion);
    BOOST_TEST(mgr.addRegion("degenerate", getRect(5.0, 5.0, 5.0, 5.0)) == constraintMgr::noRegion);
    BOOST_TEST(mgr.addRegion("flat", {Point(0.0, 0.0), Point(10.0, 0.0)}) ==
               constraintMgr::noRegion);
    BOOST_TEST(mgr.getNumRegions() == 0u);
}

BOOST_AUTO_TEST_CASE(containment_includes_the_boundary) {
    const constraintMgr mgr = getSingleFence();
    BOOST_TEST(mgr.contains(0, Point(50.0, 50.0)));
    BOOST_TEST(mgr.contains(0, Point(0.0, 0.0)));
    BOOST_TEST(mgr.contains(0, Point(100.0, 100.0)));
    BOOST_TEST(mgr.contains(0, Point(0.0, 100.0)));
    BOOST_TEST(!mgr.contains(0, Point(-0.001, 50.0)));
    BOOST_TEST(!mgr.contains(0, Point(50.0, 100.001)));
}

BOOST_AUTO_TEST_CASE(an_unconstrained_cell_is_always_legal) {
    const constraintMgr mgr = getSingleFence();
    BOOST_TEST(mgr.contains(constraintMgr::noRegion, Point(1e9, 1e9)));
    BOOST_TEST(!mgr.contains(7, Point(1e9, 1e9)));
}

BOOST_AUTO_TEST_CASE(a_region_is_the_union_of_its_rectangles_not_an_outline) {
    constraintMgr mgr;
    mgr.addRegion("er0", {Point(0.0, 0.0), Point(10.0, 10.0), Point(20.0, 0.0), Point(30.0, 10.0)});

    BOOST_TEST(mgr.contains(0, Point(5.0, 5.0)));
    BOOST_TEST(mgr.contains(0, Point(25.0, 5.0)));
    BOOST_TEST(!mgr.contains(0, Point(15.0, 5.0)));

    const Region *r = mgr.getRegion(0);
    BOOST_REQUIRE(r != nullptr);
    BOOST_TEST(r->rects.size() == 2u);
    BOOST_TEST(r->area == 200.0);
    BOOST_TEST(r->bounds.lowerLeft.x == 0.0);
    BOOST_TEST(r->bounds.upperRight.x == 30.0);
}

BOOST_AUTO_TEST_CASE(clamping_leaves_a_legal_position_alone) {
    const constraintMgr mgr = getSingleFence();
    Point p(42.0, 42.0);
    mgr.clampToRegion(0, p);
    BOOST_TEST(p.x == 42.0);
    BOOST_TEST(p.y == 42.0);
}

BOOST_AUTO_TEST_CASE(clamping_pulls_a_position_inside) {
    const constraintMgr mgr = getSingleFence();
    Point p(500.0, 20.0);
    mgr.clampToRegion(0, p);
    BOOST_TEST(p.x == 100.0);
    BOOST_TEST(p.y == 20.0);

    Point q(-5.0, -5.0);
    mgr.clampToRegion(0, q);
    BOOST_TEST(q.x == 0.0);
    BOOST_TEST(q.y == 0.0);
}

BOOST_AUTO_TEST_CASE(clamping_chooses_the_nearest_rectangle_of_a_split_region) {
    constraintMgr mgr;
    mgr.addRegion("er0",
                  {Point(0.0, 0.0), Point(10.0, 10.0), Point(100.0, 0.0), Point(110.0, 10.0)});

    Point p(99.0, 5.0);
    mgr.clampToRegion(0, p);
    BOOST_TEST(p.x == 100.0);
    BOOST_TEST(p.y == 5.0);
    BOOST_TEST(mgr.contains(0, p));
}

BOOST_AUTO_TEST_CASE(push_out_escapes_a_fence_and_reports_the_move) {
    const constraintMgr mgr = getSingleFence();
    Point p(50.0, 50.0);
    const bool moved = mgr.pushOutOfRegions(p, BBox(Point(0.0, 0.0), Point(100.0, 100.0)));
    BOOST_TEST(moved);
    BOOST_TEST(!mgr.contains(0, p));
}

BOOST_AUTO_TEST_CASE(push_out_leaves_a_clear_position_untouched) {
    const constraintMgr mgr = getSingleFence();
    Point p(500.0, 500.0);
    BOOST_TEST(!mgr.pushOutOfRegions(p, BBox(Point(0.0, 0.0), Point(1000.0, 1000.0))));
    BOOST_TEST(p.x == 500.0);
    BOOST_TEST(p.y == 500.0);
}

BOOST_AUTO_TEST_CASE(push_out_escapes_abutting_fences_without_ping_ponging) {
    constraintMgr mgr;
    mgr.addRegion("er0", getRect(0.0, 0.0, 10.0, 10.0));
    mgr.addRegion("er1", getRect(10.0, 0.0, 20.0, 10.0));

    Point p(5.0, 5.0);
    const bool moved = mgr.pushOutOfRegions(p, BBox(Point(0.0, 0.0), Point(100.0, 100.0)));
    BOOST_TEST(moved);
    BOOST_TEST(!mgr.contains(0, p));
    BOOST_TEST(!mgr.contains(1, p));
    BOOST_TEST(p.x >= 0.0);
    BOOST_TEST(p.x <= 100.0);
    BOOST_TEST(p.y >= 0.0);
    BOOST_TEST(p.y <= 100.0);
}

BOOST_AUTO_TEST_CASE(push_out_prefers_an_escape_that_stays_on_the_die) {
    constraintMgr mgr;
    mgr.addRegion("er0", getRect(0.0, 0.0, 20.0, 100.0));

    Point p(10.0, 50.0);
    mgr.pushOutOfRegions(p, BBox(Point(0.0, 0.0), Point(100.0, 100.0)));
    BOOST_TEST(p.x > 20.0);
    BOOST_TEST(p.x <= 100.0);
    BOOST_TEST(p.y == 50.0);
}

BOOST_AUTO_TEST_CASE(assign_by_prefix_stamps_matching_cells_only) {
    Graph graph;
    (void)graph.addCell("eh0/a");
    (void)graph.addCell("eh0/b");
    (void)graph.addCell("eh1/a");
    (void)graph.addCell("other");
    (void)graph.addNet("eh0/net");

    constraintMgr mgr = getSingleFence();
    const std::size_t assigned = mgr.assignByPrefix(0, "eh0/", graph);
    BOOST_TEST(assigned == 2u);

    BOOST_TEST(graph.getCellId("eh0/a") != static_cast<std::size_t>(-1));
    BOOST_TEST(graph.getCell(graph.getCellId("eh0/a")).regionId == 0);
    BOOST_TEST(graph.getCell(graph.getCellId("eh0/b")).regionId == 0);
    BOOST_TEST(graph.getCell(graph.getCellId("eh1/a")).regionId == constraintMgr::noRegion);
    BOOST_TEST(graph.getCell(graph.getCellId("other")).regionId == constraintMgr::noRegion);
    BOOST_CHECK_THROW((void)graph.getCellId("eh0/net"), std::runtime_error);
    BOOST_TEST(graph.getNetId("eh0/net") != static_cast<std::size_t>(-1));

    const Region *r = mgr.getRegion(0);
    BOOST_REQUIRE(r != nullptr);
    BOOST_TEST(r->cellCount == 2u);
}

BOOST_AUTO_TEST_CASE(the_first_matching_group_wins) {
    Graph graph;
    (void)graph.addCell("eh0/a");
    (void)graph.addCell("eh0/b");

    constraintMgr mgr;
    mgr.addRegion("er0", getRect(0.0, 0.0, 10.0, 10.0));
    mgr.addRegion("er1", getRect(20.0, 0.0, 30.0, 10.0));

    BOOST_TEST(mgr.assignByPrefix(0, "eh0/", graph) == 2u);
    BOOST_TEST(mgr.assignByPrefix(1, "eh0/", graph) == 0u);
    BOOST_TEST(graph.getCell(graph.getCellId("eh0/a")).regionId == 0);
    BOOST_TEST(mgr.getRegion(1)->cellCount == 0u);
}

BOOST_AUTO_TEST_CASE(assign_rejects_an_unusable_region_or_prefix) {
    Graph graph;
    (void)graph.addCell("eh0/a");

    constraintMgr mgr = getSingleFence();
    BOOST_TEST(mgr.assignByPrefix(constraintMgr::noRegion, "eh0/", graph) == 0u);
    BOOST_TEST(mgr.assignByPrefix(9, "eh0/", graph) == 0u);
    BOOST_TEST(mgr.assignByPrefix(0, "", graph) == 0u);
    BOOST_TEST(graph.getCell(graph.getCellId("eh0/a")).regionId == constraintMgr::noRegion);
}

BOOST_AUTO_TEST_CASE(a_footprint_must_lie_wholly_inside_its_fence) {
    const constraintMgr mgr = getSingleFence();
    BOOST_TEST(mgr.containsBox(0, BBox(Point(10.0, 10.0), Point(20.0, 20.0))));
    BOOST_TEST(mgr.containsBox(0, BBox(Point(90.0, 90.0), Point(100.0, 100.0))));
    BOOST_TEST(!mgr.containsBox(0, BBox(Point(95.0, 10.0), Point(105.0, 20.0))));
}

BOOST_AUTO_TEST_CASE(a_footprint_may_span_abutting_rectangles_of_one_fence) {
    constraintMgr mgr;
    std::vector<Point> corners = getRect(0.0, 0.0, 50.0, 100.0);
    const std::vector<Point> right = getRect(50.0, 0.0, 100.0, 100.0);
    corners.insert(corners.end(), right.begin(), right.end());
    mgr.addRegion("er0", corners);
    BOOST_TEST(mgr.containsBox(0, BBox(Point(40.0, 10.0), Point(60.0, 20.0))));
}

BOOST_AUTO_TEST_CASE(a_box_overlaps_a_fence_only_through_its_interior) {
    const constraintMgr mgr = getSingleFence();
    BOOST_TEST(mgr.overlapsAnyRegion(BBox(Point(95.0, 10.0), Point(105.0, 20.0))));
    BOOST_TEST(!mgr.overlapsAnyRegion(BBox(Point(100.0, 10.0), Point(110.0, 20.0))));
}
