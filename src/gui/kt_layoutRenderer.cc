#include "gui/kt_layoutRenderer.h"

#include "datamodel/kt_dm.h"
#include "geometry/kt_geometry.h"
#include "gui/kt_layout.h"
#include "gui/kt_layoutStyle.h"
#include "util/kt_parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <oneapi/tbb/parallel_for.h>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace ktplace::gui {

namespace {

constexpr std::size_t bandHeight = 32;
constexpr double fullCover = 1024.0;
constexpr double fullLight = 256.0 * 1024.0;
constexpr double minBoxPixels = 2.0;
constexpr double minMarkPixels = 3.0;
constexpr float selectedFill = 0.45F;
constexpr float connectedFill = 0.2F;
constexpr float macroOpacity = 0.34F;
constexpr double denseCellOpacity = 0.9;
constexpr double largeCellOpacity = 0.45;
constexpr double minRowPixels = 4.0;
constexpr double longNetShare = 0.1;
constexpr double meanNetLight = 0.25;
constexpr double meanMarkedLight = 0.5;
constexpr std::size_t pinsAlwaysInFull = 32;
constexpr std::array markedLayers{Layer::Connectivity, Layer::Selection};
constexpr double halfBright = 1.3;
constexpr double glow = 0.9;
constexpr double pinsAtFullLight = 4.0;
constexpr double cellOpacityUnderNets = 0.25;
constexpr std::size_t hatchSpacing = 8;
constexpr std::array fenceHues{0x4fb3a5U, 0xb57edcU, 0xd98c5fU, 0x6f9fe8U, 0xa3b859U, 0xd9708fU};
constexpr double heatOpacity = 0.85;
constexpr double coolestOpaque = 0.25;

constexpr Color outside = Color::of(0x0d0f14);
constexpr Color dieColor = Color::of(0x161922);
constexpr Color crowdedColor = Color::of(0xffb454);
constexpr Color white = Color::of(0xffffff);

struct CellLook {
    Color fill;
    Color edge;
    bool isHatched = false;
};

double getOverlap(const Interval &span, std::size_t pixel) {
    const auto at = static_cast<double>(pixel);
    return std::max(0.0, std::min(span.end, at + 1.0) - std::max(span.start, at));
}

BBox getAtLeast(const BBox &box, double pixels) {
    const double addX = 0.5 * std::max(0.0, pixels - box.getWidth());
    const double addY = 0.5 * std::max(0.0, pixels - box.getHeight());
    return BBox(Point(box.lowerLeft.x - addX, box.lowerLeft.y - addY),
                Point(box.upperRight.x + addX, box.upperRight.y + addY));
}

void blend(Color &under, const Color &over, double share) {
    const auto alpha = static_cast<float>(share);
    under.red += alpha * (over.red - under.red);
    under.green += alpha * (over.green - under.green);
    under.blue += alpha * (over.blue - under.blue);
}

Color getMix(Color from, const Color &to, double share) {
    blend(from, to, share);
    return from;
}

CellLook getLookOf(CellKind kind, const Color &color) {
    CellLook look{.fill = color, .edge = color};
    switch (kind) {
        case CellKind::Movable:
        case CellKind::Macro:
        case CellKind::MovableMacro:
            look.fill.alpha = macroOpacity;
            look.isHatched = kind == CellKind::Macro;
            break;
        case CellKind::Pad:
            break;
    }
    return look;
}

std::uint32_t getPacked(const Color &color) {
    const auto getByte = [](float channel) {
        return static_cast<std::uint32_t>(std::clamp(channel, 0.0F, 1.0F) * 255.0F + 0.5F);
    };
    return 0xff000000U | getByte(color.blue) << 16U | getByte(color.green) << 8U |
           getByte(color.red);
}

class BoxLayer {
public:
    void clear(std::size_t imageWidth) {
        width = imageWidth;
        cover.assign(width * bandHeight, 0);
    }
    [[nodiscard]] std::span<const std::uint32_t> getRow(std::size_t row) const {
        return std::span(cover).subspan(row * width, width);
    }

