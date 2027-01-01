#include "visualization/kt_frameRaster.h"

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "visualization/kt_frame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <mutex>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#define cimg_display 0
#define cimg_use_pthread 1
#define cimg_verbosity 0
#include "CImg.h"

namespace ktplace {

namespace {

using TextMask = cimg_library::CImg<unsigned char>;

constexpr Rgb black = Rgb::of(0x000000);
constexpr Rgb white = Rgb::of(0xffffff);
constexpr Rgb background = Rgb::of(0x101418);
constexpr Rgb textPrimary = Rgb::of(0xe6edf3);
constexpr Rgb textSecondary = Rgb::of(0x9aa7b4);
constexpr Rgb dieEdge = Rgb::of(0x8b97a3);

constexpr Rgb getMix(Rgb under, Rgb over, float share) {
    const auto mix = [share](std::uint8_t from, std::uint8_t to) {
        const float value = static_cast<float>(from) + share * static_cast<float>(to - from);
        return static_cast<std::uint8_t>(value + 0.5F);
    };
    return {.r = mix(under.r, over.r), .g = mix(under.g, over.g), .b = mix(under.b, over.b)};
}

constexpr Rgb rowColour = getMix(background, Rgb::of(0x8fa3b8), 0.34F);
constexpr Rgb movableFill = getMix(background, Rgb::of(0x4fc3f7), 0.92F);
constexpr Rgb fixedFill = getMix(background, Rgb::of(0xef5350), 0.9F);

constexpr int shareLevels = 6;

constexpr int getLevel(float share) {
    return static_cast<int>(share * static_cast<float>(shareLevels) + 0.5F);
}

constexpr float getShare(int level) {
    return static_cast<float>(level) / static_cast<float>(shareLevels);
}

std::string getGrouped(std::size_t n) {
    std::string digits = std::to_string(n);
    for (std::size_t at = digits.size(); at > 3; at -= 3) {
        digits.insert(at - 3, ",");
    }
    return digits;
}

TextMask getTextMask(const std::string &text, double height) {
    constexpr unsigned char ink = 255;
    static std::mutex drawing;
    const std::scoped_lock lock(drawing);
    const auto &font =
        cimg_library::CImgList<unsigned char>::font(static_cast<unsigned int>(std::lround(height)));
    TextMask mask;
    mask.draw_text(0, 0, "%s", &ink, 0, 1.0F, &font, text.c_str());
    return mask;
}

class CoverLayer {
public:
    CoverLayer(int layerWidth, int layerHeight)
        : width(layerWidth),
          height(layerHeight),
          pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {}

    void add(const BBox &box, double rim = 0.0) {
        const Interval spanX = box.getX();
        const Interval spanY = box.getY();
        const int firstColumn = getFirstPixel(spanX, width);
        columns.clear();
        for (int column = firstColumn; column < getEndPixel(spanX, width); ++column) {
            columns.push_back(getLengths(spanX, rim, column));
        }
        for (int row = getFirstPixel(spanY, height); row < getEndPixel(spanY, height); ++row) {
            const auto [lineAll, lineInside] = getLengths(spanY, rim, row);
            auto pixel = pixels.begin() + static_cast<std::ptrdiff_t>(row) * width + firstColumn;
            for (const auto &[all, inside] : columns) {
                putOnTop(*pixel++, getCover(all * lineAll), getCover(inside * lineInside));
            }
        }
    }

    void paint(Image &image, Rgb fill) const {
        const Rgb rimColour = getMix(black, fill, 0.72F);
        std::array<Rgb, shareLevels + 1> shades;
        for (int level = 0; level <= shareLevels; ++level) {
            shades[static_cast<std::size_t>(level)] = getMix(rimColour, fill, getShare(level));
        }
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            const auto [all, inside] = pixels[i];
            if (const int level = getLevel(all / full); level > 0) {
                const auto shade =
                    static_cast<std::size_t>(getLevel(static_cast<float>(inside) / all));
                image.pixels[i] = getMix(image.pixels[i], shades[shade], getShare(level));
            }
        }
    }

private:
    struct Cover {
        std::uint8_t all = 0;
        std::uint8_t inside = 0;
    };
    static constexpr float full = 255.0F;

    int width;
    int height;
    std::vector<Cover> pixels;
    std::vector<std::pair<float, float>> columns;

