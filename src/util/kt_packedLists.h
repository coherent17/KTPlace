#pragma once

#include "util/kt_parallel.h"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <span>
#include <vector>

namespace ktplace {

template <typename T>
class PackedLists {
public:
    PackedLists() = default;

    PackedLists(std::size_t numLists, auto &&appendList) : firstItem(numLists + 1) {
        const std::size_t numParts = (numLists + parallelGrain - 1) / parallelGrain;
        const auto visitParts = [&](auto &&visitPart) {
            parallelFor(
                numParts,
                [&](std::size_t part) {
                    const std::size_t first = part * parallelGrain;
                    visitPart(part, first, std::min(numLists, first + parallelGrain));
                },
                1);
        };
        std::vector<std::vector<T>> parts(numParts);
        visitParts([&](std::size_t part, std::size_t first, std::size_t last) {
            for (std::size_t list = first; list < last; ++list) {
                const std::size_t before = parts[part].size();
                appendList(list, parts[part]);
                firstItem[list + 1] = parts[part].size() - before;
            }
        });
        std::partial_sum(firstItem.begin(), firstItem.end(), firstItem.begin());
        items.resize(firstItem.back());
        visitParts([&](std::size_t part, std::size_t first, std::size_t) {
            std::ranges::copy(parts[part],
                              items.begin() + static_cast<std::ptrdiff_t>(firstItem[first]));
        });
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return firstItem.size() - 1;
    }
    [[nodiscard]] std::span<const T> operator[](std::size_t list) const {
        return std::span(items).subspan(firstItem[list], firstItem[list + 1] - firstItem[list]);
    }
    void add(std::span<const T> list) {
        items.insert(items.end(), list.begin(), list.end());
        firstItem.push_back(items.size());
    }

private:
    std::vector<std::size_t> firstItem{0};
    std::vector<T> items;
};

}  // namespace ktplace