    void addBox(const BBox &box, double weight) {
        const Interval x(std::max(box.lowerLeft.x, 0.0),
                         std::min(box.upperRight.x, static_cast<double>(width)));
        const Interval y(std::max(box.lowerLeft.y, 0.0),
                         std::min(box.upperRight.y, static_cast<double>(bandHeight)));
        if (x.start >= x.end || y.start >= y.end) {
            return;
        }
        const auto first = static_cast<std::size_t>(x.start);
        const auto last = static_cast<std::size_t>(std::ceil(x.end)) - 1;
        for (auto row = static_cast<std::size_t>(y.start); static_cast<double>(row) < y.end;
             ++row) {
            const double share = weight * fullCover * getOverlap(y, row);
            const auto inside = static_cast<std::uint32_t>(share);
            const std::span pixels = std::span(cover).subspan(row * width, width);
            pixels[first] += static_cast<std::uint32_t>(share * getOverlap(x, first));
            for (std::size_t column = first + 1; column < last; ++column) {
                pixels[column] += inside;
            }
            if (last > first) {
                pixels[last] += static_cast<std::uint32_t>(share * getOverlap(x, last));
            }
        }
    }

    void addOutline(const BBox &box, double weight) {
        const auto &[from, to] = box;
        addBox(BBox(from, Point(to.x, from.y + 1.0)), weight);
        addBox(BBox(Point(from.x, to.y - 1.0), to), weight);
        addBox(BBox(Point(from.x, from.y + 1.0), Point(from.x + 1.0, to.y - 1.0)), weight);
        addBox(BBox(Point(to.x - 1.0, from.y + 1.0), Point(to.x, to.y - 1.0)), weight);
    }

private:
    std::size_t width = 0;
    std::vector<std::uint32_t> cover;
};

class LineLayer {
public:
    void clear(std::size_t imageWidth) {
        width = imageWidth;
        light.assign(getStride() * (bandHeight + 2 * margin), 0);
    }
    [[nodiscard]] std::span<const std::uint32_t> getRow(std::size_t row) const {
        return std::span(light).subspan((row + margin) * getStride() + margin, width);
    }

    void addLine(const Point &from, const Point &to, double weight) {
        if (std::max(from.y, to.y) < -1.0 || std::min(from.y, to.y) > bandHeight + 1.0) {
            return;
        }
        const Axis x{.from = from.x, .to = to.x, .size = width, .stride = 1};
        const Axis y{.from = from.y, .to = to.y, .size = bandHeight, .stride = getStride()};
        if (std::abs(to.x - from.x) >= std::abs(to.y - from.y)) {
            addSteps(x, y, weight);
        } else {
            addSteps(y, x, weight);
        }
    }

private:
    struct Axis {
        double from;
        double to;
        std::size_t size;
        std::size_t stride;
    };

    static constexpr std::size_t margin = 3;
    static constexpr double fixedPoint = 65536.0;

    [[nodiscard]] std::size_t getStride() const {
        return width + 2 * margin;
    }

    void addSteps(Axis along, Axis across, double weight) {
        if (along.from > along.to) {
            std::swap(along.from, along.to);
            std::swap(across.from, across.to);
        }
        Interval span(std::max(along.from, 0.0),
                      std::min(along.to, static_cast<double>(along.size)));
        const Interval reach(-1.0, static_cast<double>(across.size) + 1.0);
        double slope = 0.0;
        if (across.from != across.to) {
            slope = (across.to - across.from) / (along.to - along.from);
            const auto [enter, leave] =
                std::minmax({along.from + (reach.start - across.from) / slope,
                             along.from + (reach.end - across.from) / slope});
            span = Interval(std::max(span.start, enter), std::min(span.end, leave));
        } else if (!reach.contains(across.from)) {
            return;
        }
        if (span.start >= span.end) {
            return;
        }
        const auto first = static_cast<std::size_t>(span.start);
        const auto steps = static_cast<std::size_t>(std::ceil(span.end)) - first;
        const double light256 = weight * fullLight / 256.0 * span.getLength();
        const auto amount = static_cast<std::uint32_t>(light256 / static_cast<double>(steps) + 0.5);
        const double start =
            across.from + slope * (static_cast<double>(first) + 0.5 - along.from) - 0.5;
        auto at = static_cast<std::int32_t>((start + margin) * fixedPoint);
        const auto step = static_cast<std::int32_t>(slope * fixedPoint);
        std::size_t pixel = (first + margin) * along.stride;
        for (std::size_t k = 0; k < steps; ++k, pixel += along.stride, at += step) {
            const auto position = static_cast<std::uint32_t>(at);
            const std::size_t lower = pixel + (position >> 16U) * across.stride;
            const std::uint32_t share = (position >> 8U) & 0xffU;
            light[lower] += amount * (256U - share);
            light[lower + across.stride] += amount * share;
        }
    }

    std::size_t width = 0;
    std::vector<std::uint32_t> light;
};

struct MarkedCell {
    std::uint32_t cell = 0;
    float edge = 1.0F;
    float fill = 0.0F;
};

struct MarkedNet {
    std::uint32_t net = 0;
    std::uint32_t startPin = 0;
    float weight = 1.0F;
};

struct Marks {
    std::vector<MarkedCell> cells;
    std::vector<MarkedNet> nets;

