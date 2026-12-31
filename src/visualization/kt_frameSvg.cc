#include "visualization/kt_frameSvg.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <oneapi/tbb/parallel_for.h>
#include <string_view>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

class SvgFrame {
public:
    SvgFrame(const FrameScene &frameScene, const FrameCaption &frameCaption)
        : scene(frameScene), caption(frameCaption), view(frameScene.die, 1.0) {}

    [[nodiscard]] std::string getDocument(std::size_t step, std::size_t numSteps) {
        put(R"(<svg xmlns="http://www.w3.org/2000/svg" width="{0}" height="{0}" viewBox="0 0 {0} {0}">)"
            "\n<rect width=\"100%\" height=\"100%\" fill=\"#101418\"/>\n<title>step {1}: "
            "{2}</title>\n",
            frameSize, step, caption.note);
        drawProgress(step, numSteps);
        put("{}\n", getRect(scene.die, R"(fill="none" stroke="#bdbdbd" stroke-width="1")"));
        drawRowLines();
        drawFences();
        drawCells("#ef5350", "#5c1a1a", 2.0, true);
        drawCells("#4fc3f7", "#0b3d54", 0.75, false);
        drawCaption(step, numSteps);
        put("</svg>\n");
        return std::move(text);
    }

private:
    static constexpr double left = frameMargin / 3.0;

    const FrameScene &scene;
    const FrameCaption &caption;
    ViewPort view;
    std::vector<double> rows = getRowLines(scene);
    std::string text;

    template <typename... Args>
    void put(std::format_string<Args...> format, Args &&...args) {
        std::format_to(std::back_inserter(text), format, std::forward<Args>(args)...);
    }

    [[nodiscard]] std::string getRect(const BBox &box, std::string_view style,
                                      double minimum = 0.0) const {
        return std::format(R"(<rect x="{:.1f}" y="{:.1f}" width="{:.1f}" height="{:.1f}" {}/>)",
                           view.getX(box.lowerLeft.x), view.getY(box.upperRight.y),
                           std::max(minimum, box.getWidth() * view.getScale()),
                           std::max(minimum, box.getHeight() * view.getScale()), style);
    }

    void drawText(double x, double y, std::string_view colour, int size, std::string_view line) {
        put("<text x=\"{:.1f}\" y=\"{:.1f}\" fill=\"{}\" font-family=\"monospace\" "
            "font-size=\"{}\">{}</text>\n",
            x, y, colour, size, line);
    }

    void drawProgress(std::size_t step, std::size_t numSteps) {
        const double done =
            numSteps > 1 ? static_cast<double>(step) / static_cast<double>(numSteps - 1) : 1.0;
        put("<rect x=\"{}\" y=\"{}\" width=\"{:.1f}\" height=\"6\" fill=\"#4fc3f7\"/>\n", left,
            frameSize - 14.0, (frameSize - 2.0 * left) * done);
    }

    void drawRowLines() {
        put("<g stroke=\"#8fa3b8\" stroke-opacity=\"0.34\" stroke-width=\"1\">\n");
        for (std::size_t i = 0; i < rows.size(); i += rowLineEvery) {
            put("<line x1=\"{:.1f}\" y1=\"{:.1f}\" x2=\"{:.1f}\" y2=\"{:.1f}\"/>\n",
                view.getX(scene.die.lowerLeft.x), view.getY(rows[i]),
                view.getX(scene.die.upperRight.x), view.getY(rows[i]));
        }
        put("</g>\n");
    }

    void drawFences() {
        const std::size_t count = scene.fences != nullptr ? scene.fences->getNumRegions() : 0;
        for (std::size_t i = 0; i < count; ++i) {
            const Region &region = *scene.fences->getRegion(static_cast<int>(i));
            const std::string_view colour = fenceColours[i % fenceColours.size()];
            for (const BBox &rect : region.rects) {
                put("{}\n", getRect(rect, std::format(R"(fill="{0}" fill-opacity="0.13" )"
                                                      R"(stroke="{0}" stroke-width="1.5")",
                                                      colour)));
            }
            drawText(view.getX(region.bounds.lowerLeft.x) + 3.0,
                     view.getY(region.bounds.lowerLeft.y) - 3.0, colour, 11, region.name);
        }
    }

    void drawCells(std::string_view fill, std::string_view stroke, double minimum, bool isFixed) {
        constexpr std::size_t chunkSize = 4096;
        const std::size_t numCells = scene.graph.getNumCells();
        std::vector<std::string> chunks((numCells + chunkSize - 1) / chunkSize);
        tbb::parallel_for(std::size_t{0}, chunks.size(), [&](std::size_t chunk) {
            const std::size_t end = std::min(numCells, (chunk + 1) * chunkSize);
            for (std::size_t v = chunk * chunkSize; v < end; ++v) {
                const Vertex &cell = scene.graph.getCell(v);
                if ((cell.isFixed || cell.isTerminal) == isFixed) {
                    chunks[chunk] += getRect(
                        BBox::of(scene.x[v], scene.y[v], cell.width, cell.height), "", minimum);
                    chunks[chunk] += '\n';
                }
            }
        });
        put("<g fill=\"{}\" stroke=\"{}\" stroke-opacity=\"0.75\" stroke-width=\"0.6\">\n", fill,
            stroke);
        for (const std::string &chunk : chunks) {
            text += chunk;
        }
        put("</g>\n");
    }

    void drawCaption(std::size_t step, std::size_t numSteps) {
        const std::string total = numSteps > 0 ? std::format(" / {}", numSteps - 1) : "";
        drawText(left, 24.0, "#ffffff", 14,
                 std::format("step {}{} — {}", step, total, caption.note));
        if (caption.hpwl > 0.0) {
            const std::string initial = caption.hpwlInitial > 0.0
                                            ? std::format("  (initial {:.1f})", caption.hpwlInitial)
                                            : "";
            drawText(left, 44.0, "#90caf9", 13,
                     std::format("HPWL = {:.1f}{}", caption.hpwl, initial));
        }
        if (caption.overflow > 0.0) {
            drawText(left, 62.0, "#ffeb3b", 12,
                     std::format("density overflow = {:.1e}", caption.overflow));
        }
        const CellCounts counts = CellCounts::of(scene.graph);
        std::string legend = std::format("movable {}", counts.movable);
        if (counts.fixed > 0) {
            legend += std::format("   fixed macro {}", counts.fixed);
        }
        if (counts.pads > 0) {
            legend += std::format("   I/O pad {}", counts.pads);
        }
        if (!rows.empty()) {
            legend += std::format("   row ({})", rows.size());
        }
        drawText(left, caption.overflow > 0.0 ? 80.0 : 62.0, "#90caf9", 12, legend);
    }
};

}  // namespace

void writeFrameSvg(const std::string &path, const FrameScene &scene, const FrameCaption &caption,
                   std::size_t step, std::size_t numSteps) {
    std::ofstream(path) << SvgFrame(scene, caption).getDocument(step, numSteps);
}

}  // namespace ktplace
