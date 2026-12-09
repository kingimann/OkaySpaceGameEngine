// The 3D Modeling window and the UV Editor (ModelingWindow.hpp). The mesh edit mode they drive (its state, undo, the
// polygon view, the modeling commands and the selection tools) stays in main.cpp with the Scene view. Moved out of
// main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 15b): only the includes, the namespace lines and
// the linkage of the names main.cpp still uses differ.
#include "EditorCommon.hpp"
#include "ModelingWindow.hpp"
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

// ---- 3D Modeling window -----------------------------------------------------
// A dedicated panel for building/editing 3D meshes, so modeling isn't buried in
// the Inspector. Quick-create primitives, swap the selected mesh's shape, run
// mesh ops (subdivide/smooth/weld/recenter), import OBJ, and sculpt terrain — all
// in one place. Operates on the current selection's MeshRenderer/Terrain.
// ---- UV Editor -----------------------------------------------------------------
// The UV layout of the selected mesh over its texture, with v = 0 at the top as
// the renderers sample it. In mesh edit mode it edits: click / Shift+click / drag
// a box to pick UV points, double-click for a whole island, drag a picked point to
// move the selection, and the toolbar rotates, flips, scales, fits, packs and
// unwraps. Edits write the mesh's per-corner UVs as edit-mode undo steps.
namespace {
struct UVEditorState {
    const MeshRenderer* mr = nullptr;      // whose corners `sel` refers to
    std::set<int> sel;                     // selected triangle corners
    Vec2 centre{0.5f, 0.5f};               // view centre, in UV
    float span = 1.15f;                    // UV units across the view
    bool boxing = false;
    ImVec2 boxA{0, 0};
    bool dragging = false, dragUndo = false;
    Vec2 dragLast{0, 0};
    std::uint64_t key = 0;                 // topology the caches below were built for
    std::vector<std::pair<int, int>> outline;      // polygon edges, as corner pairs
    std::vector<std::vector<int>> vertCorners;     // each vertex's corners
};
UVEditorState g_uvEd;

bool SameUVPoint(const Vec2& a, const Vec2& b) { return std::fabs(a.x - b.x) <= 1e-5f && std::fabs(a.y - b.y) <= 1e-5f; }
} // namespace

void DrawUVEditor(EditorState& ed) {
    ImGui::SetNextWindowSize(ImVec2(620, 680), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("UV Editor", &g_showUVEditor)) { ImGui::End(); return; }
    UVEditorState& st = g_uvEd;
    GameObject* go = ed.selected();
    MeshRenderer* mr = go ? go->GetComponent<MeshRenderer>() : nullptr;
    if (!mr || mr->mesh.triangles.empty()) {
        ImGui::TextDisabled("Select a mesh object to see its UVs.");
        ImGui::End();
        return;
    }
    Mesh& m = mr->mesh;
    const bool editing = mr == EditedRenderer();
    const bool cornerUV = m.HasCornerUVs();
    const bool anyUV = cornerUV || m.HasUVs();
    const bool canEdit = editing && cornerUV;
    const int nc = (int)m.triangles.size();
    auto uvOf = [&](int c) { return cornerUV ? m.cornerUVs[c] : m.uvs[m.triangles[c]]; };

    // Caches per topology: the polygon outline (no triangulation diagonals) and each vertex's corners.
    const std::uint64_t key = PolyTopologyKey(m);
    if (st.mr != mr || st.key != key) {
        if (st.mr != mr) st.sel.clear();
        st.mr = mr;
        st.key = key;
        st.outline.clear();
        st.vertCorners.assign(m.vertices.size(), {});
        for (int c = 0; c < nc; ++c) if (m.triangles[c] >= 0 && m.triangles[c] < (int)m.vertices.size()) st.vertCorners[m.triangles[c]].push_back(c);
        const bool pf = (int)m.polyFace.size() == m.TriangleCount();
        std::map<std::pair<int, int>, std::vector<int>> edgeTris;
        for (int t = 0; t < m.TriangleCount(); ++t)
            for (int k = 0; k < 3; ++k) {
                const int a = m.triangles[t * 3 + k], b = m.triangles[t * 3 + (k + 1) % 3];
                edgeTris[{std::min(a, b), std::max(a, b)}].push_back(t);
            }
        for (int t = 0; t < m.TriangleCount(); ++t)
            for (int k = 0; k < 3; ++k) {
                const int a = m.triangles[t * 3 + k], b = m.triangles[t * 3 + (k + 1) % 3];
                bool diagonal = false;
                if (pf)
                    for (int u : edgeTris[{std::min(a, b), std::max(a, b)}])
                        if (u != t && m.polyFace[u] == m.polyFace[t]) diagonal = true;
                if (!diagonal) st.outline.push_back({t * 3 + k, t * 3 + (k + 1) % 3});
            }
    }
    for (auto it = st.sel.begin(); it != st.sel.end();) it = (*it < 0 || *it >= nc) ? st.sel.erase(it) : std::next(it);

    // Corners of the same vertex at the same UV move together (one UV point).
    auto addPoint = [&](int c, bool on) {
        const Vec2 t = uvOf(c);
        for (int k : st.vertCorners[m.triangles[c]])
            if (SameUVPoint(uvOf(k), t)) { if (on) st.sel.insert(k); else st.sel.erase(k); }
    };
    // Grow the selection to whole UV islands (corners joined by triangles and shared UV points).
    auto selectIslands = [&]() {
        std::vector<int> parent(nc);
        std::iota(parent.begin(), parent.end(), 0);
        std::function<int(int)> find = [&](int x) { while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; } return x; };
        auto join = [&](int a, int b) { a = find(a); b = find(b); if (a != b) parent[b] = a; };
        for (int t = 0; t < m.TriangleCount(); ++t) { join(t * 3, t * 3 + 1); join(t * 3, t * 3 + 2); }
        for (const auto& cs : st.vertCorners)
            for (std::size_t i = 0; i < cs.size(); ++i)
                for (std::size_t j = i + 1; j < cs.size(); ++j)
                    if (SameUVPoint(uvOf(cs[i]), uvOf(cs[j]))) join(cs[i], cs[j]);
        std::set<int> roots;
        for (int c : st.sel) roots.insert(find(c));
        for (int c = 0; c < nc; ++c) if (roots.count(find(c))) st.sel.insert(c);
    };
    // Transform the selected corners about their bounding-box centre (one undo step).
    auto transformSel = [&](const std::function<Vec2(const Vec2&)>& fn) {
        if (st.sel.empty() || !canEdit) return;
        EditUndoPoint(ed, mr);
        Vec2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
        for (int c : st.sel) { const Vec2 t = m.cornerUVs[c]; lo.x = std::min(lo.x, t.x); lo.y = std::min(lo.y, t.y); hi.x = std::max(hi.x, t.x); hi.y = std::max(hi.y, t.y); }
        const Vec2 mid = (lo + hi) * 0.5f;
        for (int c : st.sel) m.cornerUVs[c] = mid + fn(m.cornerUVs[c] - mid);
        ed.dirty = true;
    };
    // Unwrap / pack through the polygon mesh: triangles may be renumbered, so the UV selection resets.
    auto polyOp = [&](const char* what, const std::function<bool(okay::modeling::PolyMesh&)>& op) {
        if (!editing) return;
        const std::vector<int> keepFaces = g_meshSelFaces;
        const int tris = m.TriangleCount();
        if (ApplyPoly(ed, mr, op)) {
            if (mr->mesh.TriangleCount() == tris) g_meshSelFaces = keepFaces;
            st.sel.clear();
            ConsoleLog(what);
        }
    };
    auto selectedPolyFaces = [&]() {
        std::vector<int> out;
        if (g_meshSelMode != 1 || g_meshSelFaces.empty()) return out;
        std::vector<int> tf;
        okay::modeling::PolyMesh::FromMesh(m, {false, true, 1.0f}, &tf);
        std::set<int> fs;
        for (int t : g_meshSelFaces) if (t >= 0 && t < (int)tf.size()) fs.insert(tf[t]);
        return std::vector<int>(fs.begin(), fs.end());
    };

    // ---- Toolbar -----------------------------------------------------------------
    if (!editing) ImGui::TextDisabled("Showing the UVs. Press Tab on the object (mesh edit mode) to edit them.");
    else if (!cornerUV) ImGui::TextDisabled("No UVs yet: Unwrap, or use a projection in Modeling > Edit.");
    ImGui::BeginDisabled(!canEdit);
    if (ImGui::SmallButton("All##uve")) for (int c = 0; c < nc; ++c) st.sel.insert(c);
    ImGui::SameLine();
    if (ImGui::SmallButton("None##uve")) st.sel.clear();
    ImGui::SameLine();
    if (ImGui::SmallButton("Islands##uve")) selectIslands();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Grow the selection to the whole UV islands it touches (or double-click a point).");
    ImGui::SameLine();
    if (ImGui::SmallButton("From 3D##uve")) {
        st.sel.clear();
        for (int f : g_meshSelFaces) if (f >= 0 && f < m.TriangleCount()) for (int k = 0; k < 3; ++k) st.sel.insert(f * 3 + k);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select the UVs of the faces selected in the 3D view (Face mode).");
    ImGui::SameLine(0, 14);
    if (ImGui::SmallButton("Rot -90##uve")) transformSel([](const Vec2& d) { return Vec2{-d.y, d.x}; });
    ImGui::SameLine();
    if (ImGui::SmallButton("Rot +90##uve")) transformSel([](const Vec2& d) { return Vec2{d.y, -d.x}; });
    ImGui::SameLine();
    if (ImGui::SmallButton("Flip U##uve")) transformSel([](const Vec2& d) { return Vec2{-d.x, d.y}; });
    ImGui::SameLine();
    if (ImGui::SmallButton("Flip V##uve")) transformSel([](const Vec2& d) { return Vec2{d.x, -d.y}; });
    ImGui::SameLine();
    if (ImGui::SmallButton("x0.5##uve")) transformSel([](const Vec2& d) { return d * 0.5f; });
    ImGui::SameLine();
    if (ImGui::SmallButton("x2##uve")) transformSel([](const Vec2& d) { return d * 2.0f; });
    ImGui::SameLine();
    if (ImGui::SmallButton("Fit##uve") && !st.sel.empty()) {
        Vec2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
        for (int c : st.sel) { const Vec2 t = m.cornerUVs[c]; lo.x = std::min(lo.x, t.x); lo.y = std::min(lo.y, t.y); hi.x = std::max(hi.x, t.x); hi.y = std::max(hi.y, t.y); }
        const float s = 1.0f / std::max(1e-6f, std::max(hi.x - lo.x, hi.y - lo.y));
        EditUndoPoint(ed, mr);
        for (int c : st.sel) m.cornerUVs[c] = (m.cornerUVs[c] - lo) * s;
        ed.dirty = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Scale and move the selection to fill the 0-1 square (keeps its shape).");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!editing);
    if (ImGui::SmallButton("Unwrap##uve")) {
        const std::vector<int> faces = selectedPolyFaces();
        polyOp("Unwrapped", [&](okay::modeling::PolyMesh& pm) { return okay::modeling::Unwrap(pm, faces); });
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Unwrap the faces selected in 3D (or all) along their seams.");
    ImGui::SameLine();
    if (ImGui::SmallButton("Pack##uve")) {
        const std::vector<int> faces = selectedPolyFaces();
        polyOp("Packed UV islands", [&](okay::modeling::PolyMesh& pm) { okay::modeling::PackUVIslands(pm, faces, 0.02f, false); return true; });
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0, 14);
    if (ImGui::SmallButton("Frame##uve")) { st.centre = {0.5f, 0.5f}; st.span = 1.15f; }
    ImGui::SameLine();
    if (anyUV) {
        ImGui::TextDisabled("%d selected", (int)st.sel.size());
        if (ImGui::IsItemHovered()) {
            const float d = okay::modeling::UVAngleDistortion(okay::modeling::PolyMesh::FromMesh(m, {false, true, 1.0f}));
            ImGui::SetTooltip("Corners selected. Angle distortion of the whole layout: %.1f deg (0 = angles kept exactly)", d);
        }
    }

    // ---- Canvas --------------------------------------------------------------------
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float size = std::max(64.0f, std::min(avail.x, avail.y));
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##uvcanvas", ImVec2(size, size),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    auto toScreen = [&](const Vec2& t) { return ImVec2(p0.x + ((t.x - st.centre.x) / st.span + 0.5f) * size, p0.y + ((t.y - st.centre.y) / st.span + 0.5f) * size); };
    auto toUV = [&](const ImVec2& s) { return Vec2{st.centre.x + ((s.x - p0.x) / size - 0.5f) * st.span, st.centre.y + ((s.y - p0.y) / size - 0.5f) * st.span}; };
    ImGuiIO& io = ImGui::GetIO();
    // Zoom at the cursor; middle / right drag pans.
    if (hovered && io.MouseWheel != 0.0f) {
        const Vec2 at = toUV(io.MousePos);
        const float ns = std::clamp(st.span * (io.MouseWheel > 0 ? 0.85f : 1.0f / 0.85f), 0.02f, 50.0f);
        st.centre = at + (st.centre - at) * (ns / st.span);
        st.span = ns;
    }
    if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
        st.centre.x -= io.MouseDelta.x / size * st.span;
        st.centre.y -= io.MouseDelta.y / size * st.span;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + size, p0.y + size);
    dl->PushClipRect(p0, p1, true);
    dl->AddRectFilled(p0, p1, IM_COL32(26, 28, 34, 255));
    const ImVec2 q0 = toScreen({0, 0}), q1 = toScreen({1, 1});
    okay::ui2d::Tex tex = (mr->texture.empty() || mr->texture[0] == '@') ? nullptr : GetThumb(mr->texture);   // '@...' is a picture made in memory (a terrain's baked layers): there is no file to show
    if (tex) dl->AddImage((ImTextureID)tex, q0, q1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 170));
    else {   // checker in the 0-1 square
        const int n = 8;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const ImVec2 a = toScreen({(float)x / n, (float)y / n}), b = toScreen({(float)(x + 1) / n, (float)(y + 1) / n});
                dl->AddRectFilled(a, b, ((x + y) & 1) ? IM_COL32(60, 64, 74, 255) : IM_COL32(44, 47, 56, 255));
            }
    }
    dl->AddRect(q0, q1, IM_COL32(200, 205, 215, 140));
    if (anyUV) {
        // Faces selected in 3D, lightly filled.
        if (g_meshSelMode == 1)
            for (int f : g_meshSelFaces)
                if (f >= 0 && f < m.TriangleCount())
                    dl->AddTriangleFilled(toScreen(uvOf(f * 3)), toScreen(uvOf(f * 3 + 1)), toScreen(uvOf(f * 3 + 2)), IM_COL32(255, 170, 40, 45));
        for (const auto& e : st.outline) {
            const bool sel = st.sel.count(e.first) && st.sel.count(e.second);
            dl->AddLine(toScreen(uvOf(e.first)), toScreen(uvOf(e.second)), sel ? IM_COL32(255, 170, 40, 255) : IM_COL32(190, 205, 230, 200), sel ? 2.0f : 1.0f);
        }
        if (nc <= 120000)
            for (int c = 0; c < nc; ++c) dl->AddCircleFilled(toScreen(uvOf(c)), 2.0f, IM_COL32(150, 180, 230, 200));
        for (int c : st.sel) dl->AddCircleFilled(toScreen(uvOf(c)), 3.5f, IM_COL32(255, 170, 40, 255));
    }

    // ---- Picking and moving (edit mode) -----------------------------------------------
    if (canEdit) {
        auto nearest = [&](const ImVec2& s) {
            int best = -1;
            float bd = 8.0f * 8.0f;
            for (int c = 0; c < nc; ++c) {
                const ImVec2 p = toScreen(m.cornerUVs[c]);
                const float d = (p.x - s.x) * (p.x - s.x) + (p.y - s.y) * (p.y - s.y);
                if (d < bd) { bd = d; best = c; }
            }
            return best;
        };
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const int c = nearest(io.MousePos);
            if (c >= 0) {
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { addPoint(c, true); selectIslands(); }
                else if (io.KeyShift) addPoint(c, !st.sel.count(c));
                else {
                    if (!st.sel.count(c)) { st.sel.clear(); addPoint(c, true); }
                    st.dragging = true; st.dragUndo = false; st.dragLast = toUV(io.MousePos);
                }
            } else {
                st.boxing = true;
                st.boxA = io.MousePos;
            }
        }
        if (st.dragging) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const Vec2 now = toUV(io.MousePos);
                Vec2 d = now - st.dragLast;
                if (io.KeyCtrl) {   // snap the move to 1/16ths
                    d = Vec2{std::round(d.x * 16.0f) / 16.0f, std::round(d.y * 16.0f) / 16.0f};
                }
                if (d.x != 0.0f || d.y != 0.0f) {
                    if (!st.dragUndo) { EditUndoPoint(ed, mr); st.dragUndo = true; }
                    for (int c : st.sel) m.cornerUVs[c] = m.cornerUVs[c] + d;
                    st.dragLast = st.dragLast + d;
                    ed.dirty = true;
                }
            } else st.dragging = false;
        }
        if (st.boxing) {
            const ImVec2 b = io.MousePos;
            const ImVec2 lo(std::min(st.boxA.x, b.x), std::min(st.boxA.y, b.y)), hi(std::max(st.boxA.x, b.x), std::max(st.boxA.y, b.y));
            dl->AddRectFilled(lo, hi, IM_COL32(255, 170, 40, 30));
            dl->AddRect(lo, hi, IM_COL32(255, 170, 40, 200));
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                st.boxing = false;
                if (!io.KeyShift) st.sel.clear();
                for (int c = 0; c < nc; ++c) {
                    const ImVec2 p = toScreen(m.cornerUVs[c]);
                    if (p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y) st.sel.insert(c);
                }
            }
        }
    }
    dl->PopClipRect();
    ImGui::End();
}

