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
    void drawPlayer();
    void togglePlaying();
    void step(int count);
    [[nodiscard]] bool isPlaying() const {
        return playing;
    }
    [[nodiscard]] bool hasHistory() const {
        return frames.size() > 1;
    }

private:
    struct Section {
        std::size_t start = 0;
        std::size_t end = 0;
        ImVec4 color;
    };

    [[nodiscard]] std::vector<Section> getSections() const;
    [[nodiscard]] double getChangeAt(std::size_t index) const;
    void goTo(std::size_t index, bool isSmooth);
    void seek(float share);
    void thinOut();
    void drawSummary() const;
    void drawChart();
    void drawStage(const Section &section, bool isFirst, bool isLast);
    void drawTrack(float width);

    LayoutView &view;
    std::vector<std::shared_ptr<const LayoutFrame>> frames;
    std::size_t position = 0;
    bool playing = false;
    double nextStep = 0.0;
};

}  // namespace ktplace::gui
