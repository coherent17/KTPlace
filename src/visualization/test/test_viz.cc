// SPDX-License-Identifier: BSD-3-Clause

#define BOOST_TEST_MODULE ktplace_viz
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_graph.h"
#include "visualization/kt_animation.h"
#include "visualization/kt_frameRaster.h"
#include "visualization/kt_frameSvg.h"
#include "visualization/kt_gif.h"
#include "visualization/kt_png.h"
#include "visualization/kt_snapshots.h"
#include "visualization/kt_visualizer.h"

#include <algorithm>
#include <array>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#include <zlib.h>

using namespace ktplace;

namespace {

class ScratchDir {
public:
    explicit ScratchDir(const std::string &name)
        : path(std::filesystem::temp_directory_path() / ("ktplace_test_viz_" + name)) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~ScratchDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    ScratchDir(const ScratchDir &) = delete;
    ScratchDir &operator=(const ScratchDir &) = delete;

    [[nodiscard]] std::filesystem::path getFile(const std::string &name) const {
        return path / name;
    }

private:
    std::filesystem::path path;
};

std::string readAll(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::size_t getCount(const std::string &text, const std::string &what) {
    std::size_t count = 0;
    for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
        ++count;
    }
    return count;
}

void addCell(Graph &graph, const std::string &name, const BBox &box, bool isFixed = false) {
    Vertex &cell = graph.getCell(graph.addCell(name));
    cell.position = box.lowerLeft;
    cell.width = box.getWidth();
    cell.height = box.getHeight();
    cell.isFixed = isFixed;
    cell.isTerminal = isFixed;
}

struct Sample {
    Graph graph;
    std::vector<float> x;
    std::vector<float> y;
    BBox die;

    explicit Sample(Graph source) : graph(std::move(source)), die(getFixedCellBBox(graph)) {
        for (std::size_t v = 0; v < graph.getNumCells(); ++v) {
            x.push_back(static_cast<float>(graph.getCell(v).position.x));
            y.push_back(static_cast<float>(graph.getCell(v).position.y));
        }
    }
    [[nodiscard]] FrameScene getScene(const ConstraintMgr *fences = nullptr) const {
        return {graph, x, y, die, fences};
    }
};

Sample getSample() {
    Graph graph;
    addCell(graph, "fix1", BBox::of(0.0, 0.0, 10.0, 10.0), true);
    addCell(graph, "fix2", BBox::of(90.0, 90.0, 10.0, 10.0), true);
    addCell(graph, "m1", BBox::of(20.0, 20.0, 4.0, 4.0));
    addCell(graph, "m2", BBox::of(40.0, 20.0, 4.0, 4.0));
    addCell(graph, "m3", BBox::of(20.0, 40.0, 4.0, 4.0));
    return Sample(std::move(graph));
}

std::vector<std::uint8_t> getGifDecoded(const std::vector<std::uint8_t> &blocks, int bitsPerPixel) {
    std::vector<bool> bits;
    std::size_t at = 0;
    for (; blocks.at(at) != 0; at += blocks[at] + std::size_t{1}) {
        for (std::size_t i = at + 1; i <= at + blocks[at]; ++i) {
            for (int bit = 0; bit < 8; ++bit) {
                bits.push_back(((blocks.at(i) >> bit) & 1) != 0);
            }
        }
    }
    BOOST_REQUIRE(at + 1 == blocks.size());

    const std::size_t clear = std::size_t{1} << bitsPerPixel;
    std::vector<std::vector<std::uint8_t>> table;
    int width = 0;
    const auto reset = [&] {
        table.assign(clear + 2, {});
        for (std::size_t i = 0; i < clear; ++i) {
            table[i] = {static_cast<std::uint8_t>(i)};
        }
        width = bitsPerPixel + 1;
    };
    reset();
    std::vector<std::uint8_t> out;
    std::vector<std::uint8_t> previous;
    for (std::size_t bit = 0; bit + width <= bits.size();) {
        std::size_t code = 0;
        for (int i = 0; i < width; ++i) {
            code |= static_cast<std::size_t>(bits[bit++]) << i;
        }
        if (code == clear + 1) {
            return out;
        }
        if (code == clear) {
            reset();
            previous.clear();
            continue;
        }
        BOOST_REQUIRE(code <= table.size());
        std::vector<std::uint8_t> entry = code < table.size() ? table[code] : previous;
        if (code == table.size()) {
            entry.push_back(previous.front());
        }
        out.insert(out.end(), entry.begin(), entry.end());
        if (!previous.empty() && table.size() < 4096) {
            previous.push_back(entry.front());
            table.push_back(previous);
            if (table.size() == std::size_t{1} << width && width < 12) {
                ++width;
            }
        }
        previous = std::move(entry);
    }
    BOOST_FAIL("the stream has no end code");
    return out;
}

void writeStills(const ScratchDir &dir, int count, double zoom = 1.0) {
    const Sample sample = getSample();
    for (int i = 0; i < count; ++i) {
        writeFrameRaster(dir.getFile(std::format("stills/frame_{:04}.ppm", i)).string(),
                         sample.getScene(), {}, zoom);
    }
}

VisualizerOptions getAnimOptions(const ScratchDir &dir, std::size_t maxFrames, int blend = 1) {
    VisualizerOptions options;
    options.directory = dir.getFile("").string();
    options.animMaxFrames = maxFrames;
    options.animBlend = blend;
    options.animZoom = 1.0;
    options.congestion = false;
    return options;
}

struct Animator {
    explicit Animator(const VisualizerOptions &options) {
        viz.configure(options);
        viz.beginStage({.stage = "legalize", .subdir = ""});
    }
    ~Animator() {
        viz.reset();
    }
    Animator(const Animator &) = delete;
    Animator &operator=(const Animator &) = delete;