// The simple (beginner) view of the Modeling window: logic in ModelingEasy*.hpp, drawing in ModelingEasyUi.cpp; this only lends it
// the selection, undo and the editor's own operations. Pick-mode numbers differ: ours are 0 corners, 1 edges, 2 faces.
static void DrawModelingSimple(EditorState& ed) {
    namespace em = oked::easymodel;
    GameObject* go = ed.selected();
    MeshRenderer* mr = go ? go->GetComponent<MeshRenderer>() : nullptr;
    const bool editing = mr && g_meshEdit && g_meshEditObj == go;
    oked::easymodel_ui::Host h;
    h.mesh = mr ? &mr->mesh : nullptr;
    h.state.haveObject = mr != nullptr;
    h.state.editMode = editing;
    h.state.selMode = g_meshSelMode == 1 ? 2 : g_meshSelMode == 2 ? 1 : 0;
    h.state.selCount = !editing ? 0 : (int)(g_meshSelMode == 1 ? g_meshSelFaces.size() : g_meshSelMode == 2 ? g_meshSelEdges.size() : g_meshSelVerts.size());
    h.state.modalActive = editing && g_meModal.Active();
    h.addShape = [&](const std::string& n) { ed.CreateMesh(n); ed.view3D = true; ed.dirty = true; ConsoleLog("Created " + n); };
    h.addModel = [&](const Mesh& m, const std::string& n) {
        GameObject* g = ed.CreateMesh("Cube");
        if (MeshRenderer* r = g ? g->GetComponent<MeshRenderer>() : nullptr) { r->mesh = m; r->meshPath.clear(); r->color = okay::Color{1, 1, 1, 1}; g->name = n; FitColliders(g); }
        ed.view3D = true; ed.dirty = true;
    };
    h.meshOp = [&](const std::string& label, const std::function<void(Mesh&)>& fn) { if (mr) ModelOp(ed, mr, label.c_str(), fn); };
    h.args = [&] {
        em::ToolArgs a;
        if (editing && g_meshSelMode == 1) a.faces = g_meshSelFaces;
        if (editing && g_meshSelMode == 0) a.corners = g_meshSelVerts;
        return a;
    };
    h.setGizmo = [](int t) { g_tool = t == 0 ? Tool::Move : t == 1 ? Tool::Rotate : Tool::Scale; };
    h.pickMode = [&](bool on, int mode) {
        if (!go || !mr) return;
        if (on) { if (!editing) SetMeshEditMode(ed, go, true); g_meshSelMode = mode == 2 ? 1 : mode == 1 ? 2 : 0; }
        else if (editing) SetMeshEditMode(ed, go, false);
    };
    h.canUndo = [&] { return editing ? (!g_meshUndo.empty() || ed.CanUndo()) : ed.CanUndo(); };
    h.canRedo = [&] { return editing ? (!g_meshRedo.empty() || ed.CanRedo()) : ed.CanRedo(); };
    h.undo = [&] { if (!(editing && MeshUndo(false))) ed.Undo(); };
    h.redo = [&] { if (!(editing && MeshUndo(true))) ed.Redo(); };
    h.addSolid = [&] {
        if (!go) return;
        for (auto* c : go->GetComponents<Collider3D>()) go->RemoveComponent(c);
        go->AddComponent<MeshCollider3D>(); ed.dirty = true;
    };
    h.saveAsset = [&] { if (go && mr) SaveMeshAssetNow(ed, go, mr); };
    h.thumb = [](const std::string& key, const std::function<Mesh()>& build) -> void* {
        static std::unordered_map<std::string, okay::ui2d::Tex> cache;
        auto it = cache.find(key);
        if (it != cache.end()) return it->second;
        static int s_frame = -1, s_made = 0;
        if (s_frame != ImGui::GetFrameCount()) { s_frame = ImGui::GetFrameCount(); s_made = 0; }
        if (s_made >= 2 || !g_sdlRenderer) return nullptr;
        ++s_made;
        okay::Scene sc;
        GameObject* g = sc.CreateGameObject("easy thumb");
        MeshRenderer* m = g->AddComponent<MeshRenderer>();
        m->mesh = build(); m->color = okay::Color{1, 1, 1, 1};
        sc.Update(0.0f);
        okay::ui2d::Tex tex = RenderObjectThumb(sc, g);
        cache[key] = tex;
        return tex;
    };
    h.log = [](const std::string& m, int lv) { ConsoleLog(m, lv); };
    g_meshSymX = g_view.modelingMirror;   // the simple view's one mirror switch (on by default) drives X symmetry in edit mode
    h.mirror = g_view.modelingMirror;
    h.setMirror = [](bool on) { g_view.modelingMirror = on; g_meshSymX = on; };
    h.loadRecent = [] { return em::RecentFromCodes(g_view.modelingRecent, 4); };
    h.saveRecent = [](const std::vector<std::string>& r) { const auto c = em::RecentToCodes(r); for (int i = 0; i < 4; ++i) g_view.modelingRecent[i] = c[(std::size_t)i]; };
    h.setPicks = [&](const std::vector<int>& faces, const std::vector<int>& corners) { if (!faces.empty()) g_meshSelFaces = faces; if (!corners.empty()) g_meshSelVerts = corners; };
    oked::easymodel_ui::DrawEasyModeling(h);
}

