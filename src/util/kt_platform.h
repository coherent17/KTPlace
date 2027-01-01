#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace ktplace {

struct PlatformInfo {
    std::string host;
    std::string os;
    std::string cpu;
    std::string compiler;
    unsigned cores = 0;
    unsigned threads = 0;
    std::uint64_t memoryBytes = 0;
    std::uint64_t availableBytes = 0;

    [[nodiscard]] static PlatformInfo detect();
    void report() const;

private:
    [[nodiscard]] static PlatformInfo detectSystem();
};

[[nodiscard]] std::string getHomeDirectory();
[[nodiscard]] std::string getListFilesCommand(std::string arguments);
[[nodiscard]] double getCpuSeconds();
[[nodiscard]] std::size_t getPeakResidentBytes();

void prepareConsole();
[[nodiscard]] bool closeDesktopConsole();

class RawTerminal {
public:
    RawTerminal();
    ~RawTerminal();
    RawTerminal(const RawTerminal &) = delete;
    RawTerminal &operator=(const RawTerminal &) = delete;

    [[nodiscard]] static bool isAvailable();
    [[nodiscard]] static std::optional<char> readByte();

private:
    struct Mode;
    std::unique_ptr<Mode> saved;
};

}  // namespace ktplace
