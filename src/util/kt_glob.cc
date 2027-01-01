#include "util/kt_glob.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace ktplace {

bool isGlobMatch(std::string_view pattern, std::string_view text) {
    std::size_t next = 0;
    std::size_t at = 0;
    std::size_t star = std::string_view::npos;
    std::size_t resume = 0;
    while (at < text.size()) {
        if (next < pattern.size() && pattern[next] == '*') {
            star = next++;
            resume = at;
        } else if (next < pattern.size() && (pattern[next] == '?' || pattern[next] == text[at])) {
            ++next;
            ++at;
        } else if (star != std::string_view::npos) {
            next = star + 1;
            at = ++resume;
        } else {
            return false;
        }
    }
    return pattern.find_first_not_of('*', next) == std::string_view::npos;
}

NamePatterns::NamePatterns(std::span<const std::string> patterns) {
    for (const std::string_view pattern : patterns) {
        if (pattern.find_first_of("*?") == std::string_view::npos) {
            names.insert(pattern);
        } else {
            globs.push_back(pattern);
        }
    }
}

bool NamePatterns::contains(std::string_view name) const {
    return names.contains(name) || std::ranges::any_of(globs, [name](std::string_view glob) {
               return isGlobMatch(glob, name);
           });
}

}  // namespace ktplace
