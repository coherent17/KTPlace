// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_ripplelg
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_dm.h"
#include "legalizer/ripplelg/ripplelg.h"

#include <boost/test/unit_test.hpp>
#include <cstdint>
#include <string>

using namespace ktplace;

namespace {

constexpr double rowHeight = 10.0;
constexpr int rowCount = 10;
constexpr double rowWidth = 120.0;

void makeMixedClump(ktDM &db) {
    for (int r = 0; r < rowCount; ++r) {
        const std::size_t row = db.addRow(r * rowHeight, rowHeight, 1.0, 1.0);
        (void)db.addSubrow(row, 0.0, rowWidth);
    }
    std::uint64_t state = 99;
    const auto next = [&state] {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(state >> 40U) / static_cast<double>(1ULL << 24U);
    };
    for (int i = 0; i < 160; ++i) {
        const bool tall = i % 5 == 0;
        const std::size_t id = db.addCell("c" + std::to_string(i), tall ? 2.0 : 3.0,
                                          tall ? 2.0 * rowHeight : rowHeight);
        db.setCellPosition(id, Point(40.0 + 30.0 * next(), 30.0 + 30.0 * next()));
    }
    for (int i = 0; i < 160; ++i) {
        const std::string net = "n" + std::to_string(i);
        (void)db.addNet(net);
        (void)db.addPin("c" + std::to_string(i), net, Point(0.5, 0.5), false);
        (void)db.addPin("c" + std::to_string((i * 37 + 11) % 160), net, Point(0.5, 0.5), true);
    }
}

void legalize(ktDM &db) {
    db.setSolution(ripplelg::runRipplelg(db, RipplelgOptions{}));
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_ripplelg)

BOOST_AUTO_TEST_CASE(a_mixed_height_clump_becomes_legal) {
    ktDM db;
    makeMixedClump(db);
    legalize(db);
    BOOST_TEST(db.getDefects().empty());
    for (const std::size_t c : db.getCellsTallerThan(1)) {
        const auto row = static_cast<long>(db.getCellPosition(c).y / rowHeight);
        BOOST_TEST(row % 2 == 0, "double-height cell " << c << " off the P/G parity");
    }
}

BOOST_AUTO_TEST_CASE(legalization_is_deterministic) {
    ktDM first;
    makeMixedClump(first);
    legalize(first);
    ktDM second;
    makeMixedClump(second);
    legalize(second);
    BOOST_TEST((first.getSolution() == second.getSolution()));
}

BOOST_AUTO_TEST_CASE(every_stage_offers_a_frame) {
    ktDM db;
    makeMixedClump(db);
    RipplelgOptions options;
    options.frames = 0;
    std::size_t frames = 0;
    (void)ripplelg::runRipplelg(db, options,
                                {.onFrame = [&frames](const Solution &, const FrameInfo &) {
                                    ++frames;
                                }});
    BOOST_TEST(frames == 4u);
}

BOOST_AUTO_TEST_SUITE_END()
