// The Project panel (ProjectPanel.hpp): its state (the okaypb::Browser, selection, clipboard, favourites, view
// preferences), the asset import and drag-and-drop helpers, the folder tree, asset colour labels, thumbnails and
// DrawProject. Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 15a): only the
// includes, the namespace lines and the linkage of the names main.cpp still uses differ.
#include "EditorCommon.hpp"
#include "ProjectPanel.hpp"
#include "MainShared.hpp"
#include "EditorState.hpp"
#include "EditorPerf.hpp"
#include "okay/Core/Memory.hpp"
#include "okay/Animation/AnimationLogic.hpp"
#include "SaveBeforePrompt.hpp"
#include "ObjectRef.hpp"
#include "okay/Render/TextureCacheFiles.hpp"
#include "okay/Render/ModelImportProblem.hpp"
#include "OwnSwitches.hpp"
#include "RendererSettingsPanel.hpp"
#include "OwnStack.hpp"
#include "CrashHandler.hpp"
#include "ActionExport.hpp"
#include "MenuBarModel.hpp"
#include "ToolbarModel.hpp"
#include "SaveShortcutModel.hpp"
#include "HierarchyContextModel.hpp"
#include "SceneAddMenu.hpp"
#include "ControllerInspectorUi.hpp"
#include "VehicleEditorUi.hpp"
#include "MenuEntriesUI.hpp"
#include "ProjectState.hpp"
#include "BuildSecrets.hpp"
#include "BuildSettingsWindow.hpp"
#include "AndroidBuild.hpp"
#include "InstallerBuilderHook.hpp"
#include "BuildGame.hpp"
#include "Updater.hpp"
#include "WorkerCall.hpp"
#include "FindInFiles.hpp"
#include "ScriptEditorAppHost.hpp"
#include "VisualScriptAppHost.hpp"
#include "AssetManagerWindow.hpp"
#include "PluginsWindow.hpp"
#include "AnimationTab.hpp"
#include "ActionsTable.hpp"
#include "ProjectWindows.hpp"
#include "SceneUIEdit.hpp"
#include "ActionsEditor.hpp"
#include "PanelLayout.hpp"
#include "EditorSelfTest.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include "okay/Input/PlatformKeys.hpp"
#include "FpHandsWindow.hpp"
#include "AnimatorWindow.hpp"
#include "TimelineWindow.hpp"
#include "NavigationWindow.hpp"
#include "DialogueWindow.hpp"
#include "BehaviorTreeWindow.hpp"
#include "okay/Components/PhysicsToyPresets.hpp"
#include "okay/Components/BehaviorTreeRunner.hpp"
#include "okay/AntiCheat/DetectInspector.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/AssetManager.hpp"
#include "okay/Render/TextureAsset.hpp"
#include "LocalizationWindow.hpp"
#include "ContentEditors.hpp"
#include "WeaponEditor.hpp"
#include "okay/Core/Utf8.hpp"
#include "okay/Core/BuildPipeline.hpp"
#include "okay/Core/BuildInfo.hpp"
#include "okay/Core/Clock.hpp"
#include <cstdio>
#include "LevelTools.hpp"
#include "SplineTools.hpp"
#include "WindTools.hpp"
#include "VolumeTools.hpp"
#include "okay/Components/HoldPrompt.hpp"
#include "okay/Components/LocalPlayerInput.hpp"
#include "okay/Components/UIOwnerData.hpp"
#include "okay/Render/LightingPresets.hpp"
#include "okay/Render/LightProbeBake.hpp"
#include "okay/Render/SceneLightBake.hpp"
#include "okay/Render/GpuTexture.hpp"
#include "okay/Render/Lightmap.hpp"
#include "okay/Modeling/EditTransform.hpp"
#include "okay/Modeling/MaterialLibrary.hpp"
#include "okay/Modeling/MeshUndo.hpp"
#include "okay/Modeling/ModelOpUndo.hpp"
#include "okay/Modeling/ShapeOps.hpp"
#include "okay/Modeling/MeshExport.hpp"
#include "okay/Modeling/MeshLibrary.hpp"
#include "okay/Optimize/MeshSimplify.hpp"
#include "okay/Modeling/Curve.hpp"
#include "okay/Modeling/Remesh.hpp"
#include "okay/Modeling/Reference.hpp"
#include "okay/Modeling/Arrange.hpp"
#include "okay/Modeling/ScreenSelect.hpp"
#include "okay/Modeling/SelectOps.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/MeshAsset.hpp"
#include "okay/Modeling/PolyMesh.hpp"
#include "GuidedPanel.hpp"
#include "ModelingEasyUi.hpp"
#include "ModelingHighlight.hpp"
#include "ModelingSidebarUi.hpp"
#include "PreviewFraming.hpp"
#include "ModelingToolIndex.hpp"
#include "ModelingStarters.hpp"
#include "okay/Modeling/PolyOps.hpp"
#include "okay/Modeling/UVUnwrap.hpp"
#include "okay/Render/SkyStars.hpp"
#include "okay/Render/RendererFeatures.hpp"
#include "okay/Render/GLRenderer.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayShader.hpp"
#include "okay/Render/Culling.hpp"
#include "okay/Render/D3D11Renderer.hpp"
#include "okay/Render/ShaderBundle.hpp"
#include "okay/Core/Paths.hpp"
#include "okay/Core/Profiler.hpp"
#include "okay/Core/SystemCost.hpp"
#include "okay/Components/ControllerPresets.hpp"
#include "okay/Core/FrameOverlay.hpp"
#include "okay/Render/OcclusionOverlay.hpp"
#include "okay/Animation/HumanoidLibrary.hpp"
#include "okay/Animation/PlayerSetup.hpp"
#include "okay/Animation/ClipGraph.hpp"
#include "okay/Render/ModelImport.hpp"
#include "okay/Scene/UITemplates.hpp"
#include "okay/Components/SettingsScreen.hpp"
#include "okay/Components/CaptionOverlay.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Core/GameSaves.hpp"
#include "okay/UI/TooltipPlace.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "PlatformDisplays.hpp"
#include "okay/Scene/UIStyles.hpp"
#include "okay/Scene/UILayoutTools.hpp"
#include "okay/Platform/PlayFab/PlayFab.hpp"
#include "okay/Platform/NativeFetch.hpp"
#include "DialogService.hpp"
#include "EditorFrameTick.hpp"
#include "Splash.hpp"
#include "OkayScriptUIBridge.hpp"
#include "QuitPromptState.hpp"
#include "LauncherWatch.hpp"
#include "HangWatchdog.hpp"
#include "UIInspectorLayout.hpp"
#include "InspectorPanel.hpp"
#include "okay/Scene/DisplayNames.hpp"
#include "PrefabEdit.hpp"
#include "InspectorModel.hpp"
#include "UIMenuModel.hpp"
#include "UIGalleryWindow.hpp"
#include "okay/Scene/UIScreens.hpp"
#include "UIRuntimeTools.hpp"
#include "UIInspectorOverlay.hpp"
#include "UIInspectorWidgetsMore.hpp"
#include "OkayPanels.hpp"
#include "okay/AntiCheat/AntiCheatIntegrity.hpp"
#include "FileDialog.hpp"
#include "PlatformClipboard.hpp"
#include "ImGuiPainterRenderer.hpp"
#include "PainterBridge.hpp"
#include "OwnPainter.hpp"
#include "ImGuiPlatformFeed.hpp"
#include <numeric>
#include <algorithm>
#include <iterator>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <map>
#include <memory>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <set>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <deque>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <cctype>
#include <vector>
#include "ScriptText.hpp"
#include "PluginScriptApi.hpp"
#include "VsCanvasTools.hpp"
#include "VisualScriptModel.hpp"
#include "ScriptingDensity.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Core/HardwareStartup.hpp"
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Platform/WindowLogic.hpp"
#include "AppIcon.hpp"
#include "OkayTheme.hpp"
#include "AppearanceUI.hpp"
#include "ControllersPageUI.hpp"
#include "imgui.h"
#include "AnimatorPreview.hpp"
#include "imgui_internal.h"
#include "okay/UI/OkayUIDock.hpp"
#include "EditorTabs.hpp"
#include "SignInGate.hpp"
#include "ModalGuard.hpp"
#include "OkayThreads.hpp"
#include "okay/Platform/Account/Account.hpp"
#include "EditorLayoutMath.hpp"
#include "SceneGizmos.hpp"
#include "okay/Scripting/OkayScriptVM.hpp"
#include "okay/Animation/HumanoidActions.hpp"
#include "okay/Components/Seat.hpp"
#include "okay/Scripting/ScriptUI.hpp"
#include "okay/Scripting/StarterScripts.hpp"
#include "okay/Lua/LuaScriptVM.hpp"
#include "okay/JavaScript/JavaScriptVM.hpp"
#include "okay/Scripting/CSharpScriptVM.hpp"
#include "okay/Scene/EnsureCamera.hpp"
#include "ScriptAssist.hpp"
#include "ScriptIdeApp.hpp"
#include "GameFiber.hpp"
#include "okay/VisualScript/VsDebug.hpp"
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/Scripting/ScriptHotReload.hpp"
#include "okay/VisualScript/VsVariables.hpp"
#include "VsVariablePanel.hpp"
#include "AnimComponentNames.hpp"
#include "ExamplesRoot.hpp"
#include "NodePlayground.hpp"
#include "InputDebugger.hpp"
#include "InputActionsWindow.hpp"
#include "TemplateTable.hpp"
#include "MobileSettingsPanel.hpp"
#include "ModulesPanelUI.hpp"
#include "AutoPerf.hpp"
#include "EditorWidgets.hpp"
#include "ConsolePanel.hpp"
#include "ProblemsPanel.hpp"
#include "HierarchyPanelModel.hpp"
#include "OkayUIPen.hpp"
#include "okay/Graphics/Image.hpp"
#include "SceneManagerPanel.hpp"
#include "NetSimPanel.hpp"
#include "DeviceEmulator.hpp"
#include "okay/Platform/Mobile.hpp"
#include "AntiCheatSetupUi.hpp"
#include "UIPreviewPainter.hpp"
#include "okay/UI/UIRenderer.hpp"
#include "AppRestart.hpp"
#include "UpdaterCore.hpp"
#include "TestBuild.hpp"
#include "ProjectUpgradeUI.hpp"
#include "ProjectUpgrade.hpp"
#include "okay/Core/ThumbnailCache.hpp"
#include "ProjectBrowser.hpp"
#include "ProjectPanelUI.hpp"
#include "ProjectTabs.hpp"
#include "ProjectLayout.hpp"
#include "ProjectNewAssets.hpp"
#include "ProjectList.hpp"
#include "WebRun.hpp"
#include "AutomationEditor.hpp"
#include "AutomationOps.hpp"
#include "AutosaveModel.hpp"
#include "MenuActions.hpp"
#include "LaunchFile.hpp"
#include "okay/Core/FileCopy.hpp"

namespace oked {

// Lowercase a copy of a string (main.cpp).
std::string Lower(std::string s);

// Cached albedo color of a .okaymat — a cheap material "thumbnail" for the
// Project browser (a real render would need a preview scene). Reloads when the
// file's write time changes, so edits show up without a restart.
static bool GetMaterialSwatch(const std::string& path, ImVec4& out) {
    struct Entry { ImVec4 col; std::filesystem::file_time_type mtime; bool ok; };
    static std::unordered_map<std::string, Entry> cache;
    std::error_code ec;
    auto mt = std::filesystem::last_write_time(path, ec);
    auto it = cache.find(path);
    if (it != cache.end() && (ec || it->second.mtime == mt)) {
        out = it->second.col;
        return it->second.ok;
    }
    okay::Material m;
    bool ok = okay::Material::LoadFromFile(path, m);
    Entry e{ImVec4(m.color.r, m.color.g, m.color.b, 1.0f), mt, ok};
    cache[path] = e;
    out = e.col;
    return ok;
}

// Compact "modified ago" stamp for a file: "now", "5m", "3h", "12d" ("" if the
// time can't be read). Used by the Project list's Date column.
static std::string AgoShort(std::int64_t modifiedEpochSeconds) {
    if (modifiedEpochSeconds <= 0) return {};
    auto secs = static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count()) - static_cast<long long>(modifiedEpochSeconds);
    if (secs < 0) secs = 0;
    if (secs < 60)    return "now";
    if (secs < 3600)  return std::to_string(secs / 60) + "m";
    if (secs < 86400) return std::to_string(secs / 3600) + "h";
    return std::to_string(secs / 86400) + "d";
}

// Visual kind (icon color + short letter) for an asset, by extension.
// An asset's icon: a category (for the drawn glyph), a tint, and a short label.
enum class AssetIcon { Folder, Script, Material, Scene, Prefab, Image, Audio, Mesh, Data, Visual, Generic };
struct AssetKind { ImU32 col; const char* letter; AssetIcon icon; };
bool IsModelExt(const std::string& extLower);   // below: every model format this build imports
static AssetKind KindOf(const std::string& extLower, bool isDir) {
    if (isDir) return {IM_COL32(235, 200, 90, 255), "", AssetIcon::Folder};
    if (extLower == ".okayscene")  return {IM_COL32(90, 150, 240, 255), "SCN", AssetIcon::Scene};
    if (extLower == ".okayprefab") return {IM_COL32(80, 210, 225, 255), "PFB", AssetIcon::Prefab};
    if (extLower == ".png" || extLower == ".jpg" || extLower == ".jpeg" ||
        extLower == ".bmp" || extLower == ".tga") return {IM_COL32(110, 200, 120, 255), "IMG", AssetIcon::Image};
    if (extLower == ".wav")        return {IM_COL32(230, 160, 70, 255), "WAV", AssetIcon::Audio};
    if (extLower == ".okay")       return {IM_COL32(120, 180, 255, 255), "OKS", AssetIcon::Script};
    if (extLower == ".lua" || extLower == ".js" || extLower == ".cs") return {IM_COL32(150, 140, 235, 255), "SCR", AssetIcon::Script};
    if (extLower == ".okaymat")    return {IM_COL32(235, 110, 170, 255), "MAT", AssetIcon::Material};
    if (extLower == ".okaydata")   return {IM_COL32(110, 205, 190, 255), "DAT", AssetIcon::Data};
    if (extLower == ".obj" || IsModelExt(extLower)) return {IM_COL32(150, 175, 210, 255), "MDL", AssetIcon::Mesh};   // .fbx, .gltf, .glb ... were "File"
    if (extLower == ".ogg" || extLower == ".mp3" || extLower == ".flac") return {IM_COL32(230, 160, 70, 255), "AUD", AssetIcon::Audio};
    if (extLower == ".okayvs")     return {IM_COL32(150, 200, 170, 255), "VS",  AssetIcon::Visual};
    if (extLower == ".okayseq")    return {IM_COL32(200, 130, 230, 255), "SEQ", AssetIcon::Visual};
    if (extLower == ".okaydialog") return {IM_COL32(220, 170, 110, 255), "DLG", AssetIcon::Visual};
    if (extLower == ".okayquest")  return {IM_COL32(170, 190, 110, 255), "QST", AssetIcon::Data};
    if (extLower == ".okaybt")     return {IM_COL32(120, 190, 150, 255), "BT",  AssetIcon::Visual};
    if (extLower == ".okayclip")   return {IM_COL32(190, 160, 240, 255), "CLIP", AssetIcon::Visual};
    return {IM_COL32(150, 152, 162, 255), "FILE", AssetIcon::Generic};
}

// A readable type name for an asset category (list view + details strip).
static const char* AssetTypeName(AssetIcon ic) {
    switch (ic) {
        case AssetIcon::Folder:   return "Folder";
        case AssetIcon::Script:   return "Script";
        case AssetIcon::Material: return "Material";
        case AssetIcon::Scene:    return "Scene";
        case AssetIcon::Prefab:   return "Object Template";
        case AssetIcon::Image:    return "Texture";
        case AssetIcon::Audio:    return "Audio Clip";
        case AssetIcon::Mesh:     return "Model";
        case AssetIcon::Data:     return "Data Asset";
        case AssetIcon::Visual:   return "Visual Script";
        default:                  return "File";
    }
}

// Draw a simple type icon inside the cell rect (a folder shape, a script page, a
// material sphere, ...), so scripts/folders/materials are recognizable at a glance.
static void DrawAssetIcon(ImDrawList* dl, ImVec2 mn, ImVec2 mx, const AssetKind& k) {
    ImU32 c = k.col, dim = (k.col & 0x00FFFFFF) | 0x66000000;
    float w = mx.x - mn.x, h = mx.y - mn.y;
    ImVec2 ctr(mn.x + w * 0.5f, mn.y + h * 0.5f);
    float r = (w < h ? w : h) * 0.30f;
    switch (k.icon) {
        case AssetIcon::Folder: {
            ImVec2 a(mn.x + w*0.18f, mn.y + h*0.34f), b(mx.x - w*0.18f, mx.y - h*0.24f);
            dl->AddRectFilled(ImVec2(a.x, a.y - h*0.10f), ImVec2(a.x + w*0.30f, a.y + h*0.04f), c, 2.0f); // tab
            dl->AddRectFilled(a, b, c, 3.0f);
            dl->AddRectFilled(ImVec2(a.x, a.y), ImVec2(b.x, a.y + h*0.06f), dim);
            break;
        }
        case AssetIcon::Script: {  // a page with text lines
            ImVec2 a(mn.x + w*0.28f, mn.y + h*0.18f), b(mx.x - w*0.28f, mx.y - h*0.18f);
            dl->AddRectFilled(a, b, IM_COL32(235,238,245,255), 2.0f);
            for (int i = 0; i < 4; ++i) {
                float y = a.y + (b.y - a.y) * (0.22f + i * 0.2f);
                dl->AddLine(ImVec2(a.x + w*0.06f, y), ImVec2(b.x - w*0.06f, y), c, 1.5f);
            }
            break;
        }
        case AssetIcon::Material: {  // a shaded sphere
            dl->AddCircleFilled(ctr, r, c, 24);
            dl->AddCircleFilled(ImVec2(ctr.x - r*0.32f, ctr.y - r*0.32f), r*0.42f, IM_COL32(255,255,255,120), 16);
            break;
        }
        case AssetIcon::Scene:  dl->AddNgonFilled(ctr, r, c, 6); break;       // hex
        case AssetIcon::Prefab: dl->AddNgonFilled(ctr, r, c, 6);
                                dl->AddCircleFilled(ctr, r*0.4f, IM_COL32(20,30,40,255), 12); break;
        case AssetIcon::Audio: {
            dl->AddRectFilled(ImVec2(ctr.x - r*0.7f, ctr.y - r*0.3f), ImVec2(ctr.x, ctr.y + r*0.3f), c);
            dl->AddTriangleFilled(ImVec2(ctr.x, ctr.y - r*0.7f), ImVec2(ctr.x, ctr.y + r*0.7f), ImVec2(ctr.x + r*0.6f, ctr.y), c);
            break;
        }
        case AssetIcon::Mesh: {   // a cube seen from above a corner: a light top face and two side faces
            const float q = r * 1.05f, hq = q * 0.5f;
            const ImVec2 top(ctr.x, ctr.y - q), lft(ctr.x - q, ctr.y - hq), rgt(ctr.x + q, ctr.y - hq), mid(ctr.x, ctr.y);
            const ImVec2 lb(ctr.x - q, ctr.y + hq), rb(ctr.x + q, ctr.y + hq), bot(ctr.x, ctr.y + q);
            dl->AddQuadFilled(top, rgt, mid, lft, IM_COL32(205, 220, 240, 255));
            dl->AddQuadFilled(lft, mid, bot, lb, c);
            dl->AddQuadFilled(mid, rgt, rb, bot, ((c >> 1) & 0x007f7f7fu) | 0xff000000u);   // the shaded side
            break;
        }
        default:                dl->AddRectFilled(ImVec2(ctr.x - r, ctr.y - r*1.2f), ImVec2(ctr.x + r, ctr.y + r*1.2f), c, 2.0f); break;
    }
}

// Move an asset (file or folder) into a destination folder (drag-and-drop).
// The Assets folder the Project panel is currently browsing — updated each frame by
// DrawProject(). OS file drops (SDL_DROPFILE) and the Import button copy here, so an
// imported file lands in the folder you're looking at. Empty until a project opens.
std::string g_assetImportDir;

// The Project panel's file logic (okaypb): safe create / rename / move / copy / delete with undo and
// reference rewriting. One per project; DrawProject() keeps it pointed at the open project's Assets.
std::unique_ptr<okaypb::Browser> g_pb;
std::string g_projectSelected;   // the file picked in the Project panel (the Inspector shows its import settings)
std::string g_pbRoot;
static EditorState* g_projEd = nullptr;
static std::vector<std::string> g_dragMulti;   // all dragged items when a multi-selection is dragged (the payload carries one)
static void ProjectApplyMoves(const okaypb::Result& r);
// ---- Project panel right-click menus. The item lists come from editor/ProjectContextModel.hpp (pure, tested in
// project_context_model); DrawProject draws them (oked::projectpanel::DrawContextMenu) and runs the chosen id (docs/editor/project_panel.md).
static std::vector<std::string> g_projClip;   // the copy / cut clipboard (paths); DrawProject's s_assetClip is this
static bool g_projClipCut = false;
// A menu drawn before DrawProject's own state exists (a folder in the tree, a starred item) asks for its action here;
// DrawProject runs it in the same frame with the code the grid's menu uses.
struct ProjectMenuRequest { std::string action, path; };
static ProjectMenuRequest g_projReq;
// Expand / collapse asked from a tree folder's menu, applied to the tree nodes as they are drawn next:
// 1 expand every folder inside it, 2 collapse every folder inside it, 3 collapse every folder except it and the ones it is in.
static int g_treeActMode = 0;
static std::string g_treeActPath;
static std::map<std::string, ImGuiID> g_treeIds;   // each drawn tree folder's node id (to reset the ones inside a collapsed folder)
static std::string g_createIn;                     // "Create" from a folder's menu: make it in that folder, not the one being shown
// What a menu action applies to when it is not the grid's selection: the one folder of a tree menu, the one starred item of the
// Favourites list. Set by the request handler, used by the action and the Duplicate / Reimport / Delete / Copy code that follows in
// the same frame, then cleared. Those items are not selected, so the selection (and what the details strip shows) stays as it was.
static std::vector<std::string> g_projTargets;
// The folder the panel must show next frame: the one it was showing was renamed or moved (ProjectApplyMoves sets it).
static std::string g_projGoto;
static void ProjectCtxFill(okaypb::ctx::State& st, const std::string& full, bool isDir);   // what every Project menu needs to know (defined after the colour labels)
// A menu's State is made when its popup opens and kept while it stays open (the popup runs every frame): making it asks the
// database and the disk, which a big folder or a long selection turned into a freeze.
static okaypb::ctx::State& ProjectCtxState(const std::string& key, const std::function<void(okaypb::ctx::State&)>& fill) {
    static okaypb::ctx::State s_state;
    static std::string s_key;
    if (ImGui::IsWindowAppearing() || s_key != key) { s_state = okaypb::ctx::State(); fill(s_state); s_key = key; }
    return s_state;
}
// A model's "Scale" import setting (Project panel > Import Settings): multiplies its size when it is added to a scene.
void ApplyModelImportScale(GameObject* root, const std::string& path) {
    const float s = okay::ModelImportScale(path);
    if (root && root->transform && s != 1.0f) root->transform->localScale = root->transform->localScale * s;
}   // after a rename / move / undo: labels, the open scene
// A UTF-8 path to the editor's native narrow text (the ANSI code page on Windows; a name it cannot hold keeps its UTF-8 text instead of
// throwing while the panel is drawn). See okaypb::paths::ToNative.
static std::string NativePath(const std::string& p) { return okaypb::paths::ToNative(p); }
// The other way: a path as the panel holds it (native narrow text, the ANSI code page on Windows) to the UTF-8 text the asset database
// and okaypb::Browser expect. The panel passed its native text straight in, so on Windows a folder or project with an accented or
// non-Latin name was not found in the database (empty folder, no files). On Linux and macOS both are UTF-8 and this changes nothing.
static std::string DbPath(const std::string& native) { return okaypb::paths::FromNative(native); }
static std::string DbPath(const std::filesystem::path& p) { return p.generic_u8string(); }
static std::vector<std::string> DbPaths(const std::vector<std::string>& native) {
    std::vector<std::string> out; out.reserve(native.size());
    for (const std::string& n : native) out.push_back(DbPath(n));
    return out;
}

