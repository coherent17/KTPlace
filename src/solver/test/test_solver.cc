// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_solver
#define BOOST_TEST_DYN_LINK

#include "geometry/kt_geometry.h"
#include "solver/assignment/kt_assignment.h"
#include "solver/bipartition/kt_bipartition.h"
#include "solver/community/kt_community.h"
#include "solver/conjugateGradient/kt_conjugateGradient.h"
#include "solver/conjugateGradient/kt_sparseSystem.h"
#include "solver/nesterov/kt_nesterov.h"
#include "solver/networkSimplex/kt_leastMovement.h"
#include "solver/networkSimplex/kt_networkSimplex.h"
#include "solver/poisson/kt_poissonSolver.h"

#include <algorithm>
#include <array>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <oneapi/tbb/global_control.h>
#include <span>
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

std::vector<float> getBowlBottom(float upperLimit) {
    Nesterov descent({.lowest = {-10.0F, -10.0F},
                      .highest = {upperLimit, upperLimit},
                      .evaluate = [](std::span<const float>) {},
                      .writeSlopes =
                          [](std::span<const float> point, std::size_t, std::span<float> slopes) {
                              slopes[0] = point[0] - 3.0F;
                              slopes[1] = 20.0F * (point[1] + 4.0F);
                          }},
                     {0.0F, 0.0F}, 1e-3);
    for (int step = 0; step < 300; ++step) {
        descent.step();
    }
    return {descent.getPoint().begin(), descent.getPoint().end()};
}