    static int getFirstPixel(const Interval &span, int size) {
        return static_cast<int>(std::clamp<double>(span.start, 0.0, size));
    }
    static int getEndPixel(const Interval &span, int size) {
        return static_cast<int>(std::ceil(std::clamp<double>(span.end, 0.0, size)));
    }

    static std::pair<float, float> getLengths(const Interval &span, double rim, int pixel) {
        const auto getLength = [pixel](double start, double end) {
            return static_cast<float>(
                std::max(0.0, std::min(end, pixel + 1.0) - std::max<double>(start, pixel)));
        };
        return {getLength(span.start, span.end), getLength(span.start + rim, span.end - rim)};
    }

    static int getCover(float share) {
        return static_cast<int>(share * full + 0.5F);
    }

    static void putOnTop(Cover &pixel, int all, int inside) {
        const int before = pixel.all;
        const int visible = std::min(before, getCover(1.0F) - all);
        const int visibleInside =
            visible == before ? pixel.inside : pixel.inside * visible / before;
        pixel = {.all = static_cast<std::uint8_t>(visible + all),
                 .inside = static_cast<std::uint8_t>(visibleInside + inside)};
    }
};

class Canvas {
public:
    Canvas(int width, int height, Rgb colour)
        : image{.width = width,
                .height = height,
                .pixels = std::vector<Rgb>(
                    static_cast<std::size_t>(width) * static_cast<std::size_t>(height), colour)} {}

    [[nodiscard]] CoverLayer getEmptyLayer() const {
        return {image.width, image.height};
    }

    void paint(const CoverLayer &layer, Rgb fill) {
        layer.paint(image, fill);
    }

    void fill(const BBox &box, Rgb colour) {
        fill(getEdge(box.lowerLeft.x), getEdge(box.lowerLeft.y), getEdge(box.upperRight.x),
             getEdge(box.upperRight.y), colour);
    }

    void outline(const BBox &box, int thickness, Rgb colour) {
        const int left = getEdge(box.lowerLeft.x);
        const int top = getEdge(box.lowerLeft.y);
        const int right = std::max(getEdge(box.upperRight.x), left + thickness);
        const int bottom = std::max(getEdge(box.upperRight.y), top + thickness);
        fill(left, top, right, top + thickness, colour);
        fill(left, bottom - thickness, right, bottom, colour);
        fill(left, top, left + thickness, bottom, colour);
        fill(right - thickness, top, right, bottom, colour);
    }

    void drawText(const Point &at, const TextMask &text, Rgb colour) {
        const int left = getEdge(at.x);
        const int top = getEdge(at.y);
        for (int y = std::max(top, 0); y < std::min(top + text.height(), image.height); ++y) {
            for (int x = std::max(left, 0); x < std::min(left + text.width(), image.width); ++x) {
                const int level = getLevel(static_cast<float>(text(x - left, y - top)) / 255.0F);
                Rgb &pixel = *getPixel(x, y);
                pixel = getMix(pixel, colour, getShare(level));
            }
        }
    }

    [[nodiscard]] Image takeImage() {
        return std::move(image);
    }

private:
    Image image;

    [[nodiscard]] static int getEdge(double at) {
        return static_cast<int>(std::lround(at));
    }

    [[nodiscard]] std::vector<Rgb>::iterator getPixel(int x, int y) {
        return image.pixels.begin() + static_cast<std::ptrdiff_t>(y) * image.width + x;
    }

    void fill(int left, int top, int right, int bottom, Rgb colour) {
        left = std::max(left, 0);
        right = std::min(right, image.width);
        for (int y = std::max(top, 0); y < std::min(bottom, image.height) && left < right; ++y) {
            std::fill(getPixel(left, y), getPixel(right, y), colour);
        }
    }
};

class Frame {
public:
    Frame(const FrameScene &frameScene, double frameZoom)
        : scene(frameScene),
          zoom(std::max(frameZoom, 1.0)),
          view(scene.die, zoom),
          canvas(getPixels(frameSize), getPixels(frameSize), background) {}

    void drawDie() {
        const BBox die = view.getPixels(scene.die);
        canvas.outline(getWidened(die, 1.0), 1, black);
        canvas.outline(getWidened(die, -getPixels(2.0)), getPixels(1.25), dieEdge);
    }

