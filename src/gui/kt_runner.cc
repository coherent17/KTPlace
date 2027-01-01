#include "gui/kt_runner.h"

#include "kt_flowMgr.h"
#include "kt_option.h"

#include "datamodel/kt_dm.h"
#include "util/kt_log.h"
#include "util/kt_scopedTimer.h"

#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <thread>
#include <utility>

namespace ktplace::gui {

namespace {

using Clock = std::chrono::steady_clock;

constexpr int maxFramesWaiting = 4;

struct StopRequested {};

kt_option getOptions(const RunRequest &request) {
    kt_option options;
    options.inputPath = request.design;
    options.workDir = request.workDir;
    options.mode = Mode::Gui;
    std::error_code failure;
    std::filesystem::create_directories(options.workDir, failure);
    return options;
}

}  // namespace

class Runner::Impl {
public:
    Impl(TaskQueue &guiTasks, Callbacks runCallbacks)
        : tasks(guiTasks), callbacks(std::move(runCallbacks)) {}

    TaskQueue &tasks;
    Callbacks callbacks;
    std::atomic<bool> isBusy = false;
    std::atomic<bool> stopRequested = false;
    std::atomic<int> framesWaiting = 0;
    Clock::time_point stageStart = Clock::now();
    std::unique_ptr<FlowMgr> session;
    std::shared_ptr<const LayoutGeometry> geometry;
    std::shared_ptr<const LayoutFences> fences;
    std::jthread thread;

    void openSession();
    void beginSession(const RunRequest &request);
    void launch(std::function<RunResult()> job, bool fromConsole = false);
    static RunResult attempt(const std::function<RunResult()> &job, bool fromConsole);
    RunResult load(const RunRequest &request);
    RunResult evaluate(const std::string &command, const RunRequest &request);

    void deliver(LayoutFrame frame) {
        if (!frame.isCommitted && framesWaiting >= maxFramesWaiting) {
            return;
        }
        ++framesWaiting;
        tasks.post([this, shared = std::make_shared<const LayoutFrame>(std::move(frame))] {
            --framesWaiting;
            callbacks.frame(shared);
        });
    }

    RunResult place(const RunRequest &request);
};

void Runner::Impl::openSession() {
    session = std::make_unique<FlowMgr>();
    geometry.reset();
    session->setCommitHook([this](std::string_view stage, const ktDM &db) {
        const Clock::time_point stageEnd = Clock::now();
        if (!geometry || stage == "load") {
            geometry = LayoutGeometry::of(db);
            fences = LayoutFences::of(db);
        } else if (stage == "fences") {
            fences = LayoutFences::of(db);
        }
        LayoutFrame frame = LayoutFrame::getCommitted(geometry, fences, db, std::string(stage));
        frame.stageSeconds = std::chrono::duration<double>(stageEnd - stageStart).count();
        deliver(std::move(frame));
        stageStart = Clock::now();
        if (stopRequested) {
            throw StopRequested{};
        }
    });
    session->setFrameHook([this](std::string_view stage, const std::vector<float> &x,
                                 const std::vector<float> &y, double hpwl) {
        if (stopRequested) {
            throw StopRequested{};
        }
        deliver({.geometry = geometry,
                 .fences = fences,
                 .x = x,
                 .y = y,
                 .hpwl = hpwl,
                 .stage = std::string(stage)});
    });
}

RunResult Runner::Impl::place(const RunRequest &request) {
    if (!session || !session->isFreshlyLoaded(request.design)) {
        TimerRegistry::getInstance().reset();
        openSession();
    }
    kt_option options = getOptions(request);
    options.tclFile = request.script;
    session->run(options);
    ktlog.echo("Placement completed successfully!");
    return {.outcome = RunResult::Outcome::Placed, .message = options.getOutputPath()};
}

void Runner::Impl::beginSession(const RunRequest &request) {
    openSession();
    session->begin(getOptions(request));
}

RunResult Runner::Impl::load(const RunRequest &request) {
    session.reset();
    beginSession(request);
    session->readDesign(request.design);
    return {.outcome = RunResult::Outcome::Loaded, .message = request.design};
}

RunResult Runner::Impl::evaluate(const std::string &command, const RunRequest &request) {
    if (!session) {
        beginSession(request);
    }
    return {.outcome = RunResult::Outcome::Evaluated, .message = session->evaluate(command)};
}

RunResult Runner::Impl::attempt(const std::function<RunResult()> &job, bool fromConsole) {
    RunResult result;
    try {
        result = job();
    } catch (const StopRequested &) {
        result = {.outcome = RunResult::Outcome::Stopped, .message = "stopped"};
        ktlog.warning("stopped before it finished; nothing was written");
    } catch (const FatalError &error) {
        result.message = error.what();
    } catch (const std::exception &error) {
        result.message = error.what();
        if (!fromConsole) {
            ktlog.warning("run failed: {}", error.what());
        }
    }
    result.fromConsole = fromConsole;
    return result;
}

void Runner::Impl::launch(std::function<RunResult()> job, bool fromConsole) {
    isBusy = true;
    stopRequested = false;
    stageStart = Clock::now();
    thread = std::jthread([this, job = std::move(job), fromConsole] {
        const RunResult result = attempt(job, fromConsole);
        isBusy = false;
        tasks.post([this, result] {
            callbacks.finished(result);
        });
    });
}

Runner::Runner(TaskQueue &tasks, Callbacks callbacks)
    : pImpl(std::make_unique<Impl>(tasks, std::move(callbacks))) {}

Runner::~Runner() {
    stop();
    pImpl->thread = {};
    pImpl->session.reset();
    ktlog.shutdown();
}

bool Runner::start(const RunRequest &request) {
    if (isRunning()) {
        return false;
    }
    pImpl->launch([impl = pImpl.get(), request] {
        return impl->place(request);
    });
    return true;
}

bool Runner::open(const RunRequest &request) {
    if (isRunning()) {
        return false;
    }
    pImpl->launch([impl = pImpl.get(), request] {
        return impl->load(request);
    });
    return true;
}

bool Runner::execute(const std::string &command, const RunRequest &request) {
    if (isRunning()) {
        return false;
    }
    pImpl->launch(
        [impl = pImpl.get(), command, request] {
            return impl->evaluate(command, request);
        },
        true);
    return true;
}

void Runner::stop() {
    pImpl->stopRequested = true;
}

bool Runner::isRunning() const {
    return pImpl->isBusy;
}

}  // namespace ktplace::gui
