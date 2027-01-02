#define BOOST_TEST_MODULE ktplace_io
#define BOOST_TEST_DYN_LINK
#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "datamodel/kt_rows.h"
#include "geometry/kt_geometry.h"
#include "io/kt_inputReader.h"

#include <boost/test/unit_test.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace ktplace;
namespace fs = std::filesystem;

namespace {

class DesignDir {
public:
    explicit DesignDir(std::string_view name) : path(fs::temp_directory_path() / name) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~DesignDir() {
        fs::remove_all(path);
    }
    DesignDir(const DesignDir &) = delete;
    DesignDir &operator=(const DesignDir &) = delete;

    void write(std::string_view file, std::string_view text) const {
        std::ofstream(path / file) << text;
    }

    [[nodiscard]] const InputFormat *getFormat() const {
        return getInputFormat(path);
    }
    [[nodiscard]] std::unique_ptr<ktDM> read() const {
        BOOST_REQUIRE(getFormat() != nullptr);
        return getFormat()->read(path);
    }

private:
    fs::path path;
};

const Vertex &getCell(const ktDM &db, std::string_view name) {
    return db.getGraph().getCell(db.getCellId(name));
}

constexpr std::string_view nodes = R"(UCLA nodes 1.0
# Created : by hand

NumNodes : 3
NumTerminals : 1

	c0	1.0	2.0
	c1	3.0	2.0
	pad0	1.0	2.0	terminal
)";

constexpr std::string_view nets = R"(UCLA nets 1.0

NumNets : 2
NumPins : 5

NetDegree : 3	n0
	c0 I	: 0.25	-0.5
	c1 O	: 0.0	0.0
	pad0 I
NetDegree : 2
	c0 I	: 0.0	0.0
	ghost O	: 0.0	0.0
)";

constexpr std::string_view techLef = R"(VERSION 5.8 ;
PROPERTYDEFINITIONS
  MACRO LEF57_EDGETYPE STRING ;
END PROPERTYDEFINITIONS
SITE core
  CLASS CORE ;
  SIZE 0.100 BY 0.900 ;
END core
END LIBRARY
)";

constexpr std::string_view cellsLef = R"(VERSION 5.8 ;
MACRO NSTD
  CLASS CORE ;
  SIZE 0.200 BY 0.900 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    PORT
      RECT 0.050 0.300 0.100 0.400 ;
    END
  END A
  OBS
    RECT 0.000 0.000 0.200 0.900 ;
  END
END NSTD
MACRO RAM
  CLASS BLOCK ;
  SIZE 5.000 BY 10.000 ;
END RAM
END LIBRARY
)";

constexpr std::string_view floorplanDef = R"(VERSION 5.8 ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 20000 ) ;
ROW row0 core 100 900 N DO 10 BY 1 STEP 100 0 ;
REGIONS 1 ;
	- fence ( 3000 4000 ) ( 0 0 ) ( 9 9 ) + TYPE FENCE ;
END REGIONS
COMPONENTS 3 ;
	- top/u[1] NSTD + PLACED ( 1000 2000 ) N ;
	- top/u[2] NSTD
	  + UNPLACED ;
	- m1 RAM + FIXED ( 5000 5000 ) N ;
END COMPONENTS
PINS 2 ;
	- east + NET n0
	  + PLACED ( 9490 300 ) N
	  + LAYER metal3 ( 0 0 ) ( 510 100 ) ;
	- south + NET n0
	  + PLACED ( 4000 600 ) S
	  + LAYER metal3 ( 0 0 ) ( 510 100 ) ;
END PINS
NETS 1 ;
	- n0 ( top/u[1] A ) ( PIN south )
	  + ROUTED metal1 ( 100 200 ) ( 300 200 ) ;