    void drawFences() {
        for (std::size_t i = 0; i < scene.fences.size(); ++i) {
            const Region &region = scene.fences[i];
            const Rgb colour = Rgb::of(fenceColours[i % fenceColours.size()]);
            const Rgb edge = getMix(background, colour, 0.9F);
            for (const BBox &rect : region.rects) {
                canvas.fill(view.getPixels(rect), getMix(background, colour, 0.13F));
                canvas.outline(view.getPixels(rect), 1, edge);
            }
            const Point corner = view.getPixel(region.bounds.lowerLeft);
            canvas.drawText(Point(corner.x + getPixels(3.0), corner.y - getPixels(3.0)),
                            getTextMask(region.name, bodyHeight * zoom), edge);
        }
    }

    void drawRows() {
        for (std::size_t i = 0; i < scene.rows.size(); i += rowLineEvery) {
            const Point start = view.getPixel(Point(scene.die.lowerLeft.x, scene.rows[i]));
            const Point end = view.getPixel(Point(scene.die.upperRight.x, scene.rows[i]));
            canvas.fill(BBox(start, Point(end.x, end.y + 1.0)), rowColour);
        }
    }

    void drawCells(auto &&cells, double minWidth, Rgb fill) {
        constexpr double rimWidth = 0.55;
        constexpr double smallestWithRim = 3.0;
        CoverLayer layer = canvas.getEmptyLayer();
        for (const BBox &cell : cells) {
            BBox box = view.getPixels(cell);
            box.upperRight.x = std::max(box.upperRight.x, box.lowerLeft.x + minWidth);
            const bool hasRim = std::min(box.getWidth(), box.getHeight()) >= smallestWithRim;
            layer.add(box, hasRim ? rimWidth : 0.0);
        }
        canvas.paint(layer, fill);
    }

    void drawDemand(const RoutingDemand &demand) {
        const float top = demand.p99 > 0.0F ? demand.p99 : std::max(demand.peak, 1e-9F);
        for (std::size_t iy = 0; iy < demand.ny; ++iy) {
            for (std::size_t ix = 0; ix < demand.nx; ++ix) {
                const BBox bin =
                    BBox::of(demand.origin.x + static_cast<double>(ix) * demand.binSize,
                             demand.origin.y + static_cast<double>(iy) * demand.binSize,
                             demand.binSize, demand.binSize);
                canvas.fill(view.getPixels(bin), getHeat(demand.at(ix, iy) / top));
            }
        }
        for (const BBox &cell : scene.fixedCells) {
            canvas.outline(view.getPixels(cell), getPixels(0.6),
                           getMix(background, fixedFill, 0.6F));
        }
    }

    void drawHeader(const std::string &heading, const std::string &note, const std::string &value,
                    const std::string &detail) {
        drawText(frameMargin, 14.0, heading, titleHeight, textPrimary);
        drawText(frameMargin, 40.0, note, bodyHeight, textSecondary);
        drawTextEndingAt(frameSize - frameMargin, 14.0, value, titleHeight, textPrimary);
        drawTextEndingAt(frameSize - frameMargin, 40.0, detail, bodyHeight, textSecondary);
    }

    void addLegendText(const std::string &text, double gapAfter) {
        const TextMask mask = getTextMask(text, bodyHeight * zoom);
        canvas.drawText(Point(legendX, getPixels(legendTop)), mask, textSecondary);
        legendX += mask.width() + getPixels(gapAfter);
    }

    void addLegendEntry(Rgb colour, const std::string &label) {
        const double size = getPixels(10.0);
        canvas.fill(BBox::of(legendX, getPixels(legendTop + 1.5), size, size), colour);
        legendX += size + getPixels(7.0);
        addLegendText(label, 22.0);
    }

    void addHeatBar() {
        const int length = getPixels(220.0);
        for (int i = 0; i < length; ++i) {
            canvas.fill(BBox::of(legendX + i, getPixels(legendTop + 2.0), 1.0, getPixels(10.0)),
                        getHeat(static_cast<float>(i) / static_cast<float>(length)));
        }
        legendX += length + getPixels(8.0);
    }

    [[nodiscard]] Image takeImage() {
        return canvas.takeImage();
    }

private:
    static constexpr double titleHeight = 19.0;
    static constexpr double bodyHeight = 13.0;
    static constexpr double legendTop = 68.0;