// Favorite (pinned) folders shown at the top of the Project panel's tree pane —
// "Favorites" for one-click jumps to folders you use a lot. Session-lived
// (reset on restart), keyed by absolute path.
std::vector<std::string> g_favFolders;   // (old session-wide list: only read once, to move it into the project)
// Favourites now live in the project (<project>/.okay/favourites.txt): files and folders, one star each.
static okaypb::Favourites g_fav;
static std::string g_favRoot;
static void DrawStar(ImDrawList* dl, ImVec2 c, float R, ImU32 col) {   // (the star glyph is tofu in the UI font)
    ImVec2 pts[10];
    for (int k = 0; k < 10; ++k) {
        const float ang = -1.5707963f + k * 0.62831853f, rr = (k % 2 == 0) ? R : R * 0.45f;
        pts[k] = ImVec2(c.x + std::cos(ang) * rr, c.y + std::sin(ang) * rr);
    }
    dl->AddConcavePolyFilled(pts, 10, col);
}

// "Ping" an asset in the Project panel: navigate to its folder and
// highlight it. Set by Inspector fields' "Show in Project"; consumed by DrawProject.
std::string g_pingAsset;

// Project-panel view preferences + favorites, persisted beside the working dir
// (same convention as okay_recent.txt) so they survive editor restarts.
static int   g_projFilter = 0;      // 0 All,1 Scripts,2 Images,3 Scenes,4 Materials,5 Prefabs,6 Data,7 Audio,8 Models
static int   g_projSort   = 0;      // 0 Name, 1 Type, 2 Size, 3 Date
static int   g_projView   = 0;      // 0 grid (tiles), 1 list (rows)
static float g_projCell   = 112.0f; // grid tile size (readable thumbnails; the view menu can shrink them)
static float g_projTreeW  = 200.0f; // folder-tree pane width (drag the splitter)
// The list view's columns (drag a border in its header): the name column's share of the row and the Type, Size and Date widths.
static float g_listNameFrac = 0.5f, g_listTypeW = 124.0f, g_listSizeW = 78.0f, g_listDateW = 76.0f;
void SaveProjectViewPrefs() {
    std::ostringstream f;
    f << "filter " << g_projFilter << "\nsort " << g_projSort
      << "\nview " << g_projView << "\ncell " << (int)g_projCell
      << "\ntreew " << (int)g_projTreeW
      << "\nlistname " << (int)std::lround(g_listNameFrac * 100.0f) << "\nlisttype " << (int)g_listTypeW
      << "\nlistsize " << (int)g_listSizeW << "\nlistdate " << (int)g_listDateW << "\n";
    okayproj::WriteTextAtomic(EditorFile("okay_projectview.txt"), f.str());
}
static void LoadProjectViewPrefs() {
    std::ifstream f(EditorFile("okay_projectview.txt"));
    std::string k;
    while (f >> k) {
        if (k == "fav") {   // rest of the line: a path (may contain spaces)
            std::string p; std::getline(f >> std::ws, p);
            if (!p.empty() && std::find(g_favFolders.begin(), g_favFolders.end(), p) == g_favFolders.end())
                g_favFolders.push_back(p);
        } else {
            int v = 0; if (!(f >> v)) break;
            if      (k == "filter") g_projFilter = v < 0 ? 0 : (v > 8 ? 0 : v);
            else if (k == "sort")   g_projSort   = v < 0 ? 0 : (v > 3 ? 0 : v);
            else if (k == "view")   g_projView   = v != 0 ? 1 : 0;
            else if (k == "cell")   g_projCell   = v < 48 ? 48.0f : (v > 128 ? 128.0f : (float)v);
            else if (k == "treew")  g_projTreeW  = v < 120 ? 120.0f : (v > 480 ? 480.0f : (float)v);
            else if (k == "listname") g_listNameFrac = (float)std::clamp(v, 20, 85) / 100.0f;   // the same limits as the drag
            else if (k == "listtype") g_listTypeW = (float)std::clamp(v, 50, 400);
            else if (k == "listsize") g_listSizeW = (float)std::clamp(v, 40, 300);
            else if (k == "listdate") g_listDateW = (float)std::clamp(v, 40, 300);
        }
    }
}

static bool IsFavFolder(const std::string& p) { return g_fav.Has(DbPath(p)); }   // (a file or a folder)
static void ToggleFavFolder(const std::string& p) {
    std::string err;
    if (!g_fav.Toggle(DbPath(p), &err)) ConsoleLog("Favourites: " + err, 1);
}

// Copy an external file into the project's Assets (into destDir, or its current import
// dir). Picks a non-clashing name and returns the destination path (empty on failure).
std::string ImportAssetFile(const std::string& srcPath, std::filesystem::path destDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path src(srcPath);
    if (srcPath.empty() || !fs::exists(src, ec)) {
        ConsoleLog("Import failed: not a file — " + srcPath, 2);
        return {};
    }
    if (destDir.empty() || !fs::is_directory(destDir, ec)) {
        // Fall back to the tracked Assets dir, then the current directory's Assets.
        destDir = g_assetImportDir.empty() ? fs::path("Assets") : fs::path(g_assetImportDir);
        fs::create_directories(destDir, ec);
        if (!fs::is_directory(destDir, ec)) { ConsoleLog("Import failed: no Assets folder to import into.", 2); return {}; }
    }
    if (g_pb && okaypb::IsInside(g_pb->Root(), DbPath(destDir))) {   // the safe, undo-able copy (files and folders)
        const okaypb::Result r = g_pb->ImportFile(DbPath(srcPath), DbPath(destDir));
        if (!r.ok) { ConsoleLog("Import failed: " + r.error, 2); return {}; }
        const std::string out = NativePath(r.paths[0]);
        const char* kind = ImportKindLabel(Lower(fs::path(out).extension().string()));
        ConsoleLog("Imported " + (kind ? std::string(kind) + " " : std::string()) + fs::path(out).filename().string() + " -> " + destDir.filename().string());
        return out;
    }
    if (fs::is_directory(src, ec)) { ConsoleLog("Import failed: not a file — " + srcPath, 2); return {}; }
    // Choose a unique destination name: "<stem>.ext", then "<stem> 2.ext", ...
    std::string stem = src.stem().string(), ext = src.extension().string();
    fs::path dst = destDir / (stem + ext);
    for (int n = 2; fs::exists(dst, ec); ++n) dst = destDir / (stem + " " + std::to_string(n) + ext);
    {   // copy beside it first, then rename: a failed copy never leaves half a file under the real name
        fs::path part = dst; part += ".tmp";
        okay::CopyFileOver(src, part, ec);   // a .tmp left by a crashed import is replaced
        if (!ec) fs::rename(part, dst, ec);
        if (ec) { std::error_code rm; fs::remove(part, rm); ConsoleLog("Import failed: " + ec.message(), 2); return {}; }
    }
    const char* kind = ImportKindLabel(Lower(ext));
    ConsoleLog("Imported " + (kind ? std::string(kind) + " " : std::string()) + dst.filename().string()
               + " -> " + destDir.filename().string());
    return dst.string();
}

static void MoveAssetInto(const std::string& src, const std::filesystem::path& destDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path s(src);
    if (s.empty() || s.parent_path() == destDir || !fs::is_directory(destDir, ec) || !g_pb) return;
    std::vector<std::string> items{src};   // dragging one of several selected items moves them all
    if (std::find(g_dragMulti.begin(), g_dragMulti.end(), src) != g_dragMulti.end()) items = g_dragMulti;
    const okaypb::Result r = g_pb->Move(DbPaths(items), DbPath(destDir));
    if (!r.ok) { ConsoleLog("Move failed: " + r.error, 2); return; }
    ProjectApplyMoves(r);
    ConsoleLog("Moved " + (items.size() == 1 ? s.filename().string() : std::to_string(items.size()) + " items") + " -> " + destDir.filename().string() +
               (r.referencesRewritten ? " (" + std::to_string(r.referencesRewritten) + " reference" + (r.referencesRewritten == 1 ? "" : "s") + " updated)" : std::string()));
    if (!r.note.empty()) ConsoleLog(r.note, 1);
}

// Save a GameObject as a .okayprefab in `destDir` (drag from the
// Hierarchy into the Project panel). Picks a non-clashing "<name>.okayprefab".
void SavePrefabInto(GameObject* go, const std::filesystem::path& destDir) {
    namespace fs = std::filesystem;
    if (!go) return;
    std::error_code ec;
    if (destDir.empty() || !fs::is_directory(destDir, ec)) { ConsoleLog("Can't save Object Template: no Assets folder.", 2); return; }
    std::string base = go->name.empty() ? std::string("Prefab") : go->name;
    fs::path out = destDir / (base + ".okayprefab");
    for (int n = 2; fs::exists(out, ec); ++n) out = destDir / (base + " " + std::to_string(n) + ".okayprefab");
    if (oked::SaveAsPrefabFile(*go, out.string())) {
        ConsoleLog("Saved Object Template " + out.filename().string() + " -> " + destDir.filename().string());
        go->prefabSource = out.string();   // the dragged object becomes an instance of it
    } else
        ConsoleLog("Could not save the Object Template: " + out.string(), 2);
}

// A drop target on the last-drawn item: an asset path is MOVED into `destDir`; a
// GameObject dragged from the Hierarchy is SAVED there as a prefab.
static void AssetDropTarget(const std::filesystem::path& destDir) {
    if (ImGui::BeginDragDropTarget()) {
        // Accent glow over the hovered folder so the drop target is unmistakable
        // (replaces ImGui's thin default yellow rect).
        {
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(mn, mx, ImGui::GetColorU32(AccentCol(0.28f)), 4.0f);
            dl->AddRect(mn, mx, ImGui::GetColorU32(AccentCol(1.0f)), 4.0f, 0, 2.0f);
        }
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("ASSET_PATH",
                                        ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
            MoveAssetInto(std::string((const char*)p->Data), destDir);
        if (const ImGuiPayload* g = ImGui::AcceptDragDropPayload("GO_PTR",
                                        ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
            SavePrefabInto(*(GameObject**)g->Data, destDir);
        ImGui::EndDragDropTarget();
    }
}

// Recursive folder tree (left pane). Clicking a node makes it the current dir.
// Is `desc` inside `anc` (a strict descendant)? Component-wise so separators
// and trailing slashes don't produce false negatives.
static bool PathIsAncestor(const std::filesystem::path& anc, const std::filesystem::path& desc) {
    auto a = anc.lexically_normal(), d = desc.lexically_normal();
    auto ai = a.begin(), di = d.begin();
    for (; ai != a.end() && di != d.end(); ++ai, ++di) if (*ai != *di) return false;
    return ai == a.end() && di != d.end();
}
// "Expand All Subfolders" / "Collapse All Subfolders" / "Collapse Other Folders" (a folder's right-click menu): applied to
// each tree node just before it is drawn. Expanding sets every folder inside the target open (the recursion then draws
// them all in one frame); collapsing also resets the stored open state of the folders inside, which are not drawn.
static std::string TreeKey(const std::filesystem::path& p) {
    std::string k = p.lexically_normal().generic_string();
    while (k.size() > 1 && k.back() == '/') k.pop_back();
    return k;
}
static void TreeApplyAct(const std::filesystem::path& node) {
    if (!g_treeActMode) return;
    const std::filesystem::path target(g_treeActPath);
    const bool isTarget = TreeKey(node) == TreeKey(target);
    const bool inside = PathIsAncestor(target, node);
    const bool above = PathIsAncestor(node, target);
    if (g_treeActMode == 1 && (isTarget || inside)) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
    else if (g_treeActMode == 2 && isTarget) {
        ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        for (const auto& kv : g_treeIds)
            if (PathIsAncestor(target, std::filesystem::path(kv.first))) ImGui::GetStateStorage()->SetInt(kv.second, 0);
    } else if (g_treeActMode == 3) {
        if (above) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        else if (!isTarget) ImGui::SetNextItemOpen(false, ImGuiCond_Always);
    }
}
// Copy Text of the Project menus: names, Assets-relative paths or full paths of `paths`, one per line.
static void ProjectCopyText(const std::string& what, const std::vector<std::string>& paths) {
    if (paths.empty() || !g_pb) return;
    ImGui::SetClipboardText(okaypb::ctx::CopyText(what, g_pb->ProjectDir(), paths).c_str());
    const char* word = what == "name" ? "name" : what == "rel" ? "relative path" : "full path";
    ConsoleLog("Copied " + std::to_string(paths.size()) + " " + word + (paths.size() == 1 ? "" : "s") + " to the clipboard");
}
// Show in Explorer / File Manager: a file is picked in its folder where the OS allows it. No command line is built (LaunchFile.hpp),
// so no character in a name matters.
static void ProjectReveal(const std::string& path, bool selectFile) {
    const oked::launch::Result r = oked::launch::Reveal(path, selectFile);
    if (!r.ok) ConsoleLog("Can't show it in the file manager: " + r.error, 1);
}
// A folder is inside the project's Assets folder, links resolved (a link in Assets that points out does not count). The file
// operations of okaypb::Browser check this themselves; code that writes files another way asks here first.
static bool ProjectFolderInsideAssets(const std::string& folder) {
    if (!g_pb || folder.empty()) return false;
    return okayproj::IsSameOrInside(okayproj::Normalized(std::filesystem::u8path(folder)), okayproj::Normalized(std::filesystem::u8path(g_pb->Root())));
}

// Keyboard use of the folder tree: the tree remembers the folders it drew (last frame) and whether each is open, so
// Up / Down / Left / Right in DrawProject can walk it.
static std::vector<std::string> g_treeShown, g_treeShownNow;   // visible folders, top to bottom
static std::map<std::string, bool> g_treeOpen;                  // drawn open state
static int g_treeFrame = -1;
static int g_treeReq = 0;            // 1: open the current folder, 2: close it (applied when it is drawn)
static bool g_treeFocused = false;   // the last click was in the tree, so arrow keys walk it
static void TreeBeginFrame() {
    if (g_treeFrame == ImGui::GetFrameCount()) return;
    g_treeFrame = ImGui::GetFrameCount();
    g_treeShown.swap(g_treeShownNow);
    g_treeShownNow.clear();
}
static void TreeNote(const std::string& path, bool open) { g_treeShownNow.push_back(path); g_treeOpen[path] = open; }

// The Project panel's folder tree. `reveal` is set for one frame
// when the browsed folder changed from OUTSIDE the tree (breadcrumb, grid
// double-click, ping, favorites) — the tree then expands every ancestor so the
// highlight is always visible, without fighting manual collapses otherwise.
// Navigating from the tree clears the search box (a stale search made the grid
// look empty/broken after a "Show in Project" ping).
static void DrawFolderTree(const std::filesystem::path& dir, char* dirBuf, std::size_t bufsz,
                           char* search, bool reveal) {
    namespace fs = std::filesystem;
    // The folders come from the asset database's folder list (okaypb::Browser::SubFolders): no disk walk per open node.
    struct TreeSub { fs::path path; bool hasKids = false; int items = 0; };
    std::vector<TreeSub> subsList;
    if (g_pb && g_pb->Indexed())
        for (const okaypb::Browser::FolderRow& fr : g_pb->SubFolders(DbPath(dir)))
            subsList.push_back({fs::path(NativePath(fr.path)), fr.hasKids, fr.items});
    fs::path cur(dirBuf);
    for (const auto& pr : subsList) {
        const fs::path& s = pr.path;
        bool hasKids = pr.hasKids;
        ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                               ImGuiTreeNodeFlags_OpenOnDoubleClick;
        if (!hasKids) f |= ImGuiTreeNodeFlags_Leaf;
        bool isCur = (cur == s);
        if (isCur) f |= ImGuiTreeNodeFlags_Selected;
        if (reveal && PathIsAncestor(s, cur)) ImGui::SetNextItemOpen(true);
        if (g_treeReq && isCur) { ImGui::SetNextItemOpen(g_treeReq == 1); g_treeReq = 0; }   // Right / Left on the keyboard
        g_treeIds[s.string()] = ImGui::GetID(s.string().c_str());
        TreeApplyAct(s);                                                                       // Expand / Collapse from a folder's menu
        bool open = ImGui::TreeNodeEx(s.string().c_str(), f, "     %s", s.filename().u8string().c_str());   // (u8string: the UI draws UTF-8)
        TreeNote(s.string(), open);
        {   // drawn folder glyph in the label's leading space + a dim item count on the right
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            float fs = ImGui::GetFontSize();
            float ix = mn.x + ImGui::GetTreeNodeToLabelSpacing() + fs * 0.5f;
            DrawTbIcon(ImGui::GetWindowDrawList(), TbIcon::Folder, ImVec2(ix, (mn.y + mx.y) * 0.5f), fs * 0.95f,
                       isCur ? IM_COL32(250, 210, 110, 255) : IM_COL32(214, 178, 96, 230));
            if (pr.items > 0) {
                char cnt[8]; std::snprintf(cnt, sizeof(cnt), "%d", pr.items);
                float cw = ImGui::CalcTextSize(cnt).x;
                ImGui::GetWindowDrawList()->AddText(ImVec2(mx.x - cw - 6.0f, mn.y + (mx.y - mn.y - fs) * 0.5f),
                                                    ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.8f), cnt);
            }
        }
        if (isCur && reveal) ImGui::SetScrollHereY(0.5f);   // bring the highlight into view
        // A click on the arrow only opens or closes the folder; a click on the name shows it. (OkayUI toggles on the release and
        // IsItemClicked is the press, so IsItemToggledOpen alone let an arrow click also jump into the folder.)
        const bool onArrow = hasKids && ImGui::GetIO().MousePos.x < ImGui::GetItemRectMin().x + ImGui::GetTreeNodeToLabelSpacing();
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen() && !onArrow) {
            std::strncpy(dirBuf, s.string().c_str(), bufsz - 1);
            if (search) search[0] = '\0';
            g_treeFocused = true;
        }
        // Right-click a folder: the same folder menu as the grid (Create here, Rename, Delete, Move to..., Paste Into,
        // Expand / Collapse, Favourites, Copy Text, Show in Explorer, Properties). DrawProject runs the chosen item.
        if (ImGui::BeginPopupContextItem()) {
            const okaypb::ctx::State& st = ProjectCtxState("tree|" + s.string(), [&](okaypb::ctx::State& fresh) {
                fresh.where = okaypb::ctx::Where::Tree;
                ProjectCtxFill(fresh, s.string(), true);
                fresh.hasSubfolders = hasKids;
            });
            const std::string act = oked::projectpanel::DrawContextMenu(okaypb::ctx::FolderTreeMenu(st));
            if (!act.empty()) g_projReq = {act, s.string()};
            ImGui::EndPopup();
        }
        AssetDropTarget(s);   // drop assets onto a folder to move them in
        if (open) { DrawFolderTree(s, dirBuf, bufsz, search, reveal); ImGui::TreePop(); }
    }
}

// Does a GameObject reference the asset with this filename? Checks the common
// path-bearing components (textures, meshes, fonts, scripts) so the Project tab can
// "Find References in Scene" — most-used Project action. Matches by filename
// suffix so a relative or absolute path both count.
static bool ObjectUsesAsset(GameObject* go, const std::string& fname) {
    if (!go || fname.empty()) return false;
    std::string b = Lower(fname);
    auto hit = [&](const std::string& p) {
        if (p.empty()) return false;
        std::string a = Lower(p);
        return a == b || (a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0);
    };
    if (auto* sr = go->GetComponent<SpriteRenderer>()) if (hit(sr->texture)) return true;
    if (auto* mr = go->GetComponent<MeshRenderer>())   if (hit(mr->texture) || hit(mr->meshPath)) return true;
    if (auto* im = go->GetComponent<UIImage>())        if (hit(im->texture)) return true;
    if (auto* ri = go->GetComponent<UIRawImage>())     if (hit(ri->texture)) return true;
    if (auto* tr = go->GetComponent<TextRenderer>())   if (hit(tr->fontPath)) return true;
    if (auto* bt = go->GetComponent<UIButton>())       if (hit(bt->fontPath)) return true;
    for (auto* sc : go->GetComponents<ScriptComponent>()) if (hit(sc->Path())) return true;
    return false;
}

// Project type filters (g_projFilter ids): 1 scripts, 2 images, 3 scenes,
// 4 materials, 5 prefabs, 6 data, 7 audio, 8 models.
static bool ProjectFilterMatches(int f, const std::string& ext) { return okaypb::FilterMatches(static_cast<okaypb::Filter>(f), ext); }
// ---- Asset color labels (per project, stored in <project>/.okaylabels) ----------
static const char* kAssetLabelNames[] = {"None", "Red", "Orange", "Yellow", "Green", "Blue", "Purple"};
static const ImU32 kAssetLabelCols[] = {0, IM_COL32(230, 80, 80, 255), IM_COL32(240, 150, 60, 255), IM_COL32(235, 205, 70, 255),
                                        IM_COL32(100, 200, 110, 255), IM_COL32(90, 150, 240, 255), IM_COL32(170, 110, 230, 255)};
static const int kAssetLabelCount = 7;
static std::map<std::string, int> g_assetLabels;   // project-relative path -> label index
static std::string g_assetLabelsProj = "\x01";
static void EnsureAssetLabels(const std::string& proj) {
    if (proj == g_assetLabelsProj) return;
    g_assetLabelsProj = proj; g_assetLabels.clear();
    std::ifstream f(std::filesystem::path(proj) / ".okaylabels");
    std::string line;
    while (std::getline(f, line)) {
        auto tab = line.find('\t');
        if (tab == std::string::npos) continue;
        int idx = std::atoi(line.substr(0, tab).c_str());
        if (idx > 0 && idx < kAssetLabelCount) g_assetLabels[line.substr(tab + 1)] = idx;
    }
}
static std::string AssetLabelKey(const std::string& proj, const std::string& full) {
    std::error_code ec;
    auto rel = std::filesystem::relative(full, proj, ec);
    return ec ? full : rel.generic_string();
}
static int AssetLabelOf(const std::string& proj, const std::string& full) {
    if (g_assetLabels.empty()) return 0;
    auto it = g_assetLabels.find(AssetLabelKey(proj, full));
    return it == g_assetLabels.end() ? 0 : it->second;
}
static void SetAssetLabel(const std::string& proj, const std::string& full, int idx) {
    std::string k = AssetLabelKey(proj, full);
    if (idx <= 0) g_assetLabels.erase(k); else g_assetLabels[k] = idx;
    std::ofstream f(std::filesystem::path(proj) / ".okaylabels", std::ios::trunc);
    for (const auto& kv : g_assetLabels) f << kv.second << "\t" << kv.first << "\n";
}
// Pictures for the Project panel come from the asset database's ThumbnailCache, through okaypb::Browser::Thumb: keyed by
// the asset's GUID and content hash, kept on disk in <project>/Library/Thumbnails, made lazily (a few milliseconds per frame,
// see Browser::ThumbFrame) and shown as the type icon until their turn. Textures are decoded and shrunk, audio is drawn
// as a waveform, and prefabs, scenes, materials, models and mesh files are rendered by the functions above. This file
// only turns the cache's Image into an SDL texture, kept while it is used.
struct ProjThumbTex { okay::ui2d::Tex tex = nullptr; int lastUse = 0; };
static std::map<std::string, ProjThumbTex> g_thumbTex;   // "<guid>:<hash>" -> texture
static int g_thumbFrame = 0;
static bool g_thumbGensFor = false;
static std::string g_thumbGenRoot;
static void ProjectRegisterThumbGenerators() {
    if (!g_pb || g_thumbGenRoot == g_pb->Root()) return;
    g_thumbGenRoot = g_pb->Root();
    g_pb->AddThumbGenerator({"okayprefab"}, RenderPrefabImage);
    g_pb->AddThumbGenerator({"okayscene"}, RenderSceneImage);
    g_pb->AddThumbGenerator({"okaymat"}, RenderMaterialImage);
    g_pb->AddThumbGenerator({"okaymesh"}, RenderMeshFileImage);
    g_pb->AddThumbGenerator(okay::ExtensionsOfType(okay::AssetType::Model), RenderModelImage);
    g_thumbGensFor = true;
}
// Types that can have a picture at all (a script never does: do not even ask). Data files and fonts do.
static bool ProjectHasThumb(const std::string& ext) {
    switch (okay::AssetTypeFromExtension(ext)) {
        case okay::AssetType::Texture: case okay::AssetType::Model: case okay::AssetType::Mesh: case okay::AssetType::Audio:
        case okay::AssetType::Material: case okay::AssetType::Scene: case okay::AssetType::Prefab:
        case okay::AssetType::Data: case okay::AssetType::Font: return true;
        default: return false;
    }
}
okay::ui2d::Tex ProjectThumb(const std::string& abs) {
    if (!g_pb || !g_sdlRenderer) return nullptr;
    if (!ProjectHasThumb(Lower(std::filesystem::path(abs).extension().string()))) return nullptr;
    ProjectRegisterThumbGenerators();
    const okaypb::Browser::ThumbResult r = g_pb->Thumb(DbPath(NativePath(abs)));
    if (r.key.empty()) return nullptr;
    auto it = g_thumbTex.find(r.key);
    if (it != g_thumbTex.end()) { it->second.lastUse = g_thumbFrame; return it->second.tex; }
    if (!r.ready) return nullptr;   // not made yet (or no picture for it): the icon shows
    {   // a picture with nothing drawn in it (a model that rendered empty: the .fbx of round 5's list view) is no picture: the icon shows
        const std::vector<std::uint8_t>& px = r.image->Pixels();
        bool any = false;
        for (std::size_t i = 3; i < px.size() && !any; i += 4) any = px[i] > 8;
        if (!any) { g_thumbTex[r.key] = {nullptr, g_thumbFrame}; return nullptr; }
    }
    okay::ui2d::Tex tex = okay::pb::CreateTexture(g_sdlRenderer, r.image->Width(), r.image->Height(), okay::pb::Access::Static, true, true,
                                               (const std::uint8_t*)r.image->Pixels().data());
    g_thumbTex[r.key] = {tex, g_thumbFrame};
    return tex;
}
// Every frame: textures nobody asked for in the last two seconds go (a changed or deleted asset has a new key, so its
// old picture is never drawn again, and here it is freed).
void ProjectThumbFrame() {
    ++g_thumbFrame;
    // Whole-scene pictures (scenes, prefabs, models) wait while a mouse button is held: one of them can take longer than a frame,
    // and a stall is felt most in the middle of a drag. (Not "since the last event": any mouse move is an event.)
    if (g_pb) g_pb->ThumbFrame(10.0, !ImGui::IsAnyMouseDown());
    if (g_thumbTex.size() < 64 || (g_thumbFrame & 31) != 0) return;
    for (auto it = g_thumbTex.begin(); it != g_thumbTex.end();) {
        if (g_thumbFrame - it->second.lastUse > 120) { if (it->second.tex) okay::pb::DestroyTexture(g_sdlRenderer, it->second.tex); it = g_thumbTex.erase(it); }
        else ++it;
    }
}
// The asset's picture must be made again (Reimport, changed import settings).
void ProjectForgetThumb(const std::string& abs) {
    if (!g_pb) return;
    okay::Guid g; std::uint64_t h = 0;
    g_pb->ThumbKey(DbPath(NativePath(abs)), g, h);
    g_pb->ForgetThumb(DbPath(NativePath(abs)));
    const std::string pre = g.ToString() + ":";
    for (auto it = g_thumbTex.begin(); it != g_thumbTex.end();) {
        if (it->first.rfind(pre, 0) == 0) { if (it->second.tex) okay::pb::DestroyTexture(g_sdlRenderer, it->second.tex); it = g_thumbTex.erase(it); } else ++it;
    }
}

// A small orange warning triangle: the asset names a file that is not there (a broken reference).
static void DrawBrokenBadge(ImDrawList* dl, ImVec2 c, float r) {
    dl->AddTriangleFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r * 1.1f, c.y + r * 0.9f), ImVec2(c.x - r * 1.1f, c.y + r * 0.9f), IM_COL32(245, 175, 50, 255));
    dl->AddTriangle(ImVec2(c.x, c.y - r), ImVec2(c.x + r * 1.1f, c.y + r * 0.9f), ImVec2(c.x - r * 1.1f, c.y + r * 0.9f), IM_COL32(40, 28, 8, 230), 1.2f);
    dl->AddLine(ImVec2(c.x, c.y - r * 0.35f), ImVec2(c.x, c.y + r * 0.35f), IM_COL32(40, 28, 8, 255), 1.8f);
    dl->AddCircleFilled(ImVec2(c.x, c.y + r * 0.62f), 1.1f, IM_COL32(40, 28, 8, 255));
}

