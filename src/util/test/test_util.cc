#define BOOST_TEST_MODULE ktplace_util
#define BOOST_TEST_DYN_LINK
#include "util/kt_commandHistory.h"
#include "util/kt_glob.h"
#include "util/kt_log.h"
#include "util/kt_packedLists.h"
#include "util/kt_parallel.h"
#include "util/kt_platform.h"
#include "util/kt_scopedTimer.h"

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ktplace;

namespace {

class CaptureCerr {
public:
    CaptureCerr() : original(std::cerr.rdbuf(buffer.rdbuf())) {}
    ~CaptureCerr() {
        std::cerr.rdbuf(original);
    }
    CaptureCerr(const CaptureCerr &) = delete;
    CaptureCerr &operator=(const CaptureCerr &) = delete;

    [[nodiscard]] std::string getStr() const {
        return buffer.str();
    }

private:
    std::ostringstream buffer;
    std::streambuf *original;
};

class TempLog {
public:
    TempLog() {
        static int counter = 0;
        path = std::filesystem::temp_directory_path() /
               ("ktplace_log_" + std::to_string(++counter) + ".log");
    }
    ~TempLog() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    TempLog(const TempLog &) = delete;
    TempLog &operator=(const TempLog &) = delete;

    [[nodiscard]] std::string getStr() const {
        return path.string();
    }

    [[nodiscard]] std::string getContents() const {
        std::ifstream in(path);
        if (!in.is_open()) {
            return {};
        }
        std::ostringstream out;
        out << in.rdbuf();
        return out.str();
    }

private:
    std::filesystem::path path;
};

constexpr const char *yellow = "\033[1;33m";
constexpr const char *red = "\033[1;31m";
constexpr const char *reset = "\033[0m";

}  // namespace

BOOST_AUTO_TEST_CASE(echo_reaches_both_sinks_without_colour) {
    TempLog log;
    ktlog.configure(log.getStr(), false);

    {
        CaptureCerr cap;
        ktlog.echo("plain record {}", 42);
        BOOST_TEST(cap.getStr().find("plain record 42") != std::string::npos);
        BOOST_TEST(cap.getStr().find(yellow) == std::string::npos);
        BOOST_TEST(cap.getStr().find(red) == std::string::npos);
    }
    BOOST_TEST(log.getContents().find("plain record 42") != std::string::npos);
    ktlog.configure("", false);
}

BOOST_AUTO_TEST_CASE(warning_is_yellow_on_console_and_plain_in_the_transcript) {
    TempLog log;
    ktlog.configure(log.getStr(), false);

    std::string console;
    {
        CaptureCerr cap;
        ktlog.warning("cell {} is taller than one row", 7);
        console = cap.getStr();
    }

    BOOST_TEST(console.find(yellow) != std::string::npos);
    BOOST_TEST(console.find("warning") != std::string::npos);
    BOOST_TEST(console.find(reset) != std::string::npos);
    BOOST_TEST(console.find("cell 7 is taller than one row") != std::string::npos);

    const std::string file = log.getContents();
    BOOST_TEST(file.find("warning: ") != std::string::npos);
    BOOST_TEST(file.find("cell 7 is taller than one row") != std::string::npos);
    BOOST_TEST(file.find('\033') == std::string::npos);
    ktlog.configure("", false);
}

BOOST_AUTO_TEST_CASE(warning_accepts_a_preassembled_message) {
    TempLog log;
    ktlog.configure(log.getStr(), false);

    const std::string message = "malformed {brace} in input";
    std::string console;
    {
        CaptureCerr cap;
        ktlog.warning(std::string_view(message));
        console = cap.getStr();
    }
    BOOST_TEST(console.find(message) != std::string::npos);
    BOOST_TEST(log.getContents().find(message) != std::string::npos);
    ktlog.configure("", false);
}

