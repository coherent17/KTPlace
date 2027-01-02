#pragma once

#include "util/kt_platform.h"

#include <chrono>
#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

namespace ktplace {

class Stopwatch {
public:
    using Clock = std::chrono::steady_clock;

    [[nodiscard]] Clock::time_point getStart() const {
        return start;
    }
    [[nodiscard]] double getElapsedSeconds() const;
    [[nodiscard]] double getCpuElapsedSeconds() const;

private:
    Clock::time_point start = Clock::now();
    double cpuStart = getCpuSeconds();
};

struct TimedRun {
    std::string step;
    std::size_t depth = 0;
    Stopwatch::Clock::time_point start;
    double wallSeconds = 0.0;
    double cpuSeconds = 0.0;
};

struct StepTime {
    std::string step;
    std::size_t depth = 0;
    std::size_t numRuns = 0;
    double wallSeconds = 0.0;
    double cpuSeconds = 0.0;
    double nestedSeconds = 0.0;
};

class TimerRegistry {
public:
    static TimerRegistry &getInstance();

    TimerRegistry(const TimerRegistry &) = delete;
    TimerRegistry &operator=(const TimerRegistry &) = delete;

    void add(TimedRun run);
    void reset();

    [[nodiscard]] std::vector<TimedRun> getRuns() const;
    [[nodiscard]] std::vector<StepTime> getSteps() const;
    void report() const;

private:
    TimerRegistry() = default;

    mutable std::mutex mutex;
    std::vector<TimedRun> runs;
};

class ScopedTimer {
public:
    explicit ScopedTimer(std::string stepName, bool announceOnExit = false);
    ~ScopedTimer();

    ScopedTimer(const ScopedTimer &) = delete;
    ScopedTimer &operator=(const ScopedTimer &) = delete;

private:
    std::string step;
    bool announce;
    std::size_t depth;
    Stopwatch stopwatch;
};

}  // namespace ktplace