    [[nodiscard]] bool empty() const {
        return cells.empty() && nets.empty();
    }
    void clear() {
        cells.clear();
        nets.clear();
    }
};

struct MarkLayers {
    BoxLayer cells;
    LineLayer nets;
};

struct Band {
    BoxLayer cells;
    BoxLayer outlines;
    LineLayer shortNets;
    LineLayer longNets;
    std::array<MarkLayers, markedLayers.size()> marks;
    std::vector<Color> row;
};

struct BandContent {
    std::vector<BBox> cells;
    std::vector<std::uint32_t> shortNets;
    std::vector<std::uint32_t> longNets;
    std::array<Marks, markedLayers.size()> marks;

    void clear() {
        cells.clear();
        shortNets.clear();
        longNets.clear();
        std::ranges::for_each(marks, &Marks::clear);
    }
};

struct Visible {
    std::vector<BandContent> bands;
    double netPixels = 0.0;
};

struct PixelRow {
    std::span<Color> pixels;
    std::size_t y = 0;
};

void paintSpan(const PixelRow &row, const Interval &x, const Color &color, double share) {
    const Interval inside(std::max(x.start, 0.0),
                          std::min(x.end, static_cast<double>(row.pixels.size())));
    for (auto column = static_cast<std::size_t>(inside.start);
         static_cast<double>(column) < inside.end; ++column) {
        blend(row.pixels[column], color, color.alpha * share * getOverlap(inside, column));
    }
}

void paintBox(const PixelRow &row, const BBox &box, const CellLook &look, double opacity = 1.0) {
    const Interval x = box.getX();
    const Interval y = box.getY();
    const double share = opacity * getOverlap(y, row.y);
    if (share <= 0.0) {
        return;
    }
    paintSpan(row, x, look.fill, share);
    if (look.isHatched) {
        const auto first = static_cast<std::size_t>(std::max(0.0, std::ceil(x.start)));
        const auto last =
            std::min(row.pixels.size(), static_cast<std::size_t>(std::max(0.0, std::floor(x.end))));
        for (std::size_t column = first + (hatchSpacing - (first + row.y) % hatchSpacing);
             column < last; column += hatchSpacing) {
            blend(row.pixels[column], look.edge, 0.35 * share);
        }
    }
    const double border = std::min(1.0, 0.25 * std::min(x.getLength(), y.getLength()));
    const double level = opacity * std::max(getOverlap(Interval(y.start, y.start + border), row.y),
                                            getOverlap(Interval(y.end - border, y.end), row.y));
    paintSpan(row, x, look.edge, level);
    paintSpan(row, Interval(x.start, x.start + border), look.edge, share - level);
    paintSpan(row, Interval(x.end - border, x.end), look.edge, share - level);
}

}  // namespace

class LayoutRenderer::Impl {
public:
    explicit Impl(std::shared_ptr<const LayoutGeometry> layout);

    void setMarked(std::span<const std::uint32_t> cells, std::span<const std::uint32_t> nets);
    void draw(const Motion &motion, const Camera &newCamera, const LayoutStyle &newStyle,
              const ImageView &image, std::size_t newNetStride);

    std::shared_ptr<const LayoutFences> layoutFences;
    std::shared_ptr<const HeatMap> heatMap;
    double hottest = 0.0;

private:
    [[nodiscard]] Point getPixel(const Point &place) const {
        return camera.getPixel(place, screen.getCenter());
    }
    [[nodiscard]] BBox getPixels(const BBox &box) const {
        return BBox(getPixel(box.lowerLeft), getPixel(box.upperRight));
    }
    [[nodiscard]] BBox getCellBox(std::size_t cell) const {
        return BBox::of(corner[cell].x, corner[cell].y, geometry->width[cell] * camera.scale,
                        geometry->height[cell] * camera.scale);
    }
    [[nodiscard]] BBox getMarkBox(std::size_t cell) const {
        return getAtLeast(getCellBox(cell), minMarkPixels);
    }
    [[nodiscard]] Point getPin(std::size_t pin) const {
        const NetlistPins &pins = geometry->pins;
        const Point &at = corner[pins.pinCell[pin]];
        return Point(at.x + pins.pinDx[pin] * camera.scale, at.y + pins.pinDy[pin] * camera.scale);
    }
    [[nodiscard]] const CellLook &getLook(CellKind kind) const {
        return looks[static_cast<std::size_t>(kind)];
    }
    [[nodiscard]] bool isShown(CellKind kind) const {
        return style[getLayerOf(kind)].isShown;
    }
    [[nodiscard]] bool isDrawn(const BBox &net) const {
        return net.getHalfPerimeter() >= 1.0 && net.isOverlapping(screen);
    }
    [[nodiscard]] bool hasMarksIn(std::size_t m) const {
        return style[markedLayers[m]].isShown && !marks[m].empty();
    }