    void record(int count = 1) {
        for (int i = 0; i < count; ++i) {
            viz.frame(sample.graph, sample.x, sample.y, sample.die, nullptr, {});
        }
    }
    [[nodiscard]] bool finish() {
        return viz.finish(sample.graph, sample.die, nullptr, 1.0);
    }

    Sample sample = getSample();
    Visualizer &viz = Visualizer::getInstance();
};

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_viz)

BOOST_AUTO_TEST_CASE(compressed_pixels_decode_to_themselves) {
    for (const int bitsPerPixel : {2, 8}) {
        for (const std::size_t size : {1, 4096, 200000}) {
            std::vector<std::uint8_t> flat(size, 1);
            std::vector<std::uint8_t> noise(size);
            std::uint32_t state = 1;
            for (std::uint8_t &pixel : noise) {
                state = state * 1664525U + 1013904223U;
                pixel = static_cast<std::uint8_t>((state >> 24) & ((1U << bitsPerPixel) - 1U));
            }
            BOOST_TEST((getGifDecoded(gifCompress(flat, bitsPerPixel), bitsPerPixel) == flat));
            BOOST_TEST((getGifDecoded(gifCompress(noise, bitsPerPixel), bitsPerPixel) == noise));
        }
    }
}

BOOST_AUTO_TEST_CASE(a_gif_has_its_size_its_palette_and_a_loop) {
    const ScratchDir dir("gif");
    const GifScreen screen{.width = 300, .height = 2, .palette = std::vector<Rgb>(5)};
    const std::vector frames(2, gifCompress(std::vector<std::uint8_t>(600, 4), 3));
    BOOST_REQUIRE(writeGif(dir.getFile("a.gif").string(), screen, frames, {}));
    const std::string gif = readAll(dir.getFile("a.gif"));
    BOOST_TEST(gif.starts_with(std::string("GIF89a\x2c\x01\x02\x00\xf2", 11)));
    BOOST_TEST(gif.contains("NETSCAPE2.0"));
    BOOST_TEST(gif.back() == '\x3b');
    BOOST_TEST(!writeGif("/proc/self/nonexistent_dir/a.gif", screen, frames, {}));
    BOOST_TEST(!writeGif(dir.getFile("none.gif").string(), screen, {}, {}));
}

BOOST_AUTO_TEST_CASE(a_written_gif_takes_its_stills_with_it) {
    const ScratchDir dir("cleanup");
    std::filesystem::create_directory(dir.getFile("stills"));
    writeStills(dir, 3);
    BOOST_TEST(writeAnimatedGif(dir.getFile("stills"), dir.getFile("a.gif").string(), {}));
    BOOST_TEST(std::filesystem::exists(dir.getFile("a.gif")));
    BOOST_TEST(!std::filesystem::exists(dir.getFile("stills")));
}

BOOST_AUTO_TEST_CASE(stills_that_make_no_gif_are_kept) {
    const ScratchDir dir("kept");
    std::filesystem::create_directory(dir.getFile("stills"));
    BOOST_TEST(!writeAnimatedGif(dir.getFile("stills"), dir.getFile("a.gif").string(), {}));
    writeStills(dir, 2, 2.0);
    writeStills(dir, 1, 1.0);
    BOOST_TEST(!writeAnimatedGif(dir.getFile("stills"), dir.getFile("a.gif").string(), {}));
    BOOST_TEST(std::filesystem::exists(dir.getFile("stills/frame_0001.ppm")));
    BOOST_TEST(!std::filesystem::exists(dir.getFile("a.gif")));
}