    const FrameScene &scene;
    double zoom;
    ViewPort view;
    Canvas canvas;
    double legendX = getPixels(frameMargin);

    [[nodiscard]] int getPixels(double length) const {
        return std::max(1, static_cast<int>(std::lround(length * zoom)));
    }

    [[nodiscard]] static BBox getWidened(const BBox &box, double by) {
        return BBox(Point(box.lowerLeft.x - by, box.lowerLeft.y - by),
                    Point(box.upperRight.x + by, box.upperRight.y + by));
    }

    [[nodiscard]] static Rgb getHeat(float scaled) {
        constexpr float heatLevels = 64.0F;
        const float level = std::floor(std::min(scaled, 1.0F) * heatLevels);
        const auto [r, g, b, alpha] = getDemandColour(level / heatLevels);
        return getMix(background, {.r = r, .g = g, .b = b}, static_cast<float>(alpha) / 255.0F);
    }

    void drawText(double x, double y, const std::string &text, double height, Rgb colour) {
        canvas.drawText(Point(getPixels(x), getPixels(y)), getTextMask(text, height * zoom),
                        colour);
    }
    void drawTextEndingAt(double x, double y, const std::string &text, double height, Rgb colour) {
        const TextMask mask = getTextMask(text, height * zoom);
        canvas.drawText(Point(getPixels(x) - mask.width(), getPixels(y)), mask, colour);
    }
};

void addLine(CoverLayer &layer, const Point &from, const Point &to, double thickness) {
    const double slope = (to.y - from.y) / (to.x - from.x);
    for (double x = from.x; x < to.x; x += 1.0) {
        const double length = std::min(1.0, to.x - x);
        const double y = from.y + slope * (x - from.x);
        const auto [low, high] = std::minmax({y, y + slope * length});
        layer.add(BBox(Point(x, low - 0.5 * thickness), Point(x + length, high + 0.5 * thickness)));
    }
}

std::string getDetail(const Snapshot &snapshot) {
    std::string detail;
    if (snapshot.hpwlBefore > 0.0) {
        detail = std::format("{:+.2f}% vs stage input   ",
                             100.0 * (snapshot.hpwl / snapshot.hpwlBefore - 1.0));
    }
    if (snapshot.overflow > 0.0) {
        detail += std::format("overflow {:.1f}%", 100.0 * snapshot.overflow);
    }
    return detail;
}

}  // namespace

std::array<std::uint8_t, 4> getDemandColour(float scaled) {
    constexpr float faintDemand = 0.03F;
    constexpr std::array<std::pair<float, Rgb>, 5> stops{{{0.0F, Rgb::of(0x1f4ed8)},
                                                          {0.35F, Rgb::of(0x1fb58f)},
                                                          {0.6F, Rgb::of(0xe6d22e)},
                                                          {0.8F, Rgb::of(0xf08a24)},
                                                          {1.0F, Rgb::of(0xe52b2b)}}};
    const float value = std::clamp(scaled, 0.0F, 1.0F);
    if (value < faintDemand) {
        return {};
    }
    std::size_t k = 1;
    while (k + 1 < stops.size() && value > stops[k].first) {
        ++k;
    }
    const auto &[low, lowColour] = stops[k - 1];
    const auto &[high, highColour] = stops[k];
    const Rgb colour = getMix(lowColour, highColour, (value - low) / (high - low));
    const auto alpha = std::lround(255.0F * 0.78F * std::pow(value, 0.6F));
    return {colour.r, colour.g, colour.b, static_cast<std::uint8_t>(alpha)};
}

Image drawPlacement(const FrameScene &scene, const CellPositions &cells, const Snapshot &snapshot,
                    double zoom, bool withRows) {
    Frame frame(scene, zoom);
    frame.drawDie();
    frame.drawFences();
    if (withRows) {
        frame.drawRows();
    }
    frame.drawCells(scene.fixedCells, 2.0, fixedFill);
    frame.drawCells(scene.movableCells | std::views::transform([&cells](const FrameCell &cell) {
                        return cells.getBox(cell);
                    }),
                    0.75, movableFill);

    frame.drawHeader(snapshot.heading, snapshot.note, std::format("HPWL {:.4e}", snapshot.hpwl),
                     getDetail(snapshot));
    frame.addLegendEntry(movableFill, "Movable cells " + getGrouped(scene.movableCells.size()));
    if (const std::size_t numFixed = scene.fixedCells.size() - scene.numPads; numFixed > 0) {
        frame.addLegendEntry(fixedFill, "Fixed macros " + getGrouped(numFixed));
    }
    if (scene.numPads > 0) {
        frame.addLegendEntry(fixedFill, "I/O pads " + getGrouped(scene.numPads));
    }
    if (withRows) {
        frame.addLegendEntry(rowColour, "Rows " + getGrouped(scene.rows.size()));
    }
    return frame.takeImage();
}

