#include "gui/kt_fileDialog.h"

#include "gui/kt_theme.h"
#include "gui/kt_widgets.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

namespace ktplace::gui {

namespace {

namespace fs = std::filesystem;

const char *getTitle(FileDialog::Kind kind) {
    switch (kind) {
        case FileDialog::Kind::Design:
            return "Open a design";
        case FileDialog::Kind::Script:
            return "Choose a Tcl script";
        case FileDialog::Kind::Image:
            break;
    }
    return "Save the view as an image";
}

std::string getDesignFormat(const fs::path &directory) {
    std::error_code failure;
    for (const fs::directory_entry &file : fs::directory_iterator(directory, failure)) {
        const std::string name = file.path().filename().string();
        const auto endsIn = [&name](std::string_view end) {
            return name.ends_with(end) || name.ends_with(std::string(end) + ".gz");
        };
        if (endsIn(".def")) {
            return "LEF/DEF design";
        }
        if (endsIn(".aux") || endsIn(".nodes")) {
            return "Bookshelf design";
        }
    }
    return {};
}

}  // namespace

void FileDialog::open(Kind newKind, const std::string &start,
                      std::function<void(const std::string &)> chosenHandler) {
    kind = newKind;
    handler = std::move(chosenHandler);
    fileName = kind == Kind::Image ? "layout.png" : "";
    std::error_code failure;
    const fs::path given = start.empty() ? fs::current_path() : fs::absolute(start, failure);
    enter(start.empty() ? given : given.parent_path());
    wantsOpen = true;
}

void FileDialog::enter(const fs::path &path) {
    std::error_code failure;
    if (!fs::is_directory(path, failure)) {
        folderText = folder.string();
        return;
    }
    folder = path;
    folderText = folder.string();
    marked.reset();
    entries.clear();
    for (const fs::directory_entry &file :
         fs::directory_iterator(folder, fs::directory_options::skip_permission_denied, failure)) {
        const std::string name = file.path().filename().string();
        if (name.starts_with('.')) {
            continue;
        }
        Entry entry{.name = name, .description = {}, .isDirectory = file.is_directory(failure)};
        if (entry.isDirectory) {
            entry.description = kind == Kind::Design ? getDesignFormat(file.path()) : "";
            entry.isChoice = !entry.description.empty();
        } else {
            entry.isChoice = kind == Kind::Script && name.ends_with(".tcl");
            entry.description = entry.isChoice ? "Tcl script" : "";
        }
        if (entry.isDirectory || entry.isChoice) {
            entries.push_back(std::move(entry));
        }
    }
    std::ranges::stable_sort(entries, {}, [](const Entry &entry) {
        return std::tuple(!entry.isDirectory, entry.name);
    });
}

void FileDialog::choose(const fs::path &path) {
    ImGui::CloseCurrentPopup();
    handler(path.string());
}

void FileDialog::drawEntries() {
    std::optional<fs::path> next;
    std::optional<fs::path> chosen;
    if (ImGui::BeginChild("entries", ImVec2(0.0F, -getPixels(42.0F)))) {
        for (std::size_t k = 0; k < entries.size(); ++k) {
            const Entry &entry = entries[k];
            if (drawRow({.icon = entry.isDirectory ? Icon::Folder : Icon::File,
                         .iconColor = entry.isChoice ? Theme::accent : Theme::faint,
                         .text = entry.name,
                         .note = entry.description,
                         .isMarked = marked == k})) {
                marked = k;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    (entry.isChoice ? chosen : next) = folder / entry.name;
                }
            }
        }
    }
    ImGui::EndChild();
    if (next) {
        enter(*next);
    } else if (chosen) {
        choose(*chosen);
    }
}

void FileDialog::drawFooter() {
    const bool isImage = kind == Kind::Image;
    if (isImage) {
        ImGui::SetNextItemWidth(getPixels(300.0F));
        ImGui::InputText("##name", &fileName);
        ImGui::SameLine();
    }
    drawAligned("answers", 1.0F, [&] {
        if (drawButton({.label = "Cancel", .look = ButtonLook::Soft})) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (drawButton(
                {.label = isImage ? "Save" : "Open",
                 .look = ButtonLook::Primary,
                 .isEnabled = isImage ? !fileName.empty() : marked && entries[*marked].isChoice})) {
            choose(folder / (isImage ? fileName : entries[*marked].name));
        }
    });
}

void FileDialog::draw() {
    if (std::exchange(wantsOpen, false)) {
        ImGui::OpenPopup("files");
    }
    ImGui::SetNextWindowSize(ImVec2(getPixels(700.0F), getPixels(540.0F)), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));
    if (!ImGui::BeginPopupModal("files", nullptr,
                                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        return;
    }
    drawStrong(getTitle(kind), 20.0F);
    ImGui::Spacing();
    if (drawButton({.icon = Icon::ArrowUp, .hint = {"Up one folder"}, .look = ButtonLook::Soft})) {
        enter(folder.parent_path());
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::InputText("##folder", &folderText, ImGuiInputTextFlags_EnterReturnsTrue)) {
        enter(folderText);
    }
    drawEntries();
    drawFooter();
    ImGui::EndPopup();
}

}  // namespace ktplace::gui
