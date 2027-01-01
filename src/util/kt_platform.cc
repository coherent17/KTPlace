#include "util/kt_platform.h"

#include "util/kt_reportTable.h"

#include <cstdint>
#include <format>
#include <string>
#include <thread>

namespace ktplace {

namespace {

std::string getCompilerName() {
#if defined(__clang__)
    return std::format("clang {}", __clang_version__);
#elif defined(__GNUC__)
    return std::format("g++ {}", __VERSION__);
#else
    return "unknown";
#endif
}

std::string getGibibytes(std::uint64_t bytes) {
    return std::format("{:.1f} GiB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
}

}  // namespace

PlatformInfo PlatformInfo::detect() {
    PlatformInfo info = detectSystem();
    info.compiler = getCompilerName();
    info.threads = std::thread::hardware_concurrency();
    if (info.cpu.empty()) {
        info.cpu = "unknown";
    }
    if (info.cores == 0) {
        info.cores = info.threads;
    }
    return info;
}

void PlatformInfo::report() const {
    ReportTable table("Platform");
    table.add("host", host);
    table.add("os", os);
    table.add("cpu", cpu);
    table.add("cores / threads", std::format("{} / {}", cores, threads));
    table.add("memory", availableBytes > 0
                            ? std::format("{} ({} available)", getGibibytes(memoryBytes),
                                          getGibibytes(availableBytes))
                            : getGibibytes(memoryBytes));
    table.add("compiler", compiler);
    table.emit();
}

}  // namespace ktplace
