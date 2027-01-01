#pragma once

#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace ktplace::gui {

class TaskQueue {
public:
    using Task = std::move_only_function<void()>;

    explicit TaskQueue(std::function<void()> wakeUpCall) : wakeUp(std::move(wakeUpCall)) {}

    void post(Task task) {
        {
            const std::scoped_lock lock(mutex);
            if (isClosed) {
                return;
            }
            tasks.push_back(std::move(task));
        }
        wakeUp();
    }

    void runAll() {
        std::vector<Task> ready;
        {
            const std::scoped_lock lock(mutex);
            ready.swap(tasks);
        }
        for (Task &task : ready) {
            task();
        }
    }

    void close() {
        const std::scoped_lock lock(mutex);
        isClosed = true;
        tasks.clear();
    }

private:
    std::function<void()> wakeUp;
    std::mutex mutex;
    std::vector<Task> tasks;
    bool isClosed = false;
};

}  // namespace ktplace::gui
