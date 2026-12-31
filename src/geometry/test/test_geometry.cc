#define BOOST_TEST_MODULE ktplace_geometry
#define BOOST_TEST_DYN_LINK
#include "geometry/kt_geometry.h"

#include <boost/test/unit_test.hpp>
#include <vector>

using namespace ktplace;

BOOST_AUTO_TEST_SUITE(ktplace_geometry)

BOOST_AUTO_TEST_CASE(an_empty_box_takes_the_first_point_exactly) {
    BBox box = BBox::getEmpty();
    BOOST_TEST(box.isEmpty());
    BOOST_TEST(box.getHalfPerimeter() == 0.0);
    box.extend(3.0, -2.0);
    BOOST_TEST(!box.isEmpty());
    BOOST_TEST(box.lowerLeft.x == 3.0);
    BOOST_TEST(box.upperRight.x == 3.0);
    BOOST_TEST(box.lowerLeft.y == -2.0);
    BOOST_TEST(box.upperRight.y == -2.0);
    BOOST_TEST(box.getHalfPerimeter() == 0.0);
}

BOOST_AUTO_TEST_CASE(extending_by_points_and_boxes_grows_to_cover_them) {
    BBox box = BBox::getEmpty();
    box.extend(1.0, 5.0);
    box.extend(4.0, 2.0);
    BOOST_TEST(box.getWidth() == 3.0);
    BOOST_TEST(box.getHeight() == 3.0);
    BOOST_TEST(box.getHalfPerimeter() == 6.0);
    box.extend(BBox(Point(-1.0, 0.0), Point(2.0, 10.0)));
    BOOST_TEST(box.lowerLeft.x == -1.0);
    BOOST_TEST(box.lowerLeft.y == 0.0);
    BOOST_TEST(box.upperRight.x == 4.0);
    BOOST_TEST(box.upperRight.y == 10.0);
}

BOOST_AUTO_TEST_CASE(of_builds_a_box_from_corner_and_size) {
    const BBox box = BBox::of(2.0, 3.0, 4.0, 5.0);
    BOOST_TEST(box.upperRight.x == 6.0);
    BOOST_TEST(box.upperRight.y == 8.0);
    BOOST_TEST(box.getArea() == 20.0);
    BOOST_TEST(box.getCenter().x == 4.0);
    BOOST_TEST(box.getCenter().y == 5.5);
    BOOST_TEST(box.getX().start == 2.0);
    BOOST_TEST(box.getY().end == 8.0);
}

BOOST_AUTO_TEST_CASE(containment_includes_the_edges) {
    const BBox box(Point(0.0, 0.0), Point(10.0, 10.0));
    BOOST_TEST(box.contains(Point(0.0, 10.0)));
    BOOST_TEST(box.contains(Point(5.0, 5.0)));
    BOOST_TEST(!box.contains(Point(10.5, 5.0)));
}

BOOST_AUTO_TEST_CASE(boxes_that_only_touch_do_not_overlap) {
    const BBox a(Point(0.0, 0.0), Point(10.0, 10.0));
    BOOST_TEST(a.isOverlapping(BBox(Point(5.0, 5.0), Point(15.0, 15.0))));
    BOOST_TEST(!a.isOverlapping(BBox(Point(10.0, 0.0), Point(20.0, 10.0))));
    BOOST_TEST(!a.isOverlapping(BBox(Point(0.0, 10.0), Point(10.0, 20.0))));
}

BOOST_AUTO_TEST_CASE(the_intersection_of_disjoint_boxes_is_empty) {
    const BBox a(Point(0.0, 0.0), Point(10.0, 10.0));
    const BBox overlap = a.getIntersection(BBox(Point(5.0, -5.0), Point(15.0, 5.0)));
    BOOST_TEST(overlap.lowerLeft.x == 5.0);
    BOOST_TEST(overlap.lowerLeft.y == 0.0);
    BOOST_TEST(overlap.upperRight.x == 10.0);
    BOOST_TEST(overlap.upperRight.y == 5.0);
    BOOST_TEST(a.getIntersection(BBox(Point(20.0, 20.0), Point(30.0, 30.0))).isEmpty());
}

BOOST_AUTO_TEST_CASE(an_interval_contains_its_ends_and_the_tolerance_widens_it) {
    const Interval span(1.0, 3.0);
    BOOST_TEST(span.getCenter() == 2.0);
    BOOST_TEST(span.contains(1.0));
    BOOST_TEST(span.contains(3.0));
    BOOST_TEST(!span.contains(3.1));
    BOOST_TEST(span.contains(3.1, 0.2));
}

BOOST_AUTO_TEST_CASE(uncovered_and_common_intervals) {
    using ktplace::Interval;
    const std::vector<Interval> covers{Interval(-5.0, 2.0), Interval(4.0, 6.0), Interval(5.0, 5.5),
                                       Interval(9.0, 20.0)};
    const std::vector<Interval> open = ktplace::getUncovered(Interval(0.0, 10.0), covers);
    BOOST_TEST((open == std::vector<Interval>{Interval(2.0, 4.0), Interval(6.0, 9.0)}));
    const std::vector<Interval> other{Interval(0.0, 3.0), Interval(4.0, 7.0)};
    BOOST_TEST((ktplace::getIntersections(open, other) ==
                std::vector<Interval>{Interval(2.0, 3.0), Interval(6.0, 7.0)}));
}

BOOST_AUTO_TEST_SUITE_END()
