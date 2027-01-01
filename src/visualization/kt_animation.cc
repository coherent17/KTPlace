#include "visualization/kt_animation.h"

#include "visualization/kt_frame.h"
#include "visualization/kt_gif.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_pipeline.h>
#include <oneapi/tbb/task_arena.h>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

constexpr int frameDelayCs = 12;
constexpr int lastFrameDelayCs = 96;
constexpr std::size_t maxColours = unchangedPixel;
constexpr std::size_t numKeys = std::size_t{1} << 24;

using Indices = std::vector<std::uint8_t>;
using SharedIndices = std::shared_ptr<const Indices>;

std::uint32_t getKey(Rgb colour) {
    return std::uint32_t{colour.r} << 16U | std::uint32_t{colour.g} << 8U | colour.b;
}

std::vector<Rgb> getCommonColours(std::size_t numFrames, const DrawFrame &drawFrame) {
    constexpr std::size_t maxSamples = 12;
    const std::size_t numSamples = std::min(numFrames, maxSamples);
    std::vector<std::atomic<std::uint32_t>> counts(numKeys);
    tbb::parallel_for(std::size_t{0}, numSamples, [&](std::size_t sample) {
        const Image image = drawFrame((sample + 1) * numFrames / numSamples - 1);
        for (auto run = image.pixels.begin(); run != image.pixels.end();) {
            const auto next = std::find_if(run, image.pixels.end(), [&](Rgb pixel) {
                return pixel != *run;
            });
            counts[getKey(*run)] += static_cast<std::uint32_t>(next - run);
            run = next;
        }
    });
    std::vector<std::uint32_t> keys;
    for (std::uint32_t key = 0; key < numKeys; ++key) {
        if (counts[key] > 0) {
            keys.push_back(key);
        }
    }
    std::ranges::stable_sort(keys, std::ranges::greater{}, [&counts](std::uint32_t key) {
        return counts[key].load();
    });
    std::vector<Rgb> colours;
    for (const std::uint32_t key : keys | std::views::take(maxColours)) {
        colours.push_back(Rgb::of(key));
    }
    return colours;
}

class PaletteIndex {
public:
    explicit PaletteIndex(const std::vector<Rgb> &colours) : palette(colours), known(numKeys) {}

    [[nodiscard]] Indices getIndices(const Image &image) {
        Indices indices(image.pixels.size());
        std::ranges::transform(image.pixels, indices.begin(), [this](Rgb pixel) {
            return getIndex(pixel);
        });
        return indices;
    }

private:
    [[nodiscard]] std::uint8_t getIndex(Rgb colour) {
        std::atomic<std::uint16_t> &entry = known[getKey(colour)];
        std::uint16_t indexPlusOne = entry.load(std::memory_order_relaxed);
        if (indexPlusOne == 0) {
            indexPlusOne = static_cast<std::uint16_t>(getNearest(colour) + 1);
            entry.store(indexPlusOne, std::memory_order_relaxed);
        }
        return static_cast<std::uint8_t>(indexPlusOne - 1);
    }

    [[nodiscard]] std::ptrdiff_t getNearest(Rgb colour) const {
        const auto getDistance = [colour](Rgb other) {
            const int dr = other.r - colour.r;
            const int dg = other.g - colour.g;
            const int db = other.b - colour.b;
            return dr * dr + dg * dg + db * db;
        };
        return std::ranges::min_element(palette, {}, getDistance) - palette.begin();
    }

    const std::vector<Rgb> &palette;
    std::vector<std::atomic<std::uint16_t>> known;
};

}  // namespace

bool writeAnimation(const std::string &path, std::size_t numFrames, const DrawFrame &drawFrame) {
    const std::vector<Rgb> palette = getCommonColours(numFrames, drawFrame);
    PaletteIndex paletteIndex(palette);
    const Image first = drawFrame(0);
    GifWriter gif(path, first.width, first.height, palette);

    std::size_t nextToDraw = 0;
    std::size_t numWritten = 0;
    auto shown = std::make_shared<const Indices>(first.pixels.size(), unchangedPixel);

    const auto chooseFrame = [&](tbb::flow_control &control) {
        if (nextToDraw == numFrames) {
            control.stop();
        }
        return nextToDraw++;
    };
    const auto draw = [&](std::size_t frame) {
        return std::make_shared<const Indices>(paletteIndex.getIndices(drawFrame(frame)));
    };
    const auto pairWithPrevious = [&](const SharedIndices &pixels) {
        return std::pair(std::exchange(shown, pixels), pixels);
    };
    const auto compress = [](const std::pair<SharedIndices, SharedIndices> &frames) {
        const auto &[before, after] = frames;
        Indices changes(after->size());
        std::ranges::transform(*before, *after, changes.begin(),
                               [](std::uint8_t old, std::uint8_t now) {
                                   return old == now ? unchangedPixel : now;
                               });
        return getGifCompressed(changes);
    };
    const auto write = [&](const Indices &compressed) {
        ++numWritten;
        gif.addFrame(compressed, numWritten < numFrames ? frameDelayCs : lastFrameDelayCs);
    };

    using tbb::filter_mode;
    tbb::parallel_pipeline(
        2 * static_cast<std::size_t>(tbb::this_task_arena::max_concurrency()),
        tbb::make_filter<void, std::size_t>(filter_mode::serial_in_order, chooseFrame) &
            tbb::make_filter<std::size_t, SharedIndices>(filter_mode::parallel, draw) &
            tbb::make_filter<SharedIndices, std::pair<SharedIndices, SharedIndices>>(
                filter_mode::serial_in_order, pairWithPrevious) &
            tbb::make_filter<std::pair<SharedIndices, SharedIndices>, Indices>(
                filter_mode::parallel, compress) &
            tbb::make_filter<Indices, void>(filter_mode::serial_in_order, write));
    return gif.finish();
}

}  // namespace ktplace
