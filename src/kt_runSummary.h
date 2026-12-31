#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ktplace {

struct CommittedStage {
    std::string stage;
    std::string step;
    double hpwl = 0.0;
    std::uint32_t checksum = 0;
};

class RunSummary {
public:
    void add(CommittedStage entry);
    void clear() noexcept;
    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] bool empty() const noexcept;
    void report() const;

private:
    std::vector<CommittedStage> committed;
};

}  // namespace ktplace