BOOST_AUTO_TEST_CASE(a_sink_receives_every_record_with_its_level_and_step) {
    CaptureCerr console;
    std::vector<std::pair<Logger::Level, std::string>> records;
    ktlog.setSink([&records](Logger::Level level, std::string_view line) {
        records.emplace_back(level, std::string(line));
    });
    ktlog.beginStep("sinkstep");
    ktlog.echo("hello {}", 1);
    ktlog.trace("detail");
    ktlog.warning("careful");
    ktlog.setSink(nullptr);
    ktlog.echo("after");

    BOOST_REQUIRE_EQUAL(records.size(), 3U);
    BOOST_TEST((records[0].first == Logger::Level::Echo));
    BOOST_TEST(records[0].second == "[sinkstep] hello 1");
    BOOST_TEST((records[1].first == Logger::Level::Trace));
    BOOST_TEST((records[2].first == Logger::Level::Warning));
    BOOST_TEST(records[2].second == "[sinkstep] warning: careful");
    ktlog.beginStep("ktplace");
}

BOOST_AUTO_TEST_CASE(fatal_is_red_and_throws_instead_of_exiting_when_asked) {
    TempLog log;
    ktlog.configure(log.getStr(), false);
    ktlog.throwOnFatal(true);
    std::string thrown;
    std::string console;
    {
        CaptureCerr cap;
        try {
            ktlog.fatal("cannot open {}", "y.nodes");
        } catch (const FatalError &e) {
            thrown = e.what();
        }
        console = cap.getStr();
    }
    ktlog.throwOnFatal(false);
    ktlog.configure("", false);
    BOOST_TEST(thrown == "cannot open y.nodes");
    BOOST_TEST(console ==
               "[ktplace] " + std::string(red) + "fatal: " + reset + "cannot open y.nodes\n");
    BOOST_TEST(log.getContents() == "[ktplace] fatal: cannot open y.nodes\n");
}

BOOST_AUTO_TEST_CASE(the_trace_log_holds_every_level_and_the_log_all_but_trace) {
    TempLog log;
    ktlog.configure(log.getStr(), false);
    {
        CaptureCerr cap;
        ktlog.echo("an echo");
        ktlog.warning("a warning");
        ktlog.trace("a trace");
    }
    ktlog.configure("", false);
    std::ostringstream trace;
    trace << std::ifstream(Logger::tracePathFor(log.getStr())).rdbuf();
    std::filesystem::remove(Logger::tracePathFor(log.getStr()));

    BOOST_TEST(log.getContents() == "[ktplace] an echo\n[ktplace] warning: a warning\n");
    BOOST_TEST(trace.str() ==
               "[ktplace] an echo\n[ktplace] warning: a warning\n[ktplace] a trace\n");
}

BOOST_AUTO_TEST_CASE(a_step_prints_a_centred_banner_and_prefixes_its_lines) {
    TempLog log;
    ktlog.configure(log.getStr(), false);
    {
        CaptureCerr cap;
        ktlog.beginStep("load");
        ktlog.echo("reading");
    }
    ktlog.configure("", false);
    ktlog.beginStep("ktplace");
    std::filesystem::remove(Logger::tracePathFor(log.getStr()));

    const std::string rule(60, '#');
    const std::string title = '#' + std::string(27, ' ') + "load" + std::string(27, ' ') + '#';
    BOOST_TEST(log.getContents() == rule + "\n" + title + "\n" + rule + "\n[load] reading\n");
}

BOOST_AUTO_TEST_CASE(a_scoped_timer_records_its_interval_on_scope_exit) {
    TimerRegistry::getInstance().reset();
    {
        const ScopedTimer timer("unit-timer-a");
        BOOST_TEST(timer.getElapsedSeconds() >= 0.0);
    }
    const TimerStats *stats = TimerRegistry::getInstance().find("unit-timer-a");
    BOOST_REQUIRE(stats != nullptr);
    BOOST_TEST(stats->calls == 1U);
    BOOST_TEST(stats->wallSeconds >= 0.0);
    BOOST_TEST(stats->cpuSeconds >= 0.0);
}

BOOST_AUTO_TEST_CASE(repeated_intervals_accumulate_under_one_name) {
    TimerRegistry::getInstance().reset();
    for (int i = 0; i < 5; ++i) {
        const ScopedTimer timer("unit-timer-b");
    }
    const TimerStats *stats = TimerRegistry::getInstance().find("unit-timer-b");
    BOOST_REQUIRE(stats != nullptr);
    BOOST_TEST(stats->calls == 5U);
}