    template <typename Body>
    void forEachBand(const BBox &box, Body body) const;
    template <typename Body>
    void collect(std::size_t count, Body body);
    template <typename AddNet>
    double collectNets(std::size_t count, AddNet addNet);
    void findCells();
    void findNets();
    void findMarks(std::size_t m);
    [[nodiscard]] Marks getMarks(std::span<const std::uint32_t> nets,
                                 const std::vector<bool> &isSelected) const;

    void addNet(LineLayer &layer, std::uint32_t net, const Point &start, double weight,
                double bottom) const;
    void fill(Band &band, std::size_t b) const;
    void paintBand(std::size_t b, const ImageView &image);
    void paintBackground(const PixelRow &row) const;
    void paintBoxes(const PixelRow &row, std::span<const std::uint32_t> boxes) const;
    void paintCells(const PixelRow &row, std::span<const std::uint32_t> cover,
                    std::span<const std::uint32_t> outline) const;
    void paintHeat(const PixelRow &row) const;
    void paintNets(const PixelRow &row, std::span<const std::uint32_t> shortLight,
                   std::span<const std::uint32_t> longLight) const;
    void paintMarks(const PixelRow &row, const Color &color, std::span<const std::uint32_t> amount,
                    double full) const;

    std::shared_ptr<const LayoutGeometry> geometry;
    std::vector<std::uint32_t> standardCells;
    std::vector<std::uint32_t> lowerBoxes;
    std::vector<std::uint32_t> upperBoxes;
    double rowHeight = 1.0;

    LayoutStyle style;
    std::array<CellLook, cellKinds.size()> looks;
    Camera camera;
    BBox screen;
    std::size_t numBands = 0;
    double outlineWeight = 0.0;
    double netWeight = 0.0;
    std::size_t netStride = 1;
    std::array<Marks, markedLayers.size()> marks;
    std::array<double, markedLayers.size()> markWeight{};
    std::vector<Point> corner;
    std::vector<Point> hub;
    tbb::enumerable_thread_specific<Visible> visible;
    tbb::enumerable_thread_specific<Band> bands;
};

LayoutRenderer::Impl::Impl(std::shared_ptr<const LayoutGeometry> layout)
    : geometry(std::move(layout)),
      corner(geometry->width.size()),
      hub(geometry->pins.getNumNets()) {
    std::vector<std::uint32_t> boxes;
    for (std::uint32_t c = 0; c < geometry->kind.size(); ++c) {
        (geometry->kind[c] == CellKind::Movable ? standardCells : boxes).push_back(c);
    }
    std::ranges::stable_sort(boxes, std::ranges::greater{}, [this](std::uint32_t c) {
        return geometry->width[c] * geometry->height[c];
    });
    for (const std::uint32_t c : boxes) {
        (geometry->kind[c] == CellKind::Macro ? lowerBoxes : upperBoxes).push_back(c);
    }
    if (!geometry->rows.empty()) {
        rowHeight = geometry->rows.front().getHeight();
    }
}

template <typename Body>
void LayoutRenderer::Impl::forEachBand(const BBox &box, Body body) const {
    const double top = std::min(box.upperRight.y, screen.upperRight.y - 1.0);
    const auto last = static_cast<std::size_t>(std::max(top, 0.0)) / bandHeight;
    for (auto b = static_cast<std::size_t>(std::max(box.lowerLeft.y, 0.0)) / bandHeight; b <= last;
         ++b) {
        body(b);
    }
}

template <typename Body>
void LayoutRenderer::Impl::collect(std::size_t count, Body body) {
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, count, parallelGrain),
                      [&](const tbb::blocked_range<std::size_t> &range) {
                          Visible &part = visible.local();
                          part.bands.resize(numBands);
                          for (std::size_t i = range.begin(); i < range.end(); ++i) {
                              body(i, part);
                          }
                      });
}

template <typename AddNet>
double LayoutRenderer::Impl::collectNets(std::size_t count, AddNet addNet) {
    for (Visible &part : visible) {
        part.netPixels = 0.0;
    }
    collect(count, [&](std::size_t k, Visible &part) {
        part.netPixels += addNet(k, part);
    });
    double netPixels = 1.0;
    for (const Visible &part : visible) {
        netPixels += part.netPixels;
    }
    return getPixels(geometry->die).getIntersection(screen).getArea() / netPixels;
}

