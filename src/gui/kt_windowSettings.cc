#include "gui/kt_windowSettings.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <imgui_internal.h>
#include <string>
#include <utility>

namespace ktplace::gui {

namespace {

constexpr std::size_t maxRecentDesigns = 8;
constexpr const char *section = "KTPlace";
const std::string recentKey = "Recent=";

constexpr auto sidePanels = std::to_array<std::pair<const char *, SidePanel WindowSettings::*>>({
    {"Left", &WindowSettings::left},
    {"Right", &WindowSettings::right},
    {"Bottom", &WindowSettings::bottom},
});

}  // namespace

WindowSettings::WindowSettings(std::string path) : file(std::move(path)) {
    ImGui::GetIO().IniFilename = file.empty() ? nullptr : file.c_str();
    ImGuiSettingsHandler handler;
    handler.TypeName = section;
    handler.TypeHash = ImHashStr(section);
    handler.UserData = this;
    handler.ReadOpenFn = [](ImGuiContext *, ImGuiSettingsHandler *own, const char *) {
        return own->UserData;
    };
    handler.ReadLineFn = [](ImGuiContext *, ImGuiSettingsHandler *own, void *, const char *line) {
        static_cast<WindowSettings *>(own->UserData)->read(line);
    };
    handler.WriteAllFn = [](ImGuiContext *, ImGuiSettingsHandler *own, ImGuiTextBuffer *out) {
        static_cast<const WindowSettings *>(own->UserData)->write(*out);
    };
    ImGui::AddSettingsHandler(&handler);
    if (!file.empty()) {
        ImGui::LoadIniSettingsFromDisk(file.c_str());
    }
}

WindowSettings::~WindowSettings() {
    if (!file.empty()) {
        ImGui::SaveIniSettingsToDisk(file.c_str());
    }
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::RemoveSettingsHandler(section);
}

void WindowSettings::read(const std::string &line) {
    if (line.starts_with(recentKey) && recentDesigns.size() < maxRecentDesigns) {
        recentDesigns.push_back(line.substr(recentKey.size()));
        return;
    }
    int savedWidth = 0;
    int savedHeight = 0;
    if (std::sscanf(line.c_str(), "Size=%d,%d", &savedWidth, &savedHeight) == 2 &&
        savedWidth >= 400 && savedHeight >= 300) {
        width = savedWidth;
        height = savedHeight;
    }
    for (const auto &[key, panel] : sidePanels) {
        float size = 0.0F;
        int isShown = 0;
        if (std::sscanf(line.c_str(), std::format("{}=%f,%d", key).c_str(), &size, &isShown) == 2) {
            this->*panel = {.size = size, .isShown = isShown != 0};
        }
    }
}

void WindowSettings::write(ImGuiTextBuffer &out) const {
    out.appendf("[%s][Window]\nSize=%d,%d\n", section, width, height);
    for (const auto &[key, panel] : sidePanels) {
        const SidePanel &shown = this->*panel;
        out.appendf("%s=%.0f,%d\n", key, shown.size, static_cast<int>(shown.isShown));
    }
    for (const std::string &design : recentDesigns) {
        out.appendf("%s%s\n", recentKey.c_str(), design.c_str());
    }
    out.append("\n");
}

void WindowSettings::addRecentDesign(const std::string &design) {
    const std::string path = std::filesystem::absolute(design).lexically_normal().string();
    std::erase(recentDesigns, path);
    recentDesigns.insert(recentDesigns.begin(), path);
    recentDesigns.resize(std::min(recentDesigns.size(), maxRecentDesigns));
    ImGui::MarkIniSettingsDirty();
}

std::string WindowSettings::getDefaultFile() {
    const char *home = std::getenv("HOME");
    return home == nullptr || *home == '\0'
               ? std::string()
               : (std::filesystem::path(home) / ".ktplace_window.ini").string();
}

}  // namespace ktplace::gui