Image drawDemand(const FrameScene &scene, const RoutingDemand &demand, const Snapshot &snapshot,
                 double zoom) {
    Frame frame(scene, zoom);
    frame.drawDemand(demand);
    frame.drawDie();
    frame.drawHeader("Routing demand - " + snapshot.heading, snapshot.note,
                     std::format("peak {:.2f} nets/bin", demand.peak),
                     std::format("99th pct {:.2f}   mean {:.2f}   grid {}x{}", demand.p99,
                                 demand.mean, demand.nx, demand.ny));
    frame.addLegendText("nets per bin: 0", 8.0);
    frame.addHeatBar();
    frame.addLegendText(std::format("{:.1f} (99th pct)", demand.p99), 0.0);
    return frame.takeImage();
}

Image drawBounds(std::span<const BoundsPoint> curve) {
    constexpr int width = 900;
    constexpr int height = 420;
    constexpr BBox plot(Point(110.0, 50.0), Point(width - 30.0, height - 50.0));
    constexpr double smallText = 14.0;
    constexpr double largeText = 20.0;
    constexpr int gridLines = 4;
    constexpr Rgb ink = Rgb::of(0x282828);
    constexpr Rgb gridColour = Rgb::of(0xe1e1e1);
    constexpr Rgb lowerColour = Rgb::of(0x2471a3);
    constexpr Rgb upperColour = Rgb::of(0xc0392b);

    double highest = 1e-12;
    for (const BoundsPoint &sample : curve) {
        highest = std::max({highest, sample.upper, sample.lower});
    }
    const auto getPlace = [&](std::size_t i, double hpwl) {
        const double steps = static_cast<double>(std::max<std::size_t>(curve.size(), 2) - 1);
        return Point(plot.lowerLeft.x + plot.getWidth() * static_cast<double>(i) / steps,
                     plot.upperRight.y - plot.getHeight() * hpwl / highest);
    };

    Canvas canvas(width, height, white);
    for (int k = 0; k <= gridLines; ++k) {
        const double hpwl = highest * k / gridLines;
        const double y = getPlace(0, hpwl).y;
        canvas.fill(BBox::of(plot.lowerLeft.x, y, plot.getWidth(), 1.0), k == 0 ? ink : gridColour);
        canvas.drawText(Point(8.0, y - 7.0), getTextMask(std::format("{:.3e}", hpwl), smallText),
                        ink);
    }
    canvas.fill(BBox::of(plot.lowerLeft.x, plot.lowerLeft.y, 1.0, plot.getHeight()), ink);
    for (const auto &[bound, colour] : {std::pair(&BoundsPoint::lower, lowerColour),
                                        std::pair(&BoundsPoint::upper, upperColour)}) {
        CoverLayer line = canvas.getEmptyLayer();
        for (std::size_t i = 1; i < curve.size(); ++i) {
            addLine(line, getPlace(i - 1, curve[i - 1].*bound), getPlace(i, curve[i].*bound), 2.0);
        }
        canvas.paint(line, colour);
    }
    canvas.drawText(Point(plot.lowerLeft.x, 14.0),
                    getTextMask("SimPL convergence: HPWL of the lower and upper bounds", largeText),
                    ink);
    canvas.drawText(Point(plot.lowerLeft.x, plot.upperRight.y + 14.0),
                    getTextMask(std::format("iteration (0 .. {})", curve.size() - 1), smallText),
                    ink);
    canvas.drawText(Point(plot.upperRight.x - 150.0, plot.lowerLeft.y + 6.0),
                    getTextMask("lower bound", 16.0), lowerColour);
    canvas.drawText(Point(plot.upperRight.x - 150.0, plot.lowerLeft.y + 26.0),
                    getTextMask("upper bound", 16.0), upperColour);
    return canvas.takeImage();
}

}  // namespace ktplace
