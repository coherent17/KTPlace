#pragma once

#include <cstddef>
#include <deque>
#include <imgui.h>
#include <optional>
#include <string>
#include <string_view>

namespace ktplace::gui {

class TextView {
public:
    void append(std::string_view text, const ImVec4 &color);
    void clear();
    [[nodiscard]] bool isEmpty() const {
        return lines.empty();
    }
    void draw(float height, std::string_view filter = {});
    [[nodiscard]] std::string getText() const;

private:
    struct Line {
        std::string text;
        ImVec4 color;
    };
    struct MarkedLines {
        std::size_t start = 0;
        std::size_t end = 0;
    };

    [[nodiscard]] std::string getSelectedText() const;
    void drawLine(std::size_t index);
    void drawMenu();

    std::deque<Line> lines;
    std::optional<MarkedLines> marked;
    bool isFollowing = true;
};

}  // namespace ktplace::gui