BOOST_AUTO_TEST_CASE(the_die_box_falls_back_to_the_movable_cells) {
    BOOST_TEST(getSample().die.upperRight.x == 100.0);
    Graph graph;
    addCell(graph, "m", BBox::of(10.0, 20.0, 4.0, 4.0));
    const BBox box = getFixedCellBBox(graph);
    BOOST_TEST(box.lowerLeft.x == 10.0);
    BOOST_TEST(box.getWidth() == 4.0);
}

BOOST_AUTO_TEST_CASE(an_svg_frame_draws_every_cell_the_rows_and_the_fences) {
    const ScratchDir dir("svg");
    Graph graph;
    addCell(graph, "die", BBox::of(0.0, 0.0, 400.0, 400.0), true);
    for (int i = 0; i < 5000; ++i) {
        addCell(graph, "c" + std::to_string(i), BBox::of(i % 50 * 8.0, i / 50 * 4.0, 8.0, 4.0));
    }
    const Sample sample(std::move(graph));
    ConstraintMgr fences;
    (void)fences.addRegion("f0", {Point(0.0, 0.0), Point(50.0, 50.0)});
    writeFrameSvg(dir.getFile("a.svg").string(), sample.getScene(&fences),
                  {.heading = "", .note = "a note", .hpwl = 5.0, .overflow = 0.5}, 3, 10);
    const std::string svg = readAll(dir.getFile("a.svg"));
    constexpr std::size_t backgroundProgressDieAndFence = 4;
    BOOST_TEST(getCount(svg, "<rect ") == 5001 + backgroundProgressDieAndFence);
    BOOST_TEST(getCount(svg, "<line ") == 13U);
    BOOST_TEST(getCount(svg, "<g ") == getCount(svg, "</g>"));
    for (const char *text : {"a note", "step 3 / 9", "row (100)", ">f0<", "HPWL = 5.0"}) {
        BOOST_TEST(svg.contains(text), text);
    }
}

BOOST_AUTO_TEST_CASE(a_png_written_in_parallel_bands_decodes_to_its_pixels) {
    const ScratchDir dir("png");
    constexpr std::size_t width = 97;
    constexpr std::size_t height = 211;
    std::vector<std::uint8_t> rgb(width * height * 3);
    std::string expected;
    for (std::size_t i = 0; i < rgb.size(); ++i) {
        rgb[i] = static_cast<std::uint8_t>(i * 7 + i / 300);
        if (i % (width * 3) == 0) {
            expected += '\0';
        }
        expected += static_cast<char>(rgb[i]);
    }
    BOOST_REQUIRE(writePng(dir.getFile("a.png").string(), width, height, rgb));

    const std::string png = readAll(dir.getFile("a.png"));
    BOOST_TEST(png.starts_with("\x89PNG"));
    const std::size_t data = png.find("IDAT") + 4;
    std::string raw(expected.size(), ' ');
    uLongf rawSize = raw.size();
    BOOST_REQUIRE(uncompress(reinterpret_cast<Bytef *>(raw.data()), &rawSize,
                             reinterpret_cast<const Bytef *>(png.data() + data),
                             png.find("IEND") - 8 - data) == Z_OK);
    BOOST_TEST((raw == expected));
    BOOST_TEST(!writePng(dir.getFile("none.png").string(), 0, 0, {}));
}

BOOST_AUTO_TEST_CASE(a_legal_row_is_drawn_at_its_true_size) {
    const ScratchDir dir("row");
    constexpr int numCells = 50;
    constexpr int size = 768;
    Graph graph;
    addCell(graph, "die", BBox::of(0.0, 0.0, 400.0, 400.0), true);
    for (int i = 0; i < numCells; ++i) {
        addCell(graph, "c" + std::to_string(i), BBox::of(20.0 + 2.0 * i, 20.0, 2.0, 2.0));
    }
    const Sample sample(std::move(graph));
    writeFrameRaster(dir.getFile("a.ppm").string(), sample.getScene(), {}, 1.0);

    const std::string ppm = readAll(dir.getFile("a.ppm"));
    const std::string header = "P6\n768 768\n255\n";
    BOOST_REQUIRE(ppm.starts_with(header));
    BOOST_REQUIRE(ppm.size() == header.size() + std::size_t{size} * size * 3);
    int first = size;
    int last = -1;
    for (int y = 160; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const std::size_t at = header.size() + static_cast<std::size_t>(y * size + x) * 3;
            const int red = static_cast<unsigned char>(ppm[at]);
            const int blue = static_cast<unsigned char>(ppm[at + 2]);
            if (blue > red + 24) {
                first = std::min(first, x);
                last = std::max(last, x);
            }
        }
    }
    const double expected = 2.0 * numCells * ViewPort(sample.die, 1.0).getScale();
    BOOST_TEST(std::abs(last - first + 1 - expected) <= 3.0);
}