// After a rename / move / undo of assets: labels follow the files, the open scene follows its own file and
// every asset path in it (and in its undo history) is rewritten.
static void ProjectApplyMoves(const okaypb::Result& r) {
    if (r.moved.empty() || !g_projEd || !g_pb) return;
    EditorState& ed = *g_projEd;
    const std::string proj = g_assetLabelsProj;
    if (proj != "\x01" && !g_assetLabels.empty()) {
        std::map<std::string, int> next;
        for (const auto& kv : g_assetLabels) {
            std::string key = kv.first;
            for (const auto& m : r.moved) {
                const std::string o = AssetLabelKey(proj, NativePath(m.first)), n = AssetLabelKey(proj, NativePath(m.second));
                if (key == o) { key = n; break; }
                if (key.size() > o.size() && key.compare(0, o.size(), o) == 0 && key[o.size()] == '/') { key = n + key.substr(o.size()); break; }
            }
            next[key] = kv.second;
        }
        if (next != g_assetLabels) {
            g_assetLabels = next;
            std::ofstream f(std::filesystem::path(proj) / ".okaylabels", std::ios::trunc);
            for (const auto& kv : g_assetLabels) f << kv.second << "\t" << kv.first << "\n";
        }
    }
    g_fav.Remap(r.moved);   // stars follow
    {   // the folder on screen follows its own rename or move (or the one it is inside): DrawProject shows it from there next frame
        const std::string shown = okaypb::RemapPath(r.moved, okaypb::Slash(g_assetImportDir));
        if (!shown.empty()) g_projGoto = NativePath(shown);
    }
    {   // the build list (Scenes In Build) follows a renamed or moved scene
        std::vector<oked::SceneBuildEntry> list = oked::SceneBuildSnapshot();
        std::vector<std::string> paths;
        for (const auto& e : list) paths.push_back(e.path);
        if (okaypb::RemapPaths(r.moved, paths)) {   // (tested in project_panel_db)
            for (std::size_t i = 0; i < list.size(); ++i) list[i].path = paths[i];
            oked::SceneBuildApply(ed, list);
        }
    }
    const std::string oldScene = ed.path().empty() ? g_pb->Root() + "/untitled.okayscene" : okaypb::Slash(ed.path());
    std::string newScene = oldScene;
    for (const auto& m : r.moved)
        if (okaypb::IsInside(m.first, oldScene)) { newScene = m.second + okaypb::Slash(oldScene).substr(okaypb::Slash(m.first).size()); break; }
    if (!ed.path().empty() && newScene != oldScene) ed.FollowMovedFile(NativePath(newScene));
    const okaypb::PathMap map = r.moved;
    const std::string root = g_pb->Root();
    if (ed.RewriteAssetPaths([&](const std::string& text) { return okaypb::RewriteReferences(text, oldScene, newScene, map, root); }))
        ConsoleLog("The open scene uses what was moved, so its asset paths were updated and its scene Undo history was cleared (the Project panel's own Undo still moves the file back).", 1);
}

// Two paths name one file (the Scenes In Build list keeps canonical paths; the panel's are native ones).
static bool SameProjectFile(const std::string& a, const std::string& b) {
    const std::filesystem::path na = okayproj::Normalized(std::filesystem::u8path(a)), nb = okayproj::Normalized(std::filesystem::u8path(b));
    return okayproj::IsSameOrInside(na, nb) && okayproj::IsSameOrInside(nb, na);
}
// The scene a built game starts on is the first ticked entry of Scenes In Build.
static bool IsStartSceneFile(const std::string& scenePath) {
    return okaypb::ctx::IsStartScene(oked::SceneBuildSnapshot(), scenePath, SameProjectFile);
}
// Does double-click / Open do something for this type? Keep in step with `openAsset` in DrawProject (the Project menu greys
// Open for the types that have no editor window and points to Open with Default App).
static bool ProjectOpensInEditor(const std::string& extLower, bool isDir) {
    if (isDir) return true;
    for (const char* e : {".okayscene", ".okayprefab", ".okayweapon", ".okaydata", ".okaymat", ".okay", ".lua", ".js", ".cs", ".okayvs", ".okayseq",
                          ".okaydialog", ".okayquest", ".okayitems", ".okayloot", ".okayrecipes", ".okaybt", ".okayclip"})
        if (extLower == e) return true;
    return IsModelExt(extLower);   // a model is imported into the scene
}
// What every Project right-click menu needs to know about the item it was opened on (the menu lists and their rules are
// in ProjectContextModel.hpp). The caller sets `where` first and `count` / the view fields where they apply.
static void ProjectCtxFill(okaypb::ctx::State& st, const std::string& full, bool isDir) {
    st.kind = okaypb::MenuKind(full, isDir);
    st.canOpen = ProjectOpensInEditor(Lower(std::filesystem::path(full).extension().string()), isDir);
    st.favourite = g_fav.Has(DbPath(full));
    st.readOnly = !g_projEd || g_projEd->projectDir().empty();
    st.hasClipboard = !g_projClip.empty();
    st.clipboardCount = static_cast<int>(g_projClip.size());
    st.canUndo = g_pb && g_pb->CanUndo();
    st.undoLabel = g_pb ? g_pb->UndoLabel() : std::string();
    st.canRedo = g_pb && g_pb->CanRedo();
    st.redoLabel = g_pb ? g_pb->RedoLabel() : std::string();
    st.hierarchySelection = g_projEd && g_projEd->selected() != nullptr;
    st.indexed = g_pb && g_pb->Indexed();
    {
        std::error_code ge;
        st.gone = !std::filesystem::exists(std::filesystem::path(full), ge);          // (a folder renamed or deleted behind the panel's back)
    }
    if (!isDir) st.runsCode = !okaypb::ctx::LaunchRefusal(full).empty();   // a program or script: never given to the system's open
#if defined(_WIN32)
    st.fileManager = "Explorer";
#endif
    st.atRoot = g_pb && std::filesystem::path(okaypb::Slash(full)).lexically_normal() == std::filesystem::path(g_pb->Root()).lexically_normal();
    if (!st.atRoot) {   // the Assets folder has no colour label
        for (int i = 0; i < kAssetLabelCount; ++i) st.labelNames.push_back(kAssetLabelNames[i]);
        st.label = AssetLabelOf(g_assetLabelsProj, full);
    }
    if (!isDir && g_pb) {
        st.tags = g_pb->LabelsOf(DbPath(full));   // (just the tags: Info also walks the dependency graph)
        if (st.kind == okaypb::ctx::Kind::Scene) st.isStartScene = IsStartSceneFile(full);
        else {   // "Exclude from Build" shows as "Include in Build" for a file already left out
            std::error_code re; const std::string rel = std::filesystem::relative(std::filesystem::path(okaypb::Slash(full)), std::filesystem::path(g_pb->Root()).parent_path(), re).generic_string();
            st.excludedFromBuild = !re && oked::bsm::IsExcluded(rel, g_build.excludeList);
        }
    }
    if (isDir && g_pb) st.hasSubfolders = !g_pb->SubFolders(DbPath(full)).empty();
}

