#include "adaptor/kt_placementWriter.h"

#include "datamodel/kt_dm.h"
#include "util/kt_log.h"

#include <cstddef>
#include <fstream>
#include <iomanip>

namespace ktplace {

void writeBookshelfPlacement(const ktDM &db, const std::string &path) {
    std::ofstream out(path);
    if (!out.is_open()) {
        ktlog.fatal("Cannot open output file: {}", path);
    }
    out << std::setprecision(10);
    const Graph &graph = db.getGraph();
    for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
        const Vertex &cell = graph.getCell(v);
        out << cell.name << '\t' << cell.position.x << '\t' << cell.position.y
            << "\t: " << (cell.isFixed ? "N /FIXED" : "N") << '\n';
    }
}

}  // namespace ktplace
