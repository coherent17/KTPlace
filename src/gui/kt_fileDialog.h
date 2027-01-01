#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ktplace::gui {

class FileDialog {
public:
    enum class Kind : std::uint8_t { Design, Script, Image };

    void open(Kind newKind, const std::string &start,
              std::function<void(const std::string &)> chosenHandler);
    void draw();

private:
    struct Entry {
        std::string name;
        std::string description;
        bool isDirectory = false;
        bool isChoice = false;
    };

    void enter(const std::filesystem::path &path);
    void choose(const std::filesystem::path &path);
    void drawEntries();
    void drawFooter();

    Kind kind = Kind::Design;
    std::function<void(const std::string &)> handler;
    std::filesystem::path folder;
    std::string folderText;
    std::string fileName;
    std::vector<Entry> entries;
    std::optional<std::size_t> marked;
    bool wantsOpen = false;
};

}  // namespace ktplace::gui
