#include "io/kt_bookshelfWriter.h"

#include "datamodel/kt_dm.h"
#include "datamodel/kt_graph.h"
#include "util/kt_log.h"

#include <fstream>
#include <iomanip>
#include <string>

namespace ktplace {

void writeBookshelfPlacement(const ktDM &db, const std::string &path) {
    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) {
        ktlog.fatal("Cannot open output file: {}", path);
    }
    out << std::setprecision(10);
    for (const Vertex &cell : db.getGraph().getCells()) {
        out << cell.name << '\t' << cell.position.x << '\t' << cell.position.y
            << "\t: " << (cell.isFixed ? "N /FIXED" : "N") << '\n';
    }
}

}  // namespace ktplace
