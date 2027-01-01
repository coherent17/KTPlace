#define BOOST_TEST_MODULE ktplace_viz
#define BOOST_TEST_DYN_LINK

#include "datamodel/kt_constraintMgr.h"
#include "datamodel/kt_dm.h"
#include "datamodel/kt_solution.h"
#include "geometry/kt_geometry.h"
#include "util/kt_configMgr.h"
#include "visualization/kt_animation.h"
#include "visualization/kt_frame.h"
#include "visualization/kt_frameRaster.h"
#include "visualization/kt_frameSvg.h"
#include "visualization/kt_gif.h"
#include "visualization/kt_plotRecorder.h"
#include "visualization/kt_png.h"

#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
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

    [[nodiscard]] std::string getFile(const std::string &name) const {
        return (path / name).string();
    }
    [[nodiscard]] std::set<std::string> getFiles() const {
        std::set<std::string> files;
        for (const auto &entry : std::filesystem::recursive_directory_iterator(path)) {
            if (entry.is_regular_file()) {
                files.insert(std::filesystem::relative(entry.path(), path).generic_string());
            }
        }
        return files;
    }

private:
    std::filesystem::path path;
};

std::string readAll(const std::string &path) {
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

void addCells(ktDM &db, const std::vector<BBox> &boxes, bool isFixed = false) {
    for (const BBox &box : boxes) {
        const std::size_t id =
            db.addCell(std::format("cell{}", db.getNumCells()), box.getWidth(), box.getHeight());
        db.setCellPosition(id, box.lowerLeft);
        db.setCellFixed(id, isFixed);
    }
}

void addRows(ktDM &db, int numRows, double height, double width) {
    for (int row = 0; row < numRows; ++row) {
        (void)db.addSubrow(db.addRow(row * height, height, 1.0, 1.0), 0.0, width);
    }
}

CellPositions getPositions(const ktDM &db) {
    CellPositions cells;
    for (std::size_t id = 0; id < db.getNumCells(); ++id) {
        cells.x.push_back(static_cast<float>(db.getCellPosition(id).x));
        cells.y.push_back(static_cast<float>(db.getCellPosition(id).y));
    }
    return cells;
}

class GifReader {
public:
    explicit GifReader(const std::string &path) : bytes(readAll(path)) {
        BOOST_REQUIRE(takeText(6) == "GIF89a");
        width = takeNumber(2);
        height = takeNumber(2);
        BOOST_TEST(takeNumber(3) == 0xf7U);
        for (Rgb &colour : palette) {
            colour = {.r = takeByte(), .g = takeByte(), .b = takeByte()};
        }
        BOOST_TEST(takeText(3) == "\x21\xff\x0b");
        BOOST_TEST(takeText(11) == "NETSCAPE2.0");
        BOOST_TEST(takeText(5) == std::string_view("\x03\x01\0\0\0", 5));

        std::vector<Rgb> shown(width * height);
        while (bytes.at(at) != '\x3b') {
            BOOST_TEST(takeText(4) == "\x21\xf9\x04\x05");
            delays.push_back(takeNumber(2));
            const std::uint8_t unchanged = takeByte();
            BOOST_TEST(takeText(6) == std::string_view("\0\x2c\0\0\0\0", 6));
            BOOST_TEST(takeNumber(2) == width);
            BOOST_TEST(takeNumber(2) == height);
            BOOST_TEST(takeText(2) == std::string_view("\0\x08", 2));
            const std::vector<std::uint8_t> pixels = getDecoded(takeBlocks());
            BOOST_REQUIRE_EQUAL(pixels.size(), shown.size());
            for (std::size_t i = 0; i < pixels.size(); ++i) {
                shown[i] = pixels[i] == unchanged ? shown[i] : palette[pixels[i]];
            }
            frames.push_back(shown);
        }
        BOOST_TEST(at + 1 == bytes.size());
    }

    [[nodiscard]] static std::vector<std::uint8_t> getDecoded(const std::string &data) {
        constexpr std::size_t clear = 256;
        std::vector<std::vector<std::uint8_t>> table;
        std::vector<std::uint8_t> out;
        std::vector<std::uint8_t> previous;
        std::size_t codeBits = 9;
        for (std::size_t bit = 0; bit + codeBits <= data.size() * 8;) {
            std::size_t code = 0;
            for (std::size_t i = 0; i < codeBits; ++i, ++bit) {
                code |= (static_cast<std::size_t>(data[bit / 8]) >> (bit % 8) & 1U) << i;
            }
            if (code == clear + 1) {
                return out;
            }
            if (code == clear) {
                table.assign(clear + 2, {});
                for (std::size_t i = 0; i < clear; ++i) {
                    table[i] = {static_cast<std::uint8_t>(i)};
                }
                codeBits = 9;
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
                if (table.size() == std::size_t{1} << codeBits && codeBits < 12) {
                    ++codeBits;
                }
            }
            previous = std::move(entry);
        }
        BOOST_FAIL("the stream has no end code");
        return out;
    }

    [[nodiscard]] static std::string getJoined(const std::vector<std::uint8_t> &blocks) {
        std::string data;
        std::size_t at = 0;
        for (; blocks.at(at) != 0; at += blocks[at] + std::size_t{1}) {
            const auto start = blocks.begin() + static_cast<std::ptrdiff_t>(at) + 1;
            data.append(start, start + blocks[at]);
        }
        BOOST_TEST(at + 1 == blocks.size());
        return data;
    }

    std::size_t width = 0;
    std::size_t height = 0;
    std::vector<Rgb> palette = std::vector<Rgb>(256);
    std::vector<std::size_t> delays;
    std::vector<std::vector<Rgb>> frames;

private:
    std::string bytes;
    std::size_t at = 0;

    std::string_view takeText(std::size_t size) {
        BOOST_REQUIRE(at + size <= bytes.size());
        return std::string_view(bytes).substr(std::exchange(at, at + size), size);
    }
    std::uint8_t takeByte() {
        return static_cast<std::uint8_t>(takeText(1).front());
    }
    std::size_t takeNumber(std::size_t numBytes) {
        std::size_t number = 0;
        for (std::size_t i = 0; i < numBytes; ++i) {
            number |= static_cast<std::size_t>(takeByte()) << (8 * i);
        }
        return number;
    }
    std::string takeBlocks() {
        std::string data;
        while (const std::uint8_t size = takeByte()) {
            data += takeText(size);
        }
        return data;
    }
};

class SampleRun {
public:
    explicit SampleRun(const ScratchDir &dir) {
        addCells(db, {BBox::of(0.0, 0.0, 10.0, 10.0), BBox::of(90.0, 90.0, 10.0, 10.0)}, true);
        addCells(db, {BBox::of(20.0, 20.0, 4.0, 4.0), BBox::of(40.0, 20.0, 4.0, 4.0)});
        addRows(db, 25, 4.0, 100.0);
        (void)db.addNet("net");
        (void)db.addPin("cell2", "net", Point(2.0, 2.0));
        (void)db.addPin("cell3", "net", Point(2.0, 2.0));
        setOption("anim_zoom", 1.0);
        setOption("final_zoom", 1.0);
        plots.prepare(dir.getFile("plots"));
    }
    ~SampleRun() {
        ConfigMgr::getInstance().clear();
    }
    SampleRun(const SampleRun &) = delete;
    SampleRun &operator=(const SampleRun &) = delete;

    static void setOption(const std::string &key, OptionValue value) {
        ConfigMgr::getInstance().set(Component::Visualizer, key, std::move(value));
    }

    void place(int numFrames) {
        plots.beginStage("simpl", "Global placement", 0.0);
        for (int i = 0; i < numFrames; ++i) {
            CellPositions cells = getPositions(db);
            cells.x[3] += static_cast<float>(i);
            plots.recordFrame(cells, 20.0 + i, {.note = std::format("step {}", i)});
        }
        const std::vector<BoundsPoint> curve{{.upper = 3.0, .lower = 1.0},
                                             {.upper = 2.0, .lower = 1.5}};
        plots.recordBounds(curve);
    }

    ktDM db;
    PlotRecorder plots;
};

}  // namespace

