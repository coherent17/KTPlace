#pragma once

#include "gui/kt_layout.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ktplace::gui {

class LayoutView;

class LocatePanel {
public:
    enum class Target : std::uint8_t { Cells, Nets };

    explicit LocatePanel(LayoutView &layoutView) : view(layoutView) {}

    void open();
    void draw();
    void search(const std::string &pattern, Target target);
    [[nodiscard]] const std::vector<std::uint32_t> &getFound() const {
        return found;
    }

private:
    struct Search {
        std::shared_ptr<const LayoutGeometry> design;
        std::string pattern;
        Target target = Target::Cells;

        friend bool operator==(const Search &, const Search &) = default;
    };

    void update();
    void choose(std::vector<std::uint32_t> ids, bool wantsZoom);
    void drawHeader();
    void drawMatches();

    LayoutView &view;
    bool isOpen = false;
    bool wantsFocus = false;
    Search wanted;
    Search done;
    std::vector<std::uint32_t> found;
};

}  // namespace ktplace::gui
