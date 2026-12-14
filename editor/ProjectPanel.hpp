#pragma once
// The Project panel (ProjectPanel.cpp): its state, asset import and drag-and-drop helpers, the folder tree, asset colour
// labels, thumbnails and DrawProject. Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B,
// move 15a).
#include "EditorState.hpp"
#include "ProjectBrowser.hpp"   // okaypb::Browser
#include "okay/UI/UIPainter.hpp"   // okay::ui2d::Tex
#include <filesystem>
#include <memory>
#include <string>

namespace okay { class GameObject; }

namespace oked {

// The Assets folder the Project panel is browsing (OS file drops and Import copy here), its file logic and the
// selected file (the Inspector shows its import settings).
extern std::string g_assetImportDir;
extern std::unique_ptr<okaypb::Browser> g_pb;
extern std::string g_projectSelected;
extern std::string g_pbRoot;
// A model's "Scale" import setting applied to a newly added model.
void ApplyModelImportScale(okay::GameObject* root, const std::string& path);
// Copy an external file into the project's Assets (into destDir, or the current import folder); the new path or "".
std::string ImportAssetFile(const std::string& srcPath, std::filesystem::path destDir);
// The Project panel's view preferences (okay_projectview.txt).
void SaveProjectViewPrefs();
// Thumbnails: the per-frame budget, and forgetting one whose file changed.
void ProjectThumbFrame();
void ProjectForgetThumb(const std::string& abs);
okay::ui2d::Tex ProjectThumb(const std::string& abs);
// Save an object as a prefab file in a folder (the UI menu uses it too).
void SavePrefabInto(okay::GameObject* go, const std::filesystem::path& destDir);
// The Project panel window.
void DrawProject(okay::editor::EditorState& ed);

} // namespace oked
