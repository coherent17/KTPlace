#include "visualization/kt_frameRaster.h"

#include "datamodel/kt_dm.h"
#include "util/kt_log.h"
#include "visualization/kt_gif.h"
#include "visualization/kt_png.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <oneapi/tbb/parallel_for.h>
#include <vector>

#define cimg_display 0
#define cimg_use_pthread 1
#define cimg_verbosity 0
#include "CImg.h"

namespace ktplace {

namespace {

constexpr float faintDemand = 0.03F;

using Image = cimg_library::CImg<unsigned char>;
using Font = cimg_library::CImgList<unsigned char>;

constexpr Rgb getHexColour(std::string_view hex) {
    const auto getDigit = [](char c) {
        return c <= '9' ? c - '0' : c - 'a' + 10;
    };
    const auto getChannel = [&](std::size_t at) {
        return static_cast<std::uint8_t>(getDigit(hex[at]) * 16 + getDigit(hex[at + 1]));
    };
    return {.r = getChannel(1), .g = getChannel(3), .b = getChannel(5)};
}

constexpr Rgb background = getHexColour("#101418");
constexpr Rgb textPrimary = getHexColour("#e6edf3");
constexpr Rgb textSecondary = getHexColour("#9aa7b4");
constexpr Rgb dieEdge = getHexColour("#8b97a3");

Rgb getBlended(Rgb colour, double alpha, Rgb under = background) {
    const auto mix = [alpha](std::uint8_t top, std::uint8_t bottom) {
        return static_cast<std::uint8_t>(std::lround(alpha * top + (1.0 - alpha) * bottom));
    };
    return {.r = mix(colour.r, under.r), .g = mix(colour.g, under.g), .b = mix(colour.b, under.b)};
}

const Rgb movableFill = getBlended(getHexColour("#4fc3f7"), 0.92);
const Rgb fixedFill = getBlended(getHexColour("#ef5350"), 0.9);

Rgb getRimColour(Rgb fill) {
    return getBlended(fill, 0.72, Rgb{});
}

std::string getGrouped(std::size_t n) {
    std::string digits = std::to_string(n);
    for (std::size_t at = digits.size(); at > 3; at -= 3) {
        digits.insert(at - 3, ",");
    }
    return digits;
}

int getTextWidth(const Font &font, std::string_view text) {
    const int height = font[0].height();
    const int padding =
        height < 48 ? 1 : std::min(4, static_cast<int>(std::ceil(height / 51.0F + 0.745F)));
    int width = 0;
    for (const char c : text) {
        const auto glyph = static_cast<int>(static_cast<unsigned char>(c));
        width += c == ' '               ? font[32].width()
                 : glyph < font.width() ? font[glyph].width() + padding
                                        : 0;
    }
    return width;
}

std::vector<std::uint8_t> getInterleaved(const Image &image) {
    const auto width = static_cast<std::size_t>(image.width());
    std::vector<std::uint8_t> rgb(width * static_cast<std::size_t>(image.height()) * 3);
    tbb::parallel_for(0, image.height(), [&](int y) {
        std::uint8_t *out = rgb.data() + static_cast<std::size_t>(y) * width * 3;
        for (int channel = 0; channel < 3; ++channel) {
            const unsigned char *in = image.data(0, y, 0, channel);
            for (std::size_t x = 0; x < width; ++x) {
                out[x * 3 + static_cast<std::size_t>(channel)] = in[x];
            }
        }
    });
    return rgb;
}

bool saveImage(const std::string &path, const Image &image) {
    const std::vector<std::uint8_t> rgb = getInterleaved(image);
    if (path.ends_with(".png")) {
        return writePng(path, image.width(), image.height(), rgb);
    }
    std::ofstream out(path, std::ios::binary);
    out << std::format("P6\n{} {}\n255\n", image.width(), image.height());
    out.write(reinterpret_cast<const char *>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    out.close();
    return out.good();
}

class FrameCanvas {
public:
    FrameCanvas(const BBox &dieBox, double frameZoom)
        : zoom(std::max(frameZoom, 1.0)),
          view(dieBox, zoom),
          die(dieBox),
          image(getPixels(frameSize), getPixels(frameSize), 1, 3) {
        fillRow(0, 0, image.width() * image.height(), background);
    }

    [[nodiscard]] int getPixels(double length) const {
        return static_cast<int>(std::lround(length * zoom));
    }

    void fill(double x0, double y0, double x1, double y1, Rgb colour) {
        if (x1 <= x0 || y1 <= y0) {
            return;
        }
        const int left = std::max(0, static_cast<int>(std::floor(x0)));
        const int top = std::max(0, static_cast<int>(std::floor(y0)));
        const int right = std::min(image.width(), static_cast<int>(std::ceil(x1)));
        const int bottom = std::min(image.height(), static_cast<int>(std::ceil(y1)));
        const int firstWhole = std::min(right, std::max(left, static_cast<int>(std::ceil(x0))));
        const int endWhole =
            std::max(firstWhole, std::min(right, static_cast<int>(std::floor(x1))));
        for (int y = top; y < bottom; ++y) {
            const double coverY = std::min(y1, y + 1.0) - std::max(y0, static_cast<double>(y));
            const auto cover = [&](int x) {
                return coverY * (std::min(x1, x + 1.0) - std::max(x0, static_cast<double>(x)));
            };
            for (int x = left; x < firstWhole; ++x) {
                blendRow(x, y, 1, colour, cover(x));
            }
            blendRow(firstWhole, y, endWhole - firstWhole, colour, coverY);
            for (int x = endWhole; x < right; ++x) {
                blendRow(x, y, 1, colour, cover(x));
            }
        }
    }

    void stroke(double x0, double y0, double x1, double y1, double thickness, Rgb colour) {
        if (thickness <= 0.0 || x1 <= x0 || y1 <= y0) {
            return;
        }
        fill(x0, y0, x1, y0 + thickness, colour);
        fill(x0, y1 - thickness, x1, y1, colour);
        fill(x0, y0 + thickness, x0 + thickness, y1 - thickness, colour);
        fill(x1 - thickness, y0 + thickness, x1, y1 - thickness, colour);
    }

    void strokeBox(const BBox &box, double thickness, Rgb colour) {
        stroke(view.getX(box.lowerLeft.x), view.getY(box.upperRight.y), view.getX(box.upperRight.x),
               view.getY(box.lowerLeft.y), thickness, colour);
    }

    void fillBox(const BBox &box, Rgb colour) {
        fill(view.getX(box.lowerLeft.x), view.getY(box.upperRight.y), view.getX(box.upperRight.x),
             view.getY(box.lowerLeft.y), colour);
    }

    void drawCell(const BBox &box, double minWidth, Rgb colour, Rgb rim) {
        constexpr double maxRim = 0.55;
        constexpr double minRim = 0.2;
        constexpr double rimShare = 0.18;
        const double x0 = view.getX(box.lowerLeft.x);
        const double x1 = x0 + std::max(minWidth, box.getWidth() * view.getScale());
        const double y0 = view.getY(box.upperRight.y);
        const double y1 = view.getY(box.lowerLeft.y);
        fill(x0, y0, x1, y1, colour);
        const double width = std::min({maxRim, (x1 - x0) * rimShare, (y1 - y0) * rimShare});
        if (width >= minRim) {
            const double inset = width / 2.0;
            stroke(x0 + inset, y0 + inset, x1 - inset, y1 - inset, width, rim);
        }
    }

    void drawDie() {
        const auto getEdge = [](double at) {
            return static_cast<double>(std::lround(at));
        };
        const double x0 = getEdge(view.getX(die.lowerLeft.x));
        const double x1 = std::max(x0 + 1.0, getEdge(view.getX(die.upperRight.x)));
        const double y0 = getEdge(view.getY(die.upperRight.y));
        const double y1 = std::max(y0 + 1.0, getEdge(view.getY(die.lowerLeft.y)));
        const double inset = std::max(1, getPixels(2.0));
        stroke(x0 - 1.0, y0 - 1.0, x1 + 1.0, y1 + 1.0, 1.0, Rgb{});
        stroke(x0 + inset, y0 + inset, x1 - inset, y1 - inset, std::max(1.0, 1.25 * zoom), dieEdge);
    }

    void drawRowLine(double y) {
        const double top = static_cast<double>(std::lround(view.getY(y)));
        fill(view.getX(die.lowerLeft.x), top, view.getX(die.upperRight.x), top + 1.0,
             getBlended(getHexColour("#8fa3b8"), 0.34));
    }

    void drawFences(const ConstraintMgr &fences) {
        for (std::size_t i = 0; i < fences.getNumRegions(); ++i) {
            const Region &region = *fences.getRegion(static_cast<int>(i));
            const Rgb colour = getHexColour(fenceColours[i % fenceColours.size()]);
            const Rgb edge = getBlended(colour, 0.9);
            for (const BBox &rect : region.rects) {
                fillBox(rect, getBlended(colour, 0.13));
                strokeBox(rect, 1.0, edge);
            }
            drawText(static_cast<int>(view.getX(region.bounds.lowerLeft.x)) + getPixels(3.0),
                     static_cast<int>(view.getY(region.bounds.lowerLeft.y)) - getPixels(3.0),
                     region.name, edge, bodyFont);
        }
    }

    void drawText(int x, int y, const std::string &text, Rgb colour, const Font &font) {
        const std::array ink{colour.r, colour.g, colour.b};
        image.draw_text(x, y, "%s", ink.data(), 0, 1.0F, &font, text.c_str());
    }

    void drawHeader(const std::string &heading, const std::string &note, const std::string &value,
                    const std::string &detail) {
        const int left = getPixels(frameMargin);
        const int right = getPixels(frameSize - frameMargin);
        drawText(left, getPixels(14.0), heading, textPrimary, titleFont);
        drawText(left, getPixels(40.0), note, textSecondary, bodyFont);
        drawText(right - getTextWidth(titleFont, value), getPixels(14.0), value, textPrimary,
                 titleFont);
        drawText(right - getTextWidth(bodyFont, detail), getPixels(40.0), detail, textSecondary,
                 bodyFont);
        legendX = left;
    }

    void addLegendText(const std::string &text, double gapAfter) {
        drawText(legendX, getPixels(legendTop), text, textSecondary, bodyFont);
        legendX += getTextWidth(bodyFont, text) + getPixels(gapAfter);
    }

    void addLegendEntry(Rgb colour, const std::string &label) {
        const int size = getPixels(10.0);
        const int top = getPixels(legendTop) + (bodyFont[0].height() - size) / 2;
        fill(legendX, top, legendX + size + 1, top + size + 1, colour);
        legendX += size + getPixels(7.0);
        addLegendText(label, 22.0);
    }

    template <typename GetColour>
    void addLegendBar(double width, GetColour getColour) {
        const int length = getPixels(width);
        const int top = getPixels(legendTop) + getPixels(2.0);
        for (int i = 0; i < length; ++i) {
            fill(legendX + i, top, legendX + i + 1, top + getPixels(10.0) + 1,
                 getColour(static_cast<float>(i) / static_cast<float>(length - 1)));
        }
        legendX += length + getPixels(8.0);
    }

    void save(const std::string &path) const {
        if (!saveImage(path, image)) {
            ktlog.warning("cannot write '{}'", path);
        }
    }

private:
    static constexpr double legendTop = 68.0;

    double zoom;
    ViewPort view;
    BBox die;
    Image image;
    const Font &bodyFont = Font::font(static_cast<unsigned int>(getPixels(13.0)));
    const Font &titleFont = Font::font(static_cast<unsigned int>(getPixels(19.0)));
    int legendX = 0;

    void fillRow(int x, int y, int count, Rgb colour) {
        const std::array channels{colour.r, colour.g, colour.b};
        for (int channel = 0; channel < 3; ++channel) {
            std::fill_n(image.data(x, y, 0, channel), count,
                        channels[static_cast<std::size_t>(channel)]);
        }
    }

    void blendRow(int x, int y, int count, Rgb colour, double cover) {
        constexpr double coverLevels = 6.0;
        const double alpha = std::round(cover * coverLevels) / coverLevels;
        if (count <= 0 || alpha <= 0.0) {
            return;
        }
        if (alpha >= 1.0) {
            fillRow(x, y, count, colour);
            return;
        }
        const std::array channels{colour.r, colour.g, colour.b};
        for (int channel = 0; channel < 3; ++channel) {
            const double top = channels[static_cast<std::size_t>(channel)];
            unsigned char *at = image.data(x, y, 0, channel);
            for (int i = 0; i < count; ++i) {
                const double under = at[i];
                at[i] = static_cast<unsigned char>(under + alpha * (top - under) + 0.5);
            }
        }
    }
};

void drawCells(FrameCanvas &canvas, const FrameScene &scene) {
    const auto drawAll = [&](Rgb fill, double minWidth, auto isWanted) {
        const Rgb rim = getRimColour(fill);
        for (std::size_t v = 0; v < scene.graph.getNumCells(); ++v) {
            const Vertex &cell = scene.graph.getCell(v);
            if (isWanted(cell)) {
                canvas.drawCell(BBox::of(scene.x[v], scene.y[v], cell.width, cell.height), minWidth,
                                fill, rim);
            }
        }
    };
    drawAll(fixedFill, 2.0, [](const Vertex &cell) {
        return cell.isFixed || cell.isTerminal;
    });
    drawAll(movableFill, 0.75, [](const Vertex &cell) {
        return !cell.isFixed && !cell.isTerminal;
    });
}

std::string getDetail(const FrameCaption &caption) {
    std::string detail;
    if (caption.hpwl > 0.0 && caption.hpwlInitial > 0.0) {
        detail = std::format("{:+.2f}% vs stage input",
                             100.0 * (caption.hpwl - caption.hpwlInitial) / caption.hpwlInitial);
    }
    if (caption.hpwl > 0.0 && caption.overflow > 0.0) {
        detail += std::format("{}overflow {:.1f}%", detail.empty() ? "" : "   ",
                              100.0 * caption.overflow);
    }
    return detail;
}

std::shared_ptr<const NetlistPins> getPinsOf(const Graph &graph) {
    static std::mutex guard;
    static const Graph *cachedGraph = nullptr;
    static std::size_t cachedPins = 0;
    static std::shared_ptr<const NetlistPins> cached;
    const std::scoped_lock lock(guard);
    if (cachedGraph != &graph || cachedPins != graph.getNumPins() || !cached) {
        cached = std::make_shared<const NetlistPins>(NetlistPins::of(graph));
        cachedGraph = &graph;
        cachedPins = graph.getNumPins();
    }
    return cached;
}

}  // namespace

std::array<std::uint8_t, 4> getDemandColour(float scaled) {
    const float v = std::clamp(scaled, 0.0F, 1.0F);
    struct Stop {
        float at;
        float r, g, b;
    };
    constexpr std::array<Stop, 5> stops{{{.at = 0.0F, .r = 0x1f, .g = 0x4e, .b = 0xd8},
                                         {.at = 0.35F, .r = 0x1f, .g = 0xb5, .b = 0x8f},
                                         {.at = 0.6F, .r = 0xe6, .g = 0xd2, .b = 0x2e},
                                         {.at = 0.8F, .r = 0xf0, .g = 0x8a, .b = 0x24},
                                         {.at = 1.0F, .r = 0xe5, .g = 0x2b, .b = 0x2b}}};
    std::size_t k = 1;
    while (k + 1 < stops.size() && v > stops[k].at) {
        ++k;
    }
    const Stop &a = stops[k - 1];
    const Stop &b = stops[k];
    const float t = std::clamp((v - a.at) / (b.at - a.at), 0.0F, 1.0F);
    const auto mix = [t](float p, float q) {
        return static_cast<std::uint8_t>(std::lround(p + (q - p) * t));
    };
    const auto alpha = static_cast<std::uint8_t>(
        v < faintDemand ? 0 : std::lround(255.0F * 0.78F * std::pow(v, 0.6F)));
    return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), alpha};
}