BOOST_AUTO_TEST_SUITE(ktplace_viz)

BOOST_AUTO_TEST_CASE(compressed_pixels_decode_to_themselves) {
    for (const std::size_t size : {1, 4096, 200000}) {
        const std::vector<std::uint8_t> flat(size, 1);
        std::vector<std::uint8_t> noise(size);
        std::uint32_t state = 1;
        for (std::uint8_t &pixel : noise) {
            state = state * 1664525U + 1013904223U;
            pixel = static_cast<std::uint8_t>(state >> 24);
        }
        for (const std::vector<std::uint8_t> &pixels : {flat, noise}) {
            BOOST_TEST(
                (GifReader::getDecoded(GifReader::getJoined(getGifCompressed(pixels))) == pixels));
        }
    }
}

BOOST_AUTO_TEST_CASE(an_animation_shows_the_frames_it_was_given) {
    const ScratchDir dir("animation");
    constexpr std::size_t numFrames = 40;
    const auto drawFrame = [](std::size_t frame) {
        Image image{.width = 300, .height = 20, .pixels = std::vector<Rgb>(6000)};
        for (std::size_t i = 0; i < image.pixels.size(); ++i) {
            const auto shade = static_cast<std::uint8_t>(i / 30);
            image.pixels[i] =
                i % numFrames == frame ? Rgb::of(0xff0000) : Rgb{.r = shade, .g = shade, .b = 7};
        }
        return image;
    };
    BOOST_REQUIRE(writeAnimation(dir.getFile("a.gif"), numFrames, drawFrame));
    const GifReader gif(dir.getFile("a.gif"));
    BOOST_TEST(gif.width == 300U);
    BOOST_TEST(gif.height == 20U);
    BOOST_REQUIRE_EQUAL(gif.frames.size(), numFrames);
    for (std::size_t frame = 0; frame < numFrames; ++frame) {
        BOOST_TEST((gif.frames[frame] == drawFrame(frame).pixels));
    }
    BOOST_TEST(gif.delays.back() > gif.delays.front());
    BOOST_TEST(!writeAnimation("/proc/self/nonexistent_dir/a.gif", 2, drawFrame));
}

