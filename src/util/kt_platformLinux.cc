#include "util/kt_platform.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <termios.h>
#include <unistd.h>
#include <utility>

namespace ktplace {

namespace {

std::string getTrimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\"");
    if (first == std::string_view::npos) {
        return {};
    }
    return std::string(text.substr(first, text.find_last_not_of(" \t\"") - first + 1));
}

std::string getValueAfter(std::string_view line, char separator) {
    const auto at = line.find(separator);
    return at == std::string_view::npos ? std::string() : getTrimmed(line.substr(at + 1));
}

std::string getHostName() {
    std::array<char, 256> name{};
    return gethostname(name.data(), name.size() - 1) == 0 ? std::string(name.data()) : "";
}

std::string getKernel() {
    utsname uts{};
    if (uname(&uts) != 0) {
        return {};
    }
    return std::format("{} {} {}", uts.sysname, uts.release, uts.machine);
}

std::string getOsRelease() {
    std::ifstream in("/etc/os-release");
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("PRETTY_NAME=")) {
            return getValueAfter(line, '=');
        }
    }
    return {};
}

std::uint64_t getPhysicalMemory() {
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && pageSize > 0
               ? static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(pageSize)
               : 0;
}

std::uint64_t getAvailableMemory() {
    std::ifstream in("/proc/meminfo");
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("MemAvailable:")) {
            return std::stoull(getValueAfter(line, ':')) * 1024;
        }
    }
    return 0;
}

}  // namespace

PlatformInfo PlatformInfo::detectSystem() {
    PlatformInfo info;
    const std::string release = getOsRelease();
    info.host = getHostName();
    info.os = release.empty() ? getKernel() : std::format("{} ({})", release, getKernel());
    info.memoryBytes = getPhysicalMemory();
    info.availableBytes = getAvailableMemory();

    std::ifstream in("/proc/cpuinfo");
    std::set<std::pair<std::string, std::string> > physicalCores;
    std::string package;
    for (std::string line; std::getline(in, line);) {
        if (info.cpu.empty() && line.starts_with("model name")) {
            info.cpu = getValueAfter(line, ':');
        } else if (line.starts_with("physical id")) {
            package = getValueAfter(line, ':');
        } else if (line.starts_with("core id")) {
            physicalCores.emplace(package, getValueAfter(line, ':'));
        }
    }
    info.cores = static_cast<unsigned>(physicalCores.size());
    return info;
}

std::string getHomeDirectory() {
    const char *home = std::getenv("HOME");
    return home == nullptr ? "" : home;
}

std::string getListFilesCommand(std::string arguments) {
    return "ls " + std::move(arguments);
}

double getCpuSeconds() {
    return static_cast<double>(std::clock()) / static_cast<double>(CLOCKS_PER_SEC);
}

std::size_t getPeakResidentBytes() {
    rusage usage{};
    return getrusage(RUSAGE_SELF, &usage) == 0 ? static_cast<std::size_t>(usage.ru_maxrss) * 1024
                                               : 0;
}

void prepareConsole() {}

bool closeDesktopConsole() {
    return false;
}

struct RawTerminal::Mode {
    termios settings{};
};

RawTerminal::RawTerminal() : saved(std::make_unique<Mode>()) {
    tcgetattr(STDIN_FILENO, &saved->settings);
    termios raw = saved->settings;
    raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_iflag &= ~static_cast<tcflag_t>(IXON | ICRNL);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
}

RawTerminal::~RawTerminal() {
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved->settings);
}

bool RawTerminal::isAvailable() {
    return isatty(STDIN_FILENO) != 0 && isatty(STDERR_FILENO) != 0;
}

std::optional<char> RawTerminal::readByte() {
    char byte = 0;
    return read(STDIN_FILENO, &byte, 1) == 1 ? std::optional(byte) : std::nullopt;
}

}  // namespace ktplace