void writeFrameRaster(const std::string &path, const FrameScene &scene, const FrameCaption &caption,
                      double zoom, bool drawRows) {
    FrameCanvas canvas(scene.die, zoom);
    canvas.drawDie();
    if (scene.fences != nullptr) {
        canvas.drawFences(*scene.fences);
    }
    const std::vector<double> rows = drawRows ? getRowLines(scene) : std::vector<double>{};
    for (std::size_t i = 0; i < rows.size(); i += rowLineEvery) {
        canvas.drawRowLine(rows[i]);
    }
    drawCells(canvas, scene);

    canvas.drawHeader(caption.heading, caption.note,
                      caption.hpwl > 0.0 ? std::format("HPWL {:.4e}", caption.hpwl) : "",
                      getDetail(caption));
    const CellCounts counts = CellCounts::of(scene.graph);
    canvas.addLegendEntry(movableFill, "Movable cells " + getGrouped(counts.movable));
    if (counts.fixed > 0) {
        canvas.addLegendEntry(fixedFill, "Fixed macros " + getGrouped(counts.fixed));
    }
    if (counts.pads > 0) {
        canvas.addLegendEntry(fixedFill, "I/O pads " + getGrouped(counts.pads));
    }
    if (!rows.empty()) {
        canvas.addLegendEntry(getBlended(getHexColour("#5c6b7a"), 0.9),
                              "Rows " + getGrouped(rows.size()));
    }
    canvas.save(path);
}

