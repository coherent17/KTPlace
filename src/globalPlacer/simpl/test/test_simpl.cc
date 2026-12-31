// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_simpl
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_configMgr.h"
#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "globalPlacer/simpl/simpl_dm.h"
#include "globalPlacer/simpl/simpl_placer.h"

#include <boost/test/unit_test.hpp>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace ktplace;
using namespace ktplace::simpl;

namespace {

constexpr double rowHeight = 10.0;
constexpr int rowCount = 40;
constexpr double rowWidth = 400.0;

constexpr double fx0 = 40.0, fy0 = 40.0, fx1 = 120.0, fy1 = 120.0;

struct Built {
    std::vector<std::size_t> members, others;
};

Built buildDesign(ktDM &db, bool withFence, bool pullOthersIn = false) {
    for (int r = 0; r < rowCount; ++r) {
        const std::size_t row = db.addRow(r * rowHeight, rowHeight, 1.0, 1.0);
        (void)db.addSubrow(row, 0.0, rowWidth);
    }
    for (int p = 0; p < 4; ++p) {
        const std::size_t id = db.addCell("pad" + std::to_string(p), 1.0, 1.0, true);
        db.setCellPosition(id, Point(rowWidth + 5.0, 150.0 + 30.0 * p));
        db.setCellFixed(id, true);
    }
    Built b;
    for (int i = 0; i < 60; ++i) {
        b.members.push_back(db.addCell("m" + std::to_string(i), 2.0, rowHeight));
    }
    for (int i = 0; i < 400; ++i) {
        b.others.push_back(db.addCell("o" + std::to_string(i), 2.0, rowHeight));
    }
    int net = 0;
    const auto addNet = [&](const std::string &a, const std::string &c) {
        const std::string name = "n" + std::to_string(net++);
        (void)db.addNet(name);
        (void)db.addPin(a, name, Point(0.0, 0.0), true);
        (void)db.addPin(c, name, Point(0.0, 0.0), false);
    };
    for (int i = 0; i + 1 < 60; ++i) {
        addNet("m" + std::to_string(i), "m" + std::to_string(i + 1));
    }
    for (int i = 0; i < 60; i += 4) {
        addNet("m" + std::to_string(i), "pad" + std::to_string(i % 4));
    }
    for (int i = 0; i + 1 < 400; ++i) {
        addNet("o" + std::to_string(i), "o" + std::to_string(i + 1));
    }
    for (int i = 0; i < 400; i += 25) {
        addNet("o" + std::to_string(i), "pad" + std::to_string(i % 4));
    }
    if (pullOthersIn) {
        const std::size_t id = db.addCell("padIn", 1.0, 1.0, true);
        db.setCellPosition(id, Point(0.5 * (fx0 + fx1), 0.5 * (fy0 + fy1)));
        db.setCellFixed(id, true);
        for (int i = 5; i < 400; i += 10) {
            addNet("o" + std::to_string(i), "padIn");
        }
    }
    addNet("m0", "o0");
    if (withFence) {
        constraintMgr mgr;
        const int id = mgr.addRegion("f0", {Point(fx0, fy0), Point(fx1, fy1)});
        (void)mgr.assignByPrefix(id, "m", db.getGraph());
        db.setConstraints(std::move(mgr));
    }
    return b;
}

double place(ktDM &db, bool useFences) {
    SimplOptions options;
    options.maxIters = 30;
    options.fences = useFences;
    double warmUpHpwl = 0.0;
    const FrameHook onFrame = [&warmUpHpwl](const std::vector<float> &, const std::vector<float> &,
                                            const FrameInfo &info) {
        if (info.series.starts_with("LSS_init")) {
            warmUpHpwl = info.hpwl;
        }
    };
    db.setSolution(simpl::runSimpl(db, options, {.onFrame = onFrame, .onBounds = {}}));
    return warmUpHpwl;
}

bool isInFence(double x, double y) {
    return x >= fx0 && x <= fx1 && y >= fy0 && y <= fy1;
}

}  // namespace

struct ScopedOption {
    ScopedOption(Component component, std::string key, OptionValue value) {
        ConfigMgr::getInstance().set(component, std::move(key), std::move(value));
    }
    ~ScopedOption() {
        ConfigMgr::getInstance().clear();
    }
    ScopedOption(const ScopedOption &) = delete;
    ScopedOption &operator=(const ScopedOption &) = delete;
};

struct Offered {
    std::size_t lss = 0;
    std::size_t bounds = 0;
};

Offered getOffered() {
    ktDM db;
    (void)buildDesign(db, false);
    auto options = loadOptions<SimplOptions>();
    options.maxIters = 30;
    ProgressHooks hooks;
    Offered n;
    hooks.onFrame = [&n](const std::vector<float> &, const std::vector<float> &,
                         const FrameInfo &info) {
        n.lss += info.series == "LSS" ? 1u : 0u;
    };
    hooks.onBounds = [&n](std::span<const BoundsPoint> curve) {
        n.bounds = curve.size();
    };
    (void)simpl::runSimpl(db, options, hooks);
    return n;
}

BOOST_AUTO_TEST_SUITE(ktplace_simpl)

BOOST_AUTO_TEST_CASE(the_returned_placement_keeps_members_in_their_fence) {
    ktDM db;
    const Built b = buildDesign(db, true);
    (void)place(db, true);

    std::size_t outside = 0;
    for (const std::size_t id : b.members) {
        const auto [x, y] = db.getCellPosition(id);
        outside += isInFence(x, y) ? 0u : 1u;
    }
    BOOST_TEST(outside == 0u);
}

BOOST_AUTO_TEST_CASE(the_returned_placement_keeps_other_cells_out_of_the_fence) {
    ktDM db;
    const Built b = buildDesign(db, true, true);
    (void)place(db, true);

    std::size_t inside = 0;
    for (const std::size_t id : b.others) {
        const auto [x, y] = db.getCellPosition(id);
        inside += isInFence(x, y) ? 1u : 0u;
    }
    BOOST_TEST(inside == 0u);
}

BOOST_AUTO_TEST_CASE(the_wirelength_solve_is_not_fenced) {
    ktDM fenced;
    (void)buildDesign(fenced, true, true);
    const double on = place(fenced, true);
    ktDM open;
    (void)buildDesign(open, true, true);
    const double off = place(open, false);

    BOOST_TEST(on > 0.0);
    BOOST_TEST(on == off, boost::test_tools::tolerance(1e-9));
}

BOOST_AUTO_TEST_CASE(fences_can_still_be_turned_off_to_measure_their_cost) {
    ktDM db;
    const Built b = buildDesign(db, true);
    (void)place(db, false);
    std::size_t outside = 0;
    for (const std::size_t id : b.members) {
        const auto [x, y] = db.getCellPosition(id);
        outside += isInFence(x, y) ? 0u : 1u;
    }
    BOOST_TEST(outside > 0u);
}

BOOST_AUTO_TEST_CASE(snapshot_cadence_is_simpls_own_option) {
    const Offered byDefault = getOffered();
    BOOST_TEST(byDefault.lss > 0u);
    BOOST_TEST(byDefault.bounds > 0u);
    {
        const ScopedOption off(Component::Simpl, "trace_every", OptionValue{0});
        const Offered n = getOffered();
        BOOST_TEST(n.lss == 0u);
        BOOST_TEST(n.bounds == byDefault.bounds);
    }
}

BOOST_AUTO_TEST_SUITE_END()
