#pragma once

#include "geometry/kt_geometry.h"
#include "solver/kt_sparseSystem.h"
#include "util/kt_packedLists.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace ktplace::simpl {

using solver::SparseSystem;

inline constexpr std::uint32_t noVar = std::numeric_limits<std::uint32_t>::max();

struct PinRef {
    std::uint32_t net = 0;
    std::uint32_t pin = 0;
};

struct NetPin {
    std::uint32_t cell = 0;
    Point offset;
};

struct Netlist {
    std::size_t numMovable = 0;
    std::vector<std::uint32_t> movVertex;
    std::vector<std::uint32_t> varOfVertex;
    std::vector<double> fixedX;
    std::vector<double> fixedY;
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

    void buildB2B(const std::vector<double> &x, const std::vector<double> &y, double alpha,
                  const std::vector<double> &anchorX, const std::vector<double> &anchorY) const;
    std::size_t buildStar() const;

private:
    void buildB2BAxis(SparseSystem &sys, const std::vector<double> &pos, double lengthFloor,
                      double alpha, const std::vector<double> &anchor, bool horizontal) const;
    void buildStarAxis(SparseSystem &sys, const std::vector<std::uint32_t> &starOf,
                       std::size_t size, bool horizontal) const;
};

}  // namespace ktplace::simpl