END NETS
GROUPS 1 ;
	- g top/* m1 + REGION fence ;
END GROUPS
END DESIGN
)";

std::unique_ptr<ktDM> readFloorplan() {
    const DesignDir dir("ktplace_lefdef");
    dir.write("tech.lef", techLef);
    dir.write("cells.lef", cellsLef);
    dir.write("floorplan.def", floorplanDef);
    BOOST_TEST(dir.getFormat()->name == "lefdef");
    return dir.read();
}

}  // namespace

BOOST_AUTO_TEST_SUITE(Bookshelf)

BOOST_AUTO_TEST_CASE(reads_cells_nets_positions_and_rows) {
    const DesignDir dir("ktplace_bookshelf");
    dir.write("ktplace_bookshelf.nodes", nodes);
    dir.write("ktplace_bookshelf.nets", nets);
    dir.write("ktplace_bookshelf.wts", "UCLA wts 1.0\n\tn0 2.5\n");
    dir.write("ktplace_bookshelf.pl", R"(UCLA pl 1.0

c0	0.0	0.0 : N
c1	4.0	6.0 : N /FIXED
pad0	-5.0	0.0 : N
)");
    dir.write("ktplace_bookshelf.scl", R"(UCLA scl 1.0
NumRows : 1
CoreRow Horizontal
  Coordinate   :  4
  Height       :  2
  Sitespacing  :  0.5
  SubrowOrigin :  1 NumSites :  10
  SubrowOrigin :  20 Numsites :  0
End
)");
    BOOST_TEST(dir.getFormat()->name == "bookshelf");
    const std::unique_ptr<ktDM> db = dir.read();

    BOOST_TEST(db->getNumCells() == 3);
    BOOST_TEST(db->getNumTerminals() == 1);
    BOOST_TEST(getCell(*db, "c1").width == 3.0);
    BOOST_TEST(getCell(*db, "c1").position.y == 6.0);
    BOOST_TEST(getCell(*db, "c1").isFixed);
    BOOST_TEST(!getCell(*db, "c0").isFixed);
    BOOST_TEST(getCell(*db, "pad0").isFixed);

    const Graph &graph = db->getGraph();
    BOOST_TEST(graph.getNumNets() == 2);
    BOOST_TEST(graph.getNet(0).weight == 2.5);
    BOOST_TEST(graph.getNet(1).name == "n1");
    BOOST_TEST(graph.getNetPins(0).size() == 3);
    BOOST_TEST(graph.getNetPins(0)[0].offset.x == 0.75);
    BOOST_TEST(graph.getNetPins(0)[0].offset.y == 0.5);
    BOOST_TEST(graph.getNetPins(0)[2].offset.y == 1.0);
    BOOST_TEST(graph.getNetPins(1).size() == 1);

    BOOST_TEST_REQUIRE(db->getNumRows() == 1);
    BOOST_TEST(db->getRows()[0].y == 4.0);
    BOOST_TEST(db->getRows()[0].height == 2.0);
    BOOST_TEST(db->getRows()[0].sites.pitch == 0.5);
    BOOST_TEST((db->getRows()[0].subrows == std::vector{Subrow{.x = Interval(1.0, 6.0)}}));
}

BOOST_AUTO_TEST_CASE(a_pad_without_a_size_is_a_point) {
    const DesignDir dir("ktplace_pads");
    dir.write("ktplace_pads.nodes", "NumTerminals : 1\nc0 1 2 : Y X\npad terminal\n");
    dir.write("ktplace_pads.nets", "NetDegree : 2 n0\nc0 I : 0 0\npad I : 0 450\n");
    const std::unique_ptr<ktDM> db = dir.read();
    BOOST_TEST(getCell(*db, "pad").isTerminal);
    BOOST_TEST(getCell(*db, "pad").getArea() == 0.0);
    BOOST_TEST(!getCell(*db, "c0").isTerminal);
    BOOST_TEST(db->getGraph().getNetPins(0)[1].offset.y == 450.0);
}

BOOST_AUTO_TEST_CASE(a_missing_or_damaged_file_is_an_error) {
    const DesignDir dir("ktplace_broken");
    BOOST_TEST(dir.getFormat() == nullptr);
    dir.write("ktplace_broken.nodes", nodes);
    BOOST_CHECK_THROW((void)dir.read(), std::runtime_error);
    dir.write("ktplace_broken.nets", "NetDegree : 1 n0\n\tc0 I : 1.5 wide\n");
    BOOST_CHECK_EXCEPTION(
        (void)dir.read(), std::runtime_error, [](const std::runtime_error &error) {
            return std::string_view(error.what()).contains("\"wide\" is not a number");
        });
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(LefDef)

BOOST_AUTO_TEST_CASE(reads_components_pins_nets_rows_and_fences) {
    const std::unique_ptr<ktDM> db = readFloorplan();

    BOOST_TEST(db->getNumCells() == 5);
    BOOST_TEST(getCell(*db, "top/u[1]").width == 200.0);
    BOOST_TEST(getCell(*db, "top/u[1]").height == 900.0);
    BOOST_TEST(getCell(*db, "top/u[1]").position.y == 2000.0);
    BOOST_TEST(!getCell(*db, "top/u[1]").isFixed);
    BOOST_TEST(getCell(*db, "m1").width == 5000.0);
    BOOST_TEST(getCell(*db, "m1").isFixed);

    BOOST_TEST((db->getDie() == BBox(Point(0.0, 0.0), Point(10000.0, 20000.0))));
    BOOST_TEST_REQUIRE(db->getNumRows() == 1);
    BOOST_TEST(db->getRows()[0].y == 900.0);
    BOOST_TEST(db->getRows()[0].height == 900.0);
    BOOST_TEST((db->getRows()[0].subrows == std::vector{Subrow{.x = Interval(100.0, 1100.0)}}));

    BOOST_TEST(db->getConstraints().getNumRegions() == 1);
    BOOST_TEST(getCell(*db, "top/u[2]").regionId == 0);
    BOOST_TEST(getCell(*db, "m1").regionId == noRegion);
    BOOST_TEST(getCell(*db, "east").regionId == noRegion);

    const Graph &graph = db->getGraph();
    BOOST_TEST_REQUIRE(graph.getNumPins() == 2);
    BOOST_TEST(graph.getPin(0).offset.x == 50.0);
    BOOST_TEST(graph.getPin(0).offset.y == 300.0);
}

BOOST_AUTO_TEST_CASE(an_io_pin_takes_its_oriented_layer_shape) {
    const std::unique_ptr<ktDM> db = readFloorplan();

    const Vertex &east = getCell(*db, "east");
    BOOST_TEST(east.isIoPin);
    BOOST_TEST(east.isTerminal);
    BOOST_TEST(east.width == 510.0);
    BOOST_TEST(east.height == 100.0);
    BOOST_TEST(east.position.x == 9490.0);
    BOOST_TEST(east.position.y == 300.0);

    const Vertex &south = getCell(*db, "south");
    BOOST_TEST(south.width == 510.0);
    BOOST_TEST(south.position.x == 3490.0);
    BOOST_TEST(south.position.y == 500.0);
    const Pin &pin = db->getGraph().getPin(1);
    BOOST_TEST(south.position.x + pin.offset.x == 4000.0);
    BOOST_TEST(south.position.y + pin.offset.y == 600.0);
}

BOOST_AUTO_TEST_CASE(a_component_needs_its_macro) {
    const DesignDir dir("ktplace_nolef");
    dir.write("floorplan.def", "UNITS DISTANCE MICRONS 1000 ;\nCOMPONENTS 1 ;\n- u1 NSTD ;\n");
    BOOST_CHECK_THROW((void)dir.read(), std::runtime_error);
}

BOOST_AUTO_TEST_SUITE_END()