void LayoutRenderer::Impl::findCells() {
    if (isShown(CellKind::Movable)) {
        collect(standardCells.size(), [&](std::size_t k, Visible &part) {
            const BBox box = getCellBox(standardCells[k]);
            if (box.isOverlapping(screen)) {
                forEachBand(box, [&](std::size_t b) {
                    part.bands[b].cells.push_back(box);
                });
            }
        });
    }
}

void LayoutRenderer::Impl::findNets() {
    if (!style.showsNets()) {
        return;
    }
    const double longNet = longNetShare * camera.scale * geometry->die.getHalfPerimeter();
    const double room = collectNets(hub.size() / netStride, [&](std::size_t k, Visible &part) {
        const auto net = static_cast<std::uint32_t>(k * netStride);
        const auto pins = geometry->pins.getPinsOf(net);
        BBox box = BBox::getEmpty();
        Point sum;
        for (const std::uint32_t pin : pins) {
            const Point at = getPin(pin);
            box.extend(at);
            sum = Point(sum.x + at.x, sum.y + at.y);
        }
        const bool isLong = box.getHalfPerimeter() > longNet;
        if (!isDrawn(box) || !style[isLong ? Layer::LongNets : Layer::ShortNets].isShown) {
            return 0.0;
        }
        const auto count = static_cast<double>(pins.size());
        hub[net] = pins.size() == 2 ? getPin(pins.front()) : Point(sum.x / count, sum.y / count);
        forEachBand(box, [&](std::size_t b) {
            (isLong ? part.bands[b].longNets : part.bands[b].shortNets).push_back(net);
        });
        return box.getIntersection(screen).getHalfPerimeter();
    });
    netWeight = std::min(1.0, meanNetLight * room);
}

void LayoutRenderer::Impl::findMarks(std::size_t m) {
    if (!hasMarksIn(m)) {
        return;
    }
    const auto &[cells, nets] = marks[m];
    collect(cells.size(), [&, &cells = cells](std::size_t k, Visible &part) {
        const BBox box = getMarkBox(cells[k].cell);
        if (box.isOverlapping(screen)) {
            forEachBand(box, [&](std::size_t b) {
                part.bands[b].marks[m].cells.push_back(cells[k]);
            });
        }
    });
    const double room = collectNets(nets.size(), [&, &nets = nets](std::size_t k, Visible &part) {
        const auto pins = geometry->pins.getPinsOf(nets[k].net);
        BBox box = BBox::getEmpty();
        for (const std::uint32_t pin : pins) {
            box.extend(getPin(pin));
        }
        if (!isDrawn(box)) {
            return 0.0;
        }
        forEachBand(box, [&](std::size_t b) {
            part.bands[b].marks[m].nets.push_back(nets[k]);
        });
        return 0.5 * nets[k].weight * static_cast<double>(pins.size() - 1) *
               box.getIntersection(screen).getHalfPerimeter();
    });
    markWeight[m] = std::min(1.0, meanMarkedLight * room);
}

void LayoutRenderer::Impl::addNet(LineLayer &layer, std::uint32_t net, const Point &start,
                                  double weight, double bottom) const {
    const Point from(start.x, start.y - bottom);
    for (const std::uint32_t pin : geometry->pins.getPinsOf(net)) {
        const Point to = getPin(pin);
        layer.addLine(from, Point(to.x, to.y - bottom), weight);
    }
}