BOOST_AUTO_TEST_CASE(parallelism_of_an_unrun_timer_is_zero_not_a_division) {
    const TimerStats fresh;
    BOOST_TEST(fresh.getParallelism() == 0.0);
    const TimerStats serial{.wallSeconds = 1.0, .cpuSeconds = 1.0, .calls = 1};
    BOOST_TEST(serial.getParallelism() == 1.0);
    const TimerStats parallel{.wallSeconds = 1.0, .cpuSeconds = 4.0, .calls = 1};
    BOOST_TEST(parallel.getParallelism() == 4.0);
}

BOOST_AUTO_TEST_CASE(command_history_persists_across_sessions) {
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() /
        ("ktplace_history_" + std::to_string(std::random_device()()));
    std::filesystem::remove(file);
    {
        CommandHistory history(file.string());
        history.add("read_design ibm01");
        history.add("gplace_design");
        history.add("gplace_design");
        history.add("");
        history.add("foreach s {1 2} {\n}");
        BOOST_TEST(history.getEntries().size() == 2U);
    }
    const CommandHistory reopened(file.string());
    BOOST_TEST(
        reopened.getEntries() == (std::vector<std::string>{"read_design ibm01", "gplace_design"}),
        boost::test_tools::per_element());
    std::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(command_history_keeps_only_the_newest_entries) {
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() /
        ("ktplace_history_cap_" + std::to_string(std::random_device()()));
    {
        std::ofstream out(file);
        for (std::size_t i = 0; i < CommandHistory::capacity + 5; ++i) {
            out << "cmd" << i << '\n';
        }
    }
    const CommandHistory history(file.string());
    BOOST_TEST(history.getEntries().size() == CommandHistory::capacity);
    BOOST_TEST(history.getEntries().front() == "cmd5");
    const CommandHistory reread(file.string());
    BOOST_TEST(reread.getEntries().size() == CommandHistory::capacity);
    std::filesystem::remove(file);
}

BOOST_AUTO_TEST_CASE(command_history_without_a_file_lives_in_memory) {
    CommandHistory history("");
    history.add("help");
    BOOST_TEST(history.getEntries().size() == 1U);
    BOOST_TEST(history.getFile().empty());
}

BOOST_AUTO_TEST_CASE(the_platform_reports_its_cpu_threads_and_memory) {
    const PlatformInfo info = PlatformInfo::detect();
    BOOST_TEST(!info.os.empty());
    BOOST_TEST(!info.cpu.empty());
    BOOST_TEST(!info.compiler.empty());
    BOOST_TEST(info.threads > 0U);
    BOOST_TEST(info.cores > 0U);
    BOOST_TEST(info.cores <= info.threads);
    BOOST_TEST(info.memoryBytes > 0U);
    BOOST_TEST(info.availableBytes <= info.memoryBytes);
}

BOOST_AUTO_TEST_CASE(lists_filled_in_parallel_keep_their_order) {
    const std::size_t numLists = 2 * parallelGrain + 5;
    const PackedLists<std::size_t> lists(numLists,
                                         [](std::size_t list, std::vector<std::size_t> &items) {
                                             items.insert(items.end(), list % 3, list);
                                         });
    BOOST_REQUIRE(lists.size() == numLists);
    bool isInOrder = true;
    for (std::size_t list = 0; list < numLists; ++list) {
        isInOrder = isInOrder && lists[list].size() == list % 3 &&
                    std::ranges::count(lists[list], list) == std::ssize(lists[list]);
    }
    BOOST_TEST(isInOrder);
}

BOOST_AUTO_TEST_CASE(globs_match_like_a_shell) {
    BOOST_TEST(isGlobMatch("c0", "c0"));
    BOOST_TEST(!isGlobMatch("c0", "c01"));
    BOOST_TEST(isGlobMatch("c*", "c"));
    BOOST_TEST(!isGlobMatch("c*", "pad"));
    BOOST_TEST(isGlobMatch("*clk*", "u1/clk_buf"));
    BOOST_TEST(isGlobMatch("a*b*c", "aXXbYYc"));
    BOOST_TEST(!isGlobMatch("a*b*c", "aXXbYY"));
    BOOST_TEST(isGlobMatch("n?7", "n17"));
    BOOST_TEST(!isGlobMatch("n?7", "n7"));
    BOOST_TEST(isGlobMatch("*", ""));
    BOOST_TEST(isGlobMatch("*b", "*ab"));
}