#define Button(...) MdlHlButton(__VA_ARGS__)          // inside DrawModeling every button is outlined when it matches the tool search
#define SmallButton(...) MdlHlSmallButton(__VA_ARGS__)
#define Checkbox(...) MdlHlCheckbox(__VA_ARGS__)
void DrawModeling(EditorState& ed) {
    ImGui::SetNextWindowSize(ImVec2(900, 640), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Modeling", &g_showModeling)) { ImGui::End(); return; }
    g_mdlRoot = ImGui::GetCurrentWindowRead();
    g_mdlMarkHook = MdlMark;
    // A floating window remembered tiny has no room for the sidebar + page.
    if (!ImGui::IsWindowDocked() && (ImGui::GetWindowSize().x < 640.0f || ImGui::GetWindowSize().y < 420.0f))
        ImGui::SetWindowSize(ImVec2(std::max(ImGui::GetWindowSize().x, 900.0f), std::max(ImGui::GetWindowSize().y, 640.0f)));

    // One page at a time, picked from a sidebar (instead of a tab strip under an
    // always-open Add library): Add, then the mesh tools in the order you use them.
    struct MdlPage { const char* name; const char* desc; bool needsMesh; };
    static const MdlPage kPages[] = {
        {"Add shapes", "Shapes, trees, props",       false},
        {"Change the shape", "Size, colour, solid body", true},
        {"Bend and cut", "Bend, cut, mirror",   true},
        {"Effects",   "Copies, joins, simpler",         true},
        {"Make shapes", "Spin, pipes and curves",       true},
        {"Fix the surface", "Pick, sculpt, paint parts", true},
        {"Bring in a model", "Bring in and save files",  true},
        {"Step by step", "Fences, buildings, cars",    false},   // appended (scenes and OKAY_UI_MODELPAGE use these numbers); drawn first
        {"Easy",      "Big buttons, start here",          false},   // page 8: the simple view, the default page
    };
    static int s_mdlPage = 8;
    if (const char* mp = std::getenv("OKAY_UI_MODELPAGE")) { static bool once = false; if (!once) { once = true; s_mdlPage = std::max(0, std::min(8, std::atoi(mp))); } }
    GameObject* selGo = ed.selected();
    const bool haveMesh = selGo && (selGo->GetComponent<MeshRenderer>() || selGo->GetComponent<Terrain>());   // terrain: its sculpt tools
    static oked::modeltools::SidebarState s_sb = oked::modeltools::SidebarFromPref(g_view.modelingSidebar);
    const auto sbToggle = [&] { oked::modeltools::SidebarToggle(s_sb); g_view.modelingSidebar = oked::modeltools::SidebarToPref(s_sb); SaveSettings(); };
    // Ctrl+\ folds / opens the page list while this window is focused (Ctrl+B is taken: Build Game, and Bevel in edit mode).
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Backslash, false)) sbToggle();
    {   // the page list (ModelingSidebarUi.cpp): icons + full names open, icons only folded; text is never cut
        const auto why = [&](int i) { return oked::modeltools::PageDisabledReason(kPages[i].needsMesh, haveMesh); };
        const oked::modeltools::PageListResult pl = oked::modeltools::DrawPageList(s_sb, s_mdlPage, why, g_uiScaleAll, ImGui::GetWindowSize().x);
        if (pl.clicked >= 0) s_mdlPage = pl.clicked;
        if (pl.toggled) { g_view.modelingSidebar = oked::modeltools::SidebarToPref(s_sb); SaveSettings(); }
    }
    if (kPages[s_mdlPage].needsMesh && !haveMesh) { s_mdlPage = 8; }
    ImGui::SameLine();
    ImGui::BeginChild("##mdlpage", ImVec2(0, 0), ImGuiChildFlags_Borders);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 10));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 6));
    g_mdlCurPage = s_mdlPage;
    {   // Find a tool: type "bevel" or "round"; matches are listed with their page and outlined on that page.
        static char s_find[40] = "";
        ImGui::SetNextItemWidth(UiEdgeLess(90.0f));
        if (ImGui::InputTextWithHint("##mdlfind", "Find a tool (try: bevel, round, mirror, uv)...", s_find, sizeof(s_find))) g_mdlFind = s_find;
        ImGui::SameLine();
        if (ImGui::Button("Clear##mdlfind")) { s_find[0] = 0; g_mdlFind.clear(); }
        if (!g_mdlFind.empty()) {
            const auto hits = oked::modeltools::Search(g_mdlFind, 8);
            if (hits.empty()) ImGui::TextDisabled("No tool matches \"%s\".", g_mdlFind.c_str());
            for (const auto& h : hits) {
                const auto* pgi = oked::modeltools::FindPage(h.tool->page);
                const bool usable = !kPages[h.tool->page].needsMesh || haveMesh;
                std::string row = std::string(h.tool->name) + "   -   " + (pgi ? pgi->name : "") + " > " + h.tool->section;
                ImGui::BeginDisabled(!usable);
                if (ImGui::Selectable((row + "##hit" + h.tool->id).c_str(), s_mdlPage == h.tool->page)) s_mdlPage = h.tool->page;
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s\n%s", h.tool->hint, usable ? "Click to open that page. The button is outlined." : "Select a mesh object first.");
            }
        }
    }
    if (!haveMesh) {   // nothing to edit yet: say so in plain words and offer the way to start
        ImGui::Separator();
        ImGui::TextWrapped("Select a model to edit it. No model yet? Start with some shapes.");
        if (s_mdlPage != 0 && ImGui::Button("Add shapes##mdlstart")) s_mdlPage = 0;
    }
    ImGui::Separator();
    ImGui::TextUnformatted(kPages[s_mdlPage].name);
    ImGui::SameLine(); ImGui::TextDisabled("  %s", g_mdlHint.empty() ? kPages[s_mdlPage].desc : g_mdlHint.c_str());   // the hint of the button the mouse was over
    g_mdlHint.clear();
    ImGui::Separator();
    if (s_mdlPage == 8) {
        DrawModelingSimple(ed);   // the simple view: five tabs, big buttons, "What do I click next?"
    } else if (s_mdlPage == 7) {
        // Guided Creation: designs, parts and regeneration live in GuidedPanel.cpp; this lends it the edit-mode selection
        // and the thumbnail renderer.
        namespace gu = oked::guided_ui;
        gu::Host host;
        host.ed = &ed;
        host.log = [](const std::string& m, int lv) { ConsoleLog(m, lv); };
        host.leaveEditMode = [&](GameObject* g) { if (g_meshEdit && g_meshEditObj == g) SetMeshEditMode(ed, g, false); };
        host.selectedFaces = [&](GameObject* g) {
            std::vector<int> out;
            MeshRenderer* m = g ? g->GetComponent<MeshRenderer>() : nullptr;
            if (!m || !g_meshEdit || g_meshEditObj != g) return out;
            EditPoly(m->mesh);   // makes sure mesh.polyFace is current
            std::set<int> faces;
            for (int t : g_meshSelFaces) if (t >= 0 && t < (int)m->mesh.polyFace.size()) faces.insert(m->mesh.polyFace[t]);
            out.assign(faces.begin(), faces.end());
            return out;
        };
        host.selectFaces = [&](GameObject* g, const std::vector<int>& faces) {
            MeshRenderer* m = g ? g->GetComponent<MeshRenderer>() : nullptr;
            if (!m) return;
            if (!(g_meshEdit && g_meshEditObj == g)) SetMeshEditMode(ed, g, true);
            EditPoly(m->mesh);
            const std::set<int> want(faces.begin(), faces.end());
            g_meshSelVerts.clear(); g_meshSelEdges.clear(); g_meshSelFaces.clear();
            g_meshSelMode = 1;
            for (int t = 0; t < (int)m->mesh.polyFace.size(); ++t) if (want.count(m->mesh.polyFace[t])) g_meshSelFaces.push_back(t);
        };
        host.thumb = [](const std::string& key, const std::function<Mesh()>& build) -> void* {
            static std::unordered_map<std::string, okay::ui2d::Tex> cache;
            auto it = cache.find(key);
            if (it != cache.end()) return it->second;
            static int s_frame = -1, s_made = 0;
            if (s_frame != ImGui::GetFrameCount()) { s_frame = ImGui::GetFrameCount(); s_made = 0; }
            if (s_made >= 2 || !g_sdlRenderer) return nullptr;   // a couple of pictures per frame, the rest fill in
            ++s_made;
            okay::ui2d::Tex tex = nullptr;
            {
                okay::Scene sc;
                GameObject* g = sc.CreateGameObject("guided thumb");
                MeshRenderer* m = g->AddComponent<MeshRenderer>();
                m->mesh = build();
                m->color = okay::Color{1, 1, 1, 1};   // faces carry their colours
                sc.Update(0.0f);
                tex = RenderObjectThumb(sc, g);
            }
            cache[key] = tex;
            return tex;
        };
        gu::DrawGuidedPage(host);
    } else if (s_mdlPage == 0) {

    // --- Create a new object (drops it into the scene, selects it) ---
    // Organized Blender-style into an "Add" library: Primitives / Nature / Props /
    // Structures, each a collapsible category, with a quick text filter (Blender's
    // F3 search). A button spawns that mesh by name via FromName().
    struct Cat { const char* name; std::vector<const char*> items; };
    static const std::vector<Cat> kCats = {
        {"Primitives", {"Cube", "Sphere", "Cylinder", "Cone", "Pyramid", "Wedge", "Quad",
                        "Plane", "Tube", "Torus", "TorusKnot", "Capsule", "Icosphere", "Grid",
                        "Hemisphere", "Stairs", "Gear", "Prism", "Octahedron", "Disc",
                        "Tetrahedron", "Bipyramid", "RoundedBox"}},
        {"Nature",     {"Tree", "Pine", "PalmTree", "DeadTree", "Bush", "Rock", "Mushroom",
                        "Cactus", "Crystal"}},
        {"Props",      {"Barrel", "Crate", "Fence", "Well", "StreetLamp", "Campfire",
                        "Lantern", "Chest", "Signpost", "Cart", "Tent", "Bench"}},
        {"Structures", {"House", "Tower", "Windmill", "Bridge", "RockArch"}},
    };
    static char s_addFilter[48] = "";
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##addfilter", "filter (e.g. tree, barrel)...", s_addFilter, sizeof(s_addFilter));
    std::string flt = s_addFilter;
    for (char& c : flt) c = (char)std::tolower((unsigned char)c);
    auto spawn = [&](const char* nm) {
        ed.CreateMesh(nm); ed.view3D = true; ed.dirty = true;
        ConsoleLog(std::string("Created ") + nm);
    };
    const bool filtering = !flt.empty();
    for (const Cat& cat : kCats) {
        // Which items in this category match the filter?
        std::vector<const char*> shown;
        for (const char* it : cat.items) {
            if (!filtering) { shown.push_back(it); continue; }
            std::string low = it; for (char& c : low) c = (char)std::tolower((unsigned char)c);
            if (low.find(flt) != std::string::npos) shown.push_back(it);
        }
        if (shown.empty()) continue;
        // While filtering, force categories open so matches are always visible.
        if (filtering) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        else           ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
        if (!ImGui::CollapsingHeader(cat.name)) continue;
        int perRow = 0;
        for (const char* it : shown) {
            if (perRow++ % 4 != 0) ImGui::SameLine();
            // Thumbnail tile: rendered mesh preview on top, name underneath.
            char bid[64]; std::snprintf(bid, sizeof(bid), "##add_%s", it);
            bool hit = ImGui::Button(bid, ImVec2(UiPx(72), UiPx(66)));
            ImVec2 bmn = ImGui::GetItemRectMin(), bmx = ImGui::GetItemRectMax();
            ImDrawList* mdl = ImGui::GetWindowDrawList();
            float cx2 = (bmn.x + bmx.x) * 0.5f;
            if (okay::ui2d::Tex th = GetPrimitiveThumb(it))
                mdl->AddImage((ImTextureID)th, ImVec2(cx2 - 22.0f, bmn.y + 2.0f),
                              ImVec2(cx2 + 22.0f, bmn.y + 46.0f));
            ImVec2 nts = ImGui::CalcTextSize(it);
            float ntx = cx2 - nts.x * 0.5f;
            if (ntx < bmn.x + 2.0f) ntx = bmn.x + 2.0f;
            mdl->PushClipRect(bmn, bmx, true);
            mdl->AddText(ImVec2(ntx, bmx.y - ImGui::GetTextLineHeight() - 3.0f),
                         ImGui::GetColorU32(ImGuiCol_Text), it);
            mdl->PopClipRect();
            if (ImGui::IsItemHovered() && nts.x > 68.0f) ImGui::SetTooltip("%s", it);
            if (hit) spawn(it);
        }
    }

    } else {
    GameObject* go = ed.selected();
    auto* mr = go ? go->GetComponent<MeshRenderer>() : nullptr;
    if (!go) {
        oked::EmptyState("No mesh selected", "Create a shape on the Add shapes page, or select a mesh object to model it.", nullptr, kEmptyPanel);
    } else if (mr) {
        // Auto-refit this object's colliders when its mesh changed since last frame
        // (subdivide / extrude / any deform), so physics tracks the new shape instead
        // of the original primitive's bounds. Signature = tri/vert counts + bounds.
        {
            static std::unordered_map<GameObject*, std::size_t> s_meshSig;
            Vec3 lo, hi; mr->DisplayMesh().Bounds(lo, hi);
            std::size_t sig = (std::size_t)mr->DisplayMesh().TriangleCount() * 1315423911u + mr->DisplayMesh().vertices.size();
            auto mix = [&](float f) { std::size_t h = std::hash<float>()(f); sig ^= h + 0x9e3779b9 + (sig << 6) + (sig >> 2); };
            mix(lo.x); mix(lo.y); mix(lo.z); mix(hi.x); mix(hi.y); mix(hi.z);
            auto it = s_meshSig.find(go);
            if (it != s_meshSig.end() && it->second != sig) FitColliders(go);   // mesh edited → resync colliders
            s_meshSig[go] = sig;
        }
        ImGui::TextColored(ImVec4(0.86f, 0.88f, 0.94f, 1.0f), "%s", go->name.c_str());
        ImGui::Spacing();
        // Grouped into tabs so the long modeling toolset is easy to navigate
        // (Shape / Edit / Modifiers / Edit Mesh / Import) instead of one long scroll.
        {
        if (s_mdlPage == 1) {
        // Swap the primitive shape.
        const char* shapes[] = {"Cube", "Pyramid", "Wedge", "Quad", "Plane", "Sphere",
                                "Cylinder", "Cone", "Tube", "Torus", "TorusKnot", "Capsule", "Icosphere", "Grid",
                                "Hemisphere", "Stairs", "Gear", "Prism", "Octahedron", "Disc", "Tetrahedron", "Bipyramid", "RoundedBox"};
        const int kShapeCount = 23;
        int shapeIdx = -1;
        for (int i = 0; i < kShapeCount; ++i) if (mr->mesh.name == shapes[i]) shapeIdx = i;
        if (ImGui::Combo("Primitive##model", &shapeIdx, shapes, kShapeCount)) {
            mr->mesh = Mesh::FromName(shapes[shapeIdx]); mr->meshPath.clear();
            mr->meshVariant = 0; ed.dirty = true;
        }
        // Procedural variant picker for nature props (Tree/Pine/Rock/Bush): step
        // or randomize a deterministic variation of the shape. Stored per object.
        if (Mesh::NameHasVariants(mr->mesh.name)) {
            int v = mr->meshVariant;
            ImGui::SetNextItemWidth(UiPx(120));
            if (ImGui::InputInt("Variant##model", &v)) {
                if (v < 0) v = 0;
                mr->meshVariant = v;
                mr->mesh = Mesh::FromNameSeeded(mr->mesh.name, v); ed.dirty = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Randomize##variant")) {
                mr->meshVariant = 1 + (int)(ImGui::GetTime() * 977.0) % 9999;
                mr->mesh = Mesh::FromNameSeeded(mr->mesh.name, mr->meshVariant); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Deterministic procedural variation (0 = the base model).\nEach scattered instance already gets its own variant.");
        }
        float col[4] = {mr->color.r, mr->color.g, mr->color.b, mr->color.a};
        if (ImGui::ColorEdit4("Color##model", col)) { mr->color = {col[0], col[1], col[2], col[3]}; ed.dirty = true; }
        ImGui::Checkbox("Wireframe##model", &mr->wireframe);

        // Collision: a Box collider tracks the mesh bounds (fast, but a loose box for
        // a modeled/extruded shape), while a Mesh collider collides against the actual
        // triangles (walk on it, blocked by its walls — the right choice after extruding).
        {
            bool hasMesh = go->GetComponent<MeshCollider3D>() != nullptr;
            bool hasBox  = !hasMesh && go->GetComponent<BoxCollider3D>() != nullptr;
            bool hasNone = !hasMesh && !hasBox && go->GetComponent<Collider3D>() == nullptr;
            ImGui::Text("Collision:"); ImGui::SameLine();
            if (AccentToggleButton("Box (bounds)##colmode", hasBox)) {
                for (auto* c : go->GetComponents<Collider3D>()) go->RemoveComponent(c);
                FitColliders(go, false);   // no collider left → add a fitted box
                if (!go->GetComponent<BoxCollider3D>()) { go->AddComponent<BoxCollider3D>(); FitColliders(go, false); }
                ed.dirty = true;
            }
            ImGui::SameLine();
            if (AccentToggleButton("Mesh (exact)##colmode", hasMesh)) {
                for (auto* c : go->GetComponents<Collider3D>()) go->RemoveComponent(c);
                go->AddComponent<MeshCollider3D>();   // collides against the live triangles
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Exact per-triangle collision (BVH) for floors, walls, ramps, bowls and rooms.\nA dynamic Rigidbody on this object collides as the convex hull of the mesh instead, so the body can move. Concave gaps are filled in.");
            ImGui::SameLine();
            if (AccentToggleButton("None##colmode", hasNone)) {
                for (auto* c : go->GetComponents<Collider3D>()) go->RemoveComponent(c);
                ed.dirty = true;
            }
        }

        }
        if (s_mdlPage == 2) {
        ImGui::TextDisabled("%d verts, %d triangles",
                            (int)mr->mesh.vertices.size(), mr->mesh.TriangleCount());
        SectionHeader("Detail");
        ShapeOpButton(ed, mr, okay::modeling::ShapeOp::Subdivide, false, "##model");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(g_meshSelFaces.empty()
                ? "Split every face into 4. Select faces first (Fix the surface) to subdivide just those."
                : "Subdivides only the %d selected face(s). Deselect to subdivide the whole mesh.",
                (int)g_meshSelFaces.size());
        ImGui::SameLine();
        ShapeOpButton(ed, mr, okay::modeling::ShapeOp::SubdivSmooth, false, "##model");
        // Slice: cut the whole mesh with N planes across an axis (Mesh::SliceAxis). This was also called "Loop Cut";
        // the real edge-ring Loop Cut is Ctrl+R / the Loop Cut button in Edit Mesh (modeling::LoopCut).
        static int s_loopCount = 1;
        ImGui::SetNextItemWidth(UiPx(70));
        ImGui::DragInt("##loopn", &s_loopCount, 0.1f, 1, 32, "%d slices", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SameLine(); ImGui::TextDisabled("Slice:");
        ImGui::SameLine();
        if (ImGui::Button("X##loop")) ModelOp(ed, mr, "Slice X", [&](Mesh& m) { m.SliceAxis(0, s_loopCount); });
        ImGui::SameLine();
        if (ImGui::Button("Y##loop")) ModelOp(ed, mr, "Slice Y", [&](Mesh& m) { m.SliceAxis(1, s_loopCount); });
        ImGui::SameLine();
        if (ImGui::Button("Z##loop")) ModelOp(ed, mr, "Slice Z", [&](Mesh& m) { m.SliceAxis(2, s_loopCount); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cut the whole mesh with evenly spaced planes across an axis: adds editable divisions to a wall/box/cylinder.\nFor a real edge loop through a ring of quads, use Loop Cut (Ctrl+R) in Fix the surface.");
        ImGui::SameLine();
        ShapeOpButton(ed, mr, okay::modeling::ShapeOp::SmoothRound, false, "##model");
        static float s_relax = 0.5f;
        SectionHeader("Clean up");
        ImGui::SetNextItemWidth(UiPx(130)); ImGui::SliderFloat("##rlx", &s_relax, 0.05f, 1.0f, "strength %.2f");
        ImGui::SameLine();
        if (ImGui::Button("Relax##model")) ModelOp(ed, mr, "Relax", [&](Mesh& m) { m.Smooth(s_relax); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Laplacian smooth: relax every vertex toward its neighbours without adding triangles (evens out sculpts and lumpy imports).");
        ImGui::SameLine();
        if (ImGui::Button("Fill Holes##model")) {
            int nH = 0; ModelOp(ed, mr, "Fill Holes", [&](Mesh& m) { nH = m.FillHoles(); });
            ConsoleLog(nH > 0 ? ("Filled " + std::to_string(nH) + " hole(s)") : std::string("No holes found"));
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cap every open boundary (e.g. after Delete Faces) so the mesh is watertight again.");
        ImGui::SameLine();
        if (ImGui::Button("Bridge##model")) {
            bool ok = false; ModelOp(ed, mr, "Bridge", [&](Mesh& m) { ok = m.BridgeLoops(); });
            ConsoleLog(ok ? std::string("Bridged the two openings")
                          : std::string("[warn] Bridge needs exactly two open boundaries (delete two facing faces first)"));
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Connect two open boundaries with a wall — delete two facing faces (even on a Combined mesh) and bridge them into a tunnel.");
        SectionHeader("Shape");
        ImGui::TextDisabled("Symmetrize (keep + half, mirror):");
        ImGui::SameLine();
        auto symAxis = [&](const char* lbl, int axis) {
            if (!ImGui::SmallButton(lbl)) return;
            ModelOp(ed, mr, "Symmetrize", [&](Mesh& m) { m.Symmetrize(axis); });   // Mesh::Symmetrize: keep + half, mirror, weld
        };
        symAxis("X##sym", 0); ImGui::SameLine();
        symAxis("Y##sym", 1); ImGui::SameLine();
        symAxis("Z##sym", 2);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Make the mesh perfectly symmetric: keep the positive half (about the pivot) and mirror it over the other side.");
        static float s_snapAll = 0.25f;
        ImGui::SetNextItemWidth(UiPx(130)); ImGui::DragFloat("##snapall", &s_snapAll, 0.01f, 0.01f, 5.0f, "grid %.2f");
        ImGui::SameLine();
        if (ImGui::Button("Snap Grid##model")) ModelOp(ed, mr, "Snap Grid", [&](Mesh& m) { m.SnapToGrid(s_snapAll); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Quantize every vertex to this grid step — crisp low-poly look, modular kit alignment.");
        SectionHeader("Shading");
        if (ImGui::Button("Shade Smooth##model")) ModelOp(ed, mr, "Shade Smooth", [&](Mesh& m) { m.ComputeSmoothNormals(); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Blend lighting across faces (organic shapes). Saved with the scene.");
        ImGui::SameLine();
        if (ImGui::Button("Flat##shade")) ModelOp(ed, mr, "Shade Flat", [&](Mesh& m) { m.normals.clear(); m.autoSmoothAngle = 0.0f; });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Faceted lighting per face (crisp low-poly look).");
        static float s_autoSmooth = 30.0f;
        ImGui::SetNextItemWidth(UiPx(120));
        ImGui::DragFloat("##asang", &s_autoSmooth, 1.0f, 5.0f, 89.0f, "angle %.0f\xC2\xB0");
        ImGui::SameLine();
        if (ImGui::Button("Auto Smooth##model")) ModelOp(ed, mr, "Auto Smooth", [&](Mesh& m) { m.ComputeAutoSmoothNormals(s_autoSmooth); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Blender's Auto Smooth: smooth across shallow edges, crisp across sharp ones\n(above this angle). A cylinder gets a smooth barrel + hard cap rims in one click.\nSaved with the scene.");
        static float s_jitter = 0.05f; static int s_jitterSeed = 1;
        SectionHeader("Deform");
        ImGui::SetNextItemWidth(UiPx(130)); ImGui::DragFloat("##jit", &s_jitter, 0.005f, 0.0f, 2.0f, "amount %.3f");
        ImGui::SameLine();
        if (ImGui::Button("Jitter##model")) {
            const int seed = s_jitterSeed++;
            ModelOp(ed, mr, "Jitter", [&](Mesh& m) { m.JitterVertices({}, s_jitter, seed); });
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Nudge every vertex by a random offset — instant hand-made / rocky look (each click varies).");
        static float s_shear = 0.3f;
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(80));
        ImGui::DragFloat("##shr", &s_shear, 0.01f, -3.0f, 3.0f, "shear %.2f");
        ImGui::SameLine();
        if (ImGui::Button("Shear X##model")) ModelOp(ed, mr, "Shear X", [&](Mesh& m) { m.Shear(0, 1, s_shear); });
        ImGui::SameLine();
        if (ImGui::Button("Z##shear")) ModelOp(ed, mr, "Shear Z", [&](Mesh& m) { m.Shear(2, 1, s_shear); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Slant the mesh: slide along the axis proportionally to height — leaning towers, italic props.");
        SectionHeader("Pivot & export");
        ShapeOpButton(ed, mr, okay::modeling::ShapeOp::Weld, false, "##model");
        ImGui::SameLine();
        ShapeOpButton(ed, mr, okay::modeling::ShapeOp::Recenter, false, "##model");
        ImGui::SameLine();
        ShapeOpButton(ed, mr, okay::modeling::ShapeOp::Ground, false, "##model");
        ImGui::SameLine();
        ShapeOpButton(ed, mr, okay::modeling::ShapeOp::Fit1u, false, "##model");
        ImGui::SameLine();
        if (ImGui::Button("Export OBJ##model")) {
            // Save into the project's Assets folder under the object's name, never on top of an existing file
            // (okay/Modeling/MeshExport.hpp: Box.obj, then Box_2.obj, ...). Face colours go to a .mtl beside it.
            namespace fs = std::filesystem;
            fs::path assets = ed.projectDir().empty() ? fs::path("Assets")
                                                      : fs::path(ed.projectDir()) / "Assets";
            std::error_code ec; fs::create_directories(assets, ec);
            std::string out = okay::modeling::NextFreeExportPath(assets, go->name);
            if (mr->DisplayMesh().SaveOBJ(out)) ConsoleLog("Exported " + out);
            else ConsoleLog("[error] OBJ export failed: " + out);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Write this mesh to Assets/<name>.obj (with face colours in a .mtl, vertex colours, quads and normals)\nfor other objects, projects, or Blender. An existing file is never replaced: the next free name is used.");

        SectionHeader("UV Unwrap");
        ImGui::TextDisabled("Project texture coordinates onto the mesh:");
        static float s_uvTile = 1.0f;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::DragFloat("##uvt", &s_uvTile, 0.05f, 0.1f, 32.0f, "tile %.1f");
        ImGui::SameLine();
        // Projections fill one UV per face corner. In edit mode the mesh stays welded
        // (corner UVs); otherwise it's split at the new seams so it draws exactly.
        auto project = [&](const std::function<void(Mesh&)>& fn) {
            const bool editing = mr == EditedRenderer();
            ModelOp(ed, mr, "UV Project", [&](Mesh& m) {
                m.cornerUVs.clear();
                fn(m);
                if (!editing) m = m.SplitCornerUVs();
            });
        };
        if (ImGui::Button("Box##uv")) project([&](Mesh& m) { m.ProjectUVBox(s_uvTile); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tri-planar: each face projects along its dominant axis. The go-to for buildings and edited geometry.");
        ImGui::SameLine();
        if (ImGui::Button("Planar Y##uv")) project([&](Mesh& m) { m.ProjectUVPlanar(1, s_uvTile); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Straight-down projection — floors, terrain, tabletops.");
        ImGui::SameLine();
        if (ImGui::Button("Cylinder##uv")) project([&](Mesh& m) { m.ProjectUVCylinder(s_uvTile); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Wrap around Y — columns, cans, tree trunks, lathe results.");
        ImGui::SameLine();
        if (ImGui::Button("Sphere##uv")) project([&](Mesh& m) { m.ProjectUVSphere(s_uvTile); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Project from the centre outward — planets, rocks, heads.");
        if (mr->mesh.uvs.empty())
            ImGui::TextDisabled("No UVs yet — textures use a default mapping.");

        SectionHeader("Symmetry, deform and shell");
        // Whole-mesh modeling ops (symmetry / deform / shell).
        if (ImGui::Button("Mirror X##model")) ModelOp(ed, mr, "Mirror X", [&](Mesh& m) { m.Mirror(0); });
        ImGui::SameLine(); if (ImGui::Button("Mirror Y##model")) ModelOp(ed, mr, "Mirror Y", [&](Mesh& m) { m.Mirror(1); });
        ImGui::SameLine(); if (ImGui::Button("Mirror Z##model")) ModelOp(ed, mr, "Mirror Z", [&](Mesh& m) { m.Mirror(2); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Append a flipped copy across the axis plane so the model is symmetric (seam welded).");
        static float s_spherify = 1.0f, s_twist = 90.0f, s_solid = 0.1f;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##sph", &s_spherify, 0.0f, 1.0f, "%.2f");
        ImGui::SameLine(); if (ImGui::Button("Spherify##model")) ModelOp(ed, mr, "Spherify", [&](Mesh& m) { m.Spherify(s_spherify); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Round the shape toward a sphere (0 = none, 1 = full).");
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##tw", &s_twist, -360.0f, 360.0f, "%.0f");
        ImGui::SameLine(); if (ImGui::Button("Twist Y##model")) ModelOp(ed, mr, "Twist Y", [&](Mesh& m) { m.Twist(s_twist, 1); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Wring the mesh around Y (degrees per world unit of height).");
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##sol", &s_solid, 0.01f, 1.0f, "%.2f");
        ImGui::SameLine(); if (ImGui::Button("Solidify##model")) ModelOp(ed, mr, "Solidify", [&](Mesh& m) { m.Solidify(s_solid); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Give a flat/curved surface thickness (adds an inner shell).");
        static float s_taper = 0.4f, s_bend = 90.0f;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##tp", &s_taper, 0.0f, 2.0f, "%.2f");
        ImGui::SameLine(); if (ImGui::Button("Taper Y##model")) ModelOp(ed, mr, "Taper Y", [&](Mesh& m) { m.Taper(1, s_taper); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Scale the top toward the centre (cylinder->cone). 1 = no change, 0 = point.");
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##bn", &s_bend, -180.0f, 180.0f, "%.0f");
        ImGui::SameLine(); if (ImGui::Button("Bend X##model")) ModelOp(ed, mr, "Bend X", [&](Mesh& m) { m.Bend(s_bend, 0); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Curve the mesh into an arc along X (degrees over its length).");

        // ---- Modifiers (Blender-style: array / remesh / decimate / boolean) ----
        }
        if (s_mdlPage == 3) {
        static int   s_arrayN = 3; static float s_arrayDX = 1.5f;
        ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragInt("##arrn", &s_arrayN, 0.1f, 1, 64);
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(80)); ImGui::DragFloat("##arrdx", &s_arrayDX, 0.05f, -50.0f, 50.0f, "dx %.2f");
        ImGui::SameLine(); if (ImGui::Button("Array X##model")) { std::string why; ModelOp(ed, mr, "Array X", [&](Mesh& m) { m.Array(s_arrayN, {s_arrayDX, 0, 0}, &why); }); if (!why.empty()) ConsoleLog(why, 1); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Repeat the mesh N times, each shifted further along X (fences, columns, stairs).");

        static float s_voxel = 0.25f;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##vox", &s_voxel, 0.02f, 2.0f, "voxel %.2f");
        ImGui::SameLine(); if (ImGui::Button("Remesh##model")) {
            ModelOp(ed, mr, "Remesh", [&](Mesh& m) { m.Remesh(s_voxel); });
            ConsoleLog("Remeshed: " + std::to_string(mr->mesh.TriangleCount()) + " tris @ voxel " + std::to_string(s_voxel));
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rebuild as a watertight blocky voxelization (Blender's Blocks remesh). Smooth/Subdivide after to round it.");

        static float s_decim = 0.3f;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##dec", &s_decim, 0.02f, 2.0f, "cell %.2f");
        ImGui::SameLine(); if (ImGui::Button("Decimate##model")) {
            int t = 0; ModelOp(ed, mr, "Decimate", [&](Mesh& m) { t = m.Decimate(s_decim); });
            ConsoleLog("Decimated to " + std::to_string(t) + " triangles");
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cut triangle count by clustering vertices onto a grid (cell size).");

        // Boolean needs a second mesh: pick another scene object as the operand.
        {
            std::vector<GameObject*> meshes;
            for (const auto& up : ed.scene().Objects())
                if (up.get() != go && up->GetComponent<MeshRenderer>()) meshes.push_back(up.get());
            static int s_boolTarget = 0;
            if (s_boolTarget >= (int)meshes.size()) s_boolTarget = 0;
            const char* curName = meshes.empty() ? "(none)" : meshes[s_boolTarget]->name.c_str();
            ImGui::SetNextItemWidth(UiPx(120));
            if (ImGui::BeginCombo("Operand##bool", curName)) {
                for (int i = 0; i < (int)meshes.size(); ++i)
                    if (ImGui::Selectable(meshes[i]->name.c_str(), i == s_boolTarget)) s_boolTarget = i;
                ImGui::EndCombo();
            }
            static float s_boolVox = 0.15f;
            ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##bvox", &s_boolVox, 0.02f, 1.0f, "voxel %.2f");
            auto doBool = [&](Mesh::BoolOp op, const char* what) {
                if (meshes.empty()) return;
                auto* om = meshes[s_boolTarget]->GetComponent<MeshRenderer>();
                if (!om) return;
                // Bring the operand into this object's local space (both meshes are in
                // their own object's local frame; subtract our world offset).
                Mesh other = om->mesh;
                Vec3 delta = meshes[s_boolTarget]->transform->Position() - go->transform->Position();
                for (Vec3& v : other.vertices) v += delta;
                ModelOp(ed, mr, "Boolean", [&](Mesh& m) { m = Mesh::Boolean(m, other, op, s_boolVox); });
                ConsoleLog(std::string("Boolean ") + what + ": " + std::to_string(mr->mesh.TriangleCount()) + " tris");
                ed.dirty = true;
            };
            if (ImGui::Button("Union##bool")) doBool(Mesh::BoolOp::Union, "union");
            ImGui::SameLine(); if (ImGui::Button("Subtract##bool")) doBool(Mesh::BoolOp::Difference, "difference");
            ImGui::SameLine(); if (ImGui::Button("Intersect##bool")) doBool(Mesh::BoolOp::Intersect, "intersect");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("CSG with the chosen operand mesh (voxel-based; pick a small voxel for crisp seams).");
        }

        // Convex hull + planar bisect (both operate on this mesh alone).
        if (ImGui::Button("Convex Hull##model")) {
            ModelOp(ed, mr, "Convex Hull", [&](Mesh& m) { m.MakeConvexHull(); });
            ConsoleLog("Convex hull: " + std::to_string(mr->mesh.TriangleCount()) + " tris");
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Wrap the mesh's points in their tight convex shell (great for colliders / crystals).");
        ImGui::TextDisabled("Bisect (keep half, capped):");
        auto biAxis = [&](const char* lbl, Vec3 n) {
            if (ImGui::Button(lbl)) {
                ModelOp(ed, mr, "Bisect", [&](Mesh& m) {
                    Vec3 lo, hi; m.Bounds(lo, hi);
                    const Vec3 c{(lo.x+hi.x)*0.5f, (lo.y+hi.y)*0.5f, (lo.z+hi.z)*0.5f};  // cut through the centre
                    m.Bisect(c, n, true, true);
                });
            }
        };
        biAxis("+X##bi", {1,0,0});  ImGui::SameLine(); biAxis("-X##bi", {-1,0,0}); ImGui::SameLine();
        biAxis("+Y##bi", {0,1,0});  ImGui::SameLine(); biAxis("-Y##bi", {0,-1,0}); ImGui::SameLine();
        biAxis("+Z##bi", {0,0,1});  ImGui::SameLine(); biAxis("-Z##bi", {0,0,-1});
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Slice through the centre along an axis and keep the half on that side (the cut face is capped).");
        ImGui::TextDisabled("Split in two objects:");
        auto splitAxis = [&](const char* lbl, Vec3 nrm) {
            if (!ImGui::Button(lbl)) return;
            ed.PushUndo();
            Vec3 lo, hi; mr->mesh.Bounds(lo, hi);
            Vec3 c = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
            Mesh other = mr->mesh;
            mr->mesh.Bisect(c, nrm, true, true);          // this object keeps the + half
            other.Bisect(c, nrm, true, false);            // the new one gets the - half
            if (!other.vertices.empty()) {
                GameObject* no = ed.scene().CreateGameObject(go->name + " Half");
                if (go->transform->Parent()) no->transform->SetParent(go->transform->Parent(), false);
                no->transform->localPosition = go->transform->localPosition;
                no->transform->localRotation = go->transform->localRotation;
                no->transform->localScale    = go->transform->localScale;
                auto* nmr = no->AddComponent<MeshRenderer>();
                nmr->mesh = other;
                nmr->color = mr->color;         nmr->texture = mr->texture;
                nmr->tiling = mr->tiling;       nmr->emissive = mr->emissive;
                nmr->specular = mr->specular;   nmr->shininess = mr->shininess;
                nmr->unlit = mr->unlit;         nmr->doubleSided = mr->doubleSided;
                nmr->texFilter = mr->texFilter; nmr->texOffset = mr->texOffset;
                ConsoleLog("Split '" + go->name + "' into two objects");
            }
            ed.dirty = true;
        };
        splitAxis("X##sp2", {1,0,0}); ImGui::SameLine();
        splitAxis("Y##sp2", {0,1,0}); ImGui::SameLine();
        splitAxis("Z##sp2", {0,0,1});
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cut through the centre and keep BOTH capped halves as separate objects — break a rock apart, make doors from a wall.");

        static float s_fatten = 0.1f, s_wire = 0.08f;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##fat", &s_fatten, -1.0f, 1.0f, "%.2f");
        ImGui::SameLine(); if (ImGui::Button("Shrink/Fatten##model")) ModelOp(ed, mr, "Shrink/Fatten", [&](Mesh& m) { m.ShrinkFatten(s_fatten); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Push every vertex out (+) or in (-) along its normal — inflate or shrink the surface.");
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##wire", &s_wire, 0.01f, 0.5f, "%.2f");
        ImGui::SameLine(); if (ImGui::Button("Wireframe##model")) {
            ModelOp(ed, mr, "Wireframe", [&](Mesh& m) { m.Wireframe(s_wire); });
            ConsoleLog("Wireframe: " + std::to_string(mr->mesh.TriangleCount()) + " tris");
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Turn every edge into a solid beam — a wire lattice / cage version of the mesh.");

        static float s_dispAmt = 0.15f, s_dispFreq = 2.0f; static int s_dispSeed = 0;
        ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragFloat("##dispA", &s_dispAmt, 0.01f, 0.0f, 5.0f, "amt %.2f");
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragFloat("##dispF", &s_dispFreq, 0.05f, 0.05f, 20.0f, "frq %.2f");
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(60)); ImGui::DragInt("##dispS", &s_dispSeed, 0.1f, 0, 9999, "s%d");
        ImGui::SameLine(); if (ImGui::Button("Displace##model")) ModelOp(ed, mr, "Displace", [&](Mesh& m) { m.Displace(s_dispAmt, s_dispFreq, s_dispSeed); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Roughen the surface with value noise along normals (Subdivide first for fine detail).");

        static float s_castR = 1.0f;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::SliderFloat("##castr", &s_castR, 0.1f, 5.0f, "r %.2f");
        ImGui::SameLine(); if (ImGui::Button("Cast Cyl Y##model")) ModelOp(ed, mr, "Cast Cyl Y", [&](Mesh& m) { m.CastToCylinder(s_castR, 1, 1.0f); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Round the cross-section toward a cylinder of this radius around Y.");

        static float s_stretch = 1.5f;
        ImGui::SetNextItemWidth(UiPx(80)); ImGui::SliderFloat("##str", &s_stretch, 0.1f, 4.0f, "%.2f");
        ImGui::SameLine(); if (ImGui::Button("Stretch X##model")) ModelOp(ed, mr, "Stretch X", [&](Mesh& m) { m.Stretch(0, s_stretch); });
        ImGui::SameLine(); if (ImGui::Button("Y##str")) ModelOp(ed, mr, "Stretch Y", [&](Mesh& m) { m.Stretch(1, s_stretch); });
        ImGui::SameLine(); if (ImGui::Button("Z##str")) ModelOp(ed, mr, "Stretch Z", [&](Mesh& m) { m.Stretch(2, s_stretch); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Scale along one axis about the mesh centre (stretch/squash).");

        // ---- Interactive edit mode (vertex/face select + move + ops + sculpt) ----
        }
        if (s_mdlPage == 4) {
        // Profile-driven surfaces: edit a 2D (radius, height) point list, then revolve
        // it (Lathe), sweep it into a helix (Screw), or extrude it as a flat outline.
        static std::vector<Vec2> s_profile = {
            {0.05f, 0.0f}, {0.45f, 0.05f}, {0.30f, 0.45f}, {0.20f, 0.75f}, {0.35f, 1.0f}};
        ImGui::TextDisabled("Profile points (radius, height), bottom to top:");
        int removeAt = -1;
        for (int i = 0; i < (int)s_profile.size(); ++i) {
            ImGui::PushID(i);
            ImGui::SetNextItemWidth(UiPx(150));
            ImGui::DragFloat2("##pp", &s_profile[i].x, 0.01f, -10.0f, 10.0f, "%.2f");
            ImGui::SameLine();
            if (oked::TipSmallButton("Remove", "X##pp") && s_profile.size() > 2) removeAt = i;
            ImGui::PopID();
        }
        if (removeAt >= 0) s_profile.erase(s_profile.begin() + removeAt);
        if (ImGui::SmallButton("+ Point##gen")) {
            Vec2 last = s_profile.empty() ? Vec2{0.3f, 0.0f} : s_profile.back();
            s_profile.push_back({last.x, last.y + 0.25f});
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Vase##gen"))
            s_profile = {{0.05f, 0.0f}, {0.45f, 0.05f}, {0.30f, 0.45f}, {0.20f, 0.75f}, {0.35f, 1.0f}};
        ImGui::SameLine();
        if (ImGui::SmallButton("Goblet##gen"))
            s_profile = {{0.30f, 0.0f}, {0.08f, 0.05f}, {0.06f, 0.55f}, {0.32f, 0.70f}, {0.35f, 1.0f}, {0.30f, 0.95f}};
        ImGui::SameLine();
        if (ImGui::SmallButton("Column##gen"))
            s_profile = {{0.40f, 0.0f}, {0.40f, 0.08f}, {0.25f, 0.15f}, {0.25f, 1.85f}, {0.40f, 1.92f}, {0.40f, 2.0f}};

        ImGui::Spacing();
        static int s_latheSegs = 24;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::DragInt("##lsegs", &s_latheSegs, 0.1f, 3, 128, "%d segs");
        ImGui::SameLine();
        if (ImGui::Button("Lathe##gen") && s_profile.size() >= 2) {
            ed.PushUndo(); mr->mesh = Mesh::Lathe(s_profile, s_latheSegs);
            mr->mesh.ComputeSmoothNormals(); mr->meshPath.clear();
            ConsoleLog("Lathe: " + std::to_string(mr->mesh.TriangleCount()) + " tris");
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Revolve the profile around Y — vases, bottles, goblets, columns.");

        static float s_screwTurns = 3.0f, s_screwPitch = 0.4f; static int s_screwSegs = 48;
        ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragFloat("##sctn", &s_screwTurns, 0.05f, 0.25f, 32.0f, "%.1f turns");
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragFloat("##scpt", &s_screwPitch, 0.01f, -5.0f, 5.0f, "pitch %.2f");
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragInt("##scsg", &s_screwSegs, 0.2f, 4, 256, "%d segs");
        ImGui::SameLine();
        if (ImGui::Button("Screw##gen") && s_profile.size() >= 2) {
            ed.PushUndo(); mr->mesh = Mesh::Screw(s_profile, s_screwTurns, s_screwPitch, s_screwSegs);
            mr->meshPath.clear();
            ConsoleLog("Screw: " + std::to_string(mr->mesh.TriangleCount()) + " tris");
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sweep the profile in a helix around Y — springs, screw threads, spiral ramps.");

        static float s_outDepth = 0.5f;
        ImGui::SetNextItemWidth(UiPx(90)); ImGui::DragFloat("##odep", &s_outDepth, 0.01f, 0.01f, 20.0f, "depth %.2f");
        ImGui::SameLine();
        if (ImGui::Button("Extrude Outline##gen") && s_profile.size() >= 3) {
            ed.PushUndo(); mr->mesh = Mesh::Extrude(s_profile, s_outDepth);
            mr->mesh.RefreshNormals(); mr->meshPath.clear();
            ConsoleLog("Extruded outline: " + std::to_string(mr->mesh.TriangleCount()) + " tris");
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Treat the points as a flat 2D outline (x, y) and give it thickness along Z — logos, arrows, flat props. Convex outlines cap cleanly.");

        SectionHeader("Bezier curve (pipe, ribbon, swept profile)");
        {
            namespace pmo = okay::modeling;
            ImGui::Checkbox("Show curve in the 3D view##curveshow", &g_curveShow);
            ImGui::SameLine(); ImGui::Checkbox("Closed loop##curveclosed", &g_curveClosed);
            ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(80)); ImGui::DragFloat("##curvetens", &g_curveTension, 0.01f, 0.0f, 1.0f, "round %.2f");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("0 = straight segments between the points, 0.5 = a smooth curve through them.");
            int cdel = -1;
            for (int i = 0; i < (int)g_curvePts.size(); ++i) {
                ImGui::PushID(i);
                ImGui::SetNextItemWidth(UiPx(210)); ImGui::DragFloat3("##cpt", &g_curvePts[i].x, 0.02f, -1000.0f, 1000.0f, "%.2f");
                ImGui::SameLine(); if (oked::TipSmallButton("Remove", "X##cptdel") && g_curvePts.size() > 2) cdel = i;
                ImGui::PopID();
            }
            if (cdel >= 0) g_curvePts.erase(g_curvePts.begin() + cdel);
            if (ImGui::SmallButton("+ Point##curveadd")) { const Vec3 l = g_curvePts.back(), pv = g_curvePts.size() > 1 ? g_curvePts[g_curvePts.size() - 2] : Vec3{0, 0, 0}; g_curvePts.push_back(l + (l - pv)); }
            ImGui::SameLine(); if (ImGui::SmallButton("Arc##curvearc")) { g_curvePts.clear(); for (int a = 0; a <= 6; ++a) { const float t = 3.14159265f * (float)a / 6.0f; g_curvePts.push_back({2.0f * std::cos(t), 2.0f * std::sin(t), 0}); } g_curveClosed = false; }
            ImGui::SameLine(); if (ImGui::SmallButton("S##curves")) { g_curvePts = {{-3, 0, 0}, {-1.5f, 1.5f, 0}, {1.5f, -1.5f, 0}, {3, 0, 0}}; g_curveClosed = false; }
            ImGui::SameLine(); if (ImGui::SmallButton("Spiral##curvesp")) { g_curvePts.clear(); for (int a = 0; a <= 12; ++a) { const float t = 0.9f * (float)a; g_curvePts.push_back({1.5f * std::cos(t), 0.15f * (float)a, 1.5f * std::sin(t)}); } g_curveClosed = false; }
            ImGui::SameLine(); if (ImGui::SmallButton("Loop##curveloop")) { g_curvePts = {{2, 0, 0}, {0, 0, 2}, {-2, 0, 0}, {0, 0, -2}}; g_curveClosed = true; }
            if (g_meshEdit && g_meshEditObj == go) {
                ImGui::SameLine();
                if (ToolButton("From Selected Edges##curveedges", !g_meshSelEdges.empty(), "Select a chain of edges in Fix the surface (key 2, Alt+click for a loop) first.", true)) {
                    const auto chains = pmo::OrderChains(SelectedPolyEdges(mr->mesh));
                    const pmo::EdgeChain* best = nullptr;
                    for (const auto& ch : chains) if (!best || ch.verts.size() > best->verts.size()) best = &ch;
                    if (best && best->verts.size() >= 2) {
                        const Mat4 W = go->transform->LocalToWorldMatrix();
                        g_curvePts.clear();
                        for (int v : best->verts) if (v >= 0 && v < (int)mr->mesh.vertices.size()) g_curvePts.push_back(W.MultiplyPoint(mr->mesh.vertices[v]));
                        g_curveClosed = best->closed;
                        ConsoleLog("Curve taken from " + std::to_string(g_curvePts.size()) + " vertices");
                    }
                }
            }
            static float s_cRadius = 0.15f, s_cWidth = 0.6f, s_cTaper = 1.0f; static int s_cSides = 12, s_cSpan = 8; static bool s_cCaps = true;
            ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragFloat("##cradius", &s_cRadius, 0.005f, 0.005f, 20.0f, "r %.3f");
            ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragInt("##csides", &s_cSides, 0.2f, 3, 64, "%d sides");
            ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragInt("##cspan", &s_cSpan, 0.2f, 1, 64, "%d / span");
            ImGui::SameLine(); ImGui::Checkbox("End caps##ccaps", &s_cCaps);
            ImGui::SetNextItemWidth(UiPx(70)); ImGui::DragFloat("##cwidth", &s_cWidth, 0.01f, 0.01f, 50.0f, "w %.2f");
            ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(80)); ImGui::DragFloat("##ctaper", &s_cTaper, 0.01f, 0.01f, 5.0f, "taper %.2f");
            auto makeObject = [&](const char* nm, Mesh m) {
                if (m.TriangleCount() == 0) { ConsoleLog(std::string(nm) + ": the curve needs two or more points and a size above zero", 1); return; }
                ed.PushUndo();
                GameObject* o = ed.scene().CreateGameObject(nm);
                o->AddComponent<MeshRenderer>()->mesh = std::move(m);
                ed.Select(o); ed.dirty = true;
                ConsoleLog(std::string("Made ") + nm + " from the curve");
            };
            const pmo::BezierCurve bc = pmo::CurveThrough(g_curvePts, g_curveClosed, g_curveTension);
            if (ImGui::Button("Make Pipe##curvepipe")) makeObject("Curve Pipe", pmo::CurvePipe(bc, s_cRadius, s_cSides, s_cSpan, s_cCaps));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("A round pipe along the curve as a new object (an editable mesh).");
            ImGui::SameLine(); if (ImGui::Button("Make Ribbon##curverib")) makeObject("Curve Ribbon", pmo::CurveRibbon(bc, s_cWidth, s_cSpan, true));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("A flat strip along the curve (roads, paths, flags).");
            ImGui::SameLine(); if (ImGui::Button("Sweep Profile##curvesweep") && s_profile.size() >= 2) makeObject("Curve Sweep", pmo::CurveSweep(bc, s_profile, true, s_cSpan, s_cTaper, s_cCaps));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sweeps the profile points above (radius across, height up) along the curve, tapering by the taper value.");
            ImGui::TextDisabled("Curve length %.2f", pmo::CurveLength(bc));
        }
        SectionHeader("Pipe (sweep along path)");
        static int   s_pipePreset = 1;
        static float s_pipeR = 0.2f;
        static int   s_pipeSegs = 12;
        const char* pipePresets[] = {"Straight", "Arc", "Helix", "S-Curve", "Zigzag"};
        ImGui::SetNextItemWidth(UiPx(110)); ImGui::Combo("##pipep", &s_pipePreset, pipePresets, 5);
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(80));
        ImGui::DragFloat("##piper", &s_pipeR, 0.01f, 0.02f, 5.0f, "r %.2f");
        ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70));
        ImGui::DragInt("##pipes", &s_pipeSegs, 0.1f, 3, 64, "%d segs");
        ImGui::SameLine();
        if (ImGui::Button("Pipe##gen")) {
            std::vector<Vec3> path;
            const float kPi = 3.14159265f;
            switch (s_pipePreset) {
                case 0:                                          // Straight
                    for (int i = 0; i <= 8; ++i) path.push_back({0, 2.0f * i / 8.0f, 0});
                    break;
                case 1:                                          // Arc (half circle in XY)
                    for (int i = 0; i <= 24; ++i) {
                        float t = kPi * i / 24.0f;
                        path.push_back({std::cos(t), std::sin(t), 0});
                    }
                    break;
                case 2:                                          // Helix
                    for (int i = 0; i <= 64; ++i) {
                        float t = 2.0f * kPi * 2.0f * i / 64.0f;  // 2 turns
                        path.push_back({0.8f * std::cos(t), 1.5f * i / 64.0f, 0.8f * std::sin(t)});
                    }
                    break;
                case 3:                                          // S-Curve
                    for (int i = 0; i <= 32; ++i) {
                        float t = (float)i / 32.0f;
                        path.push_back({0.6f * std::sin(t * 2.0f * kPi), 2.0f * t, 0});
                    }
                    break;
                default:                                         // Zigzag
                    path = {{0,0,0},{0.8f,0.5f,0},{0,1.0f,0},{0.8f,1.5f,0},{0,2.0f,0}};
                    break;
            }
            ed.PushUndo(); mr->mesh = Mesh::SweepPath(path, s_pipeR, s_pipeSegs, true);
            mr->meshPath.clear();
            ConsoleLog("Pipe: " + std::to_string(mr->mesh.TriangleCount()) + " tris");
            ed.dirty = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sweep a round cross-section along a path — pipes, rails, cables, springs. Frames are twist-free at bends.");
        }
        if (s_mdlPage == 5) {
        bool editing = g_meshEdit && g_meshEditObj == go;
        if (ImGui::Checkbox("Edit Mesh##model", &editing)) SetMeshEditMode(ed, go, editing);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tab in the 3D view switches too.");
        // What the mesh is as polygons (quads recovered from triangle pairs), and
        // whether it's watertight. Recomputed only when the geometry changes.
        {
            static std::uint64_t s_statHash = 0;
            static std::string s_stat;
            const std::uint64_t h = okay::modeling::GeometryHash(mr->mesh);
            if (h != s_statHash) {
                s_statHash = h;
                const okay::modeling::PolyMesh pm = okay::modeling::PolyMesh::FromMesh(mr->mesh);
                const auto rep = pm.Check();
                s_stat = std::to_string(pm.verts.size()) + " vertices, " + std::to_string(pm.faces.size()) + " faces (" +
                         std::to_string(pm.CountFaces(4)) + " quads, " + std::to_string(pm.CountFaces(3)) + " triangles, " +
                         std::to_string(pm.CountNgons()) + " n-gons)  ·  " +
                         (rep.Closed() ? std::string("closed") : std::to_string(rep.boundaryEdges) + " open edges") +
                         (rep.nonManifoldEdges ? ", " + std::to_string(rep.nonManifoldEdges) + " non-manifold" : std::string());
            }
            ImGui::TextDisabled("%s", s_stat.c_str());
        }
        SaveMeshAssetButton(ed, go, mr);
        if (!mr->meshPath.empty()) { ImGui::SameLine(); ImGui::TextDisabled("%s", mr->meshPath.c_str()); }
        if (g_meshEdit && g_meshEditObj == go) {
            ImGui::TextDisabled("Click in the 3D view to select. G move, R rotate, S scale\n"
                                "(then X/Y/Z to lock an axis, type a value, Ctrl to snap,\n"
                                "Enter or click to confirm, Esc or right-click to cancel).");
            SectionHeader("Pick parts");
            ImGui::RadioButton("Vertices##me", &g_meshSelMode, 0); ImGui::SameLine();
            ImGui::RadioButton("Edges##me", &g_meshSelMode, 2); ImGui::SameLine();
            ImGui::RadioButton("Faces##me", &g_meshSelMode, 1);
            ImGui::SameLine();
            if (ImGui::SmallButton("Select All##me")) {
                g_meshSelVerts.clear(); g_meshSelFaces.clear(); g_meshSelEdges.clear();
                if (g_meshSelMode == 0)
                    for (int i = 0; i < (int)mr->mesh.vertices.size(); ++i) g_meshSelVerts.push_back(i);
                else if (g_meshSelMode == 2)
                    for (const auto& e : EditPolyEdges(mr->mesh)) g_meshSelEdges.push_back(e);
                else
                    for (int i = 0; i < mr->mesh.TriangleCount(); ++i) g_meshSelFaces.push_back(i);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Deselect##me")) { g_meshSelVerts.clear(); g_meshSelFaces.clear(); g_meshSelEdges.clear(); }
            ImGui::Text("Selected: %d verts, %d edges, %d faces",
                        (int)g_meshSelVerts.size(), (int)g_meshSelEdges.size(), (int)g_meshSelFaces.size());
            // Selection intelligence: grow/shrink a vertex selection along edges,
            // flood-fill a connected island, or invert what's picked.
            if (ToolButton("Grow##mesel", !g_meshSelVerts.empty(), kNeedVerts, true))
                g_meshSelVerts = mr->mesh.GrownVertexSelection(g_meshSelVerts);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add every vertex touching the selection (vertex mode).");
            ImGui::SameLine();
            if (ToolButton("Shrink##mesel", !g_meshSelVerts.empty(), kNeedVerts, true))
                g_meshSelVerts = mr->mesh.ShrunkVertexSelection(g_meshSelVerts);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Peel the selection's rim off (vertex mode).");
            ImGui::SameLine();
            if (ToolButton("Linked##mesel", !g_meshSelVerts.empty(), kNeedVerts, true))
                g_meshSelVerts = mr->mesh.LinkedVertices(g_meshSelVerts[0]);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select everything connected to the first selected vertex — grab one island of a combined mesh.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Invert##mesel")) {
                if (g_meshSelMode == 0) {
                    std::set<int> cur(g_meshSelVerts.begin(), g_meshSelVerts.end());
                    g_meshSelVerts.clear();
                    for (int i = 0; i < (int)mr->mesh.vertices.size(); ++i)
                        if (!cur.count(i)) g_meshSelVerts.push_back(i);
                } else if (g_meshSelMode == 1) {
                    std::set<int> cur(g_meshSelFaces.begin(), g_meshSelFaces.end());
                    g_meshSelFaces.clear();
                    for (int i = 0; i < mr->mesh.TriangleCount(); ++i)
                        if (!cur.count(i)) g_meshSelFaces.push_back(i);
                } else {
                    auto same = [&](const std::pair<int,int>& a, const std::pair<int,int>& b) {
                        return (a.first == b.first && a.second == b.second)
                            || (a.first == b.second && a.second == b.first);
                    };
                    std::vector<std::pair<int,int>> inv;
                    for (const auto& e : EditPolyEdges(mr->mesh)) {
                        bool sel = false;
                        for (const auto& s : g_meshSelEdges) if (same(e, s)) { sel = true; break; }
                        if (!sel) inv.push_back(e);
                    }
                    g_meshSelEdges = std::move(inv);
                }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select everything that ISN'T selected (works in all three modes).");
            if (g_meshSelMode == 2)
                ImGui::TextDisabled("Alt+Click an edge to select its whole loop.");
            ImGui::TextDisabled("Ctrl+Click adds the shortest path from the last one picked.");
            if (ToolButton("Checker##me", (g_meshSelMode == 0 && !g_meshSelVerts.empty()) || (g_meshSelMode == 1 && !g_meshSelFaces.empty()),
                           "Select vertices (key 1) or faces (key 3) first.", true))
                CheckerDeselectNow(mr->mesh);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Checker Deselect: keep every other vertex or face of the selection.");
            ImGui::SameLine();
            if (ToolButton("Boundary Loop##me", !g_meshSelFaces.empty(), kNeedFaces, true))
                ConsoleLog("Select Boundary Loop: " + std::to_string(SelectBoundaryLoopNow(mr->mesh)) + " edges");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select the outline of the selected faces as edges (Edge mode).");
            ImGui::SameLine();
            if (ImGui::SmallButton("Open Edges##me")) {
                const int n = SelectProblemEdgesNow(mr->mesh, true, false);
                ConsoleLog(n ? "Selected " + std::to_string(n) + " open edges" : std::string("No open edges: the mesh is closed"));
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select every edge with a face on one side only (the rims of holes).");
            ImGui::SameLine();
            if (ImGui::SmallButton("Non-Manifold##me")) {
                const int n = SelectProblemEdgesNow(mr->mesh, false, true);
                ConsoleLog(n ? "Selected " + std::to_string(n) + " non-manifold edges" : std::string("No non-manifold edges"));
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select edges shared by three or more faces (they break bevel, bridge, booleans and export).");

            ImGui::Checkbox("Symmetry X##me", &g_meshSymX);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Mirror every move and sculpt stroke across the local X = 0 plane (edit half, get both).");
            ImGui::SameLine(); ImGui::Checkbox("Y##mesymy", &g_meshSymY);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Mirror G / R / S moves across the local Y = 0 plane (sculpt and paint strokes still mirror across X only).");
            ImGui::SameLine(); ImGui::Checkbox("Z##mesymz", &g_meshSymZ);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Mirror G / R / S moves across the local Z = 0 plane.");
            {
                bool dx = (g_symDefaultMask & 1) != 0, dy = (g_symDefaultMask & 2) != 0, dz = (g_symDefaultMask & 4) != 0;
                ImGui::TextDisabled("Start with symmetry on:"); ImGui::SameLine();
                bool ch = ImGui::Checkbox("X##symdx", &dx); ImGui::SameLine(); ch |= ImGui::Checkbox("Y##symdy", &dy); ImGui::SameLine(); ch |= ImGui::Checkbox("Z##symdz", &dz);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Edit mode starts with these planes already switched on (remembered between sessions).");
                if (ch) { g_symDefaultMask = (dx ? 1 : 0) | (dy ? 2 : 0) | (dz ? 4 : 0); SaveSettings(); }
            }
            ImGui::SameLine();
            ImGui::Checkbox("Soft Select##me", &g_meshSoftSel);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Proportional editing: nearby unselected vertices follow the move with a smooth falloff.");
            if (g_meshSoftSel) {
                ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(90));
                ImGui::DragFloat("##softr", &g_meshSoftRadius, 0.01f, 0.02f, 20.0f, "r %.2f");
            }
            {
                static const char* kPivots[] = {"Median Point", "Individual Origins", "Active Vertex"};
                ImGui::SetNextItemWidth(UiPx(150));
                g_mePivot = std::clamp(g_mePivot, 0, 2);
                ImGui::Combo("Pivot (.)##mepivot", &g_mePivot, kPivots, 3);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("What R (rotate) and S (scale) turn around: the centre of the selection, each separate part's own centre\n(several faces grow or spin in place), or the last vertex you picked. Press . in the 3D view to cycle.");
            }

            SectionHeader("Faces");
            ImGui::Spacing();
            ImGui::SetNextItemWidth(UiPx(110));
            ImGui::DragFloat("##extdist", &g_extrudeDist, 0.01f, -10.0f, 10.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Extrude Faces##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr); { std::string why; mr->mesh.ExtrudeFaces(g_meshSelFaces, g_extrudeDist, &why); if (!why.empty()) ConsoleLog(why, 1); } ed.dirty = true;
            }
            ImGui::SetNextItemWidth(UiPx(110));
            ImGui::DragFloat("##insamt", &g_insetAmt, 0.01f, 0.0f, 1.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Inset Faces##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr); { std::string why; mr->mesh.InsetFaces(g_meshSelFaces, g_insetAmt, &why); if (!why.empty()) ConsoleLog(why, 1); } ed.dirty = true;
            }
            if (ToolButton("Subdivide Sel##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr); { std::string why; mr->mesh.SubdivideFaces(g_meshSelFaces, &why); if (!why.empty()) ConsoleLog(why, 1); } g_meshSelFaces.clear(); ed.dirty = true;
            }
            // Per-face detailing (Blender's Individual ops): each selected face is
            // poked / extruded / inset on its own — studs, spikes, panels, greebles.
            static float s_indivExt = 0.2f, s_indivInset = 0.3f, s_poke = 0.15f;
            ImGui::SetNextItemWidth(UiPx(90));
            ImGui::DragFloat("##pokeh", &s_poke, 0.01f, -2.0f, 2.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Poke##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr); { std::string why; mr->mesh.PokeFaces(g_meshSelFaces, s_poke, &why); if (!why.empty()) ConsoleLog(why, 1); } g_meshSelFaces.clear(); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fan each selected face from a centre point raised by this height — spikes, pyramids, dimples.");
            ImGui::SetNextItemWidth(UiPx(90));
            ImGui::DragFloat("##indext", &s_indivExt, 0.01f, -5.0f, 5.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Extrude Indiv##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr); { std::string why; mr->mesh.ExtrudeFacesIndividual(g_meshSelFaces, s_indivExt, &why); if (!why.empty()) ConsoleLog(why, 1); } g_meshSelFaces.clear(); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Push each selected face out along ITS OWN normal as a separate stud (greebles, rivets, spikes).");
            ImGui::SetNextItemWidth(UiPx(90));
            ImGui::DragFloat("##indins", &s_indivInset, 0.01f, 0.0f, 1.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Inset Indiv##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr); { std::string why; mr->mesh.InsetFacesIndividual(g_meshSelFaces, s_indivInset, &why); if (!why.empty()) ConsoleLog(why, 1); } g_meshSelFaces.clear(); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Inset each selected face independently (panels/frames) — pair with Extrude Indiv.");
            if (ToolButton("Delete Faces##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr); mr->mesh.DeleteFaces(g_meshSelFaces); g_meshSelFaces.clear(); ed.dirty = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Flip Normals##me")) { EditUndoPoint(ed, mr); FlipNormalsNow(mr->mesh); ed.dirty = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Turn the selected faces the other way round (Face mode), or every face when none are selected.");
            ImGui::SameLine();
            if (ImGui::Button("Recalc Outside##me")) {
                EditUndoPoint(ed, mr); int n = mr->mesh.OrientFacesOutward();
                ConsoleLog(n ? "Recalculated normals: flipped " + std::to_string(n) + " inside-out faces"
                             : "Normals already consistent"); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Blender's Recalculate Normals Outside: make all face windings\nconsistent and point closed shells outward (fixes dark/inside-out faces).");
            if (ImGui::Button("Merge by Distance##me")) {
                EditUndoPoint(ed, mr); int n = mr->mesh.WeldVertices();
                g_meshSelVerts.clear(); g_meshSelFaces.clear(); g_meshSelEdges.clear();
                ConsoleLog("Merged " + std::to_string(n) + " verts"); ed.dirty = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Repair Mesh##me")) {
                EditUndoPoint(ed, mr);
                const Mesh::RepairReport rep = mr->mesh.Repair();
                g_meshSelVerts.clear(); g_meshSelFaces.clear(); g_meshSelEdges.clear();
                ConsoleLog("Repair Mesh: merged " + std::to_string(rep.mergedVerts) + " verts, capped " + std::to_string(rep.holesFilled)
                           + " holes, flipped " + std::to_string(rep.flippedFaces) + " faces; open edges "
                           + std::to_string(rep.openEdgesBefore) + " -> " + std::to_string(rep.openEdgesAfter)
                           + (rep.ClosedAfter() ? " (closed)" : " (still not closed)"));
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("One click clean-up: merge doubled vertices, drop collapsed triangles, cap holes and\nmake every face point outward. Painted colours and material slots stay. The result is in the Console.");
            SectionHeader("Corners and edges");
            static float s_bevelAmt = 0.15f;
            ImGui::SetNextItemWidth(UiPx(110));
            ImGui::DragFloat("##bevamt", &s_bevelAmt, 0.005f, 0.01f, 2.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Bevel Sel##me", !g_meshSelVerts.empty(), kNeedVerts)) {
                EditUndoPoint(ed, mr); mr->mesh.BevelVertices(g_meshSelVerts, s_bevelAmt);
                g_meshSelVerts.clear(); g_meshSelFaces.clear();   // topology changed
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Chamfer the selected corners: cut each back by this amount and cap the opening flat (knock the sharp corners off a box).");
            if (ToolButton("Relax Sel##me", !g_meshSelVerts.empty(), kNeedVerts)) {
                EditUndoPoint(ed, mr); mr->mesh.SmoothVertices(g_meshSelVerts, 0.5f); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Laplacian-smooth only the selected vertices (click repeatedly for more).");
            // Shrink/Fatten along normals (Alt+S) + To Sphere (Shift+Alt+S).
            static float s_sfDist = 0.1f, s_toSphere = 0.5f;
            ImGui::SetNextItemWidth(UiPx(90));
            ImGui::DragFloat("##sfdist", &s_sfDist, 0.005f, -5.0f, 5.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Shrink/Fatten##me", !g_meshSelVerts.empty(), kNeedVerts)) {
                EditUndoPoint(ed, mr); mr->mesh.ShrinkFattenVertices(g_meshSelVerts, s_sfDist); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move the selected vertices along their own normals — inflate (+) or carve (-) a patch without dragging an axis.");
            ImGui::SetNextItemWidth(UiPx(90));
            ImGui::DragFloat("##tosph", &s_toSphere, 0.01f, 0.0f, 1.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("To Sphere##me", !g_meshSelVerts.empty(), kNeedVerts)) {
                EditUndoPoint(ed, mr); mr->mesh.SphereizeVertices(g_meshSelVerts, s_toSphere); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Round the selected vertices toward a sphere around their centre (0 = off, 1 = fully round).");
            ImGui::SameLine(); ImGui::TextDisabled("Flatten:");
            ImGui::SameLine();
            if (ToolButton("X##fl", !g_meshSelVerts.empty(), kNeedVerts, true)) {
                EditUndoPoint(ed, mr); mr->mesh.FlattenVertices(g_meshSelVerts, 0); ed.dirty = true;
            }
            ImGui::SameLine();
            if (ToolButton("Y##fl", !g_meshSelVerts.empty(), kNeedVerts, true)) {
                EditUndoPoint(ed, mr); mr->mesh.FlattenVertices(g_meshSelVerts, 1); ed.dirty = true;
            }
            ImGui::SameLine();
            if (ToolButton("Z##fl", !g_meshSelVerts.empty(), kNeedVerts, true)) {
                EditUndoPoint(ed, mr); mr->mesh.FlattenVertices(g_meshSelVerts, 2); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Snap the selected vertices to their shared average on one axis — level a rim, square a wall.");
            if (ToolButton("Collapse Edges##me", !g_meshSelEdges.empty(), kNeedEdges)) {
                EditUndoPoint(ed, mr); mr->mesh.CollapseEdges(g_meshSelEdges);
                g_meshSelEdges.clear(); g_meshSelVerts.clear(); g_meshSelFaces.clear();
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Merge each selected edge's endpoints into one vertex — remove loops, simplify dense spots.");
            ImGui::SameLine();
            if (ToolButton("Split Edges##me", !g_meshSelEdges.empty(), kNeedEdges)) {
                EditUndoPoint(ed, mr); mr->mesh.SplitEdges(g_meshSelEdges);
                g_meshSelEdges.clear();
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Insert a midpoint on each selected edge (both neighbour faces are cut) — add detail exactly where you need it.");
            static float s_exEdge = 0.5f;
            ImGui::SetNextItemWidth(UiPx(110));
            ImGui::DragFloat("##exed", &s_exEdge, 0.01f, -10.0f, 10.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Extrude Edges##me", !g_meshSelEdges.empty(), kNeedEdges)) {
                EditUndoPoint(ed, mr);
                auto ne = mr->mesh.ExtrudeEdges(g_meshSelEdges, s_exEdge);
                if (!ne.empty()) g_meshSelEdges = ne;     // keep the new rim selected
                g_meshSelVerts.clear(); g_meshSelFaces.clear();
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pull a wall out of each selected edge along its face's normal — raise walls from a floor plate's rim. The new outer edges stay selected, so click again to keep going.");
            ImGui::SameLine();
            if (ToolButton("Duplicate Sel##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr);
                g_meshSelFaces = mr->mesh.DuplicateFaces(g_meshSelFaces);
                g_meshSelVerts.clear(); g_meshSelEdges.clear();
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy the selected faces in place as detached geometry — the copies stay selected, so just drag them away.");
            {
                ImGui::SeparatorText("Shortcuts and recent tools");
                if (!g_recentTools.empty()) {
                    std::string line = "Recent: ";
                    for (std::size_t i = 0; i < g_recentTools.size(); ++i) line += (i ? ", " : "") + g_recentTools[i];
                    ImGui::TextDisabled("%s", line.c_str());
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The last tools you used, newest first (a reminder; press the tool's own button to use it again).");
                } else ImGui::TextDisabled("Recent: (none yet)");
                if (ImGui::Button("Find a Tool... (Ctrl+K)##mecmd")) g_cmdPaletteRequest = true;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Search every modeling tool by name (bevel, extrude, similar, table...) and run it. Also in the 3D view: Ctrl+K, or right-click for the tools that fit the selection.");
                ImGui::SameLine();
                if (ImGui::Button("Repeat Last (Shift+R)##mecmd") && !g_lastCmdName.empty()) {
                    const auto cmdsNow = BuildModelCmds(ed, mr);
                    for (const ModelCmd& c : cmdsNow) if (c.name == g_lastCmdName) { RunModelCmd(c); break; }
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", g_lastCmdName.empty() ? "Run a tool first; then this runs it again." : ("Run " + g_lastCmdName + " again.").c_str());
                if (ImGui::TreeNode("Undo history##mhist")) {
                    if (g_meshUndo.empty()) ImGui::TextDisabled("Nothing to undo yet.");
                    int jump = -1;
                    for (int hi = 0, n = (int)g_meshUndo.size(); hi < n && hi < 12; ++hi) {
                        const MeshUndoStep& st = g_meshUndo[n - 1 - hi];
                        if (ImGui::Selectable((std::to_string(hi + 1) + ".  " + (st.label.empty() ? std::string("Edit") : st.label) + "##hist" + std::to_string(hi)).c_str())) jump = hi;
                    }
                    if (ImGui::IsItemHovered() && !g_meshUndo.empty()) ImGui::SetTooltip("Click a step to go back to before it (Ctrl+Y goes forward again).");
                    if (jump >= 0) for (int k = 0; k <= jump; ++k) MeshUndo(false);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("Keys in the 3D view##mkeys")) {
                    const char* rows[][2] = {
                        {"1 / 2 / 3", "Vertex / edge / face select mode"}, {"G, R, S", "Move, rotate, scale the selection"},
                        {"X, Y, Z", "Lock to an axis while moving (Shift: the plane)"}, {"Ctrl", "Snap while moving, rotating, scaling"},
                        {"type a number", "Exact value during G / R / S"}, {"Enter / Esc", "Confirm / cancel"},
                        {"G, G", "Edge slide"}, {"Ctrl+R", "Loop cut"}, {"Ctrl+B", "Bevel"}, {"K", "Knife"},
                        {"Ctrl+Z / Ctrl+Y", "Undo / redo mesh edits"}, {"Ctrl+K", "Find and run any modeling tool"},
                        {"Shift+R", "Repeat the last tool"}, {"Right-click", "Tools for the current selection"},
                    };
                    for (const auto& r : rows) { ImGui::TextUnformatted(r[0]); ImGui::SameLine(UiPx(130)); ImGui::TextDisabled("%s", r[1]); }
                    ImGui::TreePop();
                }
            }
            {
                // Snapping and measuring, shown here so they can be set and read without hunting for keys.
                ImGui::SeparatorText("Snapping and measuring");
                ImGui::Checkbox("Snap (Ctrl)##msnap", &g_snap);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("While moving (G), rotating (R) or scaling (S) the selection: on, or hold Ctrl.");
                ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70));
                ImGui::DragFloat("##msnapg", &g_snapSize, 0.01f, 0.01f, 10.0f, "grid %.2f");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move snaps to multiples of this distance (when Snap to is Grid).");
                ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70));
                ImGui::DragFloat("##msnapr", &g_rotSnapDeg, 0.5f, 1.0f, 90.0f, "turn %.0f deg");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rotate snaps to multiples of this angle. Scale snaps to 0.1.");
                ImGui::SetNextItemWidth(UiPx(110)); ImGui::DragFloat("Reduce to %##mereduce", &g_reduceRatio, 0.5f, 2.0f, 100.0f, "%.0f%%");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reduce Polygons (Ctrl+K, type reduce) keeps this percent of the triangles.");
                ImGui::SetNextItemWidth(UiPx(110)); ImGui::DragFloat("Crease sharpness##mecrease", &g_creaseW, 0.05f, 0.1f, 10.0f, "%.1f");
                ImGui::SetNextItemWidth(UiPx(110)); ImGui::DragInt("Quads target##mequad", &g_quadTarget, 2.0f, 8, 100000);
                ImGui::SameLine(); ImGui::Checkbox("All quads##mequad2", &g_quadAllQuads);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Used by Quad Remesh (Ctrl+K, type quad): about how many faces to end with, and whether leftover triangles are split into quads.");
                ImGui::SetNextItemWidth(UiPx(110)); ImGui::SliderFloat("Bevel weight##mebw", &g_bevelWeight, 0.1f, 1.0f, "%.1f");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Used by Set Bevel Weight on Selected Edges (Ctrl+K, type bevel weight); the Bevel modifier needs Use edge weights ticked.");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Used by Set Crease on Selected Edges (Ctrl+K, type crease): how many levels of subdivision the edge stays sharp.");
                ImGui::SetNextItemWidth(UiPx(110)); ImGui::DragFloat("Surface offset##msnapo", &g_wrapOffset, 0.005f, -5.0f, 5.0f, "%.3f");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Snap to Surface and Shrinkwrap (Ctrl+K, type shrinkwrap) leave the vertices this far off the other object's surface.");
                const char* targets[] = {"Grid (increments)", "Vertex", "Edge", "Face"};
                ImGui::SetNextItemWidth(UiPx(150)); ImGui::Combo("Snap to##msnapt", &g_snapTarget, targets, 4);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("What a Move (G) sticks to when Snap is on: grid steps, or the nearest vertex, edge or face of this mesh\n(the vertices you are moving are ignored).");
                if (g_snapTarget > 0) {
                    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(80));
                    ImGui::DragFloat("##msnapp", &g_snapRadiusPct, 0.1f, 0.5f, 30.0f, "reach %.1f%%");
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("How close the moved point has to come before it sticks (percent of the camera distance).");
                }
                {
                    namespace pmo = okay::modeling;
                    Vec3 sc{1, 1, 1};
                    if (go && go->transform) {
                        const Mat4 W = go->transform->LocalToWorldMatrix();
                        sc = Vec3{W.MultiplyVector({1, 0, 0}).Magnitude(), W.MultiplyVector({0, 1, 0}).Magnitude(), W.MultiplyVector({0, 0, 1}).Magnitude()};
                    }
                    // Measured twice a second, not every frame (a 100k-triangle mesh takes a couple of milliseconds).
                    static pmo::Measurement s_whole, s_sel; static double s_measT = -1.0; static const Mesh* s_measMesh = nullptr; static std::size_t s_measN = 0;
                    if (s_measT < 0.0 || ImGui::GetTime() - s_measT > 0.5 || s_measMesh != &mr->mesh || s_measN != mr->mesh.triangles.size() + g_meshSelVerts.size() + g_meshSelFaces.size() + g_meshSelEdges.size()) {
                        s_whole = pmo::MeasureMesh(mr->mesh, sc);
                        s_sel = pmo::MeasureSelection(mr->mesh, g_meshSelVerts, g_meshSelFaces, g_meshSelEdges, sc);
                        s_measT = ImGui::GetTime(); s_measMesh = &mr->mesh; s_measN = mr->mesh.triangles.size() + g_meshSelVerts.size() + g_meshSelFaces.size() + g_meshSelEdges.size();
                    }
                    const pmo::Measurement& whole = s_whole;
                    ImGui::TextDisabled("Whole mesh: %.3f x %.3f x %.3f, area %.3f, volume %.3f", whole.size.x, whole.size.y, whole.size.z, whole.area, whole.volume);
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Width x height x depth in world units (the object's scale included), surface area and volume.");
                    const pmo::Measurement& sel = s_sel;
                    if (sel.verts + sel.edges + sel.faces > 0) ImGui::Text("Selection: %s", sel.Summary().c_str());
                    else ImGui::TextDisabled("Selection: nothing (select two vertices to read the distance between them).");
                }
            }
            static float s_snapSel = 0.25f;
            ImGui::SetNextItemWidth(UiPx(110));
            ImGui::DragFloat("##snapsel", &s_snapSel, 0.01f, 0.01f, 5.0f, "%.2f");
            ImGui::SameLine();
            if (ToolButton("Snap Sel##me", !g_meshSelVerts.empty(), kNeedVerts)) {
                EditUndoPoint(ed, mr); mr->mesh.SnapToGrid(s_snapSel, g_meshSelVerts); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Quantize the selected vertices to this grid step — line up modular pieces exactly.");
            // Edge-loop tools on the polygons (quads and n-gons). The interactive
            // versions run in the 3D view: Ctrl+R loop cut, G G slide, Ctrl+B bevel, K knife.
            ImGui::SeparatorText("Edge loops");
            SectionHeader("Edge loops and joins");
            {
                namespace pmo = okay::modeling;
                const bool haveEdges = !SelectedPolyEdges(mr->mesh).empty();
                const char* kNeedSomeEdges = "Select edges first: Edge mode (key 2) and click edges, or select the faces or vertices around them.";
                auto growSel = [&](bool ring) {
                    const pmo::PolyMesh& pm = EditPoly(mr->mesh);
                    std::set<std::pair<int, int>> have;
                    std::vector<std::pair<int, int>> out;
                    for (const auto& e : SelectedPolyEdges(mr->mesh))
                        for (const auto& le : ring ? pmo::EdgeRing(pm, e.first, e.second) : pmo::EdgeLoop(pm, e.first, e.second))
                            if (have.insert({std::min(le.first, le.second), std::max(le.first, le.second)}).second) out.push_back(le);
                    g_meshSelEdges = out; g_meshSelMode = 2;
                };
                if (ToolButton("Select Loop##me", haveEdges, kNeedSomeEdges)) growSel(false);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Grow the selected edges into their whole edge loops (or Alt+Click an edge).");
                ImGui::SameLine();
                if (ToolButton("Select Ring##me", haveEdges, kNeedSomeEdges)) growSel(true);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select the ring of edges across the quads beside each selected edge (or Ctrl+Alt+Click an edge).");

                static int s_cuts = 1;
                static float s_cutPos = 0.5f;
                ImGui::SetNextItemWidth(UiPx(110));
                ImGui::InputInt("##cuts", &s_cuts);
                s_cuts = std::clamp(s_cuts, 1, 32);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("How many loops to cut");
                if (s_cuts == 1) {
                    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(90));
                    ImGui::SliderFloat("##cutpos", &s_cutPos, 0.05f, 0.95f, "at %.2f");
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Where along the ring's edges the cut goes (0.5 = the middle)");
                }
                ImGui::SameLine();
                if (ToolButton("Loop Cut##me", haveEdges, kNeedSomeEdges)) {
                    const auto first = SelectedPolyEdges(mr->mesh).front();
                    pmo::EdgeList made;
                    std::string why;                     // the engine's reason when no cut was made
                    if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) {
                            made = pmo::LoopCut(p, first.first, first.second, s_cuts, s_cutPos, &why);
                            if (made.empty()) return false;
                            g_meshSelEdges = made; g_meshSelVerts.clear(); g_meshSelMode = 2;
                            return true; }))
                        ConsoleLog("Loop cut: " + std::to_string(s_cuts) + " new loop(s)");
                    else ConsoleLog("Loop cut: " + (why.empty() ? std::string("no ring of quads through the selected edge") : why), 1);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cut new edge loops across the ring of quads through the (first) selected edge.\nIn the 3D view: Ctrl+R, point at an edge, scroll for more cuts, click, then slide.");
                ImGui::SameLine();
                if (ToolButton("Edge Slide##me", haveEdges, kNeedSomeEdges)) { EndPolyTool(true); g_ptool = PolyTool::Slide; }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Slide the selected edge loop along the faces beside it: move the mouse in the 3D view, click to confirm.\nIn the 3D view: G twice.");

                static float s_bevelW = 0.1f;
                ImGui::SetNextItemWidth(UiPx(90));
                ImGui::DragFloat("##bevelw", &s_bevelW, 0.005f, 0.001f, 10.0f, "width %.3f");
                ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(110));
                ImGui::InputInt("##bevelseg", &g_bevelSegments);
                g_bevelSegments = std::clamp(g_bevelSegments, 1, 32);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Segments: faces across each beveled edge (1 = a flat chamfer, more = rounded)");
                if (g_bevelSegments > 1) {
                    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(100));
                    ImGui::SliderFloat("##bevelprof", &g_bevelProfile, 0.0f, 1.0f, "profile %.2f");
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Profile: 0.5 is round, lower is flatter, 1 pulls out toward the old sharp corner");
                }
                ImGui::SameLine();
                if (ToolButton("Bevel##me", haveEdges, kNeedSomeEdges)) {
                    const pmo::EdgeList edges = SelectedPolyEdges(mr->mesh);
                    std::string err;
                    if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) { return pmo::BevelEdges(p, edges, s_bevelW, &err, g_bevelSegments, g_bevelProfile) > 0; })) {
                        g_meshSelEdges.clear(); g_meshSelVerts.clear();
                        ConsoleLog("Bevel: " + std::to_string(edges.size()) + " edge(s)");
                    } else ConsoleLog("Bevel: " + err, 1);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Chamfer the selected edges: each becomes a face this wide.\nIn the 3D view: Ctrl+B and move the mouse.");
                ImGui::SameLine();
                if (ToolButton("Knife##me", true, "")) { EndPolyTool(true); g_ptool = PolyTool::Knife; }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cut new edges through faces: click points on edges or vertices in the 3D view, Enter to cut.\nIn the 3D view: K.");

                if (ToolButton("Dissolve Edges##me", haveEdges, kNeedSomeEdges)) {
                    const pmo::EdgeList edges = SelectedPolyEdges(mr->mesh);
                    int n = 0;
                    if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) { n = pmo::DissolveEdges(p, edges); g_meshSelEdges.clear(); return n > 0; }))
                        ConsoleLog("Dissolved " + std::to_string(n) + " edge(s)");
                    else ConsoleLog("Dissolve: those edges are on the mesh's border (nothing to merge)", 1);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove the selected edges, merging the faces on either side into one.");
                ImGui::SameLine();
                if (ToolButton("Dissolve Verts##me", !g_meshSelVerts.empty(), kNeedVerts)) {
                    const std::vector<int> verts = g_meshSelVerts;
                    int n = 0;
                    if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) { n = pmo::DissolveVerts(p, verts); g_meshSelVerts.clear(); return n > 0; }))
                        ConsoleLog("Dissolved " + std::to_string(n) + " vertex(es)");
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove the selected vertices, merging the faces around each into one.");
                ImGui::SameLine();
                if (ToolButton("Connect Verts##me", g_meshSelVerts.size() == 2, "Select exactly two vertices on one face (Vertex mode, Shift+click).")) {
                    const int a = g_meshSelVerts[0], b = g_meshSelVerts[1];
                    std::string err;
                    if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) {
                            const pmo::EdgeList cut = pmo::KnifeCut(p, {{a, -1, 0.0f}, {b, -1, 0.0f}}, &err);
                            if (cut.empty()) return false;
                            g_meshSelEdges = cut; g_meshSelMode = 2;
                            return true; }))
                        ConsoleLog("Connected the two vertices");
                    else ConsoleLog("Connect: " + err, 1);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Split the face the two selected vertices share with a new edge between them.");
                ImGui::SameLine();
                if (ToolButton("Bridge Edge Loops##me", haveEdges, "Select two open edge loops (the rims of two holes or tube ends), or two groups of faces (Face mode).")) {
                    std::string err;
                    int n = 0;
                    if (g_meshSelMode == 1 && !g_meshSelFaces.empty()) {
                        // Face mode: the selected triangles name polygons; delete the two groups and bridge the holes.
                        std::vector<int> triFace;
                        pmo::PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f}, &triFace);   // the same polygons ApplyPoly builds
                        std::vector<int> faces;
                        for (int t : g_meshSelFaces) if (t >= 0 && t < (int)triFace.size()) faces.push_back(triFace[(std::size_t)t]);
                        if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) { n = pmo::BridgeFaces(p, faces, &err); return n > 0; }))
                            ConsoleLog("Bridged the two face groups with " + std::to_string(n) + " face(s)");
                        else ConsoleLog("Bridge: " + err, 1);
                    } else {
                        const pmo::EdgeList edges = SelectedPolyEdges(mr->mesh);
                        if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) { n = pmo::BridgeEdgeLoops(p, edges, &err); return n > 0; }))
                            ConsoleLog("Bridged with " + std::to_string(n) + " face(s)");
                        else ConsoleLog("Bridge: " + err, 1);
                    }
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Join two open edge loops (the same number of edges each) with a band of faces.\nIn Face mode: select two groups of faces (for example two facing faces); they are removed and the holes are joined.");

                // ---- Spin and Extrude Along Path -----------------------------------------------------
                {
                    static int s_spinAxis = 1, s_spinSteps = 16;
                    static float s_spinAngle = 360.0f, s_spinCentre[3] = {0, 0, 0};
                    const char* axes[] = {"X axis", "Y axis", "Z axis"};
                    ImGui::SetNextItemWidth(UiPx(80)); ImGui::Combo("##spinax", &s_spinAxis, axes, 3);
                    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(80));
                    ImGui::DragFloat("##spinang", &s_spinAngle, 1.0f, -720.0f, 720.0f, "%.0f deg");
                    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70));
                    ImGui::DragInt("##spinst", &s_spinSteps, 0.2f, 1, 256, "%d steps");
                    ImGui::SameLine();
                    if (ToolButton("Spin##me", haveEdges, kNeedSomeEdges)) {
                        const pmo::EdgeList edges = SelectedPolyEdges(mr->mesh);
                        const Vec3 ax{s_spinAxis == 0 ? 1.0f : 0.0f, s_spinAxis == 1 ? 1.0f : 0.0f, s_spinAxis == 2 ? 1.0f : 0.0f};
                        std::string err; int n = 0;
                        if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) {
                                n = pmo::SpinEdges(p, edges, Vec3{s_spinCentre[0], s_spinCentre[1], s_spinCentre[2]}, ax, s_spinAngle, s_spinSteps, &err);
                                return n > 0; }))
                            ConsoleLog("Spin: made " + std::to_string(n) + " face(s)");
                        else ConsoleLog("Spin: " + err, 1);
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Turn the selected edges around an axis through the object's centre (or the point below) and\nfill the sweep with faces: a lathe of any edges you drew. 360 deg closes into a ring.\nIf the faces point inward, press Flip Normals.");
                    ImGui::SetNextItemWidth(UiPx(200));
                    ImGui::DragFloat3("Spin centre##spinc", s_spinCentre, 0.01f, -1000.0f, 1000.0f, "%.2f");
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("A point the spin axis passes through (object space). Default: the object's origin.");

                    static int s_pathKind = 1, s_pathSteps = 6;
                    static float s_pathLen = 2.0f, s_pathBend = 90.0f;
                    const char* kinds[] = {"Straight", "Arc", "S-Curve", "Spiral"};
                    ImGui::SetNextItemWidth(UiPx(90)); ImGui::Combo("##pathk", &s_pathKind, kinds, 4);
                    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70));
                    ImGui::DragFloat("##pathl", &s_pathLen, 0.02f, 0.05f, 100.0f, "len %.2f");
                    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70));
                    ImGui::DragFloat("##pathb", &s_pathBend, 1.0f, -720.0f, 720.0f, "bend %.0f");
                    ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(70));
                    ImGui::DragInt("##paths", &s_pathSteps, 0.1f, 1, 64, "%d steps");
                    ImGui::SameLine();
                    if (ToolButton("Extrude Along Path##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                        Mesh& em = mr->mesh;
                        EditPoly(em);                                          // keeps polyFace up to date
                        std::set<int> ids;
                        for (int t : g_meshSelFaces) if (t >= 0 && t < (int)em.polyFace.size()) ids.insert(em.polyFace[t]);
                        // Start at the middle of the selection, head along its average normal.
                        Vec3 c{0, 0, 0}, nsum{0, 0, 0}; int cn = 0;
                        for (int t : g_meshSelFaces) if (t >= 0 && t < em.TriangleCount()) {
                            for (int k = 0; k < 3; ++k) { c += em.vertices[em.triangles[t * 3 + k]]; ++cn; }
                            nsum += em.FaceNormal(t);
                        }
                        if (cn) c = c * (1.0f / (float)cn);
                        Vec3 n = nsum.SqrMagnitude() > 1e-12f ? nsum.Normalized() : Vec3{0, 1, 0};
                        Vec3 u = Vec3::Cross(n, std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}).Normalized();
                        Vec3 w = Vec3::Cross(n, u);
                        std::vector<Vec3> path;
                        const int N = std::max(1, s_pathSteps);
                        for (int k = 0; k <= N; ++k) {
                            const float t = (float)k / (float)N;
                            Vec3 pt = c + n * (s_pathLen * t);
                            if (s_pathKind == 1 && std::fabs(s_pathBend) > 0.5f) {          // arc: a bend of `bend` degrees over the length
                                const float ang = s_pathBend * 0.01745329f, R = s_pathLen / ang;
                                pt = c + n * (R * std::sin(ang * t)) + u * (R * (1.0f - std::cos(ang * t)));
                            } else if (s_pathKind == 2) {
                                pt = c + n * (s_pathLen * t) + u * (0.35f * s_pathLen * std::sin(t * 6.2831853f));
                            } else if (s_pathKind == 3) {
                                const float ang = s_pathBend * 0.01745329f * t;
                                pt = c + n * (s_pathLen * t) + u * (0.3f * s_pathLen * (std::cos(ang) - 1.0f)) + w * (0.3f * s_pathLen * std::sin(ang));
                            }
                            path.push_back(pt);
                        }
                        const std::vector<int> faceIds(ids.begin(), ids.end());
                        std::string err; int n2 = 0;
                        if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) { n2 = pmo::ExtrudeAlongPath(p, faceIds, path, &err); return n2 > 0; })) {
                            g_meshSelFaces.clear();
                            ConsoleLog("Extrude Along Path: made " + std::to_string(n2) + " face(s)");
                        } else ConsoleLog("Extrude Along Path: " + err, 1);
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Push the selected faces along a curve (Straight, Arc, S-Curve or Spiral) that starts at the\nmiddle of the selection and heads along its normal. The face turns with the path (no twist).\nBend: the arc's turn in degrees (also the spiral's).");
                }

                const char* kNeedRim = "Select the edges round a hole (Alt+Click its rim in Edge mode).";
                if (ToolButton("Fill##me", haveEdges, kNeedRim)) {
                    const pmo::EdgeList edges = SelectedPolyEdges(mr->mesh);
                    std::string err;
                    int n = 0;
                    if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) { n = pmo::FillFaces(p, edges, &err); return n > 0; }))
                        ConsoleLog("Fill: made " + std::to_string(n) + " face(s)");
                    else ConsoleLog("Fill: " + err, 1);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Close a hole with one face across its rim.");
                ImGui::SameLine();
                static int s_gridSpan = 0;
                ImGui::SetNextItemWidth(UiPx(110));
                ImGui::InputInt("##gridspan", &s_gridSpan);
                s_gridSpan = std::clamp(s_gridSpan, 0, 64);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Span: quads along the first side of the grid (0 = automatic)");
                ImGui::SameLine();
                if (ToolButton("Grid Fill##me", haveEdges, kNeedRim)) {
                    const pmo::EdgeList edges = SelectedPolyEdges(mr->mesh);
                    std::string err;
                    int n = 0;
                    if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) { n = pmo::GridFill(p, edges, s_gridSpan, &err); return n > 0; }))
                        ConsoleLog("Grid fill: made " + std::to_string(n) + " quad(s)");
                    else ConsoleLog("Grid fill: " + err, 1);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Close a hole with a grid of quads that blends its four sides (the rim needs an even number of edges).");
                ImGui::SameLine();
                // The vertices to merge: the selected ones (in the order clicked), or the
                // corners of the selected edges / faces.
                std::vector<int> mergeV;
                if (g_meshSelMode == 0) mergeV = g_meshSelVerts;
                else {
                    std::set<int> seen;
                    auto add = [&](int v) { if (v >= 0 && v < (int)mr->mesh.vertices.size() && seen.insert(v).second) mergeV.push_back(v); };
                    if (g_meshSelMode == 2) for (const auto& e : g_meshSelEdges) { add(e.first); add(e.second); }
                    else for (int f : g_meshSelFaces) if (f >= 0 && f < mr->mesh.TriangleCount()) for (int k = 0; k < 3; ++k) add(mr->mesh.triangles[f * 3 + k]);
                }
                const char* kNeedTwo = "Select two or more vertices (or edges / faces) to merge.";
                auto merge = [&](bool atFirst) {
                    Vec3 c{0, 0, 0};
                    for (int v : mergeV) c += mr->mesh.vertices[v];
                    const Vec3 at = atFirst ? mr->mesh.vertices[mergeV[0]] : c * (1.0f / (float)mergeV.size());
                    int n = 0;
                    if (ApplyPoly(ed, mr, [&](pmo::PolyMesh& p) {
                            n = pmo::MergeVerts(p, mergeV, at);
                            g_meshSelVerts = {mergeV[0]}; g_meshSelEdges.clear(); g_meshSelMode = 0;
                            return n > 0; }))
                        ConsoleLog("Merged " + std::to_string(n + 1) + " vertices into one");
                };
                if (ToolButton("Merge at Center##me", mergeV.size() >= 2, kNeedTwo)) merge(false);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Merge the selected vertices into one, at their centre.");
                ImGui::SameLine();
                if (ToolButton("Merge at First##me", mergeV.size() >= 2, kNeedTwo)) merge(true);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Merge the selected vertices into the first one you selected.");
            }
            if (ToolButton("Separate##me", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr);
                Mesh part = mr->mesh.SeparateFaces(g_meshSelFaces);
                g_meshSelFaces.clear(); g_meshSelVerts.clear();
                if (!part.vertices.empty()) {
                    GameObject* no = ed.scene().CreateGameObject(go->name + " Part");
                    // Same parent + same local transform = same world placement,
                    // so the split-off part doesn't visibly move.
                    if (go->transform->Parent()) no->transform->SetParent(go->transform->Parent(), false);
                    no->transform->localPosition = go->transform->localPosition;
                    no->transform->localRotation = go->transform->localRotation;
                    no->transform->localScale    = go->transform->localScale;
                    auto* nmr = no->AddComponent<MeshRenderer>();
                    nmr->mesh = part;
                    nmr->color = mr->color;         nmr->texture = mr->texture;
                    nmr->tiling = mr->tiling;       nmr->emissive = mr->emissive;
                    nmr->specular = mr->specular;   nmr->shininess = mr->shininess;
                    nmr->unlit = mr->unlit;         nmr->doubleSided = mr->doubleSided;
                    nmr->texFilter = mr->texFilter; nmr->texOffset = mr->texOffset;
                    ed.Select(no);
                    ConsoleLog("Separated " + std::to_string(part.TriangleCount()) + " faces into '" + no->name + "'");
                }
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Split the selected faces off into their own object (Blender's P > Selection).");

            SectionHeader("UVs & Seams");
            {
                namespace mdl = okay::modeling;
                // Polygon faces of the selected triangles (face mode); empty = the whole mesh.
                auto selectedPolyFaces = [&]() {
                    std::vector<int> out;
                    if (g_meshSelMode != 1 || g_meshSelFaces.empty()) return out;
                    std::vector<int> tf;
                    mdl::PolyMesh::FromMesh(mr->mesh, {false, true, 1.0f}, &tf);
                    std::set<int> fs;
                    for (int t : g_meshSelFaces) if (t >= 0 && t < (int)tf.size()) fs.insert(tf[t]);
                    out.assign(fs.begin(), fs.end());
                    return out;
                };
                // A UV / seam change through the polygon mesh, as one undo step. The
                // shape doesn't change, so the face selection is kept.
                auto uvOp = [&](const std::function<bool(mdl::PolyMesh&)>& op) {
                    const std::vector<int> keepFaces = g_meshSelFaces;
                    const int tris = mr->mesh.TriangleCount();
                    const bool ok = ApplyPoly(ed, mr, op);
                    if (ok && mr->mesh.TriangleCount() == tris) g_meshSelFaces = keepFaces;
                    return ok;
                };
                const mdl::EdgeList selEdges = SelectedPolyEdges(mr->mesh);
                if (ToolButton("Mark Seam##uv", !selEdges.empty(), kNeedEdges, true)) {
                    int n = 0;
                    uvOp([&](mdl::PolyMesh& pm) { for (const auto& e : selEdges) if (!pm.IsSeam(e.first, e.second)) { pm.SetSeam(e.first, e.second, true); ++n; } return n > 0; });
                    ConsoleLog("Marked " + std::to_string(n) + " seam edge" + (n == 1 ? "" : "s"));
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Unwrapping cuts the surface open along seams (shown in red).\nPut them where a cut won't be seen: under arms, along the back, around caps.");
                ImGui::SameLine();
                if (ToolButton("Clear Seam##uv", !selEdges.empty(), kNeedEdges, true)) {
                    int n = 0;
                    uvOp([&](mdl::PolyMesh& pm) { for (const auto& e : selEdges) if (pm.IsSeam(e.first, e.second)) { pm.SetSeam(e.first, e.second, false); ++n; } return n > 0; });
                    ConsoleLog("Cleared " + std::to_string(n) + " seam edge" + (n == 1 ? "" : "s"));
                }
                ImGui::SameLine();
                if (ToolButton("Clear All##uvseam", !mr->mesh.seams.empty(), "No seams yet.", true)) {
                    const int n = (int)mr->mesh.seams.size();
                    uvOp([&](mdl::PolyMesh& pm) { pm.seams.clear(); return true; });
                    ConsoleLog("Cleared all " + std::to_string(n) + " seams");
                }
                static float s_seamAngle = 66.0f;
                ImGui::SetNextItemWidth(UiPx(110));
                ImGui::DragFloat("##seamang", &s_seamAngle, 0.5f, 1.0f, 180.0f, "%.0f deg");
                ImGui::SameLine();
                if (ImGui::SmallButton("Seams from Angle##uv")) {
                    int n = 0;
                    const std::vector<int> faces = selectedPolyFaces();
                    uvOp([&](mdl::PolyMesh& pm) { n = mdl::MarkSeamsByAngle(pm, s_seamAngle, faces); return n > 0; });
                    ConsoleLog("Marked " + std::to_string(n) + " seams at edges sharper than " + std::to_string((int)s_seamAngle) + " deg");
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Mark a seam on every edge whose faces meet at this angle or sharper\n(the hard edges of a box, a cylinder's caps).");

                static float s_uvMargin = 0.02f;
                auto unwrap = [&](bool smart) {
                    const std::vector<int> faces = selectedPolyFaces();
                    mdl::UnwrapReport rep;
                    float distortion = 0.0f;
                    int seams = 0;
                    const bool ok = uvOp([&](mdl::PolyMesh& pm) {
                        if (smart) seams = mdl::MarkSeamsByAngle(pm, s_seamAngle, faces);
                        mdl::UnwrapOptions o;
                        o.margin = s_uvMargin;
                        if (!mdl::Unwrap(pm, faces, o, &rep)) return false;
                        distortion = mdl::UVAngleDistortion(pm, faces);
                        return true;
                    });
                    if (!ok) { ConsoleLog("Nothing to unwrap", 1); return; }
                    std::string msg = "Unwrapped " + std::to_string(rep.islands) + " island" + (rep.islands == 1 ? "" : "s");
                    if (smart) msg += " (" + std::to_string(seams) + " seams from angle)";
                    if (rep.openedClosed) msg += ", cut " + std::to_string(rep.openedClosed) + " closed part" + (rep.openedClosed == 1 ? "" : "s") +
                                                 " open (" + std::to_string(rep.seamsAdded) + " seams added)";
                    if (rep.projected) msg += ", " + std::to_string(rep.projected) + " projected flat (couldn't be solved)";
                    char d[64]; std::snprintf(d, sizeof d, "; angle distortion %.1f deg", distortion);
                    ConsoleLog(msg + d);
                };
                if (ImGui::Button("Unwrap##uv")) unwrap(false);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Flatten the selected faces (or all) along their seams, keeping angles true\n(least squares conformal maps), then pack the islands into the 0-1 square.\nA closed part without seams is cut open along a shortest path.");
                ImGui::SameLine();
                if (ImGui::Button("Smart Unwrap##uv")) unwrap(true);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Seams from Angle, then Unwrap: one island per flat-ish region. Best for hard-surface props.");
                ImGui::SameLine();
                if (ImGui::Button("Pack Islands##uv")) {
                    const std::vector<int> faces = selectedPolyFaces();
                    uvOp([&](mdl::PolyMesh& pm) { mdl::PackUVIslands(pm, faces, s_uvMargin, false); return true; });
                    ConsoleLog("Packed UV islands");
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Arrange the existing UV islands into the 0-1 square without reshaping them.");
                ImGui::SetNextItemWidth(UiPx(110));
                ImGui::DragFloat("##uvmargin", &s_uvMargin, 0.001f, 0.0f, 0.2f, "margin %.3f");
                ImGui::SameLine();
                if (ImGui::SmallButton("UV Editor##uv")) g_showUVEditor = true;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("See and edit the UV layout over the texture.");
                if (g_meshSelMode == 1 && !g_meshSelFaces.empty()) ImGui::TextDisabled("Unwrap / Pack work on the selected faces.");
            }

            SectionHeader("Sculpt");
            if (ImGui::Checkbox("Sculpt Brush (drag on mesh)##me", &g_meshSculpt) && g_meshSculpt)
                g_meshPaint = false;                     // one brush at a time
            if (g_meshSculpt) {
                const char* modes[] = {"Grab", "Inflate", "Smooth", "Flatten", "Pinch"};
                ImGui::Combo("Brush##me", &g_sculptMode, modes, 5);
                ImGui::DragFloat("Radius##me", &g_sculptRadius, 0.01f, 0.02f, 20.0f, "%.2f");
                ImGui::DragFloat("Strength##me", &g_sculptStrength, 0.005f, 0.0f, 5.0f, "%.3f");
                ImGui::TextDisabled("Drag over the mesh in the 3D view to sculpt.");
            }

            SectionHeader("Paint");
            if (ImGui::Checkbox("Paint Brush (drag on mesh)##me", &g_meshPaint) && g_meshPaint)
                g_meshSculpt = false;
            if (g_meshPaint) {
                ImGui::ColorEdit4("Color##paint", g_paintColor);
                ImGui::DragFloat("Radius##paint", &g_paintRadius, 0.01f, 0.02f, 20.0f, "%.2f");
                ImGui::DragFloat("Blend##paint", &g_paintBlend, 0.01f, 0.05f, 1.0f, "%.2f");
                ImGui::Checkbox("Vertex colours (smooth)##paint", &g_paintVertex);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("On: the brush paints colours on the vertices, blended smoothly across each face (all four renderers).\nOff: it colours whole faces. Vertex and face colours multiply together.");
                if (g_paintVertex) { ImGui::SetNextItemWidth(UiPx(120)); ImGui::DragFloat("Hardness##paint", &g_paintHardness, 0.01f, 0.0f, 0.95f, "%.2f"); }
                ImGui::TextDisabled(g_paintVertex ? "Drag over the mesh to paint its vertices (radius, blend and hardness shape the brush)." : "Drag over the mesh to color its faces.");
            }
            if (ToolButton("Fill Vertices##paint", !g_meshSelVerts.empty() || !g_meshSelFaces.empty(), "Select vertices (key 1) or faces (key 3) first.")) {
                EditUndoPoint(ed, mr);
                std::vector<int> vs = g_meshSelVerts;
                for (int t : g_meshSelFaces) if (t >= 0 && t < mr->mesh.TriangleCount()) for (int k = 0; k < 3; ++k) vs.push_back(mr->mesh.triangles[t * 3 + k]);
                mr->mesh.FillVertexColors(vs, {g_paintColor[0], g_paintColor[1], g_paintColor[2], g_paintColor[3]});
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Set the selected vertices (or the corners of the selected faces) to exactly the brush colour.");
            ImGui::SameLine();
            if (ToolButton("Smooth Colours##paint", mr->mesh.HasVertexColors(), "There are no vertex colours yet.")) { EditUndoPoint(ed, mr); mr->mesh.SmoothVertexColors(2); ed.dirty = true; }
            ImGui::SameLine();
            if (ToolButton("Clear Vertex Colours##paint", mr->mesh.HasVertexColors(), "There are no vertex colours yet.")) { EditUndoPoint(ed, mr); mr->mesh.vertexColors.clear(); ed.dirty = true; }
            if (ToolButton("Fill Sel##paint", !g_meshSelFaces.empty(), kNeedFaces)) {
                EditUndoPoint(ed, mr);
                mr->mesh.FillFacesColor(g_meshSelFaces,
                    {g_paintColor[0], g_paintColor[1], g_paintColor[2], g_paintColor[3]});
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Set the selected faces to exactly the brush color.");
            ImGui::SameLine();
            if (ImGui::Button("Clear Paint##paint") && mr->mesh.HasFaceColors()) {
                EditUndoPoint(ed, mr); mr->mesh.triColors.clear(); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove all face colors (back to the plain material color).");

            // Material slots: name faces by slot, then recolour a whole slot at once.
            // Slots are saved with the scene and in .okaymesh files. Each slot is a colour
            // (all four renderers draw per-face colours); per-slot textures are not built yet.
            SectionHeader("Material Slots");
            static int s_slot = 0;
            const int slotN = std::max(1, mr->mesh.SlotCount());
            if (s_slot >= slotN) s_slot = slotN - 1;
            for (int i = 0; i < slotN; ++i) {
                ImGui::PushID(i);
                if (ImGui::RadioButton("##slotpick", s_slot == i)) s_slot = i;
                ImGui::SameLine();
                ImGui::Text("Slot %d (%d faces)", i, (int)mr->mesh.TrianglesInSlot(i).size());
                ImGui::SameLine();
                if ((int)mr->mesh.slotColors.size() <= i) mr->mesh.slotColors.resize(i + 1, Color{1, 1, 1, 1});
                float col[4] = {mr->mesh.slotColors[i].r, mr->mesh.slotColors[i].g, mr->mesh.slotColors[i].b, mr->mesh.slotColors[i].a};
                static bool s_slotColEdit = false;   // one undo step per colour drag
                if (ImGui::ColorEdit4("##slotcol", col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                    if (!s_slotColEdit) {
                        EditUndoPoint(ed, mr);   // snapshot before the colour is changed below
                        s_slotColEdit = true;
                    }
                    mr->mesh.slotColors[i] = {col[0], col[1], col[2], col[3]};
                    if (!mr->mesh.HasSlots()) mr->mesh.triSlot.assign((std::size_t)mr->mesh.TriangleCount(), 0);
                    mr->mesh.ApplySlotColors();
                    ed.dirty = true;
                }
                if (!ImGui::IsMouseDown(0)) s_slotColEdit = false;
                // A picture for this slot (software renderer; the GPU renderers still show the colour).
                if ((int)mr->slotTextures.size() <= i) mr->slotTextures.resize(i + 1);
                {
                    char tb[256];
                    std::strncpy(tb, mr->slotTextures[i].c_str(), sizeof(tb) - 1); tb[sizeof(tb) - 1] = '\0';
                    ImGui::SetNextItemWidth(UiPx(170));
                    if (ImGui::InputTextWithHint("##slottex", "picture path (optional)", tb, sizeof(tb))) {
                        ed.PushUndo(); mr->slotTextures[i] = tb; ed.dirty = true;
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("An image file (for example Assets/brick.png) drawn on this slot's faces instead of the plain colour.\nShown by the software renderer; OpenGL and Direct3D still show the slot colour for now.");
                }
                ImGui::PopID();
            }
            {
                namespace pmo = okay::modeling;
                ImGui::SetNextItemWidth(UiPx(150));
                if (ImGui::BeginCombo("##matlib", "Material library")) {
                    const char* group = "";
                    for (const auto& lm : pmo::MaterialLibrary()) {
                        if (std::strcmp(group, lm.group) != 0) { group = lm.group; ImGui::SeparatorText(group); }
                        ImGui::ColorButton((std::string("##lc") + lm.name).c_str(), ImVec4(lm.color.r, lm.color.g, lm.color.b, 1), ImGuiColorEditFlags_NoTooltip, ImVec2(UiPx(14), UiPx(14)));
                        ImGui::SameLine();
                        if (ImGui::Selectable(lm.name)) {
                            EditUndoPoint(ed, mr);
                            if ((int)mr->mesh.slotColors.size() <= s_slot) mr->mesh.slotColors.resize(s_slot + 1, Color{1, 1, 1, 1});
                            if (!mr->mesh.HasSlots()) mr->mesh.triSlot.assign((std::size_t)mr->mesh.TriangleCount(), 0);
                            mr->mesh.slotColors[s_slot] = lm.color;
                            mr->mesh.ApplySlotColors();
                            ed.dirty = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Give the chosen slot a ready colour (wood, stone, metal, cloth, nature, paint, glass).");
                ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(120));
                if (ImGui::BeginCombo("##slotpal", "Palette")) {
                    for (const auto& pal : pmo::SlotPalettes())
                        if (ImGui::Selectable(pal.name)) {
                            EditUndoPoint(ed, mr);
                            const int n = (int)pal.slots.size();
                            if ((int)mr->mesh.slotColors.size() < n) mr->mesh.slotColors.resize(n, Color{1, 1, 1, 1});
                            if (!mr->mesh.HasSlots()) mr->mesh.triSlot.assign((std::size_t)mr->mesh.TriangleCount(), 0);
                            for (int i = 0; i < n; ++i) mr->mesh.slotColors[i] = pal.slots[i].color;
                            mr->mesh.ApplySlotColors();
                            ed.dirty = true;
                        }
                    ImGui::EndCombo();
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Set several slots at once: House, Castle, Barn, Workshop, Forest, Desert, Winter, Primary.");
            }
            if (ImGui::SmallButton("+ Slot##slot") && slotN < 256) {
                EditUndoPoint(ed, mr);
                mr->mesh.slotColors.resize(slotN + 1, Color{1, 1, 1, 1});
                s_slot = slotN; ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add another material slot (a colour you can give faces to).");
            ImGui::SameLine();
            if (ToolButton("- Slot##slot", slotN > 1, "A mesh keeps at least one slot (use Clear Slots to remove them all).", true)) {
                EditUndoPoint(ed, mr);
                if (mr->mesh.RemoveSlot(s_slot)) {
                    if (s_slot < (int)mr->slotTextures.size()) mr->slotTextures.erase(mr->slotTextures.begin() + s_slot);
                    mr->mesh.ApplySlotColors(); s_slot = std::max(0, std::min(s_slot, slotN - 2)); ed.dirty = true;
                }
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Remove the chosen slot: its faces go to slot 0, later slots move down.");
            ImGui::SameLine();
            if (ToolButton("Up##slot", s_slot > 0, "The chosen slot is already first.", true)) {
                EditUndoPoint(ed, mr);
                if (mr->mesh.MoveSlot(s_slot, s_slot - 1)) { if (s_slot < (int)mr->slotTextures.size()) std::swap(mr->slotTextures[s_slot], mr->slotTextures[s_slot - 1]); --s_slot; ed.dirty = true; }
            }
            ImGui::SameLine();
            if (ToolButton("Down##slot", s_slot + 1 < slotN, "The chosen slot is already last.", true)) {
                EditUndoPoint(ed, mr);
                if (mr->mesh.MoveSlot(s_slot, s_slot + 1)) { if (s_slot + 1 < (int)mr->slotTextures.size()) std::swap(mr->slotTextures[s_slot], mr->slotTextures[s_slot + 1]); ++s_slot; ed.dirty = true; }
            }
            ImGui::SameLine();
            if (ToolButton("Assign Sel##slot", !g_meshSelFaces.empty(), kNeedFaces, true)) {
                EditUndoPoint(ed, mr);
                mr->mesh.AssignSlot(g_meshSelFaces, s_slot);
                mr->mesh.ApplySlotColors();
                ed.dirty = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Give the selected faces to the chosen slot (they take its colour).");
            ImGui::SameLine();
            if (ToolButton("Select Slot##slot", mr->mesh.HasSlots(), "No faces are assigned to slots yet: select faces and press Assign Sel.", true)) {
                g_meshSelFaces = mr->mesh.TrianglesInSlot(s_slot);
            }
            ImGui::SameLine();
            if (ToolButton("Clear Slots##slot", mr->mesh.HasSlots() || !mr->mesh.slotColors.empty(), "There are no slots to clear.", true)) {
                EditUndoPoint(ed, mr); mr->mesh.ClearSlots(); mr->mesh.triColors.clear(); s_slot = 0; ed.dirty = true;
            }
            ImGui::TextDisabled("Pick a slot, select faces (key 3), Assign Sel. Change the slot colour to recolour all its faces.");
        }

        }
        if (s_mdlPage == 6) {
        static char objPath[256] = "";
        std::strncpy(objPath, mr->meshPath.c_str(), sizeof(objPath) - 1);
        objPath[sizeof(objPath) - 1] = '\0';
        if (ImGui::InputText("Mesh File##model", objPath, sizeof(objPath))) { mr->meshPath = objPath; ed.dirty = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A .okaymesh or .obj file this object's mesh comes from (and is reloaded from when the scene opens).");
        ImGui::SameLine();
        if (ImGui::Button("Load##modelobj") && mr->meshPath[0]) LoadMeshFileInto(ed, mr);
        SaveMeshAssetButton(ed, go, mr);

        // Reference images: flat pictures in the world to trace a model from.
        {
            SectionHeader("Reference images (blueprints)");
            static char s_refPath[260] = "";
            ImGui::SetNextItemWidth(UiPx(220)); ImGui::InputTextWithHint("##refpath", "picture path, e.g. Assets/front.png", s_refPath, sizeof(s_refPath));
            ImGui::SameLine();
            if (ImGui::Button("Add##refimg") && s_refPath[0]) {
                RefImage ri; ri.path = s_refPath;
                ri.plane = (int)ed.scene().refImages.size() % 3;                         // front, then side, then top
                ed.scene().refImages.push_back(ri); ed.dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add a picture as a blueprint plane. The first is the front view (XY), then side (ZY), then top (XZ). Drawn over the 3D view at its opacity.");
            int refDel = -1;
            for (int ri = 0; ri < (int)ed.scene().refImages.size(); ++ri) {
                RefImage& r = ed.scene().refImages[ri];
                ImGui::PushID(ri);
                ImGui::Checkbox("##refvis", &r.visible); ImGui::SameLine();
                ImGui::TextUnformatted(r.path.c_str());
                if (GetThumb(r.path) == nullptr) { ImGui::SameLine(); ImGui::TextDisabled("(cannot load)"); }
                const char* planes[] = {"Front (XY)", "Side (ZY)", "Top (XZ)"};
                ImGui::SetNextItemWidth(UiPx(100)); ImGui::Combo("##refplane", &r.plane, planes, 3);
                ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(60)); ImGui::DragFloat("##refw", &r.width, 0.05f, 0.1f, 500.0f, "w %.1f");
                ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(60)); ImGui::DragFloat("##refo", &r.opacity, 0.01f, 0.0f, 1.0f, "a %.2f");
                ImGui::SameLine(); ImGui::Checkbox("flip##refflip", &r.flipX);
                ImGui::SetNextItemWidth(UiPx(220)); ImGui::DragFloat3("##refc", &r.centre.x, 0.05f, -1000.0f, 1000.0f, "%.2f");
                ImGui::SameLine(); if (ImGui::SmallButton("Remove##refdel")) refDel = ri;
                ImGui::PopID();
            }
            if (refDel >= 0) { ed.scene().refImages.erase(ed.scene().refImages.begin() + refDel); ed.dirty = true; }
            if (ed.scene().refImages.empty()) ImGui::TextDisabled("None yet. Use any PNG or JPG in your project (the picture, its width in world units, its opacity and centre are shown above).");
        }
        // Mesh library: the .okaymesh parts in the project's Assets folder, ready to drop into the scene.
        {
            SectionHeader("Mesh library (project Assets)");
            static std::vector<okay::modeling::MeshAssetInfo> s_lib; static bool s_libLoaded = false; static char s_libFilter[64] = "";
            namespace fsl = std::filesystem;
            const fsl::path assetsDir = ed.projectDir().empty() ? fsl::path("Assets") : fsl::path(ed.projectDir()) / "Assets";
            const bool libRefresh = ImGui::Button("Refresh##meshlib");
            if (!s_libLoaded || libRefresh) { s_lib = okay::modeling::ListMeshAssets(assetsDir.string()); s_libLoaded = true; }
            ImGui::SameLine(); ImGui::SetNextItemWidth(UiPx(150)); ImGui::InputTextWithHint("##libfilter", "filter by name", s_libFilter, sizeof(s_libFilter));
            const auto shown = okay::modeling::FilterMeshAssets(s_lib, s_libFilter);
            if (s_lib.empty()) ImGui::TextDisabled("No .okaymesh files under %s yet. Save a model with Save as Mesh Asset and it appears here.", assetsDir.string().c_str());
            ImGui::BeginChild("##meshlibbox", ImVec2(0, std::min(UiPx(180.0f), UiPx(24.0f) * (float)std::max<std::size_t>(1, shown.size()) + UiPx(8.0f))), true);
            int shownRows = 0;
            for (const auto& a : shown) {
                if (++shownRows > 200) { ImGui::TextDisabled("... %d more (use the filter)", (int)shown.size() - 200); break; }
                ImGui::PushID(shownRows);
                ImGui::BeginDisabled(!a.readable);
                if (ImGui::SmallButton("Add")) {
                    Mesh loaded; std::string lerr;
                    if (okay::modeling::LoadMeshAsset(a.path, loaded, nullptr, &lerr)) {
                        ed.PushUndo();
                        GameObject* o = ed.scene().CreateGameObject(a.name);
                        auto* nmr = o->AddComponent<MeshRenderer>();
                        nmr->mesh = std::move(loaded);
                        std::error_code rec; const fsl::path rel = ed.projectDir().empty() ? fsl::path(a.path) : fsl::relative(fsl::path(a.path), fsl::path(ed.projectDir()), rec);
                        nmr->meshPath = (rec || rel.empty()) ? a.path : rel.generic_string();
                        nmr->meshPathHash = okay::modeling::GeometryHash(nmr->mesh);
                        ed.Select(o); ed.dirty = true;
                        ConsoleLog("Added '" + a.name + "' from the library");
                    } else ConsoleLog("Mesh library: " + lerr, 1);
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip(a.readable ? "Put a copy in the scene, linked to this file." : "This file has no valid .okaymesh header.");
                ImGui::SameLine();
                ImGui::Text("%s%s%s", a.folder.empty() ? "" : (a.folder + "/").c_str(), a.name.c_str(), a.readable ? "" : "  (unreadable)");
                if (a.readable) { ImGui::SameLine(); ImGui::TextDisabled("%d verts, %d faces", a.vertices, a.faces); }
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
        // Add a finished model to the scene as its own object, with the collision you want.
        {
            SectionHeader("Add to scene as object");
            static int s_addCol = 2;
            const char* cols[] = {"No collider", "Box (bounds)", "Exact mesh"};
            ImGui::SetNextItemWidth(UiPx(140)); ImGui::Combo("Collider##addobj", &s_addCol, cols, 3);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("No collider: scenery you walk through. Box: a fitted box (fast, loose). Exact mesh: collides with the real triangles (floors, walls, ramps).");
            ImGui::SameLine();
            if (ImGui::Button("Add Copy to Scene##addobj")) {
                if (GameObject* copy = ed.DuplicateSelected()) {
                    for (auto* c : copy->GetComponents<Collider3D>()) copy->RemoveComponent(c);
                    if (s_addCol == 1) { copy->AddComponent<BoxCollider3D>(); FitColliders(copy, false); }
                    else if (s_addCol == 2) copy->AddComponent<MeshCollider3D>();
                    ConsoleLog("Added " + copy->name + " to the scene (" + std::string(cols[s_addCol]) + ")");
                    ed.dirty = true;
                }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Make an independent copy of this object (mesh, colours, material slots, modifiers) next to it, with the chosen collider.\nThe copy is selected; the original is untouched.");
        }

        if (!go->GetComponent<Rigidbody3D>() || !go->GetComponent<BoxCollider3D>()) {
            ImGui::Spacing();
            if (ImGui::Button("Add Physics (Rigidbody + Box)##model")) {
                if (!go->GetComponent<Rigidbody3D>()) go->AddComponent<Rigidbody3D>();
                BoxCollider3D* bc = go->GetComponent<BoxCollider3D>();
                if (!bc) bc = go->AddComponent<BoxCollider3D>();
                FitBox(go, bc);
                ed.dirty = true; ConsoleLog("Added Rigidbody3D + fitted BoxCollider3D");
            }
        }
        }
        }
    } else if (go->GetComponent<Terrain>()) {
        SectionHeader("Terrain");
        ImGui::Checkbox("Sculpt (drag in the 3D view)##model", &g_terrainSculpt);
        ImGui::DragFloat("Brush Radius##model", &g_terrainRadius, 0.1f, 0.5f, 50.0f);
        ImGui::DragFloat("Brush Strength##model", &g_terrainStrength, 0.1f, 0.1f, 50.0f);
        ImGui::TextDisabled("Hold the brush over the terrain and drag to raise;");
        ImGui::TextDisabled("hold Shift to lower.");
    } else {
        ImGui::Spacing();
        ImGui::TextDisabled("'%s' has no Mesh Renderer or Terrain.", go->name.c_str());
        if (ImGui::Button("Add Mesh Renderer##model")) {
            go->AddComponent<MeshRenderer>(); ed.view3D = true; ed.dirty = true;
        }
    }
    }   // mesh pages
    ImGui::PopStyleVar(2);
    ImGui::EndChild();
    ImGui::End();
}
#undef Button
#undef SmallButton
#undef Checkbox

} // namespace oked