void writeDemandRaster(const std::string &path, const FrameScene &scene,
                       const FrameCaption &caption, double zoom, std::size_t bins) {
    FrameCanvas canvas(scene.die, zoom);
    const std::shared_ptr<const NetlistPins> pins = getPinsOf(scene.graph);
    const RoutingDemand map = getRoutingDemand(pins->netPinStart, pins->pinCell, pins->pinDx,
                                               pins->pinDy, scene.x, scene.y, scene.die, bins);
    const float top = map.p99 > 0.0F ? map.p99 : std::max(map.peak, 1e-9F);
    const auto getHeat = [](float scaled) {
        const auto [r, g, b, alpha] = getDemandColour(scaled);
        return getBlended(Rgb{.r = r, .g = g, .b = b}, alpha / 255.0);
    };
    for (std::size_t iy = 0; iy < map.ny; ++iy) {
        for (std::size_t ix = 0; ix < map.nx; ++ix) {
            const Rgb heat = getHeat(map.at(ix, iy) / top);
            if (heat != background) {
                canvas.fillBox(
                    BBox::of(map.origin.x + static_cast<double>(ix) * map.binW,
                             map.origin.y + static_cast<double>(iy) * map.binH, map.binW, map.binH),
                    heat);
            }
        }
    }
    const Rgb macroEdge = getBlended(getHexColour("#ef5350"), 0.6);
    for (std::size_t v = 0; v < scene.graph.getNumCells(); ++v) {
        const Vertex &cell = scene.graph.getCell(v);
        if (cell.isFixed) {
            canvas.strokeBox(BBox::of(scene.x[v], scene.y[v], cell.width, cell.height),
                             std::max(1.0, 0.6 * zoom), macroEdge);
        }
    }
    canvas.drawDie();

    canvas.drawHeader("Routing demand - " + caption.heading, caption.note,
                      std::format("peak {:.2f} nets/bin", map.peak),
                      std::format("99th pct {:.2f}   mean {:.2f}   grid {}x{}", map.p99, map.mean,
                                  map.nx, map.ny));
    canvas.addLegendText("nets per bin: 0", 8.0);
    canvas.addLegendBar(220.0, [&](float t) {
        return getHeat(std::max(0.05F, t));
    });
    canvas.addLegendText(std::format("{:.1f} (99th pct)", map.p99), 0.0);
    canvas.save(path);
}