BOOST_AUTO_TEST_CASE(a_rare_colour_that_does_not_fit_the_palette_becomes_its_nearest_neighbour) {
    const ScratchDir dir("palette");
    Image image{.width = 511, .height = 1, .pixels = {}};
    for (std::uint32_t i = 0; i < 510; ++i) {
        image.pixels.push_back(Rgb::of((i / 2) << 16U));
    }
    image.pixels.push_back(Rgb::of(0x640001));
    BOOST_REQUIRE(writeAnimation(dir.getFile("a.gif"), 1, [&image](std::size_t) {
        return image;
    }));
    image.pixels.back() = Rgb::of(0x640000);
    BOOST_TEST((GifReader(dir.getFile("a.gif")).frames.front() == image.pixels));
}

BOOST_AUTO_TEST_CASE(a_png_written_in_parallel_bands_decodes_to_its_pixels) {
    const ScratchDir dir("png");
    Image image{.width = 97, .height = 211, .pixels = {}};
    std::string expected;
    for (std::uint32_t i = 0; i < 97 * 211; ++i) {
        const Rgb colour = Rgb::of(i * 2654435761U);
        image.pixels.push_back(colour);
        expected += i % 97 == 0 ? std::string(1, '\0') : "";
        for (const std::uint8_t channel : {colour.r, colour.g, colour.b}) {
            expected += static_cast<char>(channel);
        }
    }
    BOOST_REQUIRE(writePng(dir.getFile("a.png"), image));
    const std::string png = readAll(dir.getFile("a.png"));
    BOOST_TEST(png.starts_with("\x89PNG"));
    const std::size_t data = png.find("IDAT") + 4;
    std::string raw(expected.size(), ' ');
    uLongf rawSize = raw.size();
    BOOST_REQUIRE(uncompress(reinterpret_cast<Bytef *>(raw.data()), &rawSize,
                             reinterpret_cast<const Bytef *>(png.data() + data),
                             png.find("IEND") - 8 - data) == Z_OK);
    BOOST_TEST((raw == expected));
    BOOST_TEST(!writePng(dir.getFile("none.png"), {}));
}

