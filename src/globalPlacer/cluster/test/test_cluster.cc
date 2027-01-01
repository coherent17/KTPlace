// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_cluster
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "globalPlacer/cluster/cluster.h"

#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <string>
#include <utility>

using namespace ktplace;
using cluster::ClusteredDesign;

namespace {

constexpr double rowHeight = 10.0;
constexpr int cellsPerGroup = 4;

void connect(ktDM &db, const std::string &a, const std::string &b) {
    const std::string net = a + "-" + b;
    db.addNet(net);
    db.addPin(a, net, Point(0.5, 5.0));
    db.addPin(b, net, Point(0.5, 5.0));
}

void buildGroups(ktDM &db, const std::string &names) {
    for (int r = 0; r < 4; ++r) {
        db.addSubrow(db.addRow(r * rowHeight, rowHeight, 1.0, 1.0), 0.0, 100.0);
    }
    for (const char name : names) {
        const std::string group(1, name);
        for (int i = 0; i < cellsPerGroup; ++i) {
            db.addCell(group + std::to_string(i), 2.0, rowHeight);
            for (int j = 0; j < i; ++j) {
                connect(db, group + std::to_string(j), group + std::to_string(i));
            }
        }
    }
    for (std::size_t g = 1; g < names.size(); ++g) {
        connect(db, std::string(1, names[g - 1]) + "0", std::string(1, names[g]) + "0");
    }
}

ClusterOptions getOptions(const std::string &algorithm) {
    return {.algorithm = algorithm, .cellsPerCluster = cellsPerGroup, .areaLimit = 1.0};
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_cluster)

BOOST_AUTO_TEST_CASE(tightly_connected_cells_become_one_cell) {
    for (const char *algorithm : {"louvain", "leiden"}) {
        ktDM db;
        buildGroups(db, "abc");
        const ClusteredDesign clusters(db, getOptions(algorithm));
        const ktDM &design = clusters.getDesign();
        BOOST_TEST(design.getNumCells() == 3);
        BOOST_TEST(design.getNumNets() == 2);
        BOOST_TEST(design.getNumRows() == db.getNumRows());
        BOOST_TEST(design.getMovableArea() == db.getMovableArea());
    }
}

BOOST_AUTO_TEST_CASE(the_cells_of_a_cluster_stand_side_by_side_in_its_place) {
    ktDM db;
    buildGroups(db, "ab");
    const ClusteredDesign clusters(db, getOptions("leiden"));
    Solution placed = clusters.getDesign().getSolution();
    placed.x = {30.0, 70.0};
    placed.y = {0.0, 20.0};
    db.setSolution(clusters.getCellPositions(placed));
    BOOST_TEST(db.getDefects().empty());
    BOOST_TEST(db.getCellPosition("a0").x < 40.0);
    BOOST_TEST(db.getCellPosition("b0").x >= 70.0);
}

BOOST_AUTO_TEST_CASE(fixed_cells_and_cells_of_another_fence_stay_alone) {
    ktDM db;
    buildGroups(db, "ab");
    db.setCellFixed("a1", true);
    ConstraintMgr fences;
    const int region = fences.addRegion("fence", {Point(0.0, 0.0), Point(50.0, 40.0)});
    fences.assignByPrefix(region, "b2", db.getGraph());
    db.setConstraints(std::move(fences));
    const ClusteredDesign clusters(db, getOptions("leiden"));
    const ktDM &design = clusters.getDesign();
    BOOST_TEST(design.getNumCells() == 4);
    BOOST_TEST(design.getNumMovableCells() == 3);
    BOOST_TEST(design.getRegionOf(design.getCellId("b2")) == region);
}

BOOST_AUTO_TEST_SUITE_END()
