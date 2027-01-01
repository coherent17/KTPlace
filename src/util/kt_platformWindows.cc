#include "windows.h"

#include "util/kt_platform.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <memory>
#include <optional>
#include <psapi.h>
#include <string>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

std::string getRegistryText(const char *key, const char *name) {
    std::array<char, 256> text{};
    DWORD size = text.size();
    const LSTATUS status =
        RegGetValueA(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, text.data(), &size);
    return status == ERROR_SUCCESS ? text.data() : "";
}

std::string getHostName() {
    std::array<char, MAX_COMPUTERNAME_LENGTH + 1> name{};
    DWORD size = name.size();
    return GetComputerNameA(name.data(), &size) != 0 ? name.data() : "";
}

std::string getWindowsVersion() {
    constexpr const char *key = R"(SOFTWARE\Microsoft\Windows NT\CurrentVersion)";
    constexpr int firstWindows11 = 22000;
    const std::string build = getRegistryText(key, "CurrentBuildNumber");
    std::string product = getRegistryText(key, "ProductName");
    if (product.starts_with("Windows 10") && std::atoi(build.c_str()) >= firstWindows11) {
        product[product.find('0')] = '1';
    }
    return std::format("{} (build {})", product, build);
}

unsigned getPhysicalCores() {
    DWORD size = 0;
    GetLogicalProcessorInformation(nullptr, &size);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> units(
        size / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    if (GetLogicalProcessorInformation(units.data(), &size) == 0) {
        return 0;
    }
    return static_cast<unsigned>(std::ranges::count(
        units, RelationProcessorCore, &SYSTEM_LOGICAL_PROCESSOR_INFORMATION::Relationship));
}

double getSeconds(const FILETIME &time) {
    constexpr double secondsPerTick = 1e-7;
    const ULARGE_INTEGER ticks{.LowPart = time.dwLowDateTime, .HighPart = time.dwHighDateTime};
    return static_cast<double>(ticks.QuadPart) * secondsPerTick;
}

bool isConsole(DWORD stream) {
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(stream), &mode) != 0;
}

}  // namespace

PlatformInfo PlatformInfo::detectSystem() {
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatusEx(&memory);

    PlatformInfo info;
    info.host = getHostName();
    info.os = getWindowsVersion();
    info.cpu =
        getRegistryText(R"(HARDWARE\DESCRIPTION\System\CentralProcessor\0)", "ProcessorNameString");
    info.cores = getPhysicalCores();
    info.memoryBytes = memory.ullTotalPhys;
    info.availableBytes = memory.ullAvailPhys;
    return info;
}

std::string getHomeDirectory() {
    for (const char *variable : {"HOME", "USERPROFILE"}) {
        const char *home = std::getenv(variable);
        if (home != nullptr && *home != '\0') {
            return home;
        }
    }
    return {};
}

std::string getListFilesCommand(std::string arguments) {
    std::ranges::replace(arguments, '/', '\\');
    return "dir /b " + std::move(arguments);
}

double getCpuSeconds() {
    FILETIME created{};
    FILETIME ended{};
    FILETIME kernel{};
    FILETIME user{};
    GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user);
    return getSeconds(kernel) + getSeconds(user);
}

std::size_t getPeakResidentBytes() {
    PROCESS_MEMORY_COUNTERS counters{};
    return GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0
               ? counters.PeakWorkingSetSize
               : 0;
}

void prepareConsole() {
    const HANDLE console = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(console, &mode) != 0) {
        SetConsoleMode(console, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
}

bool closeDesktopConsole() {
    std::array<DWORD, 2> processes{};
    return GetConsoleProcessList(processes.data(), processes.size()) == 1 && FreeConsole() != 0;
}

struct RawTerminal::Mode {
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD flags = 0;
};

RawTerminal::RawTerminal() : saved(std::make_unique<Mode>()) {
    GetConsoleMode(saved->input, &saved->flags);
    SetConsoleMode(saved->input, ENABLE_VIRTUAL_TERMINAL_INPUT);
}

RawTerminal::~RawTerminal() {
    SetConsoleMode(saved->input, saved->flags);
}

bool RawTerminal::isAvailable() {
    return isConsole(STD_INPUT_HANDLE) && isConsole(STD_ERROR_HANDLE);
}

std::optional<char> RawTerminal::readByte() {
    char byte = 0;
    DWORD got = 0;
    return ReadFile(GetStdHandle(STD_INPUT_HANDLE), &byte, 1, &got, nullptr) != 0 && got == 1
               ? std::optional(byte)
               : std::nullopt;
}

}  // namespace ktplace