BOOST_AUTO_TEST_CASE(small_cells_side_by_side_fill_their_area_without_gaps) {
    ktDM db;
    addCells(db, {BBox::of(0.0, 0.0, 400.0, 1.0), BBox::of(0.0, 399.0, 400.0, 1.0)}, true);
    for (int i = 0; i < 400; ++i) {
        addCells(db, {BBox::of(20.0 + i % 100, 200.0 + i / 100, 1.0, 1.0)});
    }
    const FrameScene scene(db);
    const Image image = drawPlacement(scene, getPositions(db), {}, 1.0);
    const BBox filled = ViewPort(scene.die, 1.0).getPixels(BBox::of(20.0, 200.0, 100.0, 4.0));
    const double y = filled.getCenter().y;
    const auto getPixel = [&](double x) {
        return image.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
                            static_cast<std::size_t>(x)];
    };
    const Rgb empty = image.pixels.front();
    const Rgb cell = getPixel(filled.getCenter().x);
    BOOST_TEST((cell != empty));
    for (double x = filled.lowerLeft.x + 1.0; x < filled.upperRight.x - 1.0; x += 1.0) {
        BOOST_TEST((getPixel(x) == cell));
    }
    BOOST_TEST((getPixel(filled.lowerLeft.x - 1.0) == empty));
    BOOST_TEST((getPixel(filled.upperRight.x + 1.0) == empty));
}

BOOST_AUTO_TEST_CASE(an_svg_frame_draws_every_cell_the_rows_and_the_fences) {
    const ScratchDir dir("svg");
    ktDM db;
    addRows(db, 100, 4.0, 400.0);
    addCells(db, {BBox::of(0.0, 0.0, 400.0, 400.0)}, true);
    addCells(db, std::vector<BBox>(5000, BBox::of(8.0, 4.0, 8.0, 4.0)));
    ConstraintMgr fences;
    (void)fences.addRegion("f0", {Point(0.0, 0.0), Point(50.0, 50.0)});
    db.setConstraints(std::move(fences));
    writeFrameSvg(dir.getFile("a.svg"), FrameScene(db), getPositions(db),
                  {.stage = "", .heading = "a stage", .note = "a note", .hpwl = 5.0}, 3, 10);
    const std::string svg = readAll(dir.getFile("a.svg"));
    constexpr std::size_t backgroundProgressDieAndFence = 4;
    BOOST_TEST(getCount(svg, "<rect ") == 5001 + backgroundProgressDieAndFence);
    BOOST_TEST(getCount(svg, "<line ") == 13U);
    BOOST_TEST(getCount(svg, "<g ") == getCount(svg, "</g>"));
    for (const char *text : {"3 / 10   a stage: a note", "row 100", ">f0<", "HPWL = 5.0"}) {
        BOOST_TEST(svg.contains(text), text);
    }
}

BOOST_AUTO_TEST_CASE(a_fence_name_that_leaves_the_picture_is_cut_off) {
    ktDM db;
    addRows(db, 1, 100.0, 100.0);
    ConstraintMgr fences;
    (void)fences.addRegion(std::string(200, 'W'), {Point(90.0, -2.0), Point(100.0, 8.0)});
    db.setConstraints(std::move(fences));
    const Image image = drawPlacement(FrameScene(db), {}, {}, 1.0);
    BOOST_TEST((image.pixels.back() == image.pixels.front()));
}

BOOST_AUTO_TEST_CASE(a_run_leaves_its_pictures_and_nothing_else) {
    const ScratchDir dir("run");
    SampleRun::setOption("svg_frames", 1);
    SampleRun run(dir);
    run.place(3);
    BOOST_TEST(dir.getFiles().contains("plots/snapshots.ktsnap"));
    run.plots.draw(run.db);
    const std::set<std::string> expected{
        "plots/frames/00000_simpl.svg", "plots/frames/00001_simpl.svg",
        "plots/frames/00002_simpl.svg", "plots/frames/00003_final.svg",
        "plots/placement.gif",          "plots/placement.png",
        "plots/routing_demand.gif",     "plots/simpl_convergence.png"};
    BOOST_TEST(dir.getFiles() == expected, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(a_long_run_is_thinned_out_to_the_frame_limit) {
    const ScratchDir dir("limit");
    SampleRun::setOption("anim_max_frames", 7);
    SampleRun run(dir);
    run.place(30);
    run.plots.draw(run.db);
    const GifReader gif(dir.getFile("plots/placement.gif"));
    BOOST_TEST(gif.frames.size() == 7U);
    BOOST_TEST((gif.frames.front() != gif.frames.back()));
}

BOOST_AUTO_TEST_CASE(a_run_without_plots_writes_nothing) {
    const ScratchDir dir("off");
    SampleRun::setOption("plot", 0);
    SampleRun run(dir);
    BOOST_TEST(!run.plots.isRecordingFrames());
    run.place(3);
    run.plots.draw(run.db);
    BOOST_TEST(dir.getFiles().empty());
}

BOOST_AUTO_TEST_SUITE_END()
