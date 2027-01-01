#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace ktplace {

[[nodiscard]] bool isGlobMatch(std::string_view pattern, std::string_view text);

class NamePatterns {
public:
    explicit NamePatterns(std::span<const std::string> patterns);

    [[nodiscard]] bool contains(std::string_view name) const;

private:
    std::unordered_set<std::string_view> names;
    std::vector<std::string_view> globs;
};

template <typename Names>
[[nodiscard]] std::vector<std::uint32_t> getMatches(const Names &names,
                                                    std::span<const std::string> patterns) {
    const NamePatterns wanted(patterns);
    std::vector<std::uint32_t> matches;
    std::uint32_t id = 0;
    for (const std::string_view name : names) {
        if (wanted.contains(name)) {
            matches.push_back(id);
        }
        ++id;
    }
    return matches;
}

}  // namespace ktplace
