#pragma once

#include <cstddef>
#include <cstdint>
#include <experimental/simd>
#include <vector>

namespace ktplace::solver {

using Lanes = std::experimental::fixed_size_simd<float, 16>;

class CosineTransform {
public:
    explicit CosineTransform(std::size_t length);

    void analyze(Lanes *values) const {
        analyze(values, n);
    }
    void synthesizeCosines(Lanes *values) const {
        synthesize(values, n);
    }
    void synthesizeSines(Lanes *values) const;
    [[nodiscard]] std::size_t getFrequency(std::size_t place) const {
        return places[n + place];
    }

private:
    void analyze(Lanes *values, std::size_t size) const;
    void synthesize(Lanes *values, std::size_t size) const;

    std::size_t n;
    std::vector<float> halfSecants;
    std::vector<std::uint32_t> places;
};

}  // namespace ktplace::solver