// Search words "t:model", "t:folder"... -> a project filter id (-2 folder, -1 unknown).
static int ProjectTypeWord(const std::string& w) {
    if (w == "model" || w == "models" || w == "mesh" || w == "fbx") return 8;
    if (w == "texture" || w == "textures" || w == "image" || w == "images" || w == "sprite") return 2;
    if (w == "audio" || w == "sound" || w == "sounds" || w == "music") return 7;
    if (w == "script" || w == "scripts" || w == "code") return 1;
    if (w == "scene" || w == "scenes" || w == "level") return 3;
    if (w == "material" || w == "materials" || w == "mat") return 4;
    if (w == "prefab" || w == "prefabs") return 5;
    if (w == "data") return 6;
    if (w == "folder" || w == "dir") return -2;
    return -1;
}
void DrawProject(EditorState& ed) {
    namespace fs = std::filesystem;
    static char dirBuf[512] = ".";
    static char search[96] = "";
    static std::string selected;        // currently selected asset path (the "active" one)
    static std::set<std::string> s_multi;  // extra Ctrl-clicked items (multi-select)
    static std::string lastProject;     // re-home the browser when a project opens
    // Smart filter (sidebar): -1 off; else a type filter id (as g_projFilter) or 100 =
    // recently changed — lists matching assets from the WHOLE project, flat.
    static int s_smart = -1;
    static bool showProblems = false;   // the Broken References list was asked for (opened after the panels are drawn)
    static const int kSmartRecent = 100;
    auto smartName = [](int id) -> const char* {
        switch (id) { case 8: return "All Models"; case 2: return "All Textures"; case 7: return "All Audio";
                      case 1: return "All Scripts"; case 3: return "All Scenes"; case 5: return "All Object Templates";
                      case 4: return "All Materials"; case 6: return "All Data"; case 100: return "Recently Changed"; case 102: return "Favourites";
                      case 101: return "Unused Assets"; }
        if (id >= 200 && id < 200 + kAssetLabelCount) {
            static std::string lb; lb = std::string("Label: ") + kAssetLabelNames[id - 200]; return lb.c_str();
        }
        return "";
    };
    if (!ImGui::Begin("Project", &g_showProject)) { ImGui::End(); return; }
    // Persisted view prefs + favorites — load once, before anything reads them.
    static bool s_prefsLoaded = false;
    if (!s_prefsLoaded) { LoadProjectViewPrefs(); s_prefsLoaded = true; }
    // One column (a single list, folders open in place) or two columns (folder tree + contents); saved with the editor layout.
    bool oneCol = oked::projectlayout::ColumnsFromInt(g_view.projectColumns) == oked::projectlayout::Columns::One;
    static std::set<std::string> s_openFolders;   // folders opened in place in the one-column list (generic paths)
    static std::uint64_t s_openVer = 0;           // bumped whenever s_openFolders changes, so the list is made again
    // A pending "ping" (Show in Project): open the asset's folder with nothing filtered, select the asset, scroll to it and
    // light it up for a moment (ProjectLayout.hpp PingGlow), so it is seen among its neighbours.
    static bool s_pingScroll = false;       // scroll the pinged item into view when it is drawn
    static std::string s_pingFlash;         // the item that glows, and since when
    static double s_pingAt = 0.0;
    if (!g_pingAsset.empty()) {
        std::error_code pec;
        fs::path pp(g_pingAsset);
        if (fs::exists(pp, pec)) {
            std::strncpy(dirBuf, pp.parent_path().string().c_str(), sizeof(dirBuf) - 1);
            dirBuf[sizeof(dirBuf) - 1] = '\0';
            search[0] = '\0';
            s_smart = -1;   // (a smart view or the Favourites tab could hide it)
            selected = pp.string(); s_multi.clear();
            s_pingScroll = true;
            s_pingFlash = selected; s_pingAt = ImGui::GetTime();
        } else ConsoleLog("Can't find asset: " + g_pingAsset, 1);
        g_pingAsset.clear();
    }
    // Roomier spacing for the Project panel (it was too compact).
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,  ImVec2(12, 10));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, 8));

    std::error_code ec;
    fs::path root = ed.projectDir().empty() ? fs::absolute(".", ec)
                                            : fs::path(ed.projectDir()) / "Assets";
    if (!ed.projectDir().empty() && ed.projectDir() != lastProject) {
        lastProject = ed.projectDir();
        std::strncpy(dirBuf, root.string().c_str(), sizeof(dirBuf) - 1);
    }
    if (!g_projGoto.empty()) {   // the folder on screen was renamed or moved (here or from the tree): follow it
        std::strncpy(dirBuf, g_projGoto.c_str(), sizeof(dirBuf) - 1);
        dirBuf[sizeof(dirBuf) - 1] = '\0';
        g_projGoto.clear();
    }
    fs::path dir(dirBuf);
    if (!ed.projectDir().empty()) {   // a folder that is gone (deleted, or renamed from another program) is not shown: the nearest parent that is
        std::error_code de;
        if (!fs::is_directory(dir, de) && fs::is_directory(root, de)) {
            const std::string nearestDir = okaypb::paths::NearestFolder(root.generic_string(), dir.generic_string());
            std::strncpy(dirBuf, NativePath(nearestDir).c_str(), sizeof(dirBuf) - 1);
            dirBuf[sizeof(dirBuf) - 1] = '\0';
            dir = fs::path(dirBuf);
        }
    }
    const std::string labelProj = ed.projectDir().empty() ? root.string() : ed.projectDir();
    EnsureAssetLabels(labelProj);
    if (!g_pb || g_pbRoot != root.generic_string()) {   // one file-operations object per project
        g_pb = std::make_unique<okaypb::Browser>(DbPath(root));
        g_pbRoot = root.generic_string();
    }
    g_projEd = &ed;
    okaypb::Browser& pb = *g_pb;
    if (g_favRoot != root.generic_string()) {   // this project's stars (an old session-wide list moves in once)
        g_fav.Load(DbPath(root));   // (the list is UTF-8, as the database)
        g_favRoot = root.generic_string();
        if (!ed.projectDir().empty() && g_fav.List().empty() && !fs::exists(fs::path(ed.projectDir()) / ".okay" / "favourites.txt", ec)) {
            for (const std::string& f : g_favFolders) if (okaypb::IsInside(DbPath(root), DbPath(f))) g_fav.Toggle(DbPath(f));
            g_favFolders.clear();
        }
    }
    g_projectSelected = selected;
    // The first look at the project indexes the assets (on a worker: okaypb::Browser::Update), then an incremental scan when due
    // (waits at least 2 s and 30x as long as the last scan took).
    if (!ed.projectDir().empty() && fs::is_directory(root, ec)) { if (!pb.Indexed()) OKAY_BREADCRUMB("Project open: indexing the assets"); pb.Update(okay::platform::TicksMs32()); }
    else pb.Poll(okay::platform::TicksMs32());
    // A picture changed in another program, given new import settings, or reimported by hand: the Scene view shows the new
    // one now (before, only the panel's thumbnail was made again and the renderer kept the old pixels until a restart).
    for (const std::string& f : pb.TakeChangedFiles()) {
        if (okay::AssetTypeFromPath(f) != okay::AssetType::Texture) continue;
        if (okay::InvalidateTextureCacheForFile(f) > 0) ConsoleLog("Reloaded the picture " + fs::u8path(f).filename().u8string() + " in the Scene view");
    }
    // Let OS file-drops land in the folder we're browsing (falls back to Assets root).
    g_assetImportDir = fs::is_directory(dir, ec) ? dir.string() : root.string();

    // ---- Top bar: back/forward + breadcrumb + search ------------------
    // Folder history (browser-style): every navigation pushes the previous folder
    // onto the back stack; Back/Forward walk it without creating new history.
    static std::vector<std::string> s_navBack, s_navFwd;
    static std::string s_navLast;          // dirBuf as of last frame
    static bool s_navSuppress = false;     // this frame's change came from Back/Forward
    bool revealTree = false;               // folder changed -> expand the tree to it
    {
        std::string cur(dirBuf);
        if (s_navLast.empty()) s_navLast = cur;
        if (cur != s_navLast) {
            if (!s_navSuppress) { s_navBack.push_back(s_navLast); s_navFwd.clear(); }
            s_navLast = cur;
            revealTree = true;
            s_smart = -1;   // browsing a folder leaves the smart view
            // Navigating clears a stale search — a leftover
            // filter made every other folder look empty ("the panel is broken").
            search[0] = '\0';
        }
        s_navSuppress = false;
    }
    // The tab and folder this project was left on (once per project; the folder change above would clear the smart view).
    static std::string s_tabsLoadedFor, s_tabsSaved;
    if (!ed.projectDir().empty() && s_tabsLoadedFor != ed.projectDir()) {
        s_tabsLoadedFor = ed.projectDir();
        const oked::projecttabs::Remembered rem = oked::projecttabs::Load((fs::path(ed.projectDir()) / ".okay" / "projectview.txt").string());
        std::error_code te;
        const fs::path want = rem.folder.empty() ? root : root / fs::u8path(rem.folder);
        if (fs::is_directory(want, te)) { std::strncpy(dirBuf, want.string().c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0'; s_navLast = dirBuf; dir = want; }
        s_smart = rem.smart;
        s_tabsSaved = oked::projecttabs::Serialize(rem);
    }
    // The right-hand toolbar (create, import, type filter, view, options, search) needs the asset actions defined further down,
    // so its spot is reserved on this row now and it is drawn at the end of the function. Its width comes first: the path row
    // leaves room for it when both fit, else it goes on a row of its own.
    const float tbFh = ImGui::GetFrameHeight();
    const bool tbNarrow = ImGui::GetContentRegionAvail().x < 860.0f;   // a small dock: shorter search box, no slider (it is in "...")
    // the type filter is as wide as its longest choice and its arrow ("All types" was cut to "All type:")
    const float tbFilterW = std::ceil(ImGui::CalcTextSize("All types").x + ImGui::CalcTextSize("W").x) + tbFh + ImGui::GetStyle().FramePadding.x * 2.0f;
    float tbSearchW = tbNarrow ? 130.0f : 170.0f;
    const float tbImportW = ImGui::CalcTextSize("Import").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float tbSliderW = (g_projView == 0 && !oneCol && !tbNarrow) ? 78.0f : 0.0f;   // (search scope and the column layout are in "...")
    const float tbFixedW = tbFh * 3.0f + tbImportW + tbFilterW + tbSliderW + ImGui::GetStyle().ItemSpacing.x * (tbSliderW > 0.0f ? 6.0f : 5.0f);
    const float rowLeft = ImGui::GetWindowContentRegionMin().x, rowRight = ImGui::GetWindowContentRegionMax().x;
    {   // a very narrow dock (the Scripting layout's left column): the search box gives up width first, down to 80 pixels
        if (tbFixedW + tbSearchW > rowRight - rowLeft) tbSearchW = std::max(80.0f, rowRight - rowLeft - tbFixedW);
    }
    const float tbRightW = tbFixedW + tbSearchW;
    // Back, Forward and Up: arrow buttons (they were "<" and ">" text, and Up was only Backspace or the menu)
    auto goBack = [&] {
        s_navFwd.push_back(dirBuf);
        std::strncpy(dirBuf, s_navBack.back().c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0';
        s_navBack.pop_back();
        s_navSuppress = true; s_navLast = dirBuf;
    };
    ImGui::BeginDisabled(s_navBack.empty());
    if (ImGui::ArrowButton("##navb", ImGuiDir_Left)) goBack();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Back (the folder you were in before)");
    ImGui::SameLine(0, 2);
    ImGui::BeginDisabled(s_navFwd.empty());
    if (ImGui::ArrowButton("##navf", ImGuiDir_Right)) {
        s_navBack.push_back(dirBuf);
        std::strncpy(dirBuf, s_navFwd.back().c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0';
        s_navFwd.pop_back();
        s_navSuppress = true; s_navLast = dirBuf;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Forward");
    ImGui::SameLine(0, 2);
    const bool atRoot = fs::path(dirBuf) == root;
    ImGui::BeginDisabled(atRoot && s_smart < 0);
    if (ImGui::ArrowButton("##navup", ImGuiDir_Up)) {
        if (s_smart >= 0) s_smart = -1;   // a smart view (All Models ...): Up leaves it for the folder
        else { std::strncpy(dirBuf, dir.parent_path().string().c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0'; }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip(atRoot && s_smart < 0 ? "Up: you are in Assets, the top folder" : "Up one folder (Backspace)");
    ImGui::SameLine();
    if (ImGui::SmallButton("Assets")) { std::strncpy(dirBuf, root.string().c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0'; s_smart = -1; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The project's top folder");
    {   // the views next to the folders (was a second toolbar row): Favourites and Recent, in a small list under the arrow
        namespace pt = oked::projecttabs;
        ImGui::SameLine(0, 2);
        if (ImGui::ArrowButton("##projviews", ImGuiDir_Down)) ImGui::OpenPopup("##projviewlist");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Favourites and recent files");
        if (ImGui::BeginPopup("##projviewlist")) {
            const pt::Tab activeNow = pt::ActiveTab(s_smart, search);
            const int favN = (int)g_fav.List().size();
            for (int ti = 0; ti < 3; ++ti) {
                const pt::Tab t = (pt::Tab)ti;
                std::string lbl = pt::TabName(t);
                if (t == pt::Tab::Favourites && favN > 0) lbl += " " + pt::CountBadge(favN);
                if (ImGui::MenuItem(lbl.c_str(), nullptr, activeNow == t)) { s_smart = pt::SmartForTab(t, s_smart); search[0] = '\0'; }
            }
            ImGui::EndPopup();
        }
    }
    {   // breadcrumb of folders between root and the current dir. A deep path keeps the folder you are in and drops the oldest
        // folders behind a "..." button (ProjectLayout.hpp, BreadcrumbFirstShown), instead of running under the toolbar.
        fs::path rel = fs::relative(dir, root, ec);
        if (!ec && !rel.empty() && rel.native()[0] != '.') {
            std::vector<fs::path> parts, accs;
            fs::path acc = root;
            for (const auto& part : rel) { acc /= part; parts.push_back(part); accs.push_back(acc); }
            const float sepW = ImGui::CalcTextSize("/").x + 8.0f, padW = ImGui::GetStyle().FramePadding.x * 2.0f;
            std::vector<float> widths;
            for (const fs::path& part : parts) widths.push_back(sepW + ImGui::CalcTextSize(part.u8string().c_str()).x + padW);
            const float usedX = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
            const float smartW = s_smart >= 0 ? 220.0f : 0.0f;
            // the toolbar shares the row when the panel is wide enough for it and a short path; then the path keeps out of its way
            const bool tbBeside = oked::projectlayout::ToolbarFitsOnRow(usedX + 160.0f, rowRight, tbRightW, ImGui::GetStyle().ItemSpacing.x);
            const float budget = rowRight - usedX - smartW - (tbBeside ? tbRightW + ImGui::GetStyle().ItemSpacing.x : 0.0f);
            const int first = oked::projectlayout::BreadcrumbFirstShown(widths, budget, sepW + ImGui::CalcTextSize("...").x + padW);
            if (first > 0) {
                ImGui::SameLine(0, 4); ImGui::TextDisabled("/"); ImGui::SameLine(0, 4);
                if (ImGui::SmallButton("...##crumbmore")) {
                    std::strncpy(dirBuf, accs[(std::size_t)first - 1].string().c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0';
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Assets/%s\nClick to go to %s", rel.generic_u8string().c_str(), parts[(std::size_t)first - 1].u8string().c_str());
            }
            for (std::size_t i = (std::size_t)first; i < parts.size(); ++i) {
                ImGui::SameLine(0, 4); ImGui::TextDisabled("/"); ImGui::SameLine(0, 4);
                ImGui::PushID((int)i);
                if (ImGui::SmallButton(parts[i].u8string().c_str())) {   // (u8string: the name as UTF-8, as the UI draws it; string() is the ANSI code page on Windows)
                    std::strncpy(dirBuf, accs[i].string().c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0';
                }
                ImGui::PopID();
            }
        }
    }
    if (s_smart >= 0) {   // smart view: "Assets / All Models  x"
        ImGui::SameLine(0, 4); ImGui::TextDisabled("/"); ImGui::SameLine(0, 4);
        AccentToggleButton(smartName(s_smart), true, ImVec2(0, ImGui::GetFrameHeight() - 6.0f));
        ImGui::SameLine(0, 2);
        if (ImGui::SmallButton("x##smartoff")) s_smart = -1;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Back to folder view");
    }
    {   // right-aligned on the path's row when it fits there, else on a row of its own (it ran past the right edge and covered the path)
        const float usedX = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
        if (oked::projectlayout::ToolbarFitsOnRow(usedX, rowRight, tbRightW, ImGui::GetStyle().ItemSpacing.x)) ImGui::SameLine(rowRight - tbRightW);
        else ImGui::SetCursorPosX(std::max(rowLeft, rowRight - tbRightW));
    }
    const ImVec2 tbPos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(tbRightW, tbFh));
    {   // The view (Assets / Favourites / Recent) is chosen from the list beside "Assets" and remembered per project; the column layout
        // and the search scope are in "..." (one toolbar row instead of two).
        namespace pt = oked::projecttabs;
        pt::Remembered rem;
        rem.smart = s_smart;
        {   // the folder, relative to Assets
            std::error_code re2; const fs::path rl = fs::relative(dir, root, re2);
            rem.folder = (re2 || rl.empty() || rl == ".") ? std::string() : rl.generic_string();
        }
        const std::string now = pt::Serialize(rem);
        if (!ed.projectDir().empty() && now != s_tabsSaved && s_tabsLoadedFor == ed.projectDir()) {
            s_tabsSaved = now;
            std::error_code me; fs::create_directories(fs::path(ed.projectDir()) / ".okay", me);
            pt::Save((fs::path(ed.projectDir()) / ".okay" / "projectview.txt").string(), rem);
        }
    }
    ImGui::Separator();

    // ---- Two panes: folder tree (left) + asset grid (right), with a
    //      draggable splitter between them (width persists) --------------
    // Two columns: the tree keeps kMinTreeW.. and leaves the contents side its minimum (ProjectLayout.hpp). One column: no tree pane.
    if (oneCol) g_treeFocused = false;
    if (!oneCol) {
    g_projTreeW = oked::projectlayout::ClampTreeWidth(ImGui::GetContentRegionAvail().x, g_projTreeW);
    ImGui::BeginChild("tree", ImVec2(g_projTreeW, 0), true, ImGuiWindowFlags_NoNavInputs);   // (the arrow keys are ours here: no second focus box)
    // Smart filters: every model / texture / sound / script / ... in the project at
    // once, with counts (a cached whole-project scan, refreshed every few seconds).
    {
        // The counts come from the database's index (one pass over its records, redone only when its revision moves).
        const okaypb::Browser::Counts& cnt = pb.CountsNow();
        const int* s_cnt = cnt.byFilter; const int s_cntRecent = cnt.recent;
        ImGui::TextDisabled("SMART FILTERS");
        struct SF { int id; ImU32 col; };
        static const SF kSF[] = {{8, IM_COL32(110, 170, 255, 255)}, {2, IM_COL32(235, 160, 90, 255)},
                                 {7, IM_COL32(120, 210, 140, 255)}, {1, IM_COL32(230, 205, 90, 255)},
                                 {3, IM_COL32(175, 135, 240, 255)}, {5, IM_COL32(90, 200, 210, 255)},
                                 {4, IM_COL32(220, 130, 180, 255)}, {100, IM_COL32(200, 200, 210, 255)}};
        for (const SF& sf : kSF) {
            int n = sf.id == kSmartRecent ? s_cntRecent : s_cnt[sf.id];
            if (n == 0 && sf.id != kSmartRecent && s_smart != sf.id) continue;   // hide empty categories
            ImGui::PushID(sf.id);
            std::string lbl = std::string("     ") + smartName(sf.id);
            if (ImGui::Selectable(lbl.c_str(), s_smart == sf.id)) { s_smart = s_smart == sf.id ? -1 : sf.id; search[0] = '\0'; }
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            ImDrawList* sdl = ImGui::GetWindowDrawList();
            float r = ImGui::GetFontSize() * 0.22f, cy = (mn.y + mx.y) * 0.5f;
            if (sf.id == kSmartRecent) {   // little clock
                sdl->AddCircle(ImVec2(mn.x + 8.0f, cy), r * 1.5f, sf.col, 12, 1.4f);
                sdl->AddLine(ImVec2(mn.x + 8.0f, cy), ImVec2(mn.x + 8.0f, cy - r * 1.1f), sf.col, 1.4f);
                sdl->AddLine(ImVec2(mn.x + 8.0f, cy), ImVec2(mn.x + 8.0f + r * 0.9f, cy), sf.col, 1.4f);
            } else sdl->AddCircleFilled(ImVec2(mn.x + 8.0f, cy), r * 1.2f, sf.col);
            char cnt[12]; std::snprintf(cnt, sizeof(cnt), "%d", n);
            sdl->AddText(ImVec2(mx.x - ImGui::CalcTextSize(cnt).x - 4.0f, mn.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), cnt);
            ImGui::PopID();
        }
        {   // Broken References: missing and stale references, with a Fix button for the stale ones.
            const int bad = pb.ReferenceProblemCount();
            ImGui::PushID("brokenrefs");
            if (ImGui::Selectable("     Broken References", false)) showProblems = true;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("References to files that are not there, and references that still use the old path of a file moved outside the editor.\nClick for the list; the stale ones can be fixed.");
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            DrawBrokenBadge(ImGui::GetWindowDrawList(), ImVec2(mn.x + 8.0f, (mn.y + mx.y) * 0.5f), 5.5f);
            char cnt[12]; std::snprintf(cnt, sizeof(cnt), "%d", bad);
            ImGui::GetWindowDrawList()->AddText(ImVec2(mx.x - ImGui::CalcTextSize(cnt).x - 4.0f, mn.y), bad ? IM_COL32(245, 175, 50, 255) : ImGui::GetColorU32(ImGuiCol_TextDisabled), cnt);
            ImGui::PopID();
        }
        {   // Unused Assets: models/textures/sounds/materials/prefabs/fonts nothing references.
            if (ImGui::Selectable("     Unused Assets", s_smart == 101)) { s_smart = s_smart == 101 ? -1 : 101; search[0] = '\0'; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Assets no scene, Object Template, material or script mentions.\nCheck before deleting: code can load files by building names at runtime.");
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            float cy = (mn.y + mx.y) * 0.5f, r = ImGui::GetFontSize() * 0.26f;
            ImGui::GetWindowDrawList()->AddCircle(ImVec2(mn.x + 8.0f, cy), r, IM_COL32(160, 160, 170, 255), 12, 1.5f);
            ImGui::GetWindowDrawList()->AddLine(ImVec2(mn.x + 8.0f - r * 0.7f, cy + r * 0.7f), ImVec2(mn.x + 8.0f + r * 0.7f, cy - r * 0.7f), IM_COL32(160, 160, 170, 255), 1.5f);
        }
        // Labels in use (right-click an asset > Label to add one).
        {
            int lc[kAssetLabelCount] = {0};
            for (const auto& kv : g_assetLabels) if (kv.second > 0 && kv.second < kAssetLabelCount) lc[kv.second]++;
            bool any = false;
            for (int i = 1; i < kAssetLabelCount; ++i) if (lc[i]) any = true;
            if (any || s_smart >= 200) {
                ImGui::Spacing();
                ImGui::TextDisabled("LABELS");
                for (int i = 1; i < kAssetLabelCount; ++i) {
                    if (!lc[i] && s_smart != 200 + i) continue;
                    ImGui::PushID(500 + i);
                    std::string lbl = std::string("     ") + kAssetLabelNames[i];
                    if (ImGui::Selectable(lbl.c_str(), s_smart == 200 + i)) { s_smart = s_smart == 200 + i ? -1 : 200 + i; search[0] = '\0'; }
                    ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
                    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(mn.x + 8.0f, (mn.y + mx.y) * 0.5f), ImGui::GetFontSize() * 0.26f, kAssetLabelCols[i]);
                    char cnt[12]; std::snprintf(cnt, sizeof(cnt), "%d", lc[i]);
                    ImGui::GetWindowDrawList()->AddText(ImVec2(mx.x - ImGui::CalcTextSize(cnt).x - 4.0f, mn.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), cnt);
                    ImGui::PopID();
                }
            }
        }
        ImGui::Separator();
    }
    // Favourites: starred files and folders of this project, one click away (right-click an item > Add to
    // Favourites). Items that no longer exist drop out of the list.
    {
        const std::vector<std::string> favs = g_fav.List();
        if (!favs.empty()) {
            ImGui::TextDisabled("FAVOURITES");
            for (std::size_t i = 0; i < favs.size(); ++i) {
                const std::string fp = NativePath(favs[i]);
                std::error_code fe;
                const bool fdir = fs::is_directory(fp, fe);
                ImGui::PushID((int)i);
                std::string nm = "     " + fs::path(fp).filename().u8string();
                if (ImGui::Selectable(nm.c_str(), fdir ? fs::path(dirBuf) == fs::path(fp) : selected == fp)) {
                    if (fdir) { std::strncpy(dirBuf, fp.c_str(), sizeof(dirBuf) - 1); search[0] = '\0'; s_smart = -1; }
                    else g_pingAsset = fp;   // a file: show it in its folder
                    g_treeFocused = true;
                }
                {
                    ImVec2 smn = ImGui::GetItemRectMin();
                    DrawStar(ImGui::GetWindowDrawList(), ImVec2(smn.x + 4.0f + ImGui::GetFontSize() * 0.30f, (smn.y + ImGui::GetItemRectMax().y) * 0.5f),
                             ImGui::GetFontSize() * 0.30f, IM_COL32(255, 204, 64, 220));
                }
                if (fdir) AssetDropTarget(fs::path(fp));
                if (ImGui::BeginPopupContextItem("favctx")) {   // Open / Show in Project, Remove, Copy Text, Show in Explorer, Properties
                    const okaypb::ctx::State& st = ProjectCtxState("fav|" + fp, [&](okaypb::ctx::State& fresh) {
                        fresh.where = okaypb::ctx::Where::Favourite;
                        ProjectCtxFill(fresh, fp, fdir);
                    });
                    const std::string act = oked::projectpanel::DrawContextMenu(okaypb::ctx::FavouriteMenu(st));
                    if (!act.empty()) g_projReq = {act, fp};   // run below, with the grid menu's code
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            ImGui::Separator();
        }
    }
    ImGuiTreeNodeFlags rootF = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                               ImGuiTreeNodeFlags_SpanAvailWidth;
    if (fs::path(dirBuf) == root) rootF |= ImGuiTreeNodeFlags_Selected;
    TreeBeginFrame();
    if (g_treeReq && fs::path(dirBuf) == root) { ImGui::SetNextItemOpen(g_treeReq == 1); g_treeReq = 0; }
    g_treeIds[root.string()] = ImGui::GetID("Assets##root");
    TreeApplyAct(root);
    bool ro = ImGui::TreeNodeEx("Assets##root", rootF);
    TreeNote(root.string(), ro);
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen() &&
        ImGui::GetIO().MousePos.x >= ImGui::GetItemRectMin().x + ImGui::GetTreeNodeToLabelSpacing()) {   // (the arrow only opens / closes)
        std::strncpy(dirBuf, root.string().c_str(), sizeof(dirBuf) - 1);
        search[0] = '\0';
        g_treeFocused = true;
    }
    if (ImGui::BeginPopupContextItem("rootctx")) {   // the Assets folder: the folder menu with the changes that can't apply to it greyed
        const okaypb::ctx::State& st = ProjectCtxState("root|" + root.string(), [&](okaypb::ctx::State& fresh) {
            fresh.where = okaypb::ctx::Where::Tree;
            ProjectCtxFill(fresh, root.string(), true);
            fresh.atRoot = true;
            fresh.hasSubfolders = !pb.SubFolders(DbPath(root)).empty();
        });
        const std::string act = oked::projectpanel::DrawContextMenu(okaypb::ctx::FolderTreeMenu(st));
        if (!act.empty()) g_projReq = {act, root.string()};
        ImGui::EndPopup();
    }
    AssetDropTarget(root);
    if (ro) { DrawFolderTree(root, dirBuf, sizeof(dirBuf), search, revealTree); ImGui::TreePop(); }
    g_treeActMode = 0;   // the tree has been drawn with the request
    ImGui::EndChild();

    // Splitter: drag to resize the folder pane, double-click to reset.
    ImGui::SameLine(0, 0);
    ImGui::InvisibleButton("##projsplit", ImVec2(7.0f, -1.0f));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActive()) {
        g_projTreeW = oked::projectlayout::DragTreeWidth(ImGui::GetWindowContentRegionMax().x - ImGui::GetWindowContentRegionMin().x, g_projTreeW, ImGui::GetIO().MouseDelta.x);
    }
    if (ImGui::IsItemDeactivated()) SaveProjectViewPrefs();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { g_projTreeW = oked::projectlayout::kDefaultTreeW; SaveProjectViewPrefs(); }
    {   // a subtle handle line so the splitter is discoverable
        ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        float cx = (mn.x + mx.x) * 0.5f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(cx, mn.y + 4), ImVec2(cx, mx.y - 4),
            ImGui::GetColorU32(ImGuiCol_Border, ImGui::IsItemHovered() || ImGui::IsItemActive() ? 1.0f : 0.5f));
    }
    ImGui::SameLine(0, 0);
    }   // !oneCol
    ImGui::BeginChild("grid", ImVec2(0, 0), true);

    // Asset operations toolbar + the deferred rename target.
    static std::string renameTarget;
    static char renameBuf[256] = "";
    // Cut/Copy/Paste clipboard (a single asset path) and the deferred, confirmed
    // delete target — both file-scope so they survive across frames/folders.
    static std::vector<std::string>& s_assetClip = g_projClip;   // paths on the clipboard (empty = none; file-scope so the tree's menu sees it)
    static bool&       s_assetClipCut = g_projClipCut;           // true = move on paste, false = copy
    static std::string deleteTarget;     // pending delete, awaiting confirm
    static bool undoReq = false, redoReq = false;
    static bool duplicateSel = false, reimportSel = false;   // set by the menu / Ctrl+D, handled once below
    static std::string findRefsFor;                           // "Find References" asked for this asset
    static std::string showDepsFor;                           // "Show Dependencies" asked for this asset
    static std::string tagFor;                                // "Add Tag..." asked for this asset
    static bool s_searchAll = false;                          // search the whole project instead of this folder
    static bool s_scrollToSel = false;                        // a key moved the selection: scroll it into view
    static bool s_focusSearch = false;                        // Ctrl+F: put the cursor in the search box
    // Paste the clipboard assets into `into`, copying (or moving, if cut) each with a
    // unique name. Shared by the folder and empty-space context menus. Safe: all or nothing.
    auto pasteInto = [&](const fs::path& into) {
        if (s_assetClip.empty()) return;
        okaypb::Clipboard cb;
        cb.Set(s_assetClip, s_assetClipCut);
        const okaypb::Result r = cb.Paste(pb, DbPath(into));
        if (!r.ok) { ConsoleLog("Paste failed: " + r.error, 2); return; }
        if (s_assetClipCut) { ProjectApplyMoves(r); s_assetClip.clear(); }
        if (!r.paths.empty()) { selected = NativePath(r.paths.back()); s_multi.clear(); for (const auto& p : r.paths) s_multi.insert(NativePath(p)); }
        ConsoleLog((s_assetClipCut ? "Moved " : "Pasted ") + std::to_string(r.paths.size()) + " item" + (r.paths.size() == 1 ? "" : "s") + " into " + into.filename().string());
        if (!r.note.empty()) ConsoleLog(r.note, 1);
    };
    // Fill the clipboard from the current multi-selection (falling back to one path).
    auto clipFromSelection = [&](const std::string& fallback, bool cut) {
        if (!g_projTargets.empty()) s_assetClip = g_projTargets;   // a tree folder or a starred item: just that one
        else {
            s_assetClip.assign(s_multi.begin(), s_multi.end());
            if (s_assetClip.empty() && !fallback.empty()) s_assetClip.push_back(fallback);
        }
        s_assetClipCut = cut;
    };
    // Every "create" asks for the name first (a prompt), then makes the file under that name.
    // The prompt's callback runs on a later frame, so it only captures values and the function statics.
    auto askCreate = [&](const char* title, const char* hint, const std::string& base, const std::string& ext, const char* what,
                         std::function<okaypb::Result(const std::string& dir, const std::string& fileName)> make,
                         std::function<void(const std::string& path)> after = {}) {
        oked::projectpanel::NameRequest rq;
        rq.title = title; rq.hint = hint; rq.suffix = ext;
        // A folder's own menu (grid or tree) creates in that folder; the toolbar and the empty-space menu in the one being shown.
        const std::string createDir = g_createIn.empty() ? DbPath(dir) : DbPath(g_createIn);
        std::string first = okaypb::UniqueName(createDir, base, ext);
        rq.initial = first.substr(0, first.size() - ext.size());
        const std::string dirS = createDir, w = what, shownDir = DbPath(dir);
        rq.accept = [dirS, shownDir, w, make, after](const std::string& full) -> std::string {
            const okaypb::Result r = make(dirS, full);
            if (!r.ok) return r.error;
            selected = NativePath(r.paths[0]); s_multi.clear(); s_multi.insert(selected);
            if (okaypb::Slash(dirS) != okaypb::Slash(shownDir)) {   // made in another folder: go there so it is in view
                std::strncpy(dirBuf, NativePath(dirS).c_str(), sizeof(dirBuf) - 1);
                dirBuf[sizeof(dirBuf) - 1] = '\0';
                search[0] = '\0';
            }
            ConsoleLog("Created " + w + " " + fs::path(selected).filename().string());
            if (after) after(r.paths[0]);
            return {};
        };
        oked::projectpanel::AskName(std::move(rq));
    };
    auto mkFolder = [&]{
        askCreate("New folder", "", "New Folder", "", "folder", [](const std::string& d, const std::string& n) { return g_pb->CreateFolder(d, n); });
    };
    auto mkScript = [&]{
        askCreate("New script", "A script you attach to objects.", "NewScript", ".okay", "script", [](const std::string& d, const std::string& n) {
            std::string stem = okaypb::paths::Utf8Stem(n);
            return g_pb->MakeFile(d, n, extide::RenameScriptClass(extide::StarterScript("okayscript"), extide::ClassIdent(stem)));
        }, [](const std::string& p) { OpenScriptFileInEditor(NativePath(p)); g_showScriptEditor = true; });
    };
    auto mkCSharpScript = [&]{   // a C# MonoBehaviour (our own interpreter, docs/scripting/csharp.md)
        askCreate("New C# script", "A C# script (a MonoBehaviour) you attach to objects.", "NewScript", ".cs", "C# script", [](const std::string& d, const std::string& n) {
            std::string stem = okaypb::paths::Utf8Stem(n);
            return g_pb->MakeFile(d, n, extide::RenameScriptClass(extide::StarterScript("csharp"), extide::ClassIdent(stem)));
        }, [](const std::string& p) { OpenScriptFileInEditor(NativePath(p)); g_showScriptEditor = true; });
    };
    auto mkMaterial = [&]{
        askCreate("New material", "How a surface looks.", "New Material", ".okaymat", "material", [](const std::string& d, const std::string& n) {
            std::error_code te;
            fs::path tmp = fs::temp_directory_path(te) / ("okay_newmat_" + std::to_string(okay::platform::TicksMs32()) + ".okaymat");
            std::string text;
            if (Material{}.SaveToFile(tmp.string())) text = extide::ReadFile(tmp.string());
            fs::remove(tmp, te);
            if (text.empty()) { okaypb::Result r; r.error = "Couldn't make the material."; return r; }
            return g_pb->MakeFile(d, n, text);
        });
    };
    // A new scene starts usable: a Main Camera, plus a sun in 3D.
    auto mkScene = [&]{
        askCreate("New scene", "An empty level with a camera.", "New Scene", ".okayscene", "scene", [](const std::string& d, const std::string& n) {
            okay::Scene sc(okaypb::paths::Utf8Stem(n));
            const bool v3 = g_projEd && g_projEd->view3D;
            okay::EnsureSceneCamera(sc, !v3);
            if (v3) {
                GameObject* sun = sc.CreateGameObject("Directional Light");
                sun->AddComponent<Light>();
                sun->transform->localRotation = Quat::Euler(50.0f, -30.0f, 0.0f);
            }
            return g_pb->MakeFile(d, n, SceneSerializer::Serialize(sc));
        });
    };
    auto mkPrefab = [&]{   // the selected object (with its children) as a prefab, or an empty one
        const bool fromSel = ed.selected() != nullptr;
        askCreate("New Object Template", fromSel ? "Saves the selected object and its children." : "An empty object you can fill in later.",
                  fromSel ? ed.selected()->name : std::string("New Object Template"), ".okayprefab", "prefab", [](const std::string& d, const std::string& n) {
            GameObject* sel = g_projEd ? g_projEd->selected() : nullptr;
            okay::Scene tmp("prefab");
            GameObject* go = sel ? sel : tmp.CreateGameObject(okaypb::paths::Utf8Stem(n));
            okaypb::Result r = g_pb->MakeFile(d, n, SceneSerializer::SerializeObject(*go));
            if (r.ok && sel) sel->prefabSource = r.paths[0];   // the object becomes an instance of it, as before
            return r;
        });
    };
    auto mkVisualScript = [&]{
        askCreate("New visual script", "A graph of nodes. It opens in the Visual Script editor.", "New Graph", ".okayvs", "visual script", [](const std::string& d, const std::string& n) {
            return g_pb->MakeFile(d, n, okay::editor::vsed::VsEditGraph{}.toText());
        }, [](const std::string& p) { okay::editor::vsed::OpenFile(NativePath(p)); g_showVisualScript = true; });
    };
    auto mkStdFolders = [&]{   // all or nothing, inside Assets (links that point out are refused), one Ctrl+Z takes them away
        const std::string base = g_createIn.empty() ? DbPath(dir) : DbPath(g_createIn);
        const okaypb::Result r = g_pb->CreateFolders(base, {"Scenes", "Scripts", "Prefabs", "Materials", "Models", "Textures", "Audio"});
        if (!r.ok) { ConsoleLog("Standard folders: " + r.error, 2); return; }
        ConsoleLog("Created " + std::to_string(r.paths.size()) + " standard folder(s) in " + okaypb::paths::Utf8FileName(base) +
                   (r.paths.empty() ? "" : " (Ctrl+Z in the Project panel takes them away)"));
        if (!r.note.empty()) ConsoleLog(r.note);
    };
    // The story and AI files: each starts from the document its own window makes for "New" (editor/ProjectNewAssets.hpp)
    // and opens in that window.
    auto mkDialogue = [&]{
        askCreate("New dialogue", "A conversation graph with one starting line. It opens in the Dialogue window.", "New Dialogue", ".okaydialog", "dialogue", [](const std::string& d, const std::string& n) {
            return g_pb->MakeFile(d, n, okaypb::NewDialogueText(fs::path(fs::u8path(n)).stem().u8string()));
        }, [](const std::string& p) { OpenStoryAsset(NativePath(p)); g_showDialogue = true; });
    };
    auto mkQuest = [&]{
        askCreate("New quest file", "A quest list with one example quest. It opens in the Dialogue window (Quests tab).", "New Quests", ".okayquest", "quest file", [](const std::string& d, const std::string& n) {
            return g_pb->MakeFile(d, n, okaypb::NewQuestText());
        }, [](const std::string& p) { OpenStoryAsset(NativePath(p)); g_showDialogue = true; });
    };
    auto mkBehaviorTree = [&]{
        askCreate("New behavior tree", "A Selector with a Wait under it. It opens in the Behavior Tree window.", "New Tree", ".okaybt", "behavior tree", [](const std::string& d, const std::string& n) {
            return g_pb->MakeFile(d, n, okaypb::NewBehaviorTreeText(fs::path(fs::u8path(n)).stem().u8string()));
        }, [](const std::string& p) { if (g_projEd) OpenBehaviorTreeFile(*g_projEd, NativePath(p)); });
    };
    auto mkSequence = [&]{
        askCreate("New cutscene", "An empty cutscene sequence. It opens in the Timeline window.", "New Cutscene", ".okayseq", "cutscene", [](const std::string& d, const std::string& n) {
            return g_pb->MakeFile(d, n, okaypb::NewSequenceText(fs::path(fs::u8path(n)).stem().u8string()));
        }, [](const std::string& p) { OpenTimelineFile(NativePath(p)); });
    };
    auto mkItem = [&]{ ContentAddItem(ed); };
    auto mkData = [&]{
        askCreate("New data asset", "Fields as key = value.", "NewData", ".okaydata", "data asset", [](const std::string& d, const std::string& n) {
            return g_pb->MakeFile(d, n, "# Scriptable Object: key = value fields\nname = Item\nvalue = 10\n");
        });
    };
    // Import: copy files from the computer into the folder being shown. The toolbar's Import button and the empty-space
    // menu's "Import New Asset..." both come here.
    auto importHere = [&]{
        // May answer on a later frame (the built-in browser): the folder is copied, and `selected` is a file-static.
        const fs::path importDir = dir;
        okay::filedialog::Open("Import asset(s)", "", {}, /*multi=*/true, [importDir](const std::vector<std::string>& picks) {
            int n = 0;
            for (const std::string& path : picks) {
                if (path.empty()) continue;
                std::string out = ImportAssetFile(path, importDir);
                if (!out.empty()) { selected = out; ++n; }
            }
            ConsoleLog("Imported " + std::to_string(n) + " file(s) into " + importDir.filename().string());
        });
    };
    bool canEdit = fs::is_directory(dir, ec) && !ed.projectDir().empty();
    // View options (type filter, sort, view mode, tile size) are persisted with the
    // favorites in okay_projectview.txt; the toolbar for them is drawn at the end.
    int&   s_filter = g_projFilter;
    int&   s_sort   = g_projSort;
    int&   s_view   = g_projView;
    const int vw    = oneCol ? 1 : s_view;   // what is drawn: the one-column layout is always a list
    float& s_cell   = g_projCell;

    // Reserve room at the bottom for the selected-asset details strip and scroll
    // only the tile grid, so the "inspector" footer stays pinned in view even when
    // the folder has more assets than fit.
    // The strip wants 168 px with a selection (room for the database line: GUID, uses, used by, tags), but in a short dock the files
    // come first: the list keeps its share and the strip scrolls (ProjectLayout.hpp, DetailsStripHeight). It is worked out just
    // before the list (below the list view's column headers).
    const float detailsSep = ImGui::GetStyle().ItemSpacing.y * 2.0f + 1.0f;   // the line above the strip and the spacing around it
    const float detailsWant = (selected.empty() ? ImGui::GetFrameHeightWithSpacing() + 4.0f : 168.0f) + detailsSep;
    // List-view column geometry, shared by the header row and each entry row so they line up. The header is drawn above the scrolling
    // list (it stays in view while the rows scroll under it), so the geometry comes from the width the list will have with its scrollbar.
    // The Type, Size and Date columns sit right after the name column, which is about half the row; each border in the header is dragged to
    // resize, and the widths are kept with the view preferences (okay_projectview.txt).
    float& s_listTypeW = g_listTypeW; float& s_listSizeW = g_listSizeW; float& s_listNameFrac = g_listNameFrac; const float s_listDateW = g_listDateW;
    const float listW = std::max(1.0f, ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize);
    // In a narrow panel the three columns shrink together so Date still fits beside a name column of at least 120 pixels.
    const float colsWant = s_listTypeW + s_listSizeW + s_listDateW, colsRoom = std::max(60.0f, listW - 120.0f);
    const float colK = colsWant > colsRoom ? colsRoom / colsWant : 1.0f;
    const float kTypeCol = s_listTypeW * colK, kSizeCol = s_listSizeW * colK, kDateCol = s_listDateW * colK;
    const float nameW = std::clamp(listW * s_listNameFrac, 120.0f, std::max(120.0f, listW - kTypeCol - kSizeCol - kDateCol));
    const float typeOff = nameW;                      // x from a row's left edge
    const float sizeOff = typeOff + kTypeCol;
    const float dateOff = sizeOff + kSizeCol;
    // Column headers for the list view: click Name / Type / Size / Date to sort by it (the sorted column is in the text colour with a
    // small arrow); drag the line between two headers to resize.
    if (vw == 1) {
        const ImVec2 h0 = ImGui::GetCursorScreenPos();
        const float hh = ImGui::GetTextLineHeight() + 8.0f;
        ImDrawList* hdl = ImGui::GetWindowDrawList();
        const okaypb::ctx::Item sortItems = okaypb::ctx::SortMenu(okaypb::ctx::State{});   // the column names are the Sort menu's (one list)
        std::string names[4];
        for (int c = 0; c < 4 && c < (int)sortItems.children.size(); ++c) names[c] = sortItems.children[(size_t)c].label;
        if (names[3].rfind("Date", 0) == 0) names[3] = "Date";   // "Date Modified" is too wide for its column
        const float offs[5] = {0.0f, typeOff, sizeOff, dateOff, dateOff + kDateCol};
        for (int c = 0; c < 4; ++c) {
            ImGui::SetCursorScreenPos(ImVec2(h0.x + offs[c], h0.y));
            ImGui::PushID(c);
            if (ImGui::InvisibleButton("##hdr", ImVec2(std::max(8.0f, offs[c + 1] - offs[c] - 6.0f), hh))) { s_sort = c; SaveProjectViewPrefs(); }
            const bool hv = ImGui::IsItemHovered();
            ImGui::PopID();
            const bool on = s_sort == c;
            const ImU32 tc = ImGui::GetColorU32(on || hv ? ImGuiCol_Text : ImGuiCol_TextDisabled);
            const float tx = h0.x + offs[c] + (c == 0 ? 5.0f : 0.0f), ty = h0.y + (hh - ImGui::GetTextLineHeight()) * 0.5f;
            if (hv) hdl->AddRectFilled(ImVec2(h0.x + offs[c], h0.y), ImVec2(h0.x + offs[c + 1] - 6.0f, h0.y + hh), ImGui::GetColorU32(ImGuiCol_HeaderHovered), 4.0f);
            hdl->AddText(ImVec2(tx, ty), tc, names[c].c_str());
            if (on) {   // a small chevron after the sorted column's name: up for A to Z (Name, Type), down for biggest / newest first
                const float ax = tx + ImGui::CalcTextSize(names[c].c_str()).x + 9.0f, ay = h0.y + hh * 0.5f, a = 3.5f, k = (c >= 2) ? 1.0f : -1.0f;
                hdl->AddLine(ImVec2(ax - a, ay - k * a * 0.5f), ImVec2(ax, ay + k * a * 0.5f), tc, 1.6f);
                hdl->AddLine(ImVec2(ax, ay + k * a * 0.5f), ImVec2(ax + a, ay - k * a * 0.5f), tc, 1.6f);
            }
        }
        for (int b = 1; b < 4; ++b) {   // the borders: drag to resize the column on their left
            const float bx = h0.x + offs[b] - 4.0f;
            ImGui::SetCursorScreenPos(ImVec2(bx - 3.0f, h0.y));
            ImGui::PushID(100 + b);
            ImGui::InvisibleButton("##colsz", ImVec2(6.0f, hh));
            const bool act = ImGui::IsItemActive(), hv = ImGui::IsItemHovered();
            ImGui::PopID();
            if (hv || act) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            hdl->AddLine(ImVec2(bx, h0.y + 5.0f), ImVec2(bx, h0.y + hh - 5.0f), ImGui::GetColorU32(hv || act ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator), hv || act ? 2.0f : 1.0f);
            if (ImGui::IsItemDeactivated()) SaveProjectViewPrefs();   // the widths are kept once the drag ends
            if (act) {
                const float dx = ImGui::GetIO().MouseDelta.x;
                if (b == 1) {   // (a name column held at its widest by a narrow panel: a drag to the right must not shrink the saved share)
                    const float want = (nameW + dx) / listW;
                    if (!(dx > 0.0f && want < s_listNameFrac)) s_listNameFrac = std::clamp(want, 0.2f, 0.85f);
                }
                else if (b == 2) s_listTypeW = std::clamp(s_listTypeW + dx, 50.0f, 400.0f);
                else s_listSizeW = std::clamp(s_listSizeW + dx, 40.0f, 300.0f);
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(h0.x, h0.y + hh));
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::Separator();
    }

    const float detailsH = oked::projectlayout::DetailsStripHeight(ImGui::GetContentRegionAvail().y, detailsWant,
                                                                   ImGui::GetFrameHeightWithSpacing() + 4.0f + detailsSep);
    ImGui::BeginChild("gridscroll", ImVec2(0, -detailsH), false, ImGuiWindowFlags_NoNavInputs);
    const float gridAvailH = ImGui::GetContentRegionAvail().y;   // for fitting the tiles (below)

    // The listing comes from the asset database (okaypb::Browser::List): no disk walk of the panel's own. It is made again only
    // when the folder, the search, the sort or a filter changes, or when the database's revision moves (a scan found a change,
    // or an operation here made one), so an idle panel does no work at all.
    static std::string s_scanDir, s_scanSearch; static int s_scanSort = -2, s_scanFilter = -2, s_scanSmart = -2, s_scanCols = -1;
    static std::uint64_t s_scanOpenVer = ~0ull;
    static std::vector<int> s_scanDepth;   // one column: how deep each listed row sits (0 = in the shown folder)
    static bool s_scanAll = false;
    static std::uint64_t s_scanRev = ~0ull;
    static std::vector<okaypb::Entry> s_scanEntries;
    // Search syntax: plain words match names, labels and type words; "t:model" (model, texture, audio, script, scene, material,
    // prefab, data, folder), "ext:png", "l:red" (a colour label, or a tag from the asset database), "is:unused", "is:broken",
    // "uses:hero.png" (what uses it) and "deps:main.okayscene" (what it uses). Combine freely.
    int qColor = -1;                 // "l:red" naming a colour label is applied here (colour labels are the editor's own list)
    std::string dbText;              // the rest goes to the database
    {
        std::istringstream qs(Lower(search)); std::string w;
        while (qs >> w) {
            if (w.rfind("l:", 0) == 0) {
                const std::string ln = w.substr(2);
                for (int i = 1; i < kAssetLabelCount; ++i) if (Lower(kAssetLabelNames[i]) == ln) qColor = i;
                if (qColor > 0 && Lower(kAssetLabelNames[qColor]) == ln) continue;
            }
            if (!dbText.empty()) dbText += ' ';
            dbText += w;
        }
    }
    const bool haveProject = !ed.projectDir().empty() && fs::is_directory(root, ec);
    {
        const bool changed = s_scanDir != dir.string() || s_scanSearch != std::string(search) || s_scanSort != s_sort ||
                             s_scanFilter != s_filter || s_scanSmart != s_smart || s_scanAll != s_searchAll || s_scanRev != pb.Revision() ||
                             s_scanCols != (oneCol ? 1 : 2) || s_scanOpenVer != s_openVer;
        if (changed) {
            s_scanDir = dir.string(); s_scanSearch = search; s_scanSort = s_sort; s_scanFilter = s_filter; s_scanSmart = s_smart;
            s_scanAll = s_searchAll; s_scanRev = pb.Revision(); s_scanCols = oneCol ? 1 : 2; s_scanOpenVer = s_openVer;
            s_scanEntries.clear(); s_scanDepth.clear();
            if (haveProject) {
                okaypb::ListOptions lo;
                lo.text = dbText;
                lo.filter = static_cast<okaypb::Filter>(s_filter);
                lo.sort = s_sort == 1 ? okaypb::SortKey::Type : s_sort == 2 ? okaypb::SortKey::Size : s_sort == 3 ? okaypb::SortKey::Modified : okaypb::SortKey::Name;
                lo.descending = s_sort == 2 || s_sort == 3;   // biggest and newest first
                std::string scope = DbPath(dir);   // (the database's UTF-8 text, not the ANSI code page on Windows)
                if (s_smart >= 0) {   // a smart view lists the whole project, flat
                    scope = DbPath(root);
                    lo.recursive = true; lo.text.clear(); lo.filter = okaypb::Filter::All;
                    if (s_smart >= 1 && s_smart <= 8) lo.filter = static_cast<okaypb::Filter>(s_smart);
                    else if (s_smart == kSmartRecent) { lo.modifiedWithinSeconds = 7 * 24 * 3600; lo.sort = okaypb::SortKey::Modified; lo.descending = true; lo.limit = 200; }
                    else if (s_smart == 101) lo.unusedOnly = true;
                    else if (s_smart == oked::projecttabs::kSmartFavourites) lo.text.clear();
                } else if (!dbText.empty() || qColor > 0) {
                    if (s_searchAll) scope = DbPath(root);   // a search looks in this folder and below, or the whole project
                    lo.recursive = true;
                }
                std::vector<okaypb::Entry> list = pb.List(scope, lo);
                std::set<std::string> favSet;
                if (s_smart == oked::projecttabs::kSmartFavourites)
                    for (const std::string& f : g_fav.List()) favSet.insert(okaypb::Slash(f));
                for (okaypb::Entry& e : list) {
                    if (s_smart == oked::projecttabs::kSmartFavourites) { if (!favSet.count(okaypb::Slash(e.path))) continue; }
                    else if (s_smart >= 0 && e.isDir) continue;
                    if (s_smart == 101) {   // Unused Assets: the kinds a scene or script points at, that nothing points at
                        const okay::AssetType k = e.kind;
                        const bool referenceable = k == okay::AssetType::Texture || k == okay::AssetType::Audio || k == okay::AssetType::Model ||
                                                   k == okay::AssetType::Material || k == okay::AssetType::Prefab || k == okay::AssetType::Font;
                        if (!referenceable) continue;
                    }
                    const int colour = e.isDir ? 0 : AssetLabelOf(labelProj, NativePath(e.path));
                    if (s_smart >= 200 && colour != s_smart - 200) continue;
                    if (qColor > 0 && colour != qColor) continue;
                    s_scanEntries.push_back(std::move(e));
                }
                s_scanDepth.assign(s_scanEntries.size(), 0);
                if (oneCol && s_smart < 0 && dbText.empty() && qColor <= 0 && !s_openFolders.empty()) {
                    // One column: folders the user opened show their contents right beneath them (rows come from oked::projectlayout).
                    namespace pl = oked::projectlayout;
                    std::map<std::string, okaypb::Entry> byId;
                    const std::string rootId = DbPath(dir);
                    auto kids = [&](const std::string& id) {
                        std::vector<pl::Item> items;
                        std::vector<okaypb::Entry> got;
                        if (id == rootId) got = s_scanEntries;
                        else { okaypb::ListOptions lo2 = lo; lo2.recursive = false; got = pb.List(id, lo2); }
                        for (okaypb::Entry& ge : got) { items.push_back({ge.path, ge.isDir}); byId[ge.path] = std::move(ge); }
                        return items;
                    };
                    const std::vector<pl::Row> rows = pl::FlattenOpen(rootId, s_openFolders, kids);
                    s_scanEntries.clear(); s_scanDepth.clear();
                    for (const pl::Row& r : rows) { s_scanEntries.push_back(byId[r.id]); s_scanDepth.push_back(r.depth); }
                }
            }
        }
    }
    std::vector<okaypb::Entry>& entries = s_scanEntries;
    const std::string needle = Lower(search);

    // In a short panel (the default dock is only a few rows tall) shrink the tiles so
    // at least one full row, names included, fits instead of being cut off mid-tile.
    const float tileLabelH = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + 10.0f;
    const float cell = std::clamp(gridAvailH - tileLabelH, std::min(40.0f, s_cell), s_cell);
    float availW = ImGui::GetContentRegionAvail().x;
    int cols = (int)(availW / (cell + ImGui::GetStyle().ItemSpacing.x));
    if (cols < 1) cols = 1;
    // Selection with modifier keys: Ctrl-click toggles an item in the multi-select
    // set (keeping the others), Shift-click selects the whole visible range from
    // the active item, a plain click selects just that one. `selected` is always
    // the last-touched "active" item (drives the details strip).
    std::vector<std::string> shownPaths;   // items in display order (for range select)
    std::string rangeTo;                   // Shift+click target, resolved after the loop
    auto pickItem = [&](const std::string& full) {
        g_treeFocused = false;   // arrow keys now move through the tiles
        if (ImGui::GetIO().KeyShift && !selected.empty() && selected != full) {
            rangeTo = full;                          // range resolved once the order is known
            return;
        }
        if (ImGui::GetIO().KeyCtrl) {
            auto it = s_multi.find(full);
            if (it != s_multi.end()) s_multi.erase(it); else s_multi.insert(full);
        } else {
            s_multi.clear(); s_multi.insert(full);   // plain click = a single-item selection
        }
        selected = full;                             // the "active" item (drives the details strip)
    };
    // Whether an item shows as selected (the active one, or in the multi-set).
    auto isSelected = [&](const std::string& full) {
        return selected == full || s_multi.count(full) != 0;
    };

    // What the menus need from this panel on top of ProjectCtxFill: the view, the sort and the smart filter.
    auto viewState = [&](okaypb::ctx::State& st) {
        st.smartView = s_smart >= 0;
        st.view = s_view;
        st.sort = s_sort;
        st.tilePreset = s_cell == 64.0f ? 1 : s_cell == 96.0f ? 2 : s_cell == 128.0f ? 3 : 0;
        st.shownCount = (int)entries.size();
    };
    // Run the id of a chosen menu item. The grid and list menu, the folder tree, the Favourites list, the empty-space menu and
    // the toolbar "+" all end here, so one item does one thing everywhere. `full` is the item the menu was opened on (the
    // folder being shown for the empty-space menu and the toolbar), `isDir` says it is a folder. The item lists and their
    // rules are in ProjectContextModel.hpp. "open" is handled by the callers (it needs the open-asset code below).
    auto runAction = [&](const std::string& act, const std::string& full, bool isDir) {
        const std::string ext = Lower(fs::path(full).extension().string());
        auto starts = [&](const char* pre) { return act.compare(0, std::strlen(pre), pre) == 0; };
        // What the action applies to: the one item of a tree or Favourites menu, else the whole selection when `full` is part of it,
        // else just `full`.
        auto targets = [&]() -> std::vector<std::string> {
            if (!g_projTargets.empty()) return g_projTargets;
            if (s_multi.size() > 1 && s_multi.count(full)) return std::vector<std::string>(s_multi.begin(), s_multi.end());
            return {full};
        };
        if (starts("create:")) {
            g_createIn = isDir ? full : std::string();   // from a folder's menu: in that folder
            const std::string what = act.substr(7);
            if      (what == "folder")       mkFolder();
            else if (what == "script")       mkScript();
            else if (what == "csharp")       mkCSharpScript();
            else if (what == "visualscript") mkVisualScript();
            else if (what == "scene")        mkScene();
            else if (what == "prefab")       mkPrefab();
            else if (what == "dialogue")     mkDialogue();
            else if (what == "quest")        mkQuest();
            else if (what == "behaviortree") mkBehaviorTree();
            else if (what == "sequence")     mkSequence();
            else if (what == "material")     mkMaterial();
            else if (what == "data")         mkData();
            else if (what == "item")         mkItem();
            else if (what == "loot" || what == "recipe") {   // made by the Items window, in this folder (not in a folder outside Assets)
                const std::string target = g_createIn.empty() ? dir.generic_string() : okaypb::Slash(g_createIn);
                if (!ProjectFolderInsideAssets(target)) ConsoleLog("Can't make it there: that folder is outside the project's Assets folder.", 1);
                else if (what == "loot") ContentCreateLoot(ed, target);
                else ContentCreateRecipe(ed, target);
            }
            else if (what == "stdfolders")   mkStdFolders();
            g_createIn.clear();                          // (the name prompt has already taken the folder)
            return;
        }
        if (starts("sort:"))  { s_sort = std::clamp(act[5] - '0', 0, 3); SaveProjectViewPrefs(); return; }
        if (starts("tiles:")) {
            const int n = std::clamp(act[6] - '0', 1, 3);
            s_cell = n == 1 ? 64.0f : n == 2 ? 96.0f : 128.0f; s_view = 0; if (oneCol) { g_view.projectColumns = 2; oneCol = false; SaveSettings(); } SaveProjectViewPrefs();
            return;
        }
        if (starts("label:")) {
            const int li = std::atoi(act.c_str() + 6);
            if (li >= 0 && li < kAssetLabelCount) for (const std::string& m : targets()) SetAssetLabel(labelProj, m, li);
            return;
        }
        if (starts("tag:remove:")) { pb.RemoveLabel(DbPath(full), act.substr(11)); return; }
        if (starts("copy:"))  { ProjectCopyText(act.substr(5), targets()); return; }
        if (starts("tree:"))  { g_treeActMode = act == "tree:expand" ? 1 : act == "tree:collapse" ? 2 : 3; g_treeActPath = full; return; }
        // -- open outside the editor --
        if (act == "open:external" || act == "open:default") {
            // (OpenWithDefaultApp refuses a program or script again, whatever the menu said; the editor is named, never asked from the file type)
            const oked::launch::Result lr = act == "open:external" ? oked::launch::OpenInTextEditor(full) : oked::launch::OpenWithDefaultApp(full);
            if (!lr.ok) ConsoleLog("Can't open " + fs::path(full).filename().string() + ": " + lr.error, 1);
            return;
        }
        if (act == "reveal")       { ProjectReveal(full, !isDir); return; }
        if (act == "open:project") { ProjectReveal(ed.projectDir(), false); return; }
        // -- kind-specific --
        if (act == "prefab:place") {
            ed.PushUndo();
            std::string err;
            if (GameObject* r = SceneSerializer::InstantiateFromFile(ed.scene(), full, &err)) {
                ed.Select(r); ed.dirty = true; ConsoleLog("Instantiated " + full);
            } else ConsoleLog("Could not load the Object Template: " + err);
            return;
        }
        if (act == "prefab:child") {
            if (!ed.selected()) return;
            ed.PushUndo();
            std::string err;
            if (GameObject* r = SceneSerializer::InstantiateFromFile(ed.scene(), full, &err)) {
                r->transform->SetParent(ed.selected()->transform, false);
                ed.Select(r); ed.dirty = true;
            } else ConsoleLog("Could not load the Object Template: " + err);
            return;
        }
        if (act == "prefab:variant") {
            // A new prefab that is based on this one and stores only its differences (none yet): open it, change it, Apply.
            const std::string vp = oked::DefaultVariantPath(full);
            const oked::PrefabOpResult vr = oked::PrefabNewVariantFile(ed, full, vp);
            ConsoleLog(vr.message, vr.ok ? 0 : 2);
            if (vr.ok) g_pingAsset = vp;
            return;
        }
        if (act == "prefab:validate") {
            // The check PrefabTools runs on a file and everything it reaches (nested prefabs, variant bases, cycles, depth).
            const PrefabReport rep = PrefabTools::ValidateAsset(full);
            if (rep.issues.empty()) ConsoleLog("Object Template " + fs::path(full).filename().string() + " is fine (" + std::to_string(rep.files.size()) + " file" + (rep.files.size() == 1 ? "" : "s") + " checked)");
            for (const PrefabIssue& is : rep.issues) ConsoleLog(fs::path(is.file).filename().string() + ": " + is.message, is.severity == PrefabIssue::Severity::Error ? 2 : (is.severity == PrefabIssue::Severity::Warning ? 1 : 0));
            return;
        }
        if (act == "scene:add") { MergeSceneIntoCurrent(ed, full); return; }
        if (act == "build:exclude") {   // Build Settings > Output > Files left out of the build
            std::error_code re; const std::string rel = fs::relative(fs::path(okaypb::Slash(full)), fs::path(ed.projectDir()), re).generic_string();
            bool fits = true;
            const std::string now = oked::bsm::ToggleExcluded(g_build.excludeList, rel, sizeof(g_build.excludeList), &fits);
            if (re || rel.empty()) ConsoleLog("Could not work out this file's place in the project.", 1);
            else if (!fits) ConsoleLog("The list of files left out of the build is full. Open Build Settings > Output and clear some.", 1);
            else {
                const bool added = oked::bsm::IsExcluded(rel, now);
                std::snprintf(g_build.excludeList, sizeof(g_build.excludeList), "%s", now.c_str());
                ConsoleLog(rel + (added ? " is left out of the build." : " is back in the build."));
                SaveBuildLive(ed);
            }
            return;
        }
        if (act == "scene:start") {   // first in Scenes In Build, ticked: the Scene Manager saves the list and a build starts here
            std::vector<oked::SceneBuildEntry> list = oked::SceneBuildSnapshot();
            std::error_code ce;
            const std::string canon = fs::weakly_canonical(fs::u8path(full), ce).generic_string();   // the list keeps canonical paths
            const std::string nm = fs::path(full).filename().string();
            if (okaypb::ctx::MakeStartScene(list, ce ? okaypb::Slash(full) : canon, SameProjectFile)) {
                oked::SceneBuildApply(ed, list);
                ConsoleLog(nm + " is now the start scene: first in Scenes In Build (the Scene Manager shows the list).");
            } else ConsoleLog(nm + " already starts the game.");
            return;
        }
        if (act == "model:player") {
            sPendingPlayable = true;
            sPendingPlayablePath = full;
            sPendingPlayableOnto = SelectedPlayableAvatar(ed);
            return;
        }
        if (act == "script:edit") { OpenScriptFileInEditor(full); g_showScriptEditor = true; return; }
        // -- edit --
        if (act == "rename")    { renameTarget = full; return; }
        if (act == "duplicate") { duplicateSel = true; return; }
        if (act == "cut" || act == "copy") { clipFromSelection(full, act == "cut"); return; }
        if (act == "paste")     { pasteInto(isDir ? fs::path(full) : dir); return; }   // into a folder when it was clicked, else beside the item
        if (act == "delete")    { deleteTarget = full; return; }                          // confirmed below
        if (act == "moveto") {
            std::vector<std::string> items = targets();
            const std::string from = fs::path(full).parent_path().generic_string();
            const bool reselect = g_projTargets.empty();   // the grid's selection moves with its items; a tree folder leaves the selection alone
            oked::projectpanel::AskFolder(pb, DbPaths(items), DbPath(from), [items, reselect](const std::string& dest) {
                const okaypb::Result r = g_pb->Move(DbPaths(items), dest)   /* (dest is the picker's folder: database text already) */;
                if (!r.ok) { ConsoleLog("Move failed: " + r.error, 2); return; }
                ProjectApplyMoves(r);
                if (reselect) {
                    s_multi.clear();
                    for (const std::string& np : r.paths) s_multi.insert(NativePath(np));
                    if (!r.paths.empty()) selected = NativePath(r.paths.back());
                }
                ConsoleLog("Moved " + std::to_string(r.paths.size()) + " item" + (r.paths.size() == 1 ? "" : "s") + " into " + okaypb::paths::Utf8FileName(dest) + " (Ctrl+Z in the Project panel moves " + (r.paths.size() == 1 ? "it" : "them") + " back)");
                if (!r.note.empty()) ConsoleLog(r.note, 1);
            });
            return;
        }
        if (act == "undo") { undoReq = true; return; }
        if (act == "redo") { redoReq = true; return; }
        // -- find --
        if (act == "refs") { findRefsFor = full; return; }
        if (act == "deps") { showDepsFor = full; return; }
        if (act == "refs:scene") {
            std::string fn = fs::path(full).filename().string();
            int hits = 0; GameObject* first = nullptr;
            for (const auto& up : ed.scene().Objects()) {
                if (ObjectUsesAsset(up.get(), fn)) { ++hits; if (!first) first = up.get(); }
            }
            if (first) ed.Select(first);
            ConsoleLog(hits ? (std::to_string(hits) + " object(s) use " + fn) : ("No scene object uses " + fn));
            return;
        }
        if (act == "reimport") { reimportSel = true; return; }
        if (act == "properties") {
            oked::projectpanel::PropertyExtras ex;
            ex.favourite = g_fav.Has(DbPath(full));
            const int li = AssetLabelOf(labelProj, full);
            if (li > 0 && li < kAssetLabelCount) ex.colourLabel = kAssetLabelNames[li];
            ex.startScene = ext == ".okayscene" && IsStartSceneFile(full);
            oked::projectpanel::ShowProperties(pb, full, ex);
            return;
        }
        // -- organise --
        if (act == "favourite") {   // the clicked item decides: starred ones are unstarred, the others starred, for the whole selection
            const bool was = g_fav.Has(DbPath(full));
            for (const std::string& t : targets()) if (g_fav.Has(DbPath(t)) == was) ToggleFavFolder(t);
            return;
        }
        if (act == "tag:add") { tagFor = full; return; }
        // -- the empty space and the toolbar --
        if (act == "import")  { importHere(); return; }
        if (act == "refresh") {
            pb.Sync();
            ConsoleLog("Refreshed the Project panel: " + std::to_string(pb.AssetCount()) + " assets indexed");
            return;
        }
        if (act == "selectall") {
            s_multi.clear();
            for (const std::string& p : shownPaths) s_multi.insert(p);
            if (selected.empty() && !shownPaths.empty()) selected = shownPaths.front();
            return;
        }
        if (act == "view:grid") { s_view = 0; if (oneCol) { g_view.projectColumns = 2; oneCol = false; SaveSettings(); } SaveProjectViewPrefs(); return; }
        if (act == "view:list") { s_view = 1; SaveProjectViewPrefs(); return; }
        if (act == "up" && dir != root) {
            std::strncpy(dirBuf, dir.parent_path().string().c_str(), sizeof(dirBuf) - 1);
            dirBuf[sizeof(dirBuf) - 1] = '\0';
            return;
        }
    };

    // The per-item right-click menu, shared by the grid and list views. Returns true if "Open" was chosen (so the
    // caller runs the same open action). The list of items and what is greyed comes from ProjectContextModel.hpp.
    auto assetContext = [&](const std::string& full, const std::string& name, const std::string& ext, bool isDir) -> bool {
        (void)name; (void)ext;
        bool wantOpen = false;
        if (ImGui::BeginPopupContextItem("itemctx")) {
            // Right-clicking an item outside the current multi-selection collapses to
            // just it; right-clicking one that's already selected keeps the group.
            if (!s_multi.count(full)) { s_multi.clear(); s_multi.insert(full); }
            selected = full;
            const okaypb::ctx::State& st = ProjectCtxState("item|" + full, [&](okaypb::ctx::State& fresh) {
                fresh.where = okaypb::ctx::Where::Item;
                ProjectCtxFill(fresh, full, isDir);
                fresh.count = (int)s_multi.size();
            });
            const std::string act = oked::projectpanel::DrawContextMenu(okaypb::ctx::ItemMenu(st));
            if (act == "open") wantOpen = true;
            else if (!act.empty()) runAction(act, full, isDir);
            ImGui::EndPopup();
        }
        return wantOpen;
    };
    // Open/activate an asset (double-click or the menu's Open) — shared by both views.
    auto openAsset = [&](const std::string& full, const std::string& ext, bool isDir) {
        if (isDir) std::strncpy(dirBuf, full.c_str(), sizeof(dirBuf) - 1);
        else if (ext == ".okayscene") {
            RequestLoad(ed, full);
        } else if (ext == ".okayprefab") {
            OpenPrefabMode(ed, full);   // double-click: edit the prefab on its own (right-click > Place in Scene puts a copy in the scene)
        } else if (ext == ".okayweapon") {
            OpenWeaponFile(full);
        } else if (ext == ".okaydata") {
            g_dataAssetPath = full; g_dataAssetOpen = true;
        } else if (ext == ".okaymat") {
            g_matAssetPath = full; g_matAssetOpen = true;
        } else if (ext == ".okay" || ext == ".lua" || ext == ".js" || ext == ".cs") {
            OpenScriptFileInEditor(full);    // edit in the in-app Script Editor
        } else if (ext == ".okayvs") {
            okay::editor::vsed::OpenFile(full);   // open in the in-app node editor
            g_showVisualScript = true;
        } else if (ext == ".okayseq") {
            OpenTimelineFile(full);               // open in the Timeline window
        } else if (ext == ".okaydialog" || ext == ".okayquest") {
            OpenStoryAsset(full);                 // the Dialogue window (the graph, or the Quests tab)
            g_showDialogue = true;
        } else if (ext == ".okayitems" || ext == ".okayloot" || ext == ".okayrecipes") {
            OpenContentFile(full);
        } else if (ext == ".okaybt") {
            OpenBehaviorTreeFile(ed, full);   // open in the Behavior Tree window
        } else if (ext == ".okayclip") {
            GameObject* sel = ed.selected();
            ModelAnimator* ma = nullptr;
            for (Transform* t = sel ? sel->transform : nullptr; t && !ma; t = t->Parent())
                if (t->gameObject) ma = t->gameObject->GetComponent<ModelAnimator>();
            if (!ma && sel)
                for (const auto& up : ed.scene().Objects())
                    if (up && up->IsSelfOrDescendantOf(sel) && (ma = up->GetComponent<ModelAnimator>())) break;
            if (!ma) ConsoleLog("Select the model this pose belongs to, then open the clip.", 1);
            else {
                const int n = PoseCapture::ImportFile(*ma, full, true);
                if (n > 0) {
                    ed.dirty = true;
                    ConsoleLog("Imported pose clip onto '" + ma->gameObject->name + "'");
                } else if (n == 0) ConsoleLog("This rig is missing a bone that clip poses.", 1);
                else ConsoleLog("Couldn't read pose clip " + full, 1);
            }
        } else if (const char* k = ImportKindLabel(ext); k && std::strcmp(k, "model") == 0) {
            // Double-click a model: import it into the scene (hierarchy, textures,
            // rig + clips, size normalization — same path as drag-drop).
            ed.PushUndo();
            bool okm = false;
            if (GameObject* r = okay::ImportModelScene(ed.scene(), full, &okm); r && okm) {
                ApplyModelImportScale(r, full);
                r->transform->SetPosition(ed.camTarget);
                ed.Select(r); ed.dirty = true;
                ConsoleLog("Imported " + full);
                LogModelReport(ed, r);
            } else ConsoleLog(ModelImportFailLine("Model import", full), 2);
        }
    };

    int shown = 0, col = 0;
    for (const okaypb::Entry& e : entries) {
        const bool isDir = e.isDir;
        const std::string& name = e.name;
        const std::string& ext = e.ext;
        AssetKind k = KindOf(ext, isDir);
        const std::string full = NativePath(e.path);
        shownPaths.push_back(full);
        const bool isSel = isSelected(full);

        ImGui::PushID(shown);
        bool hov = false, dbl = false;

        if (vw == 0) {
            // ---- Grid tile (thumbnail / icon + wrapped name) ----
            ImGui::BeginGroup();
            ImVec4 cv = ImGui::ColorConvertU32ToFloat4(k.col);
            okay::ui2d::Tex thumb = isDir ? nullptr : ProjectThumb(full);   // from the database's thumbnail cache; the icon shows until it is made
            ImVec4 matCol;
            bool isMat = !isDir && k.icon == AssetIcon::Material && GetMaterialSwatch(full, matCol);
            if (thumb) {
                ImGui::ImageButton("##thumb", (ImTextureID)thumb, ImVec2(cell, cell));  // click handled below
            } else {
                // Neutral cell background; the drawn icon carries the category color.
                ImVec4 bg = isSel ? ImVec4(cv.x * 0.28f, cv.y * 0.28f, cv.z * 0.28f, 1.0f)
                                  : ImVec4(0.16f, 0.17f, 0.19f, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_Button, bg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                      ImVec4(cv.x * 0.45f, cv.y * 0.45f, cv.z * 0.45f, 1.0f));
                ImGui::Button("##cell", ImVec2(cell, cell));
                // Materials preview as a shaded ball in their albedo color.
                if (isMat) DrawMaterialBall(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(),
                                            ImGui::GetItemRectMax(), matCol);
                else DrawAssetIcon(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(),
                                   ImGui::GetItemRectMax(), k);
                ImGui::PopStyleColor(2);
            }
            // A clean accent outline marks the selected tile.
            if (isSel) {
                ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRect(mn, mx, ImGui::GetColorU32(AccentCol(1.0f)),
                                                    4.0f, 0, 2.5f);
            }
            if (!s_pingFlash.empty() && full == s_pingFlash) {   // Show in Project: a glow that pulses and fades
                const float gl = oked::projectlayout::PingGlow(ImGui::GetTime() - s_pingAt);
                if (gl > 0.0f) {
                    ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
                    ImGui::GetWindowDrawList()->AddRect(ImVec2(mn.x - 3.0f, mn.y - 3.0f), ImVec2(mx.x + 3.0f, mx.y + 3.0f),
                                                        ImGui::GetColorU32(AccentCol(gl)), 6.0f, 0, 4.0f);
                } else s_pingFlash.clear();
            }
            if (g_fav.Has(DbPath(full))) {   // starred: a small star at the top-left of the tile
                ImVec2 mn = ImGui::GetItemRectMin();
                DrawStar(ImGui::GetWindowDrawList(), ImVec2(mn.x + 11.0f, mn.y + 11.0f), 7.0f, IM_COL32(255, 204, 64, 240));
            }
            if (e.missingRefs > 0) {   // a reference in this asset points at nothing: warning badge (bottom-left)
                ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
                DrawBrokenBadge(ImGui::GetWindowDrawList(), ImVec2(mn.x + 11.0f, mx.y - 12.0f), 8.0f);
            }
            if (int lb = AssetLabelOf(labelProj, full)) {   // color label dot (top-right)
                ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(mx.x - 8.0f, mn.y + 8.0f), 5.0f, kAssetLabelCols[lb]);
                ImGui::GetWindowDrawList()->AddCircle(ImVec2(mx.x - 8.0f, mn.y + 8.0f), 5.0f, IM_COL32(20, 22, 26, 200), 12, 1.2f);
            }
            {   // a plain click on one of several selected tiles waits for the release, so you can drag the whole selection
                const bool inGroup = s_multi.size() > 1 && s_multi.count(full) && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift;
                if (ImGui::IsItemClicked() && !inGroup) pickItem(full);
                else if (inGroup && ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                         ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 25.0f) pickItem(full);
            }
            // Drag from the tile (which has an ID) so the payload attaches cleanly.
            if (ImGui::BeginDragDropSource()) {
                if (!s_multi.count(full)) { s_multi.clear(); s_multi.insert(full); selected = full; }
                g_dragMulti.assign(s_multi.begin(), s_multi.end());   // the payload below is one path (shared ID); folders move them all
                ImGui::SetDragDropPayload("ASSET_PATH", full.c_str(), full.size() + 1);
                if (g_dragMulti.size() > 1) ImGui::Text("%s and %d more", name.c_str(), (int)g_dragMulti.size() - 1);
                else ImGui::TextUnformatted(name.c_str());
                ImGui::EndDragDropSource();
            }
            if (isDir) AssetDropTarget(fs::path(full));
            {   // one line, elided to the tile width (the tooltip has the full name), so
                // a long name can't spill past the row the grid reserved for it
                std::string lbl = name;
                if (ImGui::CalcTextSize(lbl.c_str()).x > cell) {
                    while (lbl.size() > 1 && ImGui::CalcTextSize((lbl + "\xE2\x80\xA6").c_str()).x > cell) {
                        // drop a whole UTF-8 character (its continuation bytes, then its lead byte)
                        while (lbl.size() > 1 && ((unsigned char)lbl.back() & 0xC0) == 0x80) lbl.pop_back();
                        lbl.pop_back();
                    }
                    lbl += "\xE2\x80\xA6";
                }
                if (isSel) ImGui::PushStyleColor(ImGuiCol_Text, AccentCol(1.0f));
                ImGui::TextUnformatted(lbl.c_str());
                if (isSel) ImGui::PopStyleColor();
            }
            ImGui::EndGroup();
            hov = ImGui::IsItemHovered();
            if (hov) {
                if (e.missingRefs > 0) ImGui::SetTooltip("%s\n%d broken reference%s: it names a file that is not there (select it to see which).", name.c_str(), e.missingRefs, e.missingRefs == 1 ? "" : "s");
                else ImGui::SetTooltip("%s", name.c_str());
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) dbl = true;
            }
        } else {
            // ---- List row: icon chip + name, with right-aligned type & size ----
            float rowH = ImGui::GetTextLineHeight() + 12.0f;   // room for a readable icon or thumbnail (it was 16 px)
            const int rowDepth = (oneCol && shown < (int)s_scanDepth.size()) ? s_scanDepth[shown] : 0;
            if (ImGui::Selectable("##row", isSel, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, rowH)))
                pickItem(full);
            if (oneCol && isDir && ImGui::IsItemClicked(ImGuiMouseButton_Left) &&
                oked::projectlayout::OnDisclosureArrow(rowDepth, ImGui::GetItemRectMin().x + 5.0f, ImGui::GetIO().MousePos.x)) {
                if (!s_openFolders.erase(e.path)) s_openFolders.insert(e.path);   // the arrow opens / closes the folder in place
                ++s_openVer;
            }
            hov = ImGui::IsItemHovered();
            if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) dbl = true;
            if (ImGui::BeginDragDropSource()) {
                if (!s_multi.count(full)) { s_multi.clear(); s_multi.insert(full); selected = full; }
                g_dragMulti.assign(s_multi.begin(), s_multi.end());   // the payload below is one path (shared ID); folders move them all
                ImGui::SetDragDropPayload("ASSET_PATH", full.c_str(), full.size() + 1);
                if (g_dragMulti.size() > 1) ImGui::Text("%s and %d more", name.c_str(), (int)g_dragMulti.size() - 1);
                else ImGui::TextUnformatted(name.c_str());
                ImGui::EndDragDropSource();
            }
            if (isDir) AssetDropTarget(fs::path(full));
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (!s_pingFlash.empty() && full == s_pingFlash) {   // Show in Project: the row glows for a moment
                const float gl = oked::projectlayout::PingGlow(ImGui::GetTime() - s_pingAt);
                if (gl > 0.0f) dl->AddRectFilled(mn, mx, ImGui::GetColorU32(AccentCol(gl * 0.45f)), 3.0f);
                else s_pingFlash.clear();
            }
            float sq = rowH - 6.0f;
            const float oneColShift = oneCol ? oked::projectlayout::RowIndent(rowDepth) + oked::projectlayout::kArrowW : 0.0f;
            if (oneCol && isDir) {   // open / close arrow: points right when closed, down when open
                const bool isOpen = s_openFolders.count(e.path) != 0;
                const float ax = mn.x + 5.0f + oked::projectlayout::RowIndent(rowDepth) + oked::projectlayout::kArrowW * 0.5f, ay = (mn.y + mx.y) * 0.5f, ar = rowH * 0.22f;
                const ImU32 acol = ImGui::GetColorU32(ImGuiCol_Text);
                if (isOpen) dl->AddTriangleFilled(ImVec2(ax - ar, ay - ar * 0.6f), ImVec2(ax + ar, ay - ar * 0.6f), ImVec2(ax, ay + ar * 0.8f), acol);
                else dl->AddTriangleFilled(ImVec2(ax - ar * 0.6f, ay - ar), ImVec2(ax - ar * 0.6f, ay + ar), ImVec2(ax + ar * 0.8f, ay), acol);
            }
            ImVec2 c0(mn.x + 5.0f + oneColShift, mn.y + 3.0f), c1(c0.x + sq, c0.y + sq);
            // Real previews where they're cheap: image files show their pixels,
            // materials their albedo ball; everything else keeps its icon chip.
            okay::ui2d::Tex rowThumb = isDir ? nullptr : ProjectThumb(full);
            ImVec4 rowMat;
            if (rowThumb) {   // on a light chip: a dark model (the black cube of an .fbx) or a dark picture was invisible on the dark row
                dl->AddRectFilled(c0, c1, IM_COL32(118, 122, 134, 255), 3.0f);
                dl->AddImage((ImTextureID)rowThumb, c0, c1);
            }
            else if (!isDir && k.icon == AssetIcon::Material && GetMaterialSwatch(full, rowMat))
                DrawMaterialBall(dl, c0, c1, rowMat);
            else DrawAssetIcon(dl, c0, c1, k);
            ImU32 tcol = ImGui::GetColorU32(isSel ? AccentCol(1.0f)
                                                  : ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImU32 dcol = ImGui::GetColorU32(ImGuiCol_TextDisabled);
            float ty = mn.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f;
            // Right-aligned Type and Size columns (drawn with the window draw list).
            std::string tn = AssetTypeName(k.icon);
            std::string szs;
            if (!isDir) {
                const std::uintmax_t z = e.size;
                szs = z < 1024 ? std::to_string(z) + " B"
                    : z < 1024 * 1024 ? std::to_string(z / 1024) + " KB"
                    : std::to_string(z / (1024 * 1024)) + " MB";
            }
            float sizeX = mn.x + sizeOff, typeX = mn.x + typeOff, dateX = mn.x + dateOff;
            // Clip the name so a long filename never runs into the Type column.
            if (hov && c1.x + 7.0f + ImGui::CalcTextSize(name.c_str()).x > typeX - 6.0f) ImGui::SetTooltip("%s", name.c_str());   // a cut-off name: the whole name
            dl->PushClipRect(ImVec2(c1.x + 7.0f, mn.y), ImVec2(typeX - 6.0f, mx.y - 0.0f), true);
            dl->AddText(ImVec2(c1.x + 7.0f, ty), tcol, name.c_str());
            if (e.missingRefs > 0) DrawBrokenBadge(dl, ImVec2(c1.x + 7.0f + ImGui::CalcTextSize(name.c_str()).x + 12.0f, (mn.y + mx.y) * 0.5f), 6.0f);
            dl->PopClipRect();
            if (typeX > c1.x + 40.0f) dl->AddText(ImVec2(typeX, ty), dcol, tn.c_str());
            if (!szs.empty())         dl->AddText(ImVec2(sizeX, ty), dcol, szs.c_str());
            std::string ago = AgoShort(e.modified);
            if (!ago.empty())         dl->AddText(ImVec2(dateX, ty), dcol, ago.c_str());
        }

        if ((s_scrollToSel || s_pingScroll) && full == selected) { ImGui::SetScrollHereY(0.5f); s_scrollToSel = false; s_pingScroll = false; }
        if (assetContext(full, name, ext, isDir)) dbl = true;
        if (dbl) openAsset(full, ext, isDir);

        ImGui::PopID();
        if (vw == 0) { if (++col < cols) ImGui::SameLine(); else col = 0; }
        ++shown;
    }
    if (shown == 0) {
        ImGui::TextDisabled("%s", ed.projectDir().empty()
            ? "No project open. File > New Project makes one."
            : !pb.Indexed() ? "Reading the project's files..."
            : s_smart >= 0 ? "Nothing here yet."
            : (s_filter == 0 && needle.empty() && qColor <= 0)
                ? "This folder is empty.\nRight-click here (or press +) to make a folder, script or scene, or drag files here from your file manager."
                : "Nothing matches the search or the type filter. Clear the search box or pick All types.");
    }
    // Shift+click: select everything between the active item and the clicked one,
    // in display order.
    if (!rangeTo.empty()) {
        int a = -1, b = -1;
        for (int i = 0; i < (int)shownPaths.size(); ++i) {
            if (shownPaths[i] == selected) a = i;
            if (shownPaths[i] == rangeTo)  b = i;
        }
        if (a >= 0 && b >= 0) {
            if (a > b) std::swap(a, b);
            for (int i = a; i <= b; ++i) s_multi.insert(shownPaths[i]);
        } else {
            s_multi.clear(); s_multi.insert(rangeTo); selected = rangeTo;
        }
    }
    // Right-click empty space: create assets here, paste, import, refresh, view and sort, the folder's own commands. Inside the
    // scroll child so it opens over the grid's empty area, not the details strip. The items are made by ProjectContextModel.hpp.
    if (ImGui::BeginPopupContextWindow("bgctx",
            ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        const okaypb::ctx::State& st = ProjectCtxState("bg|" + dir.string(), [&](okaypb::ctx::State& fresh) {
            fresh.where = okaypb::ctx::Where::Background;
            ProjectCtxFill(fresh, dir.string(), true);
            viewState(fresh);
        });
        const std::string act = oked::projectpanel::DrawContextMenu(okaypb::ctx::BackgroundMenu(st));
        if (!act.empty()) runAction(act, dir.string(), true);
        ImGui::EndPopup();
    }
    ImGui::EndChild();   // gridscroll

    // ---- Details / preview strip (pinned footer) ---------------------------
    // Project panel shows a preview + metadata for the highlighted asset;
    // do the same so this is an inspector, not just a bare file list. Nothing
    // selected -> just the item count and clipboard hint. It is a child of its own: in a short dock its lines scroll
    // instead of running past the bottom of the panel.
    ImGui::Separator();
    ImGui::BeginChild("##details", ImVec2(0, 0), false);
    if (selected.empty()) {
        ImGui::TextDisabled("%d item%s", shown, shown == 1 ? "" : "s");
        if (!s_assetClip.empty()) {
            ImGui::SameLine();
            std::string clipLbl = s_assetClip.size() == 1
                ? fs::path(s_assetClip.front()).filename().u8string()
                : std::to_string(s_assetClip.size()) + " items";
            ImGui::TextDisabled("   |   %s: %s  (Ctrl+V to paste here)",
                                s_assetClipCut ? "Cut" : "Copied", clipLbl.c_str());
        }
    } else {
        std::error_code se;
        fs::path sp(selected);
        bool selDir = fs::is_directory(sp, se);
        std::string sext = Lower(sp.extension().string());
        AssetKind sk = KindOf(sext, selDir);
        // Left: a larger preview — the real image for textures, else the type icon.
        const float pv = 68.0f;
        okay::ui2d::Tex pthumb = selDir ? nullptr : ProjectThumb(selected);
        ImVec4 pmat;
        bool pIsMat = !selDir && sk.icon == AssetIcon::Material && GetMaterialSwatch(selected, pmat);
        ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + pv, p0.y + pv);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, p1, IM_COL32(28, 30, 34, 255), 4.0f);
        if (pthumb) dl->AddImage((ImTextureID)pthumb, ImVec2(p0.x + 2, p0.y + 2), ImVec2(p1.x - 2, p1.y - 2));
        else if (pIsMat) DrawMaterialBall(dl, p0, p1, pmat);
        else        DrawAssetIcon(dl, p0, p1, sk);
        dl->AddRect(p0, p1, IM_COL32(70, 74, 82, 255), 4.0f);
        ImGui::Dummy(ImVec2(pv, pv));
        ImGui::SameLine();
        // Right: metadata (name heading, type/size/dimensions, path, scene usage, actions).
        ImGui::BeginGroup();
        PushHeadingFont();
        ImGui::TextUnformatted(sp.filename().u8string().c_str());
        PopHeadingFont();
        std::string meta = AssetTypeName(sk.icon);
        auto humanSize = [](std::uintmax_t z) {
            return z < 1024 ? std::to_string(z) + " B"
                 : z < 1024 * 1024 ? std::to_string(z / 1024) + " KB"
                 : std::to_string(z / (1024 * 1024)) + " MB";
        };
        if (selDir) {
            int nItems = 0;
            for (const okaypb::Browser::FolderRow& fr : pb.SubFolders(DbPath(fs::path(sp).parent_path())))
                if (fs::path(NativePath(fr.path)) == sp) nItems = fr.items;   // from the database, no disk walk
            meta += "   \xe2\x80\xa2   " + std::to_string(nItems) + (nItems == 1 ? " item" : " items");
        } else {
            std::uintmax_t sz = fs::is_regular_file(sp, se) ? fs::file_size(sp, se) : 0;
            if (sz) meta += "   \xe2\x80\xa2   " + humanSize(sz);
            if (pthumb && sk.icon == AssetIcon::Image) {   // the picture's real size (the thumbnail is a shrunken copy)
                static std::map<std::string, std::pair<int, int>> s_dims;
                auto dit = s_dims.find(selected);
                if (dit == s_dims.end()) {
                    okay::Image im; std::pair<int, int> d{0, 0};
                    if (im.Load(selected)) d = {im.Width(), im.Height()};
                    if (s_dims.size() > 400) s_dims.clear();
                    dit = s_dims.emplace(selected, d).first;
                }
                if (dit->second.first > 0) meta += "   \xe2\x80\xa2   " + std::to_string(dit->second.first) + " x " + std::to_string(dit->second.second);
            }   // (a rendered preview of a prefab, scene or model has no size of its own to show)
        }
        ImGui::TextDisabled("%s", meta.c_str());
        std::error_code re2; fs::path rel = fs::relative(sp, root, re2);
        ImGui::TextDisabled("%s", (re2 || rel.empty() || rel.native()[0] == '.')
                                      ? sp.u8string().c_str()
                                      : ("Assets/" + rel.generic_u8string()).c_str());
        // From the asset database: GUID, dependency counts, tags, and a warning when a reference points at nothing.
        if (!selDir) {
            const okaypb::Browser::AssetInfo info = pb.Info(DbPath(selected));
            if (info.indexed) {
                std::string l = "GUID " + info.guidShort + (info.hasMeta ? "" : " (this session)") + "   \xe2\x80\xa2   uses " + std::to_string(info.uses) +
                                (info.usesAll > info.uses ? " (" + std::to_string(info.usesAll) + " in all)" : std::string()) +
                                "   \xe2\x80\xa2   used by " + std::to_string(info.usedBy);
                ImGui::TextDisabled("%s", l.c_str());
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("GUID %s\nContent hash %016llx\n%s", info.guid.ToString().c_str(), (unsigned long long)info.hash,
                                      info.hasMeta ? "The GUID is kept in the .okaymeta file next to the asset: renames and moves keep it."
                                                   : "No .okaymeta yet: it is written when you give the asset a tag or import settings.");
                if (!info.missing.empty()) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f), "!  %d broken reference%s", (int)info.missing.size(), info.missing.size() == 1 ? "" : "s");
                    if (ImGui::IsItemHovered()) {
                        std::string tip = "These paths are written in this file, but nothing is there:";
                        for (std::size_t i = 0; i < info.missing.size() && i < 8; ++i) tip += "\n  " + info.missing[i];
                        ImGui::SetTooltip("%s", tip.c_str());
                    }
                }
                if (!info.labels.empty()) {
                    std::string t = "Tags:";
                    for (const std::string& lb : info.labels) t += " " + lb;
                    ImGui::TextDisabled("%s", t.c_str());
                }
            }
        }
        // What uses it: other assets (the asset database) and objects in the open scene, on one line.
        if (!selDir) {
            int uses = 0;
            if (sk.icon == AssetIcon::Image || sk.icon == AssetIcon::Mesh || sk.icon == AssetIcon::Script || sk.icon == AssetIcon::Material) {
                std::string fn = sp.filename().string();
                for (const auto& up : ed.scene().Objects()) if (ObjectUsesAsset(up.get(), fn)) ++uses;
            }
            const int users = pb.UsersOf(DbPath(selected));
            if (users > 0 || uses > 0) {
                std::string line = "Used by";
                if (users > 0) line += " " + std::to_string(users) + (users == 1 ? " asset" : " assets");
                if (uses > 0) line += std::string(users > 0 ? " and " : " ") + std::to_string(uses) + (uses == 1 ? " object" : " objects") + " in the scene";
                ImGui::TextDisabled("%s", line.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Show##usedby")) findRefsFor = selected;
            }
        }
        if (s_multi.size() > 1) {
            ImGui::PushStyleColor(ImGuiCol_Text, AccentCol(1.0f));
            ImGui::Text("%d items selected  (Delete removes all)", (int)s_multi.size());
            ImGui::PopStyleColor();
        }
        if (ImGui::SmallButton("Show in File Manager"))
            extide::RevealInFiles((selDir ? sp : sp.parent_path()).string());
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy Path")) ImGui::SetClipboardText(selected.c_str());
        if (!selDir) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Dependencies##strip")) showDepsFor = selected;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("List what this asset uses (click a line to show it).");
        }
        if (!selDir && (sk.icon == AssetIcon::Image || IsModelExt(sext))) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Import Settings")) ImGui::OpenPopup("##impset");
        }
        ImGui::SetNextWindowSize(ImVec2(UiPx(360), 0), ImGuiCond_Appearing);
        if (ImGui::BeginPopup("##impset")) {
            ImGui::Text("%s", sp.filename().u8string().c_str());
            ImGui::Separator();
            if (oked::projectpanel::HasImportSettings(pb, selected)) { if (oked::projectpanel::DrawImportSettings(pb, selected)) ProjectForgetThumb(selected); }
            else ImGui::TextDisabled("This file has no import settings.");
            ImGui::EndPopup();
        }
        if (!s_assetClip.empty()) {
            ImGui::SameLine();
            std::string clipLbl = s_assetClip.size() == 1
                ? fs::path(s_assetClip.front()).filename().u8string()
                : std::to_string(s_assetClip.size()) + " items";
            ImGui::TextDisabled("(%s: %s)", s_assetClipCut ? "Cut" : "Copied", clipLbl.c_str());
        }
        ImGui::EndGroup();
    }
    ImGui::EndChild();   // ##details

    // ---- Actions: each one goes through okaypb (safe, undo-able, references kept) ---------
    const bool panelFocus = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput &&
                            !oked::projectpanel::NamePromptOpen();
    // The items an action applies to: the one item of a tree or Favourites menu, else the multi-selection, or the active item.
    auto selectionList = [&]() -> std::vector<std::string> {
        if (!g_projTargets.empty()) return g_projTargets;
        std::vector<std::string> v(s_multi.begin(), s_multi.end());
        if (v.empty() && !selected.empty()) v.push_back(selected);
        return v;
    };
    // Select what an operation produced.
    auto selectPaths = [&](const std::vector<std::string>& ps) {
        s_multi.clear();
        for (const std::string& p : ps) s_multi.insert(NativePath(p));
        if (!ps.empty()) { selected = NativePath(ps.back()); s_scrollToSel = true; }
    };
    // A menu item chosen in the folder tree or the Favourites list (drawn before this function's own state existed): the
    // grid menu's code runs it, on that one item. The item is NOT selected: it may be in a folder that is not on screen, and a
    // later Del must not reach something the person cannot see (g_projTargets carries it to the code below for this frame).
    if (!g_projReq.action.empty()) {
        const std::string act = g_projReq.action, path = g_projReq.path;
        g_projReq = {};
        std::error_code qe;
        const bool pIsDir = fs::is_directory(path, qe);
        g_projTargets.assign(1, path);
        if (act == "open") openAsset(path, Lower(fs::path(path).extension().string()), pIsDir);   // a tree folder: show it
        else if (act == "show") {   // the Favourites list: a folder opens, a file is shown in its folder
            if (pIsDir) { std::strncpy(dirBuf, path.c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0'; search[0] = '\0'; s_smart = -1; g_treeFocused = true; }
            else g_pingAsset = path;
        } else runAction(act, path, pIsDir);
    }
    // F2 or the menu: ask for a new name (the file type stays).
    if (renameTarget.empty() == false || (panelFocus && !selected.empty() && ImGui::IsKeyPressed(ImGuiKey_F2, false))) {
        const std::string target = renameTarget.empty() ? selected : renameTarget;
        renameTarget.clear();
        std::error_code re;
        const bool tDir = fs::is_directory(target, re);
        oked::projectpanel::NameRequest rq;
        const std::string fn = fs::path(target).filename().u8string();   // (UTF-8: what the name box shows and gives back)
        const std::string xt = tDir ? std::string() : fs::path(target).extension().u8string();
        rq.title = "Rename " + fn; rq.okLabel = "Rename"; rq.suffix = xt;
        rq.initial = fn.substr(0, fn.size() - xt.size());
        rq.hint = tDir ? "" : "The file type stays " + xt + ".";
        rq.accept = [target](const std::string& full) -> std::string {
            const okaypb::Result r = g_pb->Rename(DbPath(target), full);
            if (!r.ok) return r.error;
            ProjectApplyMoves(r);
            const std::string np = r.paths.empty() ? target : NativePath(r.paths[0]);
            const std::string nu = r.paths.empty() ? DbPath(target) : r.paths[0];   // the new name as UTF-8 (the class name and the log)
            const std::string e2 = Lower(fs::path(np).extension().string());
            if (e2 == ".okay" || e2 == ".cs") {   // a renamed script: its class takes the new name
                std::string srcTxt = extide::ReadFile(np);
                const std::string cls = extide::ClassIdent(okaypb::paths::Utf8Stem(nu));
                std::string out = extide::RenameScriptClass(srcTxt, cls);
                if (out != srcTxt && okayproj::WriteTextAtomic(np, out)) ConsoleLog("Renamed class to " + cls);
            }
            if (selected == target) selected = np;                 // (a folder renamed from the tree may not be selected at all: then the selection stays)
            if (s_multi.erase(target)) s_multi.insert(np);
            ConsoleLog("Renamed to " + okaypb::paths::Utf8FileName(nu) +
                       (r.referencesRewritten ? " (" + std::to_string(r.referencesRewritten) + " reference" + (r.referencesRewritten == 1 ? "" : "s") + " in " +
                                                std::to_string(r.filesRewritten) + " file" + (r.filesRewritten == 1 ? "" : "s") + " updated)" : std::string()));
            if (!r.note.empty()) ConsoleLog(r.note, 1);
            return {};
        };
        oked::projectpanel::AskName(std::move(rq));
    }
    // Delete: confirm (it lists what uses the asset), then move to the project's trash.
    if (!deleteTarget.empty()) {
        std::vector<std::string> victims;
        if (!g_projTargets.empty()) victims = g_projTargets;   // a tree folder or a starred item: just that one
        else if (s_multi.size() > 1 && s_multi.count(deleteTarget)) victims.assign(s_multi.begin(), s_multi.end());
        else victims.push_back(deleteTarget);
        const bool fromSelection = g_projTargets.empty();
        deleteTarget.clear();
        // What really goes: {A, A/x} is just A. The confirmation lists it that way, and so does Trash.
        const std::vector<std::string> outer = okaypb::paths::Outermost(victims);
        oked::projectpanel::AskDelete(pb, DbPaths(outer), [victims, outer, fromSelection]() {
            const okaypb::Result r = g_pb->Trash(DbPaths(outer));
            if (!r.ok) { ConsoleLog("Delete failed: " + r.error, 2); return; }
            for (const std::string& v : victims) s_assetClip.erase(std::remove(s_assetClip.begin(), s_assetClip.end(), v), s_assetClip.end());
            if (fromSelection) { selected.clear(); s_multi.clear(); }
            else {   // only what was deleted leaves the selection
                auto deleted = [&](const std::string& p) {
                    const std::string n = okaypb::paths::Normalize(p);
                    for (const std::string& o : outer) if (okaypb::paths::SameOrInside(o, n)) return true;
                    return false;
                };
                for (auto it = s_multi.begin(); it != s_multi.end();) it = deleted(*it) ? s_multi.erase(it) : std::next(it);
                if (deleted(selected)) selected.clear();
            }
            ConsoleLog("Deleted " + std::to_string(r.paths.size()) + " item" + (r.paths.size() == 1 ? "" : "s") + " (Ctrl+Z in the Project panel brings " + (r.paths.size() == 1 ? "it" : "them") + " back)");
        });
    }
    if (duplicateSel) {
        duplicateSel = false;
        const okaypb::Result r = pb.DuplicateMany(DbPaths(selectionList()));   // all or nothing, one Ctrl+Z; {A, A/x} copies A once (the copy has its own x)
        if (!r.ok) ConsoleLog("Duplicate failed: " + r.error, 2);
        else if (!r.paths.empty()) {
            if (g_projTargets.empty()) selectPaths(r.paths);   // (the copy of a tree folder is not in the folder on screen: no selection jump)
            ConsoleLog("Duplicated " + std::to_string(r.paths.size()) + " item" + (r.paths.size() == 1 ? "" : "s") + " (Ctrl+Z in the Project panel takes " + (r.paths.size() == 1 ? "it" : "them") + " away)");
        }
    }
    if (reimportSel) {
        reimportSel = false;
        int n = 0;
        for (const std::string& p : okaypb::paths::Outermost(selectionList())) {   // (a folder covers what is inside it)
            ProjectForgetThumb(p);                 // the picture is made again
            std::error_code re;
            if (fs::is_directory(p, re)) n += pb.ReimportFolder(DbPath(p));   // a folder: every asset in it, below it too
            else if (pb.Reimport(DbPath(p))) ++n;
        }
        ConsoleLog("Reimported " + std::to_string(n) + " asset" + (n == 1 ? "" : "s"));
    }
    if (!findRefsFor.empty()) {
        oked::projectpanel::ShowReferences(pb, DbPath(findRefsFor), [](const std::string& p) { g_pingAsset = p; }, oked::projectpanel::RefMode::UsedBy);
        findRefsFor.clear();
    }
    if (showProblems) {
        showProblems = false;
        oked::projectpanel::ShowReferenceProblems(pb, [](const std::string& p) { g_pingAsset = p; },
            [](const okaypb::Result& r) {
                ConsoleLog("Fixed " + std::to_string(r.referencesRewritten) + " reference" + (r.referencesRewritten == 1 ? "" : "s") + " in " + std::to_string(r.filesRewritten) + " file" + (r.filesRewritten == 1 ? "" : "s") + " (Ctrl+Z in the Project panel puts them back)");
            });
    }
    if (!showDepsFor.empty()) {
        oked::projectpanel::ShowReferences(pb, DbPath(showDepsFor), [](const std::string& p) { g_pingAsset = p; }, oked::projectpanel::RefMode::Uses);
        showDepsFor.clear();
    }
    if (!tagFor.empty()) {   // tags are labels in the asset database (kept in the .okaymeta; searched with l:tag)
        oked::projectpanel::NameRequest rq;
        rq.title = "Add a tag to " + fs::path(tagFor).filename().string(); rq.okLabel = "Add"; rq.initial = ""; rq.hint = "Search for it with l:tag. It is saved in the asset's .okaymeta.";
        const std::string target = tagFor;
        rq.accept = [target](const std::string& tag) -> std::string {
            std::string err;
            if (!g_pb->AddLabel(DbPath(target), tag, &err)) return err.empty() ? "The tag could not be saved." : err;
            ConsoleLog("Tagged " + fs::path(target).filename().string() + " with " + tag);
            return {};
        };
        oked::projectpanel::AskName(std::move(rq));
        tagFor.clear();
    }
    g_projTargets.clear();   // (the menus of the tree and the Favourites list have been served for this frame)
    if (panelFocus) {
        ImGuiIO& kio = ImGui::GetIO();
        const bool ctrl = kio.KeyCtrl;
        if (!selected.empty() && deleteTarget.empty() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) deleteTarget = selected;
        if (ctrl && !selected.empty() && ImGui::IsKeyPressed(ImGuiKey_C, false)) clipFromSelection(selected, false);
        if (ctrl && !selected.empty() && ImGui::IsKeyPressed(ImGuiKey_X, false)) clipFromSelection(selected, true);
        if (ctrl && !s_assetClip.empty() && canEdit && ImGui::IsKeyPressed(ImGuiKey_V, false)) pasteInto(dir);
        if (ctrl && !selected.empty() && canEdit && ImGui::IsKeyPressed(ImGuiKey_D, false)) duplicateSel = true;
        if (ctrl && pb.CanUndo() && !kio.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false)) undoReq = true;
        if (ctrl && pb.CanRedo() && (ImGui::IsKeyPressed(ImGuiKey_Y, false) || (kio.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false)))) redoReq = true;
        {   // Type to search: letters typed while the panel (not a text box) has the keyboard go into the search box
            std::vector<unsigned> typed;
            for (int i = 0; i < kio.InputQueueCharacters.Size; ++i) typed.push_back((unsigned)kio.InputQueueCharacters[i]);
            if (oked::projectlayout::TypeStartsSearch(typed, ctrl, kio.KeyAlt, kio.KeySuper, search[0] != '\0')) {
                s_focusSearch = true;   // the search box (drawn later this frame) takes the keyboard and these characters
                g_treeFocused = false;
            }
        }
        if (ctrl && !shownPaths.empty() && ImGui::IsKeyPressed(ImGuiKey_A, false)) {
            s_multi.clear();
            for (const std::string& p : shownPaths) s_multi.insert(p);
            if (selected.empty()) selected = shownPaths.front();
        }
        // In the folder tree (after a click there): Up / Down walk the folders, Right opens (then steps in), Left closes (then goes up).
        if (g_treeFocused && !g_treeShown.empty()) {
            const std::string curDir = dir.string();
            int ci = -1;
            for (int i = 0; i < (int)g_treeShown.size(); ++i) if (fs::path(g_treeShown[i]) == fs::path(curDir)) ci = i;
            auto go = [&](int i) {
                if (i < 0 || i >= (int)g_treeShown.size()) return;
                std::strncpy(dirBuf, g_treeShown[i].c_str(), sizeof(dirBuf) - 1);
                dirBuf[sizeof(dirBuf) - 1] = '\0';
                search[0] = '\0';
            };
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) go(ci < 0 ? 0 : ci + 1);
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))   go(ci < 0 ? 0 : ci - 1);
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && ci >= 0) {
                if (!g_treeOpen[g_treeShown[ci]]) g_treeReq = 1;
                else if (ci + 1 < (int)g_treeShown.size() && fs::path(g_treeShown[ci + 1]).parent_path() == fs::path(g_treeShown[ci])) go(ci + 1);   // the first folder inside
            }
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && ci >= 0) {
                if (g_treeOpen[g_treeShown[ci]]) g_treeReq = 2;
                else if (dir != root) { std::strncpy(dirBuf, dir.parent_path().string().c_str(), sizeof(dirBuf) - 1); dirBuf[sizeof(dirBuf) - 1] = '\0'; search[0] = '\0'; }
            }
        }
        // Arrow keys move the selection (Shift adds to it); Enter opens; Backspace goes up a folder.
        if (!shownPaths.empty() && !g_treeFocused) {
            int cur = -1;
            for (int i = 0; i < (int)shownPaths.size(); ++i) if (shownPaths[i] == selected) cur = i;
            int step = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) step = vw == 0 ? 1 : 0;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))  step = vw == 0 ? -1 : 0;
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))  step = vw == 0 ? cols : 1;
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))    step = vw == 0 ? -cols : -1;
            int target = -1;
            if (oneCol && cur >= 0 && s_smart < 0 && search[0] == '\0' && entries.size() == shownPaths.size() &&
                (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow))) {
                // One column: Right opens a folder in place (then steps into it), Left closes it (then steps out to the folder above).
                namespace pl = oked::projectlayout;
                std::vector<pl::Row> krows;
                for (int i = 0; i < (int)entries.size(); ++i) {
                    pl::Row r; r.id = entries[i].path; r.depth = i < (int)s_scanDepth.size() ? s_scanDepth[i] : 0;
                    r.isFolder = entries[i].isDir; r.open = r.isFolder && s_openFolders.count(r.id) != 0;
                    krows.push_back(r);
                }
                const pl::Move mv = pl::MoveSelection(krows, cur, ImGui::IsKeyPressed(ImGuiKey_RightArrow) ? pl::Key::Right : pl::Key::Left);
                if (mv.expand >= 0) { s_openFolders.insert(krows[mv.expand].id); ++s_openVer; }
                if (mv.collapse >= 0) { s_openFolders.erase(krows[mv.collapse].id); ++s_openVer; }
                if (mv.select >= 0 && mv.select != cur) target = mv.select;
                else if (mv.expand < 0 && mv.collapse < 0 && ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && dir != root) {
                    std::strncpy(dirBuf, dir.parent_path().string().c_str(), sizeof(dirBuf) - 1);   // top of the list: leave this folder
                    dirBuf[sizeof(dirBuf) - 1] = '\0';
                }
            }
            if (step != 0) target = cur < 0 ? 0 : std::clamp(cur + step, 0, (int)shownPaths.size() - 1);
            if (ImGui::IsKeyPressed(ImGuiKey_Home)) target = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_End))  target = (int)shownPaths.size() - 1;
            if (target >= 0 && target != cur) {
                if (kio.KeyShift && cur >= 0) { for (int i = std::min(cur, target); i <= std::max(cur, target); ++i) s_multi.insert(shownPaths[i]); }
                else { s_multi.clear(); s_multi.insert(shownPaths[target]); }
                selected = shownPaths[target];
                s_scrollToSel = true;
            }
            if (!ctrl && !selected.empty() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
                std::error_code oe;
                openAsset(selected, Lower(fs::path(selected).extension().string()), fs::is_directory(selected, oe));
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace, false) && dir != root && s_smart < 0 && search[0] == '\0') {
            std::strncpy(dirBuf, dir.parent_path().string().c_str(), sizeof(dirBuf) - 1);
            dirBuf[sizeof(dirBuf) - 1] = '\0';
        }
        if (kio.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) { s_focusSearch = true; g_treeFocused = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) runAction("refresh", dir.string(), true);
    }
    if (redoReq) {   // Ctrl+Y, Ctrl+Shift+Z or the menu: do again what the last Undo took back
        redoReq = false;
        if (pb.CanRedo()) {
            const std::string what = pb.RedoLabel();
            const okaypb::Result r = pb.Redo();
            if (r.ok) { ProjectApplyMoves(r); if (!r.paths.empty()) selectPaths(r.paths); ConsoleLog("Redid: " + what); }
            else ConsoleLog("Can't redo " + what + ": " + r.error, 2);
        }
    }
    if (undoReq) {   // Ctrl+Z or the menu: undo the last file operation (create, rename, move, copy, delete)
        undoReq = false;
        if (pb.CanUndo()) {
            const std::string what = pb.UndoLabel();
            const okaypb::Result r = pb.Undo();
            if (r.ok) { ProjectApplyMoves(r); if (!r.paths.empty()) selectPaths(r.paths); ConsoleLog("Undid: " + what); }
            else ConsoleLog("Can't undo " + what + ": " + r.error, 2);
        }
    }
    // Whole-grid drop: drag a GameObject from the Hierarchy anywhere onto the asset
    // area to save it here as a prefab ("drag to Project to make a prefab").
    if (ImGuiWindow* gw = ImGui::GetCurrentWindow()) {
        if (ImGui::BeginDragDropTargetCustom(gw->InnerClipRect, gw->ID)) {
            if (const ImGuiPayload* g = ImGui::AcceptDragDropPayload("GO_PTR"))
                SavePrefabInto(*(GameObject**)g->Data, dir);
            ImGui::EndDragDropTarget();
        }
    }

    ImGui::EndChild();

    // ---- Toolbar (drawn into the spot reserved on the top row) -------------------
    //   [+] [Import] [type filter] [grid/list] [...] [search........]
    {
        const ImVec2 keepCursor = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(tbPos);
        bool prefsChanged = false;
        ImGui::BeginDisabled(!canEdit || s_smart >= 0);
        bool openCreate = IconButton("##pcreate", TbIcon::Plus, "Create an asset in this folder");
        ImGui::SameLine();
        if (ImGui::Button("Import")) importHere();
        bool importHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
        ImGui::EndDisabled();
        if (importHovered) ImGui::SetTooltip("Copy textures, fonts, audio, models... into this folder.\nTip: you can also drag files from your file explorer onto the window.");
        if (openCreate) ImGui::OpenPopup("createmenu");
        if (ImGui::BeginPopup("createmenu")) {
            const okaypb::ctx::State& st = ProjectCtxState("plus|" + dir.string(), [&](okaypb::ctx::State& fresh) {
                fresh.where = okaypb::ctx::Where::Background;
                ProjectCtxFill(fresh, dir.string(), true);
                viewState(fresh);
            });
            const std::string act = oked::projectpanel::DrawContextMenu(okaypb::ctx::CreateItems(st));
            if (!act.empty()) runAction(act, dir.string(), true);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(tbFilterW);
        ImGui::BeginDisabled(s_smart >= 0);
        prefsChanged |= ImGui::Combo("##filter", &s_filter, "All types\0Scripts\0Images\0Scenes\0Materials\0Templates\0Data\0Audio\0Models\0");
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show only one type of asset in this folder");
        ImGui::SameLine();
        if (s_view == 0 && !oneCol && tbSliderW > 0.0f) {   // how big the tiles are
            ImGui::SetNextItemWidth(tbSliderW);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.26f, 0.28f, 0.33f, 1.0f));   // a visible track
            ImGui::SliderFloat("##tilesize", &s_cell, 48.0f, 128.0f, "");
            ImGui::PopStyleColor();
            prefsChanged |= ImGui::IsItemDeactivatedAfterEdit();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Thumbnail size");
            ImGui::SameLine();
        }
        if (IconButton("##pview", (s_view == 0 && !oneCol) ? TbIcon::List : TbIcon::Grid, oneCol ? "Grid view (two columns)" : (s_view == 0 ? "List view" : "Grid view"))) {
            if (oneCol) { g_view.projectColumns = 2; oneCol = false; s_view = 0; SaveSettings(); }   // tiles need the two-column layout
            else s_view ^= 1;
            prefsChanged = true;
        }
        ImGui::SameLine();
        if (IconButton("##pmore", TbIcon::More, "View options")) ImGui::OpenPopup("##projopts");
        if (ImGui::BeginPopup("##projopts")) {
            ImGui::TextDisabled("Layout");
            {
                namespace pl = oked::projectlayout;
                const pl::Columns now = pl::ColumnsFromInt(g_view.projectColumns);
                pl::Columns pick = now;
                if (ImGui::MenuItem(pl::ColumnsLabel(pl::Columns::One), nullptr, now == pl::Columns::One)) pick = pl::Columns::One;
                if (ImGui::MenuItem(pl::ColumnsLabel(pl::Columns::Two), nullptr, now == pl::Columns::Two)) pick = pl::Columns::Two;
                if (pick != now) { g_view.projectColumns = pl::ColumnsToInt(pick); oneCol = pick == pl::Columns::One; g_treeFocused = false; SaveSettings(); }
            }
            ImGui::Separator();
            ImGui::TextDisabled("Search in");
            if (ImGui::MenuItem("This folder", nullptr, !s_searchAll)) s_searchAll = false;
            if (ImGui::MenuItem("The whole project", nullptr, s_searchAll)) s_searchAll = true;
            ImGui::Separator();
            ImGui::TextDisabled("Sort by");
            const char* sorts[] = {"Name", "Type", "Size", "Date modified"};
            for (int i = 0; i < 4; ++i) if (ImGui::MenuItem(sorts[i], nullptr, s_sort == i)) { s_sort = i; prefsChanged = true; }
            ImGui::Separator();
            ImGui::TextDisabled("Tile size");
            ImGui::SetNextItemWidth(UiPx(160));
            ImGui::SliderFloat("##size", &s_cell, 48.0f, 128.0f, "%.0f px");
            prefsChanged |= ImGui::IsItemDeactivatedAfterEdit();
            for (const auto& sz : {std::pair<const char*, float>{"Small", 64.0f}, {"Medium", 96.0f}, {"Large", 128.0f}}) {
                if (ImGui::SmallButton(sz.first)) { s_cell = sz.second; s_view = 0; if (oneCol) { g_view.projectColumns = 2; oneCol = false; SaveSettings(); } prefsChanged = true; }
                ImGui::SameLine();
            }
            ImGui::NewLine();
            ImGui::Separator();
            ImGui::TextDisabled("%d assets indexed, last refresh %.1f ms", pb.AssetCount(), pb.LastScanMs());
            ImGui::Separator();
            if (ImGui::MenuItem("Show in Explorer")) extide::RevealInFiles(dir.string());
            if (ImGui::MenuItem(IsFavFolder(dir.string()) ? "Remove folder from Favourites" : "Add folder to Favourites"))
                ToggleFavFolder(dir.string());
            ImGui::TextDisabled("F2 renames, Del deletes, Ctrl+C/X/V copy, cut, paste");
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (s_focusSearch) { ImGui::SetKeyboardFocusHere(); s_focusSearch = false; }
        SearchField("##search", search, 96, s_smart >= 0 ? "Search all" : (s_searchAll ? "Search project" : "Search folder"), tbSearchW);
        if (prefsChanged) SaveProjectViewPrefs();
        ImGui::SetCursorScreenPos(keepCursor);
        ImGui::Dummy(ImVec2(0, 0));   // (ImGui requires an item after moving the cursor)
    }
    oked::projectpanel::DrawDialogs();
    ImGui::PopStyleVar(2);
    ImGui::End();
}

} // namespace oked