double getCutCost(const Hypergraph &graph, const std::vector<Side> &sides) {
    double cost = 0.0;
    for (std::size_t edge = 0; edge < graph.getNumEdges(); ++edge) {
        const auto reaches = [&](Side side) {
            return graph.getSideOfEdge(edge) == side ||
                   std::ranges::any_of(graph.getNodes(edge), [&](std::uint32_t node) {
                       return sides[node] == side;
                   });
        };
        cost += reaches(Side::First) && reaches(Side::Second) ? graph.getCost(edge) : 0.0;
    }
    return cost;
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

BOOST_AUTO_TEST_CASE(nesterov_finds_the_bottom_of_a_bowl_or_the_limit_before_it) {
    const auto tolerance = boost::test_tools::tolerance(1e-3F);
    BOOST_TEST(getBowlBottom(10.0F) == (std::vector{3.0F, -4.0F}),
               tolerance << boost::test_tools::per_element());
    BOOST_TEST(getBowlBottom(2.0F) == (std::vector{2.0F, -4.0F}),
               tolerance << boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(assignment_picks_the_cheapest_matching) {
    const std::vector<double> cost{4.0, 1.0, 3.0, 2.0, 0.0, 5.0, 3.0, 2.0, 2.0};
    BOOST_TEST(solveAssignment(cost, 3) == (std::vector<std::size_t>{1, 0, 2}));
}

BOOST_AUTO_TEST_CASE(the_cheapest_bipartition_cuts_few_edges_of_a_mesh_and_is_balanced) {
    constexpr std::uint32_t side = 32;
    Hypergraph mesh;
    for (std::uint32_t node = 0; node < side * side; ++node) {
        mesh.addNode(1.0);
    }
    for (std::uint32_t node = 0; node < side * side; ++node) {
        if (node % side + 1 < side) {
            mesh.addEdge(std::array{node, node + 1}, 1.0);
        }
        if (node + side < side * side) {
            mesh.addEdge(std::array{node, node + side}, 1.0);
        }
    }
    const Interval halfOfTheNodes(500.0, 524.0);
    const std::vector<Side> sides = getCheapestBipartition(mesh, halfOfTheNodes);
    BOOST_TEST(getCutCost(mesh, sides) <= 1.1 * side);
    BOOST_TEST(
        halfOfTheNodes.contains(static_cast<double>(std::ranges::count(sides, Side::First))));
}

BOOST_AUTO_TEST_CASE(edges_between_the_same_nodes_are_one_edge) {
    Hypergraph graph;
    for (int node = 0; node < 3; ++node) {
        graph.addNode(1.0);
    }
    graph.addEdge(std::array{0U, 2U, 1U}, 1.0);
    graph.addEdge(std::array{0U, 1U}, 1.0);
    graph.addEdge(std::array{2U, 1U, 0U}, 2.0);
    graph.addEdge(std::array{1U, 0U}, 4.0, Side::First);
    BOOST_TEST(graph.getNumEdges() == 3U);
    BOOST_TEST(graph.getCost(0) == 3.0);
}

BOOST_AUTO_TEST_CASE(a_bipartition_respects_fixed_nodes_and_edges_that_pull_to_a_side) {
    Hypergraph chain;
    chain.addNode(1.0, Side::Second);
    chain.addNode(1.0);
    chain.addNode(1.0);
    chain.addNode(1.0);
    chain.addEdge(std::array{0U, 1U}, 3.0);
    chain.addEdge(std::array{1U, 2U}, 1.0);
    chain.addEdge(std::array{2U, 3U}, 3.0);
    chain.addEdge(std::array{3U}, 2.0, Side::First);
    const Interval halfOfTheNodes(2.0, 2.0);
    const std::vector cheapest{Side::Second, Side::Second, Side::First, Side::First};
    BOOST_TEST((getCheapestBipartition(chain, halfOfTheNodes) == cheapest));
    BOOST_TEST(getCutCost(chain, cheapest) == 1.0);
    const std::vector wrongWayRound{Side::First, Side::First, Side::Second, Side::Second};
    BOOST_TEST((getCheapestBipartition(chain, halfOfTheNodes, wrongWayRound) == cheapest));
}

BOOST_AUTO_TEST_CASE(communities_are_the_tightly_connected_groups_within_the_size_limit) {
    using Ids = std::vector<std::uint32_t>;
    WeightedGraph graph{.nodeSizes = std::vector<double>(6, 1.0), .neighbours = {}};
    for (const Ids &ids :
         {Ids{1, 2}, Ids{0, 2}, Ids{0, 1, 3}, Ids{2, 4, 5}, Ids{3, 5}, Ids{3, 4}}) {
        std::vector<Neighbour> neighbours;
        for (const std::uint32_t id : ids) {
            neighbours.push_back({.node = id, .weight = 1.0});
        }
        graph.neighbours.add(neighbours);
    }
    for (const CommunityMethod method : {CommunityMethod::Louvain, CommunityMethod::Leiden}) {
        BOOST_TEST(getCommunities(graph, method, {}) == (Ids{0, 0, 0, 1, 1, 1}));
        const Ids pairs = getCommunities(graph, method, {.largestSize = 2.0});
        for (std::uint32_t id = 0; id < 6; ++id) {
            BOOST_TEST(std::ranges::count(pairs, id) <= 2);
        }
    }
}

BOOST_AUTO_TEST_CASE(communities_do_not_depend_on_the_number_of_threads) {
    constexpr std::size_t side = 128;
    const auto getNode = [](std::size_t x, std::size_t y) {
        return static_cast<std::uint32_t>((y % side) * side + x % side);
    };
    const WeightedGraph torus{
        .nodeSizes = std::vector<double>(side * side, 1.0),
        .neighbours = {side * side, [&](std::size_t node, std::vector<Neighbour> &neighbours) {
                           const std::size_t x = node % side;
                           const std::size_t y = node / side;
                           for (const std::uint32_t next :
                                {getNode(x + 1, y), getNode(x + side - 1, y), getNode(x, y + 1),
                                 getNode(x, y + side - 1)}) {
                               const auto weight = static_cast<double>(1 + node * next % 7);
                               neighbours.push_back({.node = next, .weight = weight});
                           }
                       }}};
    const auto getGroups = [&torus] {
        return getCommunities(torus, CommunityMethod::Leiden, {.largestSize = 12.0});
    };
    const std::vector<std::uint32_t> groups = getGroups();
    const tbb::global_control oneThread(tbb::global_control::max_allowed_parallelism, 1);
    BOOST_TEST((getGroups() == groups));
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

BOOST_AUTO_TEST_CASE(least_movement_moves_the_light_value_until_it_meets_its_limit) {
    const auto getValues = [](double lowerLimit) {
        LeastMovement movement(2);
        movement.addWanted(0, 5.0, 1.0);
        movement.addWanted(1, 5.0, 3.0);
        movement.addDistance(0, 1, 4.0);
        movement.addLowerLimit(0, lowerLimit);
        movement.addUpperLimit(1, 16.0);
        return movement.solve().value();
    };
    BOOST_TEST(getValues(0.0) == (std::vector{1.0, 5.0}), boost::test_tools::per_element());
    BOOST_TEST(getValues(2.0) == (std::vector{2.0, 6.0}), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(least_movement_keeps_groups_without_a_common_distance_apart) {
    LeastMovement movement(5);
    for (const std::size_t i : {0, 1, 2, 3, 4}) {
        movement.addWanted(i, 10.0, i < 2 ? 1.0 : 3.0);
    }
    movement.addDistance(0, 3, 2.0);
    movement.addDistance(2, 1, 5.0);
    BOOST_TEST(movement.solve().value() == (std::vector{8.0, 15.0, 10.0, 10.0, 10.0}),
               boost::test_tools::per_element());
}

BOOST_AUTO_TEST_SUITE_END()
