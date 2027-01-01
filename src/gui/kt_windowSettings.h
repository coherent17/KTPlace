#pragma once

#include <string>
#include <vector>

struct ImGuiTextBuffer;

namespace ktplace::gui {

struct SidePanel {
    float size = 0.0F;
    bool isShown = true;
};

class WindowSettings {
public:
    explicit WindowSettings(std::string path);
    ~WindowSettings();

    WindowSettings(const WindowSettings &) = delete;
    WindowSettings &operator=(const WindowSettings &) = delete;

    void addRecentDesign(const std::string &design);
    [[nodiscard]] const std::vector<std::string> &getRecentDesigns() const {
        return recentDesigns;
    }

    [[nodiscard]] static std::string getDefaultFile();

    int width = 1600;
    int height = 1000;
    SidePanel left{.size = 268.0F};
    SidePanel right{.size = 404.0F};
    SidePanel bottom{.size = 236.0F};

private:
    void read(const std::string &line);
    void write(ImGuiTextBuffer &out) const;

    std::string file;
    std::vector<std::string> recentDesigns;
};

}  // namespace ktplace::gui
