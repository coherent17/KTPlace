#include "gui/kt_fileDialog.h"

#include "gui/kt_theme.h"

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

const char *getWindowTitle(FileDialog::Kind kind) {
    switch (kind) {
        case FileDialog::Kind::Design:
            return "Open a design###files";
        case FileDialog::Kind::Script:
            return "Choose a Tcl script###files";
        case FileDialog::Kind::Image:
            break;
    }
    return "Save the view as an image###files";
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
    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    if (ImGui::BeginTable("entries", 2, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg,
                          ImVec2(0.0F, -footer))) {
        ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 2.0F);
        ImGui::TableSetupColumn("kind", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        for (std::size_t k = 0; k < entries.size(); ++k) {
            const Entry &entry = entries[k];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const float side = ImGui::GetTextLineHeight();
            const ImVec2 corner = ImGui::GetCursorScreenPos();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 1.5F * side);
            if (ImGui::Selectable(
                    entry.name.c_str(), marked == k,
                    ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                marked = k;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    (entry.isChoice ? chosen : next) = folder / entry.name;
                }
            }
            if (entry.isDirectory) {
                drawIcon(*ImGui::GetWindowDrawList(), Icon::Open, corner, side,
                         ImGui::GetColorU32(entry.isChoice ? Theme::accent : Theme::muted));
            }
            ImGui::TableNextColumn();
            drawHeading(entry.description);
        }
        ImGui::EndTable();
    }
    if (next) {
        enter(*next);
    } else if (chosen) {
        choose(*chosen);
    }
}

void FileDialog::draw() {
    if (wantsOpen) {
        ImGui::OpenPopup("###files");
        wantsOpen = false;
    }
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowSize(ImVec2(44.0F * unit, 32.0F * unit), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));
    bool isOpen = true;
    if (!ImGui::BeginPopupModal(getWindowTitle(kind), &isOpen)) {
        return;
    }
    if (ImGui::Button("Up")) {
        enter(folder.parent_path());
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0F);
    if (ImGui::InputText("##folder", &folderText, ImGuiInputTextFlags_EnterReturnsTrue)) {
        enter(folderText);
    }
    drawEntries();
    if (kind == Kind::Image) {
        ImGui::SetNextItemWidth(18.0F * unit);
        ImGui::InputText("##name", &fileName);
        ImGui::SameLine();
    }
    const bool canChoose =
        kind == Kind::Image ? !fileName.empty() : marked && entries[*marked].isChoice;
    ImGui::BeginDisabled(!canChoose);
    if (ImGui::Button(kind == Kind::Image ? "Save" : "Open")) {
        choose(folder / (kind == Kind::Image ? fileName : entries[*marked].name));
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::Shortcut(ImGuiKey_Escape)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

}  // namespace ktplace::gui
