// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_solver
#define BOOST_TEST_DYN_LINK

#include "geometry/kt_geometry.h"
#include "solver/kt_assignment.h"
#include "solver/kt_conjugateGradient.h"
#include "solver/kt_networkSimplex.h"
#include "solver/kt_poissonSolver.h"
#include "solver/kt_sparseSystem.h"

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

using namespace ktplace;
using namespace ktplace::solver;

namespace {

SparseSystem makeChain(std::size_t n, double left, double right) {
    SparseSystem sys;
    sys.rowPtr.push_back(0);
    sys.diag.assign(n, 2.0);
    sys.rhs.assign(n, 0.0);
    sys.rhs.front() += left;
    sys.rhs.back() += right;
    for (std::size_t i = 0; i < n; ++i) {
        if (i > 0) {
            sys.col.push_back(static_cast<std::uint32_t>(i - 1));
            sys.val.push_back(-1.0);
        }
        if (i + 1 < n) {
            sys.col.push_back(static_cast<std::uint32_t>(i + 1));
            sys.val.push_back(-1.0);
        }
        sys.rowPtr.push_back(sys.col.size());
    }
    return sys;
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_solver)

BOOST_AUTO_TEST_CASE(conjugate_gradient_spaces_a_chain_evenly) {
    const std::size_t n = 9;
    const SparseSystem sysX = makeChain(n, 0.0, 10.0);
    const SparseSystem sysY = makeChain(n, 5.0, 5.0);
    std::vector<double> x(n, 0.0);
    std::vector<double> y(n, 0.0);
    std::size_t observed = 0;
    const Residuals residuals =
        solveBothAxes(sysX, x, sysY, y, 1e-12, 100, [&](std::size_t, const Residuals &, bool) {
            ++observed;
        });
    for (std::size_t i = 0; i < n; ++i) {
        BOOST_TEST(x[i] == static_cast<double>(i + 1), boost::test_tools::tolerance(1e-9));
        BOOST_TEST(y[i] == 5.0, boost::test_tools::tolerance(1e-9));
    }
    BOOST_TEST(std::max(residuals.x, residuals.y) <= 1e-12);
    BOOST_TEST(observed <= n + 1);
}

BOOST_AUTO_TEST_CASE(conjugate_gradient_stops_at_the_limit_or_on_an_empty_right_side) {
    const SparseSystem chain = makeChain(50, 0.0, 10.0);
    const SparseSystem still = makeChain(50, 0.0, 0.0);
    std::vector<double> x(50, 0.0);
    std::vector<double> y(50, 0.0);
    std::size_t observed = 0;
    const Residuals residuals =
        solveBothAxes(chain, x, still, y, 1e-12, 3, [&](std::size_t, const Residuals &, bool) {
            ++observed;
        });
    BOOST_TEST(observed == 3U);
    BOOST_TEST(residuals.x > 1e-12);
    BOOST_TEST(std::ranges::count(y, 0.0) == 50);
}

BOOST_AUTO_TEST_CASE(assignment_picks_the_cheapest_matching) {
    const std::vector<double> cost{4.0, 1.0, 3.0, 2.0, 0.0, 5.0, 3.0, 2.0, 2.0};
    BOOST_TEST(solveAssignment(cost, 3) == (std::vector<std::size_t>{1, 0, 2}));
}

BOOST_AUTO_TEST_CASE(the_poisson_grid_is_rounded_up_to_a_power_of_two) {
    BOOST_TEST(PoissonSolver(BBox(Point(0.0, 0.0), Point(10.0, 10.0)), 20).getBins() == 32U);
}

BOOST_AUTO_TEST_CASE(one_cosine_mode_has_the_analytic_gradient) {
    const std::size_t n = 32;
    const double length = 80.0;
    PoissonSolver potential(BBox(Point(0.0, 0.0), Point(length, length)), n);
    std::vector<float> charge(n * n);
    for (std::size_t j = 0; j < n; ++j) {
        for (std::size_t i = 0; i < n; ++i) {
            const double x = (static_cast<double>(i) + 0.5) * length / static_cast<double>(n);
            charge[j * n + i] = static_cast<float>(std::cos(std::numbers::pi * x / length));
        }
    }
    potential.solve(charge);
    for (std::size_t i = 0; i < n; i += 5) {
        const double x = (static_cast<double>(i) + 0.5) * length / static_cast<double>(n);
        const Point gradient = potential.getGradient(Point(x, length / 3.0));
        const double expected =
            -(length / std::numbers::pi) * std::sin(std::numbers::pi * x / length);
        BOOST_TEST(gradient.x == expected, boost::test_tools::tolerance(1e-4));
        BOOST_TEST(std::abs(gradient.y) < 1e-4);
    }
}

BOOST_AUTO_TEST_CASE(the_gradient_of_a_lump_points_toward_it) {
    const std::size_t n = 32;
    PoissonSolver potential(BBox(Point(0.0, 0.0), Point(32.0, 32.0)), n);
    std::vector<float> charge(n * n, -1.0F / static_cast<float>(n * n - 4));
    for (const std::size_t b : {15 * n + 15, 15 * n + 16, 16 * n + 15, 16 * n + 16}) {
        charge[b] = 0.25F;
    }
    potential.solve(charge);
    const Point right = potential.getGradient(Point(24.0, 16.0));
    const Point left = potential.getGradient(Point(8.0, 16.0));
    const Point above = potential.getGradient(Point(16.0, 24.0));
    BOOST_TEST(right.x < 0.0);
    BOOST_TEST(left.x > 0.0);
    BOOST_TEST(above.y < 0.0);
    BOOST_TEST(right.x == -left.x, boost::test_tools::tolerance(1e-4));
}

BOOST_AUTO_TEST_CASE(network_simplex_finds_the_cheapest_circulation) {
    NetworkSimplex flow(3);
    flow.addArc(0, 1, 3.0, -2.0);
    flow.addArc(1, 2, unlimited, 0.5);
    flow.addArc(2, 0, 2.0, 0.5);
    flow.addArc(1, 0, unlimited, 1.5);
    BOOST_TEST(flow.solve(1000));
    BOOST_TEST(flow.getCost() == -2.5, boost::test_tools::tolerance(1e-9));
}

BOOST_AUTO_TEST_CASE(network_simplex_potentials_solve_a_fixed_order_row) {
    NetworkSimplex flow(3);
    const double wanted[2] = {5.0, 5.0};
    for (int c = 0; c < 2; ++c) {
        flow.addArc(static_cast<std::size_t>(c + 1), 0, 1.0, wanted[c]);
        flow.addArc(0, static_cast<std::size_t>(c + 1), 1.0, -wanted[c]);
    }
    flow.addArc(0, 1, unlimited, -0.0);
    flow.addArc(1, 2, unlimited, -4.0);
    flow.addArc(2, 0, unlimited, 16.0);
    BOOST_TEST(flow.solve(1000));
    const std::vector<double> &p = flow.getPotentials();
    const double x1 = p[0] - p[1];
    const double x2 = p[0] - p[2];
    BOOST_TEST(x2 - x1 >= 4.0 - 1e-9);
    BOOST_TEST(std::abs(x1 - 5.0) + std::abs(x2 - 5.0) == 4.0, boost::test_tools::tolerance(1e-9));
}

BOOST_AUTO_TEST_SUITE_END()
