#pragma once

#include "gui/kt_layout.h"

#include <cstddef>
#include <imgui.h>
#include <memory>
#include <vector>

namespace ktplace::gui {

class LayoutView;

class FlowPanel {
public:
    explicit FlowPanel(LayoutView &layoutView) : view(layoutView) {}

    void clear();
    void add(std::shared_ptr<const LayoutFrame> frame);
    void drawStages();
    void drawTimeline();
    void togglePlaying();
    void step(int count);
    [[nodiscard]] bool isPlaying() const {
        return playing;
    }

private:
    struct Section {
        std::size_t start = 0;
        std::size_t end = 0;
        ImVec4 color;
    };

    [[nodiscard]] std::vector<Section> getSections() const;
    void goTo(std::size_t index, bool isSmooth);
    void thinOut();
    void drawStage(const LayoutFrame &frame, const Section &section, const LayoutFrame *before);
    void drawChart();

    LayoutView &view;
    std::vector<std::shared_ptr<const LayoutFrame>> frames;
    std::size_t position = 0;
    bool playing = false;
    double nextStep = 0.0;
};

}  // namespace ktplace::gui
