#include "util/kt_scopedTimer.h"

#include "util/kt_log.h"
#include "util/kt_reportTable.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace ktplace {

namespace {

thread_local std::size_t numOpenTimers = 0;

struct StepNode {
    StepTime time;
    std::vector<std::size_t> nested;
};

std::size_t getNestedStep(std::vector<StepNode> &nodes, std::size_t outer, const TimedRun &run) {
    for (const std::size_t node : nodes[outer].nested) {
        if (nodes[node].time.step == run.step) {
            return node;
        }
    }
    nodes[outer].nested.push_back(nodes.size());
    nodes.push_back({.time = {.step = run.step, .depth = run.depth}, .nested = {}});
    return nodes.size() - 1;
}

void addNestedSteps(const std::vector<StepNode> &nodes, std::size_t outer,
                    std::vector<StepTime> &steps) {
    for (const std::size_t node : nodes[outer].nested) {
        steps.push_back(nodes[node].time);
        addNestedSteps(nodes, node, steps);
    }
}

}  // namespace

double Stopwatch::getElapsedSeconds() const {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

double Stopwatch::getCpuElapsedSeconds() const {
    return getCpuSeconds() - cpuStart;
}

TimerRegistry &TimerRegistry::getInstance() {
    static TimerRegistry registry;
    return registry;
}

void TimerRegistry::add(TimedRun run) {
    const std::scoped_lock lock(mutex);
    runs.push_back(std::move(run));
}

void TimerRegistry::reset() {
    const std::scoped_lock lock(mutex);
    runs.clear();
}

std::vector<TimedRun> TimerRegistry::getRuns() const {
    std::vector<TimedRun> ordered;
    {
        const std::scoped_lock lock(mutex);
        ordered = runs;
    }
    std::ranges::stable_sort(ordered, {}, [](const TimedRun &run) {
        return std::pair(run.start, run.depth);
    });
    return ordered;
}

std::vector<StepTime> TimerRegistry::getSteps() const {
    constexpr std::size_t wholeRun = 0;
    std::vector<StepNode> nodes(1);
    std::vector<std::size_t> outerSteps;
    for (const TimedRun &run : getRuns()) {
        outerSteps.resize(run.depth, wholeRun);
        const std::size_t outer = outerSteps.empty() ? wholeRun : outerSteps.back();
        const std::size_t step = getNestedStep(nodes, outer, run);
        nodes[step].time.wallSeconds += run.wallSeconds;
        nodes[step].time.cpuSeconds += run.cpuSeconds;
        ++nodes[step].time.numRuns;
        nodes[outer].time.nestedSeconds += run.wallSeconds;
        outerSteps.push_back(step);
    }
    std::vector<StepTime> steps;
    addNestedSteps(nodes, wholeRun, steps);
    return steps;
}

void TimerRegistry::report() const {
    const std::vector<StepTime> steps = getSteps();
    if (steps.empty()) {
        return;
    }
    double total = 0.0;
    for (const StepTime &step : steps) {
        total += step.depth == 0 ? step.wallSeconds : 0.0;
    }
    ReportTable table("Time per step, in run order; own: the part outside its nested steps");
    table.setHeaders({"step", "wall", "share", "own", "cpu", "cpu/wall", "runs"});
    for (const StepTime &step : steps) {
        const double wall = std::max(step.wallSeconds, 1e-9);
        table.addRow(
            {std::string(2 * step.depth, ' ') + step.step, std::format("{:.3f}s", step.wallSeconds),
             std::format("{:.1f}%", 100.0 * step.wallSeconds / std::max(total, 1e-9)),
             step.nestedSeconds > 0.0
                 ? std::format("{:.3f}s", step.wallSeconds - step.nestedSeconds)
                 : std::string(),
             std::format("{:.3f}s", step.cpuSeconds),
             std::format("{:.2f}x", step.cpuSeconds / wall), std::to_string(step.numRuns)});
    }
    table.emit();
}

ScopedTimer::ScopedTimer(std::string stepName, bool announceOnExit)
    : step(std::move(stepName)), announce(announceOnExit), depth(numOpenTimers++) {}

ScopedTimer::~ScopedTimer() {
    --numOpenTimers;
    const double wall = stopwatch.getElapsedSeconds();
    const double cpu = stopwatch.getCpuElapsedSeconds();
    TimerRegistry::getInstance().add({.step = std::move(step),
                                      .depth = depth,
                                      .start = stopwatch.getStart(),
                                      .wallSeconds = wall,
                                      .cpuSeconds = cpu});
    if (announce) {
        ktlog.echo("finished in {:.3f}s wall, {:.3f}s cpu", wall, cpu);
    }
}

}  // namespace ktplace
