#pragma once

namespace ktplace::gui {

class LayoutView;
class TaskQueue;

class LayoutCommandBinding {
public:
    LayoutCommandBinding(LayoutView &view, TaskQueue &tasks);
    ~LayoutCommandBinding();

    LayoutCommandBinding(const LayoutCommandBinding &) = delete;
    LayoutCommandBinding &operator=(const LayoutCommandBinding &) = delete;
};

}  // namespace ktplace::gui
