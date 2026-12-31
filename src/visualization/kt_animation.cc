#include "visualization/kt_animation.h"

#include "visualization/kt_gif.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <oneapi/tbb/enumerable_thread_specific.h>
#include <oneapi/tbb/parallel_for.h>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

constexpr std::size_t maxPalette = 256;
constexpr std::size_t numColours = std::size_t{1} << 24;

using ColourKey = std::uint32_t;
using ColourCounts = std::map<ColourKey, std::uint32_t>;

Rgb getColour(ColourKey key) {
    return {.r = static_cast<std::uint8_t>(key >> 16),
            .g = static_cast<std::uint8_t>(key >> 8),
            .b = static_cast<std::uint8_t>(key)};
}

struct Still {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgb;

    [[nodiscard]] std::size_t getNumPixels() const {
        return rgb.size() / 3;
    }
    [[nodiscard]] ColourKey getKey(std::size_t pixel) const {
        const std::uint8_t *at = rgb.data() + 3 * pixel;
        return static_cast<ColourKey>(at[0]) << 16 | static_cast<ColourKey>(at[1]) << 8 | at[2];
    }
};

std::optional<Still> readStill(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    std::string magic;
    Still still;
    int maxValue = 0;
    if (!(in >> magic >> still.width >> still.height >> maxValue) || magic != "P6" ||
        maxValue != 255 || still.width <= 0 || still.height <= 0) {
        return std::nullopt;
    }
    in.get();
    still.rgb.resize(static_cast<std::size_t>(still.width) * still.height * 3);
    in.read(reinterpret_cast<char *>(still.rgb.data()),
            static_cast<std::streamsize>(still.rgb.size()));
    return in ? std::optional(std::move(still)) : std::nullopt;
}

std::vector<std::filesystem::path> getStills(const std::filesystem::path &dir) {
    std::vector<std::filesystem::path> stills;
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator(dir, error)) {
        if (entry.path().filename().string().starts_with("frame_") &&
            entry.path().extension() == ".ppm") {
            stills.push_back(entry.path());
        }
    }
    std::ranges::stable_sort(stills);
    return stills;
}

class ColourSet {
public:
    bool insert(ColourKey key) {
        std::uint64_t &word = words[key >> 6];
        const std::uint64_t bit = std::uint64_t{1} << (key & 63U);
        return (std::exchange(word, word | bit) & bit) == 0;
    }
    void erase(std::span<const ColourKey> keys) {
        for (const ColourKey key : keys) {
            words[key >> 6] = 0;
        }
    }

private:
    std::vector<std::uint64_t> words = std::vector<std::uint64_t>(numColours / 64, 0);
};

struct StillColours {
    int width = 0;
    int height = 0;
    std::vector<ColourKey> distinct;
    ColourCounts sampled;
};

std::vector<ColourKey> getDistinct(const Still &still, ColourSet &seen) {
    std::vector<ColourKey> distinct;
    ColourKey last = numColours;
    for (std::size_t i = 0; i < still.getNumPixels(); ++i) {
        const ColourKey key = still.getKey(i);
        if (key != last && seen.insert(key)) {
            distinct.push_back(key);
        }
        last = key;
    }
    seen.erase(distinct);
    return distinct;
}

ColourCounts getSample(const Still &still) {
    constexpr std::size_t stride = 5;
    std::vector<ColourKey> keys;
    keys.reserve(still.getNumPixels() / stride + 1);
    for (std::size_t i = 0; i < still.getNumPixels(); i += stride) {
        keys.push_back(still.getKey(i));
    }
    std::ranges::sort(keys);
    ColourCounts counts;
    for (auto first = keys.begin(); first != keys.end();) {
        const auto last = std::upper_bound(first, keys.end(), *first);
        counts.emplace_hint(counts.end(), *first, static_cast<std::uint32_t>(last - first));
        first = last;
    }
    return counts;
}

std::vector<StillColours> getColours(const std::vector<std::filesystem::path> &stills) {
    constexpr std::size_t sampledEvery = 3;
    std::vector<StillColours> colours(stills.size());
    tbb::enumerable_thread_specific<ColourSet> seen;
    tbb::parallel_for(std::size_t{0}, stills.size(), [&](std::size_t i) {
        if (const std::optional<Still> still = readStill(stills[i])) {
            colours[i] = {.width = still->width,
                          .height = still->height,
                          .distinct = getDistinct(*still, seen.local()),
                          .sampled = i % sampledEvery == 0 ? getSample(*still) : ColourCounts{}};
        }
    });
    return colours;
}

struct WeightedColour {
    Rgb colour;
    std::uint32_t count = 0;
};

using Channel = std::uint8_t Rgb::*;

struct ColourBox {
    std::vector<WeightedColour> entries;
    Channel longest = &Rgb::r;
    double score = 0.0;

    explicit ColourBox(std::vector<WeightedColour> colours) : entries(std::move(colours)) {
        int longestSpan = 0;
        for (const Channel channel : {&Rgb::r, &Rgb::g, &Rgb::b}) {
            const auto [lo, hi] = std::ranges::minmax(
                entries | std::views::transform([channel](const WeightedColour &entry) {
                    return entry.colour.*channel;
                }));
            if (hi - lo > longestSpan) {
                longestSpan = hi - lo;
                longest = channel;
            }
        }
        score = static_cast<double>(longestSpan) * static_cast<double>(entries.size());
    }