bool writeBoundsPng(const std::string &path, std::string_view title,
                    std::span<const BoundsPoint> curve) {
    constexpr int chartW = 900;
    constexpr int chartH = 420;
    constexpr int left = 110;
    constexpr int right = 30;
    constexpr int top = 50;
    constexpr int bottom = 50;
    const unsigned char ink[] = {40, 40, 40};
    const unsigned char grid[] = {225, 225, 225};
    const unsigned char lowerInk[] = {36, 113, 163};
    const unsigned char upperInk[] = {192, 57, 43};

    double highest = 1e-12;
    for (const BoundsPoint &sample : curve) {
        highest = std::max({highest, sample.upper, sample.lower});
    }
    const auto px = [&](std::size_t i) {
        const double t =
            curve.size() < 2 ? 0.0 : static_cast<double>(i) / static_cast<double>(curve.size() - 1);
        return static_cast<int>(std::lround(left + t * (chartW - left - right)));
    };
    const auto py = [&](double v) {
        const double t = std::clamp(v / highest, 0.0, 1.0);
        return static_cast<int>(std::lround(chartH - bottom - t * (chartH - top - bottom)));
    };

    Image img(chartW, chartH, 1, 3, 255);
    for (int k = 0; k <= 4; ++k) {
        const double v = highest * k / 4.0;
        img.draw_line(left, py(v), chartW - right, py(v), grid);
        const std::string label = std::format("{:.3e}", v);
        img.draw_text(8, py(v) - 7, "%s", ink, 0, 1.0f, 14, label.c_str());
    }
    img.draw_line(left, chartH - bottom, chartW - right, chartH - bottom, ink);
    img.draw_line(left, top, left, chartH - bottom, ink);
    for (std::size_t i = 1; i < curve.size(); ++i) {
        for (int thick = 0; thick < 2; ++thick) {
            img.draw_line(px(i - 1), py(curve[i - 1].lower) + thick, px(i),
                          py(curve[i].lower) + thick, lowerInk);
            img.draw_line(px(i - 1), py(curve[i - 1].upper) + thick, px(i),
                          py(curve[i].upper) + thick, upperInk);
        }
    }
    const std::string heading(title);
    img.draw_text(left, 14, "%s", ink, 0, 1.0f, 20, heading.c_str());
    const std::string axis =
        std::format("iteration (0 .. {})", curve.empty() ? 0 : curve.size() - 1);
    img.draw_text(left, chartH - bottom + 14, "%s", ink, 0, 1.0f, 14, axis.c_str());
    img.draw_text(chartW - right - 150, top + 6, "%s", lowerInk, 0, 1.0f, 16, "lower bound");
    img.draw_text(chartW - right - 150, top + 26, "%s", upperInk, 0, 1.0f, 16, "upper bound");
    return saveImage(path, img);
}

}  // namespace ktplace