void LayoutRenderer::Impl::fill(Band &band, std::size_t b) const {
    const auto width = static_cast<std::size_t>(screen.getWidth());
    const auto bottom = static_cast<double>(b * bandHeight);
    const auto getInBand = [bottom](const BBox &box) {
        return BBox(Point(box.lowerLeft.x, box.lowerLeft.y - bottom),
                    Point(box.upperRight.x, box.upperRight.y - bottom));
    };
    band.row.resize(width);
    band.cells.clear(width);
    band.outlines.clear(width);
    if (style.showsNets()) {
        band.shortNets.clear(width);
        band.longNets.clear(width);
    }
    for (std::size_t m = 0; m < marks.size(); ++m) {
        if (hasMarksIn(m)) {
            band.marks[m].cells.clear(width);
            band.marks[m].nets.clear(width);
        }
    }
    for (const Visible &part : visible) {
        const BandContent &content = part.bands[b];
        for (const BBox &cell : content.cells) {
            const BBox box = getInBand(cell);
            band.cells.addBox(box, 1.0);
            if (outlineWeight > 0.0) {
                band.outlines.addOutline(box, outlineWeight);
            }
        }
        const auto getWeight = [this](std::uint32_t net) {
            const auto numPins = static_cast<double>(geometry->pins.getPinsOf(net).size());
            return netWeight * std::min(1.0, pinsAtFullLight / numPins);
        };
        for (const std::uint32_t net : content.shortNets) {
            addNet(band.shortNets, net, hub[net], getWeight(net), bottom);
        }
        for (const std::uint32_t net : content.longNets) {
            addNet(band.longNets, net, hub[net], getWeight(net), bottom);
        }
        for (std::size_t m = 0; m < marks.size(); ++m) {
            for (const MarkedCell &marked : content.marks[m].cells) {
                const BBox box = getInBand(getMarkBox(marked.cell));
                band.marks[m].cells.addBox(box, marked.fill);
                band.marks[m].cells.addOutline(box, marked.edge);
            }
            for (const MarkedNet &marked : content.marks[m].nets) {
                addNet(band.marks[m].nets, marked.net, getPin(marked.startPin),
                       markWeight[m] * marked.weight, bottom);
            }
        }
    }
}

void LayoutRenderer::Impl::paintBackground(const PixelRow &row) const {
    std::ranges::fill(row.pixels, outside);
    const BBox die = getPixels(geometry->die);
    paintSpan(row, die.getX(), dieColor, getOverlap(die.getY(), row.y));
    const double rowPixels = rowHeight * camera.scale;
    if (style[Layer::Rows].isShown && rowPixels > minRowPixels) {
        const double below =
            camera.getPlace(Point(0.0, static_cast<double>(row.y)), screen.getCenter()).y;
        const double above = below + 1.0 / camera.scale;
        const auto getBottom = [](const BBox &line) {
            return line.lowerLeft.y;
        };
        for (const BBox &line : std::ranges::subrange(
                 std::ranges::lower_bound(geometry->rows, below, {}, getBottom),
                 std::ranges::lower_bound(geometry->rows, above, {}, getBottom))) {
            paintSpan(row, getPixels(line).getX(), style[Layer::Rows].color,
                      std::min(1.0, rowPixels / minRowPixels - 1.0));
        }
    }
    if (style[Layer::Fences].isShown && layoutFences) {
        for (std::size_t f = 0; f < layoutFences->regions.size(); ++f) {
            const std::uint32_t hue = fenceHues[f % fenceHues.size()];
            for (const BBox &rect : layoutFences->regions[f].rects) {
                paintBox(row, getPixels(rect),
                         {.fill = Color::of(hue, 0.14F), .edge = Color::of(hue, 0.8F)});
            }
        }
    }
}

void LayoutRenderer::Impl::paintBoxes(const PixelRow &row,
                                      std::span<const std::uint32_t> boxes) const {
    const double opacity = style.showsNets() ? cellOpacityUnderNets : 1.0;
    for (const std::uint32_t c : boxes) {
        paintBox(row, getAtLeast(getCellBox(c), minBoxPixels), getLook(geometry->kind[c]), opacity);
    }
}

void LayoutRenderer::Impl::paintCells(const PixelRow &row, std::span<const std::uint32_t> cover,
                                      std::span<const std::uint32_t> outline) const {
    const CellLook &look = getLook(CellKind::Movable);
    const double opacity = std::lerp(denseCellOpacity, largeCellOpacity, outlineWeight) *
                           (style.showsNets() ? cellOpacityUnderNets : 1.0);
    for (std::size_t column = 0; column < row.pixels.size(); ++column) {
        if (cover[column] == 0) {
            continue;
        }
        const double depth = cover[column] / fullCover;
        if (depth <= 1.0) {
            blend(row.pixels[column], look.fill, depth * opacity);
        } else {
            const double crowding = std::min(1.0, std::log2(depth) / 5.0);
            blend(row.pixels[column], getMix(look.fill, crowdedColor, crowding), opacity);
        }
        if (outline[column] != 0) {
            blend(row.pixels[column], look.edge, 0.8 * std::min(1.0, outline[column] / fullCover));
        }
    }
}

