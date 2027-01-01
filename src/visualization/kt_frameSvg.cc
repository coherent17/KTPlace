#include "visualization/kt_frameSvg.h"

#include "datamodel/kt_constraintMgr.h"
#include "geometry/kt_geometry.h"
#include "visualization/kt_frame.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace ktplace {

namespace {

class SvgFrame {
public:
    SvgFrame(const FrameScene &frameScene, const Snapshot &frameSnapshot)
        : scene(frameScene), snapshot(frameSnapshot) {}

    [[nodiscard]] std::string getDocument(const CellPositions &cells, std::size_t step,
                                          std::size_t numSteps) {
        put(R"(<svg xmlns="http://www.w3.org/2000/svg" width="{0}" height="{0}" viewBox="0 0 {0} {0}">)"
            "\n<rect width=\"100%\" height=\"100%\" fill=\"#101418\"/>\n<title>{1}: {2}</title>\n",
            frameSize, snapshot.heading, snapshot.note);
        put("<rect x=\"{}\" y=\"{}\" width=\"{:.1f}\" height=\"6\" fill=\"#4fc3f7\"/>\n", left,
            frameSize - 14.0,
            (frameSize - 2.0 * left) * static_cast<double>(step) / static_cast<double>(numSteps));
        drawBox(scene.die, R"(fill="none" stroke="#bdbdbd" stroke-width="1")");
        drawRows();
        drawFences();
        drawCells(cells);
        drawCaption(step, numSteps);
        put("</svg>\n");
        return std::move(text);
    }

private:
    static constexpr double left = frameMargin / 3.0;

    const FrameScene &scene;
    const Snapshot &snapshot;
    ViewPort view{scene.die, 1.0};
    std::string text;

    template <typename... Args>
    void put(std::format_string<Args...> format, Args &&...args) {
        std::format_to(std::back_inserter(text), format, std::forward<Args>(args)...);
    }

    void drawBox(const BBox &place, std::string_view style = {}, double minimum = 0.0) {
        const BBox box = view.getPixels(place);
        put("<rect x=\"{:.1f}\" y=\"{:.1f}\" width=\"{:.1f}\" height=\"{:.1f}\" {}/>\n",
            box.lowerLeft.x, box.lowerLeft.y, std::max(minimum, box.getWidth()),
            std::max(minimum, box.getHeight()), style);
    }

    void drawText(const Point &at, std::string_view colour, int size, std::string_view line) {
        put("<text x=\"{:.1f}\" y=\"{:.1f}\" fill=\"{}\" font-family=\"monospace\" "
            "font-size=\"{}\">{}</text>\n",
            at.x, at.y, colour, size, line);
    }

    void drawRows() {
        put("<g stroke=\"#8fa3b8\" stroke-opacity=\"0.34\" stroke-width=\"1\">\n");
        for (std::size_t i = 0; i < scene.rows.size(); i += rowLineEvery) {
            const Point start = view.getPixel(Point(scene.die.lowerLeft.x, scene.rows[i]));
            const Point end = view.getPixel(Point(scene.die.upperRight.x, scene.rows[i]));
            put("<line x1=\"{:.1f}\" y1=\"{:.1f}\" x2=\"{:.1f}\" y2=\"{:.1f}\"/>\n", start.x,
                start.y, end.x, end.y);
        }
        put("</g>\n");
    }

    void drawFences() {
        for (std::size_t i = 0; i < scene.fences.size(); ++i) {
            const Region &region = scene.fences[i];
            const std::string colour =
                std::format("#{:06x}", fenceColours[i % fenceColours.size()]);
            for (const BBox &rect : region.rects) {
                drawBox(rect,
                        std::format(R"(fill="{0}" fill-opacity="0.13" stroke="{0}")", colour));
            }
            const Point corner = view.getPixel(region.bounds.lowerLeft);
            drawText(Point(corner.x + 3.0, corner.y - 3.0), colour, 11, region.name);
        }
    }

    void drawCells(const CellPositions &cells) {
        constexpr std::string_view group =
            "<g fill=\"{}\" stroke=\"{}\" stroke-opacity=\"0.75\" stroke-width=\"0.6\">\n";
        put(group, "#ef5350", "#5c1a1a");
        for (const BBox &cell : scene.fixedCells) {
            drawBox(cell, {}, 2.0);
        }
        put("</g>\n");
        put(group, "#4fc3f7", "#0b3d54");
        for (const FrameCell &cell : scene.movableCells) {
            drawBox(cells.getBox(cell), {}, 0.75);
        }
        put("</g>\n");
    }

    void drawCaption(std::size_t step, std::size_t numSteps) {
        drawText(Point(left, 24.0), "#ffffff", 14,
                 std::format("{} / {}   {}: {}", step, numSteps, snapshot.heading, snapshot.note));
        drawText(Point(left, 44.0), "#90caf9", 13, std::format("HPWL = {:.1f}", snapshot.hpwl));
        drawText(Point(left, 62.0), "#90caf9", 12,
                 std::format("movable {}   fixed macro {}   I/O pad {}   row {}",
                             scene.movableCells.size(), scene.fixedCells.size() - scene.numPads,
                             scene.numPads, scene.rows.size()));
    }
};

}  // namespace

void writeFrameSvg(const std::string &path, const FrameScene &scene, const CellPositions &cells,
                   const Snapshot &snapshot, std::size_t step, std::size_t numSteps) {
    std::ofstream(path, std::ios::binary)
        << SvgFrame(scene, snapshot).getDocument(cells, step, numSteps);
}

}  // namespace ktplace
