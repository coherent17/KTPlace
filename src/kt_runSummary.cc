#include "kt_runSummary.h"

#include "util/kt_reportTable.h"
#include "util/kt_scopedTimer.h"

#include <format>
#include <utility>

namespace ktplace {

namespace {

std::string getSeconds(const TimerStats *time, double TimerStats::*field) {
    return time != nullptr ? std::format("{:.3f}s", time->*field) : std::string();
}

std::string getChange(double before, double after) {
    return before > 0.0 ? std::format("{:+.2f}%", 100.0 * (after / before - 1.0)) : std::string();
}

}  // namespace

void RunSummary::add(CommittedStage entry) {
    committed.push_back(std::move(entry));
}

void RunSummary::clear() noexcept {
    committed.clear();
}

std::size_t RunSummary::size() const noexcept {
    return committed.size();
}

bool RunSummary::empty() const noexcept {
    return committed.empty();
}

void RunSummary::report() const {
    ktReportTable table("Run summary");
    table.setHeaders({"stage", "HPWL", "change", "wall", "cpu", "ktDM"});
    double before = 0.0;
    for (const CommittedStage &entry : committed) {
        const TimerStats *time = TimerRegistry::getInstance().find(entry.stage);
        table.addRow({entry.step == entry.stage ? entry.stage
                                                : std::format("{} ({})", entry.stage, entry.step),
                      std::format("{:.6e}", entry.hpwl), getChange(before, entry.hpwl),
                      getSeconds(time, &TimerStats::wallSeconds),
                      getSeconds(time, &TimerStats::cpuSeconds),
                      std::format("{:08x}", entry.checksum)});
        before = entry.hpwl;
    }
    table.emit();
}

}  // namespace ktplace
