// File > Import Unity Project... (see UnityImportUI.hpp).
#include "UnityImportUI.hpp"
#include "ModalGuard.hpp"   // OpenModalWhenFree: one question at a time
#include "EditorCommon.hpp"
#include "EditorWidgets.hpp"
#include "ConsolePanel.hpp"
#include "FileDialog.hpp"
#include "okay/Scene/UnityFiles.hpp"

#include <filesystem>
#include <vector>

namespace oked {

// defined in main.cpp
void ShowErrorPopup(const std::string& title, const std::string& text);

namespace {

constexpr const char* kTitle = "Import Unity Project";

struct Import {
    bool open = false, shown = false;
    std::string from, to;
    std::vector<std::string> replaced;   // scenes of the open project that would be written over
    std::string result;                  // the report, once done ("" = still asking)
};
Import g_import;

void Run() {
    okay::unityfiles::Report report;
    std::string error;
    const int scenes = okay::unityfiles::ImportProject(g_import.from, g_import.to, &report, &error);
    g_import.result = scenes > 0 ? "Imported " + std::to_string(scenes) + (scenes == 1 ? " scene: " : " scenes: ") + report.Summary()
                                 : "Nothing was imported: " + error + "\n" + report.Summary();
    ConsoleLog(g_import.result, scenes > 0 ? 0 : 2);
}

}  // namespace

void PickUnityProject(const std::string& projectDir) {
    if (projectDir.empty()) {
        ShowErrorPopup("Open a project first", "The Unity scenes are added to the open project. Open or make one, then import.");
        return;
    }
    okay::filedialog::FolderOne("Choose the Unity project's folder", "", [projectDir](const std::string& picked) {
        std::filesystem::path from(picked);
        if (from.filename() == "Assets") from = from.parent_path();
        std::error_code ec;
        if (!std::filesystem::is_directory(from / "Assets", ec)) {
            ShowErrorPopup("That isn't a Unity project", "There is no Assets folder in \"" + from.string() + "\". Pick the folder that holds Assets.");
            return;
        }
        g_import = {};
        g_import.from = from.string();
        g_import.to = projectDir;
        g_import.replaced = okay::unityfiles::ScenesReplacedBy(g_import.from, projectDir);
        g_import.open = true;
    });
}

void DrawUnityImport() {
    okayed::modalguard::HoldModal(kTitle, g_import.open, g_import.shown);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(UiPx(560), 0), ImGuiCond_Always);
    if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) return;
    bool close = false;   // (Escape: HoldModal)
    if (g_import.result.empty()) {
        ImGui::TextWrapped("From: %s", g_import.from.c_str());
        ImGui::TextWrapped("Scenes, templates, materials, models and sounds are added to this project. Scripts are only listed. "
                           "The Unity project is not changed. A large project can take a while.");
        if (!g_import.replaced.empty()) {
            ImGui::TextWrapped("These scenes in your project will be REPLACED, and your changes to them lost:");
            constexpr std::size_t kShown = 8;
            for (std::size_t i = 0; i < g_import.replaced.size() && i < kShown; ++i) ImGui::BulletText("%s", g_import.replaced[i].c_str());
            if (g_import.replaced.size() > kShown) ImGui::Text("and %d more", (int)(g_import.replaced.size() - kShown));
        }
        ImGui::Dummy(ImVec2(0, UiPx(6)));
        if (ImGui::Button(g_import.replaced.empty() ? "Import" : "Replace and import", ImVec2(UiPx(170), 0))) Run();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(UiPx(110), 0))) close = true;
    } else {
        ImGui::BeginChild("##report", ImVec2(0, UiPx(220)));
        ImGui::TextWrapped("%s", g_import.result.c_str());
        ImGui::EndChild();
        if (ImGui::Button("Close", ImVec2(UiPx(110), 0))) close = true;
    }
    if (close) { g_import = {}; ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

}  // namespace oked