    [[nodiscard]] ColourBox splitUpperHalf() {
        std::ranges::stable_sort(entries, {}, [this](const WeightedColour &entry) {
            return entry.colour.*longest;
        });
        const auto middle = entries.begin() + static_cast<std::ptrdiff_t>(entries.size() / 2);
        ColourBox upper(std::vector<WeightedColour>(middle, entries.end()));
        *this = ColourBox(std::vector<WeightedColour>(entries.begin(), middle));
        return upper;
    }

    [[nodiscard]] Rgb getMean() const {
        const auto getChannelMean = [this](Channel channel) {
            double sum = 0.0;
            double weight = 0.0;
            for (const WeightedColour &entry : entries) {
                sum += static_cast<double>(entry.count) * (entry.colour.*channel);
                weight += entry.count;
            }
            return static_cast<std::uint8_t>(std::lround(sum / weight));
        };
        return {.r = getChannelMean(&Rgb::r),
                .g = getChannelMean(&Rgb::g),
                .b = getChannelMean(&Rgb::b)};
    }
};

void addColour(std::vector<Rgb> &palette, Rgb colour) {
    if (palette.size() < maxPalette && std::ranges::find(palette, colour) == palette.end()) {
        palette.push_back(colour);
    }
}

std::vector<Rgb> getMedianCut(const ColourCounts &counts) {
    std::vector<WeightedColour> all;
    all.reserve(counts.size());
    for (const auto &[key, count] : counts) {
        all.push_back({.colour = getColour(key), .count = count});
    }
    std::vector<ColourBox> boxes{ColourBox(std::move(all))};
    while (boxes.size() < maxPalette) {
        const auto widest = std::ranges::max_element(boxes, {}, &ColourBox::score);
        if (widest->score <= 0.0) {
            break;
        }
        ColourBox upper = widest->splitUpperHalf();
        boxes.push_back(std::move(upper));
    }
    std::vector<Rgb> means;
    for (const ColourBox &box : boxes) {
        addColour(means, box.getMean());
    }
    return means;
}

std::vector<Rgb> getPalette(const std::vector<StillColours> &stills) {
    ColourCounts counts;
    for (const StillColours &still : stills) {
        for (const auto &[key, count] : still.sampled) {
            counts[key] += count;
        }
    }
    std::vector<Rgb> palette = getMedianCut(counts);
    for (const auto &[key, count] : counts) {
        addColour(palette, getColour(key));
    }
    for (const StillColours &still : stills) {
        for (const ColourKey key : still.distinct) {
            addColour(palette, getColour(key));
        }
    }
    return palette;
}

std::uint8_t getNearestIndex(const std::vector<Rgb> &palette, Rgb colour) {
    const auto getDistance = [colour](Rgb other) {
        const int dr = other.r - colour.r;
        const int dg = other.g - colour.g;
        const int db = other.b - colour.b;
        return dr * dr + dg * dg + db * db;
    };
    return static_cast<std::uint8_t>(std::ranges::min_element(palette, {}, getDistance) -
                                     palette.begin());
}

std::vector<std::uint8_t> getIndexOfColour(const std::vector<StillColours> &stills,
                                           const std::vector<Rgb> &palette) {
    std::vector<std::uint8_t> indexOf(numColours, 0);
    ColourSet assigned;
    for (const StillColours &still : stills) {
        for (const ColourKey key : still.distinct) {
            if (assigned.insert(key)) {
                indexOf[key] = getNearestIndex(palette, getColour(key));
            }
        }
    }
    return indexOf;
}

std::vector<std::uint8_t> compress(const Still &still, const std::vector<std::uint8_t> &indexOf,
                                   int bitsPerPixel) {
    std::vector<std::uint8_t> indices(still.getNumPixels());
    for (std::size_t i = 0; i < indices.size(); ++i) {
        indices[i] = indexOf[still.getKey(i)];
    }
    return gifCompress(indices, bitsPerPixel);
}

}  // namespace

bool writeAnimatedGif(const std::filesystem::path &stillsDir, const std::string &gifPath,
                      const GifTiming &timing) {
    const std::vector<std::filesystem::path> stills = getStills(stillsDir);
    const std::vector<StillColours> colours = getColours(stills);
    if (colours.empty() || std::ranges::any_of(colours, [&](const StillColours &still) {
            return still.width == 0 || still.width != colours.front().width ||
                   still.height != colours.front().height;
        })) {
        return false;
    }
    const GifScreen screen{.width = colours.front().width,
                           .height = colours.front().height,
                           .palette = getPalette(colours)};
    const std::vector<std::uint8_t> indexOf = getIndexOfColour(colours, screen.palette);

    std::vector<std::vector<std::uint8_t>> compressed(stills.size());
    tbb::parallel_for(std::size_t{0}, stills.size(), [&](std::size_t i) {
        if (const std::optional<Still> still = readStill(stills[i])) {
            compressed[i] = compress(*still, indexOf, screen.getBitsPerPixel());
        }
    });
    if (!writeGif(gifPath, screen, compressed, timing)) {
        return false;
    }
    for (const std::filesystem::path &still : stills) {
        std::error_code ignored;
        std::filesystem::remove(still, ignored);
    }
    std::error_code ignored;
    std::filesystem::remove(stillsDir, ignored);
    return true;
}

}  // namespace ktplace
