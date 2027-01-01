#pragma once

#include <algorithm>
#include <compare>
#include <limits>
#include <span>
#include <vector>

namespace ktplace {

struct Point {
    double x = 0.0;
    double y = 0.0;

    constexpr Point() noexcept = default;
    constexpr explicit Point(double xValue, double yValue) noexcept : x(xValue), y(yValue) {}

    friend bool operator==(const Point &, const Point &) = default;
};

struct Interval {
    double start = 0.0;
    double end = 0.0;

    constexpr Interval() noexcept = default;
    constexpr explicit Interval(double startValue, double endValue) noexcept
        : start(startValue), end(endValue) {}

    [[nodiscard]] constexpr double getLength() const noexcept {
        return end - start;
    }
    [[nodiscard]] constexpr double getCenter() const noexcept {
        return 0.5 * (start + end);
    }
    [[nodiscard]] constexpr bool contains(double v, double tolerance = 0.0) const noexcept {
        return v >= start - tolerance && v <= end + tolerance;
    }
    [[nodiscard]] constexpr double getClamped(double v) const noexcept {
        return std::clamp(v, start, end);
    }

    friend constexpr auto operator<=>(const Interval &, const Interval &) = default;
};

[[nodiscard]] std::vector<Interval> getUncovered(const Interval &span,
                                                 std::span<const Interval> sortedCovers);
[[nodiscard]] std::vector<Interval> getIntersections(std::span<const Interval> sortedA,
                                                     std::span<const Interval> sortedB);

struct BBox {
    Point lowerLeft;
    Point upperRight;

    constexpr BBox() noexcept = default;
    constexpr explicit BBox(const Point &lowerLeftCorner, const Point &upperRightCorner) noexcept
        : lowerLeft(lowerLeftCorner), upperRight(upperRightCorner) {}

    [[nodiscard]] static constexpr BBox getEmpty() noexcept {
        constexpr double inf = std::numeric_limits<double>::infinity();
        return BBox(Point(inf, inf), Point(-inf, -inf));
    }
    [[nodiscard]] static constexpr BBox of(double x, double y, double width,
                                           double height) noexcept {
        return BBox(Point(x, y), Point(x + width, y + height));
    }

    [[nodiscard]] constexpr double getWidth() const noexcept {
        return upperRight.x - lowerLeft.x;
    }
    [[nodiscard]] constexpr double getHeight() const noexcept {
        return upperRight.y - lowerLeft.y;
    }
    [[nodiscard]] constexpr double getArea() const noexcept {
        return getWidth() * getHeight();
    }
    [[nodiscard]] constexpr double getHalfPerimeter() const noexcept {
        return isEmpty() ? 0.0 : getWidth() + getHeight();
    }
    [[nodiscard]] constexpr Point getCenter() const noexcept {
        return Point(0.5 * (lowerLeft.x + upperRight.x), 0.5 * (lowerLeft.y + upperRight.y));
    }
    [[nodiscard]] constexpr Interval getX() const noexcept {
        return Interval(lowerLeft.x, upperRight.x);
    }
    [[nodiscard]] constexpr Interval getY() const noexcept {
        return Interval(lowerLeft.y, upperRight.y);
    }
    [[nodiscard]] constexpr bool isEmpty() const noexcept {
        return lowerLeft.x > upperRight.x || lowerLeft.y > upperRight.y;
    }

    [[nodiscard]] constexpr bool contains(const Point &p) const noexcept {
        return p.x >= lowerLeft.x && p.x <= upperRight.x && p.y >= lowerLeft.y &&
               p.y <= upperRight.y;
    }
    [[nodiscard]] constexpr bool isOverlapping(const BBox &o) const noexcept {
        return lowerLeft.x < o.upperRight.x && o.lowerLeft.x < upperRight.x &&
               lowerLeft.y < o.upperRight.y && o.lowerLeft.y < upperRight.y;
    }
    [[nodiscard]] constexpr BBox getIntersection(const BBox &o) const noexcept {
        return BBox(
            Point(std::max(lowerLeft.x, o.lowerLeft.x), std::max(lowerLeft.y, o.lowerLeft.y)),
            Point(std::min(upperRight.x, o.upperRight.x), std::min(upperRight.y, o.upperRight.y)));
    }

    [[nodiscard]] constexpr BBox getShifted(const Point &by) const noexcept {
        return BBox(Point(lowerLeft.x + by.x, lowerLeft.y + by.y),
                    Point(upperRight.x + by.x, upperRight.y + by.y));
    }

    constexpr void extend(double x, double y) noexcept {
        lowerLeft.x = std::min(lowerLeft.x, x);
        lowerLeft.y = std::min(lowerLeft.y, y);
        upperRight.x = std::max(upperRight.x, x);
        upperRight.y = std::max(upperRight.y, y);
    }
    constexpr void extend(const Point &p) noexcept {
        extend(p.x, p.y);
    }
    constexpr void extend(const BBox &o) noexcept {
        lowerLeft.x = std::min(lowerLeft.x, o.lowerLeft.x);
        lowerLeft.y = std::min(lowerLeft.y, o.lowerLeft.y);
        upperRight.x = std::max(upperRight.x, o.upperRight.x);
        upperRight.y = std::max(upperRight.y, o.upperRight.y);
    }

    friend bool operator==(const BBox &, const BBox &) = default;
};

}  // namespace ktplace