void LayoutRenderer::Impl::paintHeat(const PixelRow &row) const {
    const BBox die = getPixels(geometry->die);
    const double opacity = heatOpacity * getOverlap(die.getY(), row.y);
    if (style.heat == Heat::None || !heatMap || hottest <= 0.0 || opacity <= 0.0) {
        return;
    }
    const auto getBin = [](double at, std::size_t size) {
        const double inside = std::clamp(at - 0.5, 0.0, static_cast<double>(size) - 1.001);
        const auto bin = static_cast<std::size_t>(inside);
        return std::pair(bin, inside - static_cast<double>(bin));
    };
    const auto getPlace = [&](std::size_t column) {
        return camera.getPlace(
            Point(static_cast<double>(column) + 0.5, static_cast<double>(row.y) + 0.5),
            screen.getCenter());
    };
    const auto [lower, upward] = getBin(heatMap->getBin(getPlace(0)).y, heatMap->ny);
    for (std::size_t column = 0; column < row.pixels.size(); ++column) {
        const double share = opacity * getOverlap(die.getX(), column);
        if (share <= 0.0) {
            continue;
        }
        const auto [left, rightward] = getBin(heatMap->getBin(getPlace(column)).x, heatMap->nx);
        const auto getAt = [&, left = left, rightward = rightward](std::size_t iy) {
            return std::lerp(static_cast<double>(heatMap->at(left, iy)),
                             static_cast<double>(heatMap->at(left + 1, iy)), rightward);
        };
        const double heat =
            std::min(0.999, std::lerp(getAt(lower), getAt(lower + 1), upward) / hottest);
        const double level = heat * static_cast<double>(heatColors.size() - 1);
        const auto step = static_cast<std::size_t>(level);
        blend(row.pixels[column],
              getMix(heatColors[step], heatColors[step + 1], level - static_cast<double>(step)),
              share * std::min(1.0, heat / coolestOpaque));
    }
}

void LayoutRenderer::Impl::paintNets(const PixelRow &row, std::span<const std::uint32_t> shortLight,
                                     std::span<const std::uint32_t> longLight) const {
    const Color &shortColor = style[Layer::ShortNets].color;
    const Color &longColor = style[Layer::LongNets].color;
    for (std::size_t column = 0; column < row.pixels.size(); ++column) {
        const std::uint32_t light = shortLight[column] + longLight[column];
        if (light == 0) {
            continue;
        }
        const double amount = light / fullLight;
        const double share = std::sqrt(amount / (halfBright + amount));
        const Color color =
            getMix(shortColor, longColor, static_cast<double>(longLight[column]) / light);
        blend(row.pixels[column], getMix(color, white, glow * share * share * share), share);
    }
}

void LayoutRenderer::Impl::paintMarks(const PixelRow &row, const Color &color,
                                      std::span<const std::uint32_t> amount, double full) const {
    for (std::size_t column = 0; column < row.pixels.size(); ++column) {
        if (amount[column] != 0) {
            blend(row.pixels[column], color, std::min(1.0, amount[column] / full));
        }
    }
}

void LayoutRenderer::Impl::paintBand(std::size_t b, const ImageView &image) {
    Band &band = bands.local();
    fill(band, b);
    const std::size_t bottom = b * bandHeight;
    const std::size_t numRows = std::min(bandHeight, image.height - bottom);
    const Interval y(static_cast<double>(bottom) - minBoxPixels,
                     static_cast<double>(bottom + numRows) + minBoxPixels);
    const auto getTouching = [&](std::span<const std::uint32_t> boxes) {
        std::vector<std::uint32_t> touching;
        std::ranges::copy_if(boxes, std::back_inserter(touching), [&](std::uint32_t c) {
            return isShown(geometry->kind[c]) &&
                   getCellBox(c).isOverlapping(
                       BBox(Point(-minBoxPixels, y.start),
                            Point(screen.upperRight.x + minBoxPixels, y.end)));
        });
        return touching;
    };
    const std::vector<std::uint32_t> below = getTouching(lowerBoxes);
    const std::vector<std::uint32_t> above = getTouching(upperBoxes);
    for (std::size_t line = 0; line < numRows; ++line) {
        const PixelRow row{.pixels = band.row, .y = bottom + line};
        paintBackground(row);
        paintBoxes(row, below);
        if (isShown(CellKind::Movable)) {
            paintCells(row, band.cells.getRow(line), band.outlines.getRow(line));
        }
        paintBoxes(row, above);
        paintHeat(row);
        if (style.showsNets()) {
            paintNets(row, band.shortNets.getRow(line), band.longNets.getRow(line));
        }
        for (std::size_t m = 0; m < marks.size(); ++m) {
            if (hasMarksIn(m)) {
                const Color &color = style[markedLayers[m]].color;
                paintMarks(row, color, band.marks[m].cells.getRow(line), fullCover);
                paintMarks(row, color, band.marks[m].nets.getRow(line), fullLight);
            }
        }
        std::ranges::transform(band.row, image.pixels.subspan(row.y * image.width).begin(),
                               getPacked);
    }
}

