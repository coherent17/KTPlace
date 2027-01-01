#pragma once

#include "gui/kt_layout.h"
#include "gui/kt_taskQueue.h"

#include <functional>
#include <memory>
#include <string>

namespace ktplace::gui {

struct RunRequest {
    std::string design;
    std::string workDir;
    std::string script;
};

struct RunResult {
    enum class Outcome { Placed, Loaded, Evaluated, Stopped, Failed };
    Outcome outcome = Outcome::Failed;
    std::string message;
    bool fromConsole = false;
};

class Runner {
public:
    struct Callbacks {
        std::function<void(std::shared_ptr<const LayoutFrame>)> frame;
        std::function<void(const RunResult &)> finished;
    };

    Runner(TaskQueue &tasks, Callbacks callbacks);
    ~Runner();

    Runner(const Runner &) = delete;
    Runner &operator=(const Runner &) = delete;

    bool start(const RunRequest &request);
    bool open(const RunRequest &request);
    bool execute(const std::string &command, const RunRequest &request);
    void stop();
    [[nodiscard]] bool isRunning() const;

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};

}  // namespace ktplace::gui
