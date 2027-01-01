#pragma once

#include "datamodel/kt_graph.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "solver/conjugateGradient/kt_sparseSystem.h"
#include "util/kt_packedLists.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace ktplace::simpl {

using solver::SparseSystem;

inline constexpr std::uint32_t noVariable = std::numeric_limits<std::uint32_t>::max();

struct PinRef {
    std::uint32_t net = 0;
    std::uint32_t pin = 0;
};

struct NetPin {
    std::uint32_t cell = 0;
    Point offset;
};

struct Netlist {
    Netlist(const Graph &graph, std::vector<std::size_t> movableCells);

    std::vector<std::size_t> movable;
    std::vector<std::uint32_t> variableOf;
    PackedLists<NetPin> nets;
    std::vector<double> netWeight;
    std::vector<std::size_t> pinStart;
    std::vector<PinRef> pinsOfCell;
};

struct LinearSystems {
    const Netlist &netlist;
    SparseSystem &sysX;
    SparseSystem &sysY;
    double floorX;
    double floorY;

    void buildB2B(const Solution &placement, double alpha, const Solution &anchors) const;
    std::size_t buildStar(const Solution &placement) const;

private:
    void buildB2BAxis(SparseSystem &sys, const std::vector<double> &pos, double lengthFloor,
                      double alpha, const std::vector<double> &anchor, bool horizontal) const;
    void buildStarAxis(SparseSystem &sys, const std::vector<double> &pos,
                       const std::vector<std::uint32_t> &starOf, std::size_t size,
                       bool horizontal) const;
};

}  // namespace ktplace::simpl