void LayoutRenderer::Impl::setMarked(std::span<const std::uint32_t> cells,
                                     std::span<const std::uint32_t> nets) {
    std::vector<bool> isSelected(geometry->width.size());
    for (const std::uint32_t c : cells) {
        isSelected[c] = true;
    }
    auto &[connectivity, selection] = marks;
    connectivity = getMarks(geometry->getNetsOf(cells), isSelected);
    selection = getMarks(nets, isSelected);
    for (const std::uint32_t c : cells) {
        selection.cells.push_back({.cell = c, .fill = selectedFill});
    }
}

Marks LayoutRenderer::Impl::getMarks(std::span<const std::uint32_t> nets,
                                     const std::vector<bool> &isSelected) const {
    if (nets.empty()) {
        return {};
    }
    const NetlistPins &pins = geometry->pins;
    std::vector<std::size_t> numPins;
    for (const std::uint32_t net : nets) {
        numPins.push_back(pins.getPinsOf(net).size());
    }
    const auto middle = numPins.begin() + std::ssize(numPins) / 2;
    std::ranges::nth_element(numPins, middle);
    const auto pinsInFull = static_cast<float>(std::max(pinsAlwaysInFull, *middle));

    Marks found;
    std::vector<float> strongest(isSelected.size());
    for (const std::uint32_t net : nets) {
        const auto all = pins.getPinsOf(net);
        const auto start = std::ranges::find_if(all, [&](std::uint32_t pin) {
            return isSelected[pins.pinCell[pin]];
        });
        const float weight = std::min(1.0F, pinsInFull / static_cast<float>(all.size()));
        found.nets.push_back({.net = net,
                              .startPin = start == all.end() ? pins.netPinStart[net] : *start,
                              .weight = weight});
        for (const std::uint32_t pin : all) {
            float &strength = strongest[pins.pinCell[pin]];
            strength = std::max(strength, weight);
        }
    }
    for (std::uint32_t c = 0; c < strongest.size(); ++c) {
        if (const float strength = strongest[c]; strength > 0.0F && !isSelected[c]) {
            found.cells.push_back({.cell = c, .edge = strength, .fill = connectedFill * strength});
        }
    }
    return found;
}

void LayoutRenderer::Impl::draw(const Motion &motion, const Camera &newCamera,
                                const LayoutStyle &newStyle, const ImageView &image,
                                std::size_t newNetStride) {
    style = newStyle;
    for (const CellKind kind : cellKinds) {
        looks[static_cast<std::size_t>(kind)] = getLookOf(kind, style[getLayerOf(kind)].color);
    }
    netStride = newNetStride;
    camera = newCamera;
    screen =
        BBox::of(0.0, 0.0, static_cast<double>(image.width), static_cast<double>(image.height));
    outlineWeight = std::clamp((rowHeight * camera.scale - 4.0) / 6.0, 0.0, 1.0);
    numBands = (image.height + bandHeight - 1) / bandHeight;
    for (Visible &part : visible) {
        part.bands.resize(numBands);
        std::ranges::for_each(part.bands, &BandContent::clear);
    }
    parallelFor(corner.size(), [&](std::size_t c) {
        corner[c] = getPixel(Point(std::lerp(motion.fromX[c], motion.toX[c], motion.progress),
                                   std::lerp(motion.fromY[c], motion.toY[c], motion.progress)));
    });
    findCells();
    findNets();
    for (std::size_t m = 0; m < marks.size(); ++m) {
        findMarks(m);
    }
    tbb::parallel_for(std::size_t{0}, numBands, [&](std::size_t b) {
        paintBand(b, image);
    });
}

LayoutRenderer::LayoutRenderer(std::shared_ptr<const LayoutGeometry> geometry)
    : pImpl(std::make_unique<Impl>(std::move(geometry))) {}

LayoutRenderer::~LayoutRenderer() = default;

void LayoutRenderer::setFences(std::shared_ptr<const LayoutFences> fences) {
    pImpl->layoutFences = std::move(fences);
}

void LayoutRenderer::setMarked(std::span<const std::uint32_t> cells,
                               std::span<const std::uint32_t> nets) {
    pImpl->setMarked(cells, nets);
}

void LayoutRenderer::setHeatMap(std::shared_ptr<const HeatMap> map, double hottest) {
    pImpl->heatMap = std::move(map);
    pImpl->hottest = hottest;
}

void LayoutRenderer::draw(const Motion &motion, const Camera &camera, const LayoutStyle &style,
                          const ImageView &image, std::size_t netStride) {
    pImpl->draw(motion, camera, style, image, netStride);
}

}  // namespace ktplace::gui