BOOST_AUTO_TEST_CASE(a_visualizer_without_a_directory_draws_nothing) {
    Animator animator({});
    animator.record(3);
    animator.viz.boundsCurve("b", "t", {});
    BOOST_TEST(animator.viz.getFrameCount() == 0U);
    BOOST_TEST(!animator.finish());
}

BOOST_AUTO_TEST_CASE(blending_adds_frames_between_two_placements) {
    const ScratchDir dir("blend");
    Animator animator(getAnimOptions(dir, 20, 3));
    animator.record();
    BOOST_TEST(animator.viz.getFrameCount() == 1U);
    animator.record();
    BOOST_TEST(animator.viz.getFrameCount() == 4U);
}

BOOST_AUTO_TEST_CASE(frames_with_missing_coordinates_are_ignored) {
    const ScratchDir dir("short");
    Animator animator(getAnimOptions(dir, 10));
    animator.sample.x.pop_back();
    animator.record();
    BOOST_TEST(animator.viz.getFrameCount() == 0U);
}

BOOST_AUTO_TEST_CASE(the_budget_and_the_held_back_frames_limit_a_stage) {
    const ScratchDir dir("budget");
    for (const auto &[budget, held, kept] :
         {std::array<std::size_t, 3>{2, 0, 2}, {10, 4, 6}, {8, 1000, 4}, {0, 0, 1}}) {
        Animator animator(getAnimOptions(dir, budget));
        animator.viz.holdBack(held);
        animator.record(12);
        BOOST_TEST(animator.viz.getFrameCount() == kept);
    }
}

BOOST_AUTO_TEST_CASE(an_animation_needs_two_frames) {
    const ScratchDir dir("finish");
    Animator animator(getAnimOptions(dir, 10));
    animator.record();
    BOOST_TEST(!animator.finish());
    animator.record();
    BOOST_TEST(animator.finish());
    BOOST_TEST(readAll(dir.getFile("placement.gif")).starts_with("GIF89a"));
}

BOOST_AUTO_TEST_CASE(replayed_snapshots_draw_what_drawing_directly_does) {
    const FrameInfo first{.note = "first",
                          .series = "LSS",
                          .step = 0,
                          .numSteps = 2,
                          .hpwl = 3.0,
                          .hpwlInitial = 3.0,
                          .overflow = 0.5,
                          .mandatory = true};
    FrameInfo second;
    second.note = "second";
    second.step = 1;
    second.numSteps = 2;
    const std::vector<BoundsPoint> curve{{.upper = 3.0, .lower = 1.0},
                                         {.upper = 2.0, .lower = 1.5}};
    const Sample sample = getSample();
    std::vector<float> moved = sample.x;
    moved[4] += 30.0F;

    const auto getPictures = [&](const ScratchDir &dir, bool isReplayed) {
        VisualizerOptions options = getAnimOptions(dir, 10);
        options.svgFrames = true;
        options.congestion = true;
        options.congestionBins = 16;
        Animator animator(options);
        const std::filesystem::path file = dir.getFile("run.ktsnap");
        SnapshotWriter snapshots(file.string());
        const auto record = [&](auto &sink, auto frame) {
            sink.holdBack(2);
            sink.beginStage({.stage = "simpl", .subdir = "simpl"});
            frame(sample.x, first);
            sink.boundsCurve("bounds", "t", curve);
            sink.holdBack(0);
            sink.beginStage({.stage = "legalize", .subdir = ""});
            frame(moved, second);
        };
        if (isReplayed) {
            record(snapshots, [&](const std::vector<float> &x, const FrameInfo &what) {
                snapshots.frame(x, sample.y, sample.die, false, what);
            });
            snapshots.close();
            BOOST_TEST(replaySnapshots(file.string(), animator.viz, sample.graph, nullptr) == 2U);
        } else {
            record(animator.viz, [&](const std::vector<float> &x, const FrameInfo &what) {
                animator.viz.frame(sample.graph, x, sample.y, sample.die, nullptr, what);
            });
        }
        BOOST_TEST(animator.finish());
        std::map<std::string, std::string> pictures;
        for (const auto &entry : std::filesystem::recursive_directory_iterator(dir.getFile(""))) {
            if (entry.is_regular_file() && entry.path() != file) {
                pictures[std::filesystem::relative(entry.path(), dir.getFile("")).string()] =
                    readAll(entry.path());
            }
        }
        return pictures;
    };
    const auto direct = getPictures(ScratchDir("direct"), false);
    BOOST_TEST(direct.size() == 5U);
    BOOST_TEST((getPictures(ScratchDir("replayed"), true) == direct));
}

BOOST_AUTO_TEST_SUITE_END()
