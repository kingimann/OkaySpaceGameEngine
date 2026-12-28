// The Scene views (SceneViews.hpp): the right-click "add here" menu, the 2D scene view (DrawScene2D), the overlays
// (stats line, camera readout, name labels), the light and camera gizmos and the 3D scene view (DrawScene3D). Moved out
// of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 16): only the includes, the namespace lines
// and the linkage of the names main.cpp still uses differ.
#include "EditorCommon.hpp"
#include "SceneViews.hpp"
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

// Bone shapes built with the other gizmos but drawn after the scene image (on top
// of the meshes they're inside).
struct SkelDraw { ImVec2 q[4]; ImVec2 head; bool shape; ImU32 fill, edge; float thick, dot; };
static std::vector<SkelDraw> g_skelDraw;

// ---- Collider shapes: one wireframe routine for every 3D collider (Scene view and physics debug draw) ----
// Draws the real shape (an oriented box, rings for round shapes, hull edges, the parts of a compound, a grid for a plane),
// never the bounding box. `line(a, b)` draws one world-space segment.
template <class LineFn>
static void DrawShapeWire(okay::Collider3D* col, LineFn line) {
    using namespace okay;
    using Shape = Collider3D::Shape;
    auto basis = [](const Vec3& n, Vec3& u, Vec3& v) {
        Vec3 t = std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        u = Vec3::Cross(n, t).Normalized(); v = Vec3::Cross(n, u);
    };
    auto drawLocal = [&](const shape3d::Frame& f, const LocalShape3D& ls) {
        using K = LocalShape3D::Kind;
        auto W = [&](const Vec3& p) { return shape3d::ToWorldPoint(f, p); };
        auto ringL = [&](const Vec3& c, const Vec3& u, const Vec3& v, float r) {
            Vec3 prev = W(c + u * r);
            for (int k = 1; k <= 24; ++k) {
                float a = (float)k / 24.0f * 6.2831853f;
                Vec3 cur = W(c + u * (r * std::cos(a)) + v * (r * std::sin(a)));
                line(prev, cur); prev = cur;
            }
        };
        if (ls.kind == K::Box) {
            Vec3 cr[8];
            for (int i = 0; i < 8; ++i) cr[i] = W({(i & 1) ? ls.half.x : -ls.half.x, (i & 2) ? ls.half.y : -ls.half.y, (i & 4) ? ls.half.z : -ls.half.z});
            static const int e[12][2] = {{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7}};
            for (auto& ed2 : e) line(cr[ed2[0]], cr[ed2[1]]);
        } else if (ls.kind == K::Sphere) {
            ringL({0, 0, 0}, {1, 0, 0}, {0, 1, 0}, ls.radius); ringL({0, 0, 0}, {1, 0, 0}, {0, 0, 1}, ls.radius); ringL({0, 0, 0}, {0, 1, 0}, {0, 0, 1}, ls.radius);
        } else if (ls.kind == K::Hull) {
            for (std::size_t i = 0; i + 2 < ls.tris.size(); i += 3) {
                Vec3 a = W(ls.pts[(std::size_t)ls.tris[i]]), b = W(ls.pts[(std::size_t)ls.tris[i + 1]]), c = W(ls.pts[(std::size_t)ls.tris[i + 2]]);
                line(a, b); line(b, c); line(c, a);
            }
            if (ls.tris.empty()) for (std::size_t i = 0; i + 1 < ls.pts.size(); ++i) line(W(ls.pts[i]), W(ls.pts[i + 1]));
        } else {   // Capsule, Cylinder, Cone: rings along the long axis
            Vec3 u = ls.Axis(), p, q; basis(u, p, q);
            float hh = ls.height * 0.5f, r = ls.radius;
            float cap = ls.kind == K::Capsule ? Mathf::Max(0.0f, hh - r) : hh;
            ringL(u * -cap, p, q, r);
            if (ls.kind == K::Cone) {
                Vec3 tip = W(u * hh);
                for (const Vec3& d : {p, p * -1.0f, q, q * -1.0f}) line(W(u * -hh + d * r), tip);
            } else {
                ringL(u * cap, p, q, r);
                for (const Vec3& d : {p, p * -1.0f, q, q * -1.0f}) line(W(u * -cap + d * r), W(u * cap + d * r));
                if (ls.kind == K::Capsule) { ringL(u * -cap, p, u, r); ringL(u * cap, p, u, r); }
            }
        }
    };
    switch (col->shape()) {
    case Shape::Box: case Shape::Mesh: {
        auto* bx = static_cast<BoxCollider3D*>(col);
        LocalShape3D ls; ls.kind = LocalShape3D::Kind::Box;
        Vec3 h = bx->HalfExtents(); ls.half = h;
        Vec3 ax, ay, az; bx->WorldAxes(ax, ay, az);
        Vec3 c = bx->WorldCenter(), cr[8];
        for (int i = 0; i < 8; ++i) cr[i] = c + ax * ((i & 1) ? h.x : -h.x) + ay * ((i & 2) ? h.y : -h.y) + az * ((i & 4) ? h.z : -h.z);
        static const int e[12][2] = {{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7}};
        for (auto& ed2 : e) line(cr[ed2[0]], cr[ed2[1]]);
        break;
    }
    case Shape::Sphere: {
        auto* sp = static_cast<SphereCollider3D*>(col);
        Vec3 c = sp->WorldCenter(); float r = sp->WorldRadius();
        LocalShape3D ls; ls.kind = LocalShape3D::Kind::Sphere; ls.radius = r;
        shape3d::Frame f; f.c = c; f.r = Quat::Identity; f.s = Vec3::One;
        drawLocal(f, ls);
        break;
    }
    case Shape::Capsule: {   // (the capsule's axis turns with the object)
        auto* cap = static_cast<CapsuleCollider3D*>(col);
        Vec3 a, b; cap->Segment(a, b); float r = cap->WorldRadius();
        Vec3 axis = (b - a).SqrMagnitude() > 1e-10f ? (b - a).Normalized() : cap->WorldAxisDir(), u, v;
        basis(axis, u, v);
        auto ring = [&](const Vec3& c, const Vec3& uu, const Vec3& vv) {
            Vec3 prev = c + uu * r;
            for (int k = 1; k <= 24; ++k) { float t = (float)k / 24.0f * 6.2831853f; Vec3 cur = c + uu * (r * std::cos(t)) + vv * (r * std::sin(t)); line(prev, cur); prev = cur; }
        };
        ring(a, u, v); ring(b, u, v); ring(a, u, axis); ring(b, u, axis);
        line(a + u * r, b + u * r); line(a - u * r, b - u * r); line(a + v * r, b + v * r); line(a - v * r, b - v * r);
        break;
    }
    case Shape::Cylinder: drawLocal(shape3d::FrameOf(*col), shape3d::CylinderShape(*static_cast<CylinderCollider3D*>(col))); break;
    case Shape::Cone: case Shape::ConvexHull: drawLocal(shape3d::FrameOf(*col), static_cast<ShapeCollider3D*>(col)->Local()); break;
    case Shape::Compound: {
        auto* cc = static_cast<CompoundCollider3D*>(col);
        for (int i = 0; i < cc->PartCount(); ++i) drawLocal(cc->PartFrame(i), cc->Parts()[(std::size_t)i].shape);
        break;
    }
    case Shape::Plane: {
        auto* pl = static_cast<PlaneCollider3D*>(col);
        Vec3 c = pl->WorldCenter(), n = pl->WorldNormal(), u, v; basis(n, u, v);
        for (int k = -10; k <= 10; ++k) { line(c + u * (float)k + v * -10.0f, c + u * (float)k + v * 10.0f); line(c + v * (float)k + u * -10.0f, c + v * (float)k + u * 10.0f); }
        line(c, c + n * 1.0f);
        break;
    }
    case Shape::Heightfield: {
        auto* hf = static_cast<HeightfieldCollider3D*>(col);
        shape3d::Frame f = shape3d::FrameOf(*col);
        const int C = hf->Cols(), R = hf->Rows();
        const int si = std::max(1, C / 64), sj = std::max(1, R / 64);
        auto P = [&](int i, int j) { return shape3d::ToWorldPoint(f, {(i - (C - 1) * 0.5f) * hf->CX(), hf->HeightAt(i, j), (j - (R - 1) * 0.5f) * hf->CZ()}); };
        for (int j = 0; j < R; j += sj) for (int i = 0; i + 1 < C; ++i) line(P(i, j), P(i + 1, j));
        for (int i = 0; i < C; i += si) for (int j = 0; j + 1 < R; ++j) line(P(i, j), P(i, j + 1));
        break;
    }
    }
}

// A light or camera handle being dragged in the Scene view (editor/SceneGizmos.hpp): which object, which handle, the
// line it slides along and the values when the mouse went down. obj == nullptr = no drag.
struct LightCamHandleDrag {
    GameObject* obj = nullptr;
    oked::gizmo::HandleKind kind = oked::gizmo::HandleKind::Range;
    Vec3 axisO{0, 0, 0}, axisD{0, 0, 1};
    oked::gizmo::Values start;
    float drawDist = 0.0f;
    int index = -1;   // which of the handles was grabbed (its label is drawn beside that one)
};
LightCamHandleDrag g_lcDrag;

// ---- The Scene view's right-click "add here" menu ----------------------------------------------------------------------------
// A right-click (a click, not a drag: dragging still orbits / looks / pans, and fly mode with the button held is untouched) on the Scene
// view opens a menu at the cursor. Its create entries are the Hierarchy create slots (DrawCreateSlot) and the shared Add*Object
// creators above, so there is one copy of the creation code. The clicked spot comes from oked::sceneadd (tested headless in
// tests/test_scene_add_menu.cpp); this glue only gathers the ray / world position and runs the ids. docs/editor/scene_right_click_add.md.
struct SceneAddView {
    bool is3D = true;
    ImVec2 canvasPos{0, 0}, canvasSize{0, 0};
    Mat4 vp; Vec3 eye{0, 0, 0};                         // 3D
    ImVec2 center{0, 0}; Vec2 camPos{0, 0}; float scale = 1.0f;   // 2D
};
struct SceneAddState {
    bool pressing = false; ImVec2 pressPos{0, 0}; double pressTime = 0.0;
    oked::sceneadd::Placement place;
    ObjectRef under;
    char query[96] = "";
    bool focusSearch = false;
    int  sel = 0;
    std::vector<std::string> prefabs;
    ObjectRef renameTarget; bool renameOpen = false; char renameBuf[128] = "";
};
static SceneAddState g_sceneAdd;

// Put a just-created object where the user clicked: the pivot on the clicked point, lifted so a mesh rests ON the surface or the
// ground. UI pieces (they live under a Canvas and choose their own place) and anything already parented are left alone.
static void SceneAddPlace(EditorState& ed, GameObject* go, const oked::sceneadd::Placement& pl) {
    (void)ed;
    if (!go || !go->transform || go->transform->Parent() || IsUIElement(go) || go->GetComponent<Canvas>() || go->GetComponent<EventSystem>()) return;
    Transform* t = go->transform;
    if (pl.source == oked::sceneadd::PlaceSource::World2D) {
        t->SetPosition(Vec3{pl.pos.x, pl.pos.y, t->Position().z});
        return;
    }
    float lift = 0.0f;
    if (auto* mr = go->GetComponent<MeshRenderer>(); mr && !mr->DisplayMesh().vertices.empty()) {
        Vec3 lo, hi; mr->DisplayMesh().Bounds(lo, hi);
        lift = oked::sceneadd::RestOffsetY(pl.source, lo.y * std::fabs(t->LossyScale().y));
    }
    t->SetPosition(Vec3{pl.pos.x, pl.pos.y + lift, pl.pos.z});
}

static std::string SceneAddAssetsRoot() {
    namespace fs = std::filesystem;
    std::error_code ec;
    return (g_pickerProjectDir.empty() ? fs::absolute(".", ec) : fs::path(g_pickerProjectDir) / "Assets").string();   // the folder CollectProjectPrefabs lists
}

// Run one id of the menu or of the search list. Creating goes through the same functions the Hierarchy menu uses; the new object is
// then moved to the clicked spot. Every creator takes its own undo step first, and the move happens in the same frame, so one add = one step.
void SceneAddRun(EditorState& ed, const std::string& id, const std::string& label) {
    namespace sa = oked::sceneadd;
    SceneAddState& st = g_sceneAdd;
    GameObject* under = st.under.Get(ed.scene());
    GameObject* made = nullptr;
    const std::size_t before = ed.scene().Objects().size();
    if (id == sa::kIdEmpty || id == "empty") { HierEmptyAction(ed, "h.createempty"); made = ed.selected(); }
    else if (id == sa::kIdFocus) { if (under) { ed.Select(under); FocusSelected(ed); } }
    else if (id == sa::kIdRename) {
        if (under) {
            st.renameTarget.Set(under); st.renameOpen = true;
            std::strncpy(st.renameBuf, under->name.c_str(), sizeof(st.renameBuf) - 1);
            st.renameBuf[sizeof(st.renameBuf) - 1] = '\0';
        }
    }
    else if (id == sa::kIdDuplicate) { if (under) { if (!ed.IsSelected(under)) ed.Select(under); ed.DuplicateSelected(); ConsoleLog("Duplicated"); } }
    else if (id == sa::kIdCopy) { if (under) g_clipboard = SceneSerializer::SerializeObject(*under); }
    else if (id == sa::kIdDelete) { if (under) { if (!ed.IsSelected(under)) ed.Select(under); ed.DeleteSelected(); ConsoleLog("Deleted"); } }
    else if (id == sa::kIdPaste) {
        if (!g_clipboard.empty()) {
            ed.PushUndo();
            made = SceneSerializer::InstantiateFromText(ed.scene(), g_clipboard);
            if (made) { SceneAddPlace(ed, made, st.place); ed.Select(made); ed.dirty = true; }
        }
        return;
    }
    else if (!sa::PrefabPathFromId(id).empty()) {
        namespace fs = std::filesystem;
        const std::string path = (fs::path(SceneAddAssetsRoot()) / sa::PrefabPathFromId(id)).string();
        ed.PushUndo();
        std::string err;
        made = SceneSerializer::InstantiateFromFile(ed.scene(), path, &err);
        if (!made) ConsoleLog("Could not load the Object Template: " + err, 2);
        else { SceneAddPlace(ed, made, st.place); ed.Select(made); ed.dirty = true; ConsoleLog("Placed " + made->name); }
        return;
    }
    else if (id.rfind("mesh:", 0) == 0) made = CreatePrimitiveByName(ed, id.substr(5), label);
    else if (id == "light:directional") made = AddLightObject(ed, 0);
    else if (id == "light:point") made = AddLightObject(ed, 1);
    else if (id == "light:spot") made = AddLightObject(ed, 2);
    else if (id == "camera") { made = ed.CreateCamera(); ConsoleLog("Created Camera"); }
    else if (id == "audio:source") made = AddAudioSourceObject(ed);
    else if (id == "audio:music") made = AddMusicPlayerObject(ed);
    else if (id == "particles") made = AddParticleObject(ed);
    else if (id == "terrain") made = AddTerrainObject(ed);
    else if (id == "water") made = AddWaterObject(ed);
    else if (id == "character") made = AddCharacterObject(ed);
    else if (id == "player:controller") made = AddPlayerControllerObject(ed);
    else if (id == "2d:sprite") { made = ed.CreateSprite(); ConsoleLog("Created Sprite"); }
    else if (id == "2d:tilemap") made = AddTilemapObject(ed);
    if (made && ed.scene().Objects().size() > before) {
        SceneAddPlace(ed, made, st.place);
        ed.Select(made); ed.dirty = true;
        ed.Achievement("FIRST_OBJECT");
    }
}

static void SceneAddMenuTick(EditorState& ed, bool hovered, ImGuiIO& io, const SceneAddView& v) {
    namespace sa = oked::sceneadd;
    SceneAddState& st = g_sceneAdd;
    const bool blocked = ed.isPlaying() || g_meshEdit || g_wpPlace != nullptr;   // mesh edit mode has its own right-click tool menu
    const ImGuiPopupFlags anyPopup = ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel;
    if (hovered && !blocked && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !ImGui::IsPopupOpen(nullptr, anyPopup)) {
        st.pressing = true; st.pressPos = io.MousePos; st.pressTime = ImGui::GetTime();
    }
    if (st.pressing && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        st.pressing = false;
        const float secs = (float)(ImGui::GetTime() - st.pressTime);
        if (!blocked && sa::IsClick(io.MousePos.x - st.pressPos.x, io.MousePos.y - st.pressPos.y, secs)) {
            GameObject* under = nullptr;
            sa::Placement pl;
            if (v.is3D) {
                const float nx = 2.0f * (st.pressPos.x - v.canvasPos.x) / v.canvasSize.x - 1.0f;
                const float ny = 1.0f - 2.0f * (st.pressPos.y - v.canvasPos.y) / v.canvasSize.y;
                const Mat4 inv = v.vp.Inverse();
                const Vec3 p0 = inv.MultiplyPoint({nx, ny, -1.0f}), p1 = inv.MultiplyPoint({nx, ny, 1.0f});
                const Vec3 rd = (p1 - p0).Normalized();
                // The nearest thing under the cursor: a collider (physics ray) or a mesh's own box (so models without colliders are hit too).
                float bestT = 1e30f;
                RaycastHit3D rh = ed.scene().physics3D().Raycast(ed.scene(), p0, rd, 800.0f, nullptr);
                if (rh.hit) { bestT = Vec3::Dot(rh.point - p0, rd); under = rh.gameObject; }
                for (const auto& up : ed.scene().Objects()) {
                    GameObject* go = up.get();
                    auto* mr = go->GetComponent<MeshRenderer>();
                    if (!mr || !go->active || go->transient || mr->DisplayMesh().vertices.empty()) continue;
                    const Mat4 minv = go->transform->LocalToWorldMatrix().Inverse();
                    const Vec3 lo0 = minv.MultiplyPoint(p0), ld = minv.MultiplyVector(rd);
                    Vec3 blo, bhi; mr->DisplayMesh().Bounds(blo, bhi);
                    float t = 0.0f;
                    if (sa::RayBoxEntry({lo0.x, lo0.y, lo0.z}, {ld.x, ld.y, ld.z}, {blo.x, blo.y, blo.z}, {bhi.x, bhi.y, bhi.z}, t) && t < bestT) {
                        bestT = t; under = go;
                    }
                }
                const bool hit = under != nullptr && bestT < 1e29f;
                const Vec3 hp = p0 + rd * bestT;
                pl = sa::PlaceIn3D({{p0.x, p0.y, p0.z}, {rd.x, rd.y, rd.z}}, hit, {hp.x, hp.y, hp.z}, sa::kDefaultFallbackDistance);
            } else {
                const float wx = (st.pressPos.x - v.center.x) / v.scale + v.camPos.x;
                const float wy = -(st.pressPos.y - v.center.y) / v.scale + v.camPos.y;
                for (const auto& up : ed.scene().Objects()) {
                    GameObject* go = up.get();
                    auto* sr = go->GetComponent<SpriteRenderer>();
                    if (!sr || !go->active || go->transient) continue;
                    const Vec3 wp = go->transform->Position(), ls = go->transform->LossyScale();
                    const float hx = std::fabs(sr->size.x * ls.x * 0.5f), hy = std::fabs(sr->size.y * ls.y * 0.5f);
                    if (wx >= wp.x - hx && wx <= wp.x + hx && wy >= wp.y - hy && wy <= wp.y + hy) under = go;   // the last drawn wins
                }
                pl = sa::PlaceIn2D(wx, wy);
            }
            st.place = sa::SnapPlacement(pl, g_snapSize, g_snap);
            st.under.Set(under);
            if (under && !ed.IsSelected(under)) ed.Select(under);   // like the Hierarchy: right-click selects what it acts on
            st.query[0] = '\0'; st.sel = 0; st.focusSearch = true;
            st.prefabs = CollectProjectPrefabs();
            ImGui::OpenPopup("##sceneadd");
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) st.pressing = false;

    if (ImGui::BeginPopup("##sceneadd")) {
        GameObject* under = st.under.Get(ed.scene());
        sa::MenuState ms;
        ms.is2D = !v.is3D;
        ms.hasObjectUnder = under != nullptr;
        ms.underName = under ? under->name : std::string();
        ms.clipboardHasObject = !g_clipboard.empty();
        ms.prefabs = st.prefabs;
        ImGui::TextDisabled("Add here");
        ImGui::SetNextItemWidth(UiPx(230.0f));
        if (st.focusSearch) { ImGui::SetKeyboardFocusHere(); st.focusSearch = false; }
        if (ImGui::InputTextWithHint("##sceneaddsearch", "Search: type a name (cube, light, tree...)", st.query, sizeof(st.query))) st.sel = 0;
        const std::vector<sa::SearchItem> found = sa::Search(st.query, ms.is2D, st.prefabs);
        if (st.query[0] != '\0') {
            if (found.empty()) ImGui::TextDisabled("Nothing found. Try another word.");
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) st.sel = sa::MoveSelection(st.sel, +1, (int)found.size());
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))   st.sel = sa::MoveSelection(st.sel, -1, (int)found.size());
            st.sel = sa::MoveSelection(st.sel, 0, (int)found.size());
            const sa::SearchItem* chosen = nullptr;
            for (int i = 0; i < (int)found.size(); ++i) {
                ImGui::PushID(i);
                if (ImGui::Selectable(found[i].label.c_str(), i == st.sel)) chosen = &found[i];
                ImGui::SameLine(0, 12.0f);
                ImGui::TextDisabled("%s", found[i].group.c_str());
                ImGui::PopID();
            }
            if (!chosen && !found.empty() && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))) chosen = &found[st.sel];
            if (chosen) { SceneAddRun(ed, chosen->id, chosen->label); ImGui::CloseCurrentPopup(); }
        } else {
            ImGui::Separator();
            oked::menubar::Host h;
            h.run = [&ed](const oked::menubar::Entry& e) { SceneAddRun(ed, e.id, e.label); };
            h.slot = [&ed](const oked::menubar::Entry& e) {
                if (e.id.rfind("create.", 0) != 0) return;
                const std::size_t before = ed.scene().Objects().size();
                DrawCreateSlot(ed, e.id, nullptr);   // the Hierarchy's own create menu items
                if (ed.scene().Objects().size() > before && ed.selected()) SceneAddPlace(ed, ed.selected(), g_sceneAdd.place);
            };
            oked::menubar::DrawEntries(sa::BuildMenu(ms), h);
        }
        ImGui::EndPopup();
    }

    // Rename (from the menu): a small box in the middle of the view; Enter or OK renames, Escape cancels.
    if (st.renameOpen) { ImGui::OpenPopup("Rename Object##sceneadd"); st.renameOpen = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Rename Object##sceneadd", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        GameObject* target = st.renameTarget.Get(ed.scene());
        if (!target) { ImGui::TextUnformatted("That object is gone."); if (ImGui::Button("Close")) ImGui::CloseCurrentPopup(); }
        else {
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            const bool enter = ImGui::InputText("##sceneaddrename", st.renameBuf, sizeof(st.renameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::Spacing();
            if ((ImGui::Button("OK") || enter) && st.renameBuf[0] != '\0') {
                if (target->name != st.renameBuf) { ed.PushUndo("Rename"); target->name = st.renameBuf; ed.dirty = true; }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void DrawScene2D(EditorState& ed, ImDrawList* dl, ImVec2 canvasPos, ImVec2 canvasSize,
                 ImVec2 canvasEnd, bool hovered, ImGuiIO& io, bool gameView) {
    ImVec2 center(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + canvasSize.y * 0.5f);
    // The Game view frames through the scene's main camera (position + ortho
    // size); the Scene view uses the editor's free camera.
    Vec2  camPos = ed.cameraPos;
    float zoom   = ed.cameraZoom;
    if (gameView) {
        if (Camera* mc = SceneCamera(ed.scene())) {
            Vec3 cp = mc->RenderPosition();             // incl. shake + pixel snap
            camPos = {cp.x, cp.y};
            zoom = mc->EffectiveOrthoSize() * 2.0f;     // viewport world-height (after zoom)
        }
    }
    float scale = canvasSize.y / zoom;
    auto worldToScreen = [&](const Vec3& w) {
        return ImVec2(center.x + (w.x - camPos.x) * scale,
                      center.y - (w.y - camPos.y) * scale);
    };
    auto screenToWorld = [&](const ImVec2& s) {
        return Vec2((s.x - center.x) / scale + camPos.x,
                    -(s.y - center.y) / scale + camPos.y);
    };

    if (!gameView && hovered && io.MouseWheel != 0.0f && !io.KeyCtrl)  // Ctrl+Wheel = UI zoom
        ed.cameraZoom = Mathf::Clamp(ed.cameraZoom * (1.0f - io.MouseWheel * 0.1f), 2.0f, 200.0f);
    if (!gameView && hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
        ed.cameraPos.x -= io.MouseDelta.x / scale;
        ed.cameraPos.y += io.MouseDelta.y / scale;
    }

    dl->PushClipRect(canvasPos, canvasEnd, true);

    // Faint unit grid + world axes — Scene view only (the Game view is clean).
    if (!gameView) {
        float halfH = zoom * 0.5f;
        float halfW = halfH * (canvasSize.x / canvasSize.y);
        int x0 = (int)Mathf::Floor(camPos.x - halfW);
        int x1 = (int)Mathf::Ceil(camPos.x + halfW);
        int y0 = (int)Mathf::Floor(camPos.y - halfH);
        int y1 = (int)Mathf::Ceil(camPos.y + halfH);
        ImU32 grid = IM_COL32(40, 40, 52, 255);
        if (x1 - x0 < 200) // avoid drawing thousands of lines when zoomed way out
            for (int x = x0; x <= x1; ++x)
                dl->AddLine(worldToScreen({(float)x, (float)y0, 0}),
                            worldToScreen({(float)x, (float)y1, 0}), grid);
        if (y1 - y0 < 200)
            for (int y = y0; y <= y1; ++y)
                dl->AddLine(worldToScreen({(float)x0, (float)y, 0}),
                            worldToScreen({(float)x1, (float)y, 0}), grid);
        dl->AddLine(worldToScreen({-1000, 0, 0}), worldToScreen({1000, 0, 0}), IM_COL32(120, 60, 60, 255));
        dl->AddLine(worldToScreen({0, -1000, 0}), worldToScreen({0, 1000, 0}), IM_COL32(60, 120, 60, 255));
    }

    const auto& objs = ed.scene().Objects();
    // Draw sprites back-to-front by Sort Order (scene order breaks ties), so the
    // editor preview layers them the same way the built game does.
    {
        // Fetch each SpriteRenderer ONCE (GetComponent is a dynamic_cast scan) and
        // sort precomputed keys, instead of two component lookups per comparison.
        struct SpriteEnt { long long key; SpriteRenderer* sr; GameObject* go; };
        std::vector<SpriteEnt> sprites;
        for (const auto& up : objs)
            if (up->active) if (auto* s = up->GetComponent<SpriteRenderer>())
                sprites.push_back({s->SortKey(), s, up.get()});
        std::stable_sort(sprites.begin(), sprites.end(),
                         [](const SpriteEnt& x, const SpriteEnt& y) { return x.key < y.key; });
        for (const SpriteEnt& ent : sprites) {
            SpriteRenderer* sr = ent.sr; GameObject* go = ent.go;
            Vec3 wp = go->transform->Position();
            Vec3 ls = go->transform->LossyScale();
            float hxw = sr->size.x * ls.x * 0.5f;   // world half-extents
            float hyw = sr->size.y * ls.y * 0.5f;
            ImVec2 c = worldToScreen(wp);
            // Rotate the quad by the sprite's Z rotation (screen Y is down, so world
            // CCW maps through the worldToScreen Y-flip automatically below).
            float ang = go->transform->Rotation().ToEuler().z * Mathf::Deg2Rad;
            float ca = Mathf::Cos(ang), sa = Mathf::Sin(ang);
            auto corner = [&](float sx, float sy) {
                float ox = sx * hxw, oy = sy * hyw;                 // world-space offset
                float rx = ox * ca - oy * sa, ry = ox * sa + oy * ca; // rotate
                return ImVec2(c.x + rx * scale, c.y - ry * scale);   // to screen (Y flip)
            };
            ImVec2 pTL = corner(-1, 1), pTR = corner(1, 1), pBR = corner(1, -1), pBL = corner(-1, -1);
            // Atlas sub-rect + flips (so SpriteAnimator frames and facing preview live).
            float u0 = sr->uvMin.x, v0 = sr->uvMin.y, u1 = sr->uvMax.x, v1 = sr->uvMax.y;
            if (sr->flipX) std::swap(u0, u1);
            if (sr->flipY) std::swap(v0, v1);
            okay::ui2d::Tex stex = sr->texture.empty() ? nullptr : GetThumb(sr->texture);
            if (stex) okay::pb::SetTextureLinear(g_sdlRenderer, stex, sr->texFilter != SpriteRenderer::TexFilter::Pixel);
            ImU32 col = ToColor(sr->color);
            if (stex) dl->AddImageQuad((ImTextureID)stex, pTL, pTR, pBR, pBL,
                                       ImVec2(u0, v0), ImVec2(u1, v0), ImVec2(u1, v1), ImVec2(u0, v1), col);
            else      dl->AddQuadFilled(pTL, pTR, pBR, pBL, col);
            if (!gameView && go == ed.selected())
                dl->AddQuad(pTL, pTR, pBR, pBL, IM_COL32(255, 200, 0, 255), 2.0f);
        }
    }

    // Tilemaps: filled cells, color keyed by tile id.
    for (const auto& up : objs) {
        auto* tm = up->GetComponent<Tilemap>();
        if (!tm || !up->active || UIHidden(up.get())) continue;
        float half = tm->tileSize * 0.5f * scale;
        for (int y = 0; y < tm->Height(); ++y)
            for (int x = 0; x < tm->Width(); ++x) {
                int id = tm->GetTile(x, y);
                if (id == 0) continue;
                ImVec2 cc = worldToScreen(tm->CellToWorld(x, y));
                ImU32 col = IM_COL32(60 + (id * 70) % 196, 60 + (id * 130) % 196,
                                     80 + (id * 50) % 176, 255);
                dl->AddRectFilled(ImVec2(cc.x - half, cc.y - half),
                                  ImVec2(cc.x + half, cc.y + half), col);
            }
    }

    // Particles: filled circles (move during Play).
    for (const auto& up : objs) {
        auto* ps = up->GetComponent<ParticleSystem>();
        if (!ps || !up->active || UIHidden(up.get())) continue;
        for (const auto& p : ps->Particles()) {
            if (!p.alive) continue;
            ImVec2 sp = worldToScreen(p.position);
            dl->AddCircleFilled(sp, Mathf::Max(1.0f, p.size * scale * 0.5f), ToColor(p.color));
        }
    }
    // Lines and trails, on the same mapping as the sprites.
    DrawLinesAndTrails(ed, dl, LineView2D(Vec3{camPos, 0.0f}, scale, canvasSize.x, canvasSize.y), Vec3{camPos, -1000.0f},
                       canvasPos, canvasEnd, nullptr, ~0, nullptr);

    // World-anchored text (screen-space text is drawn by the shared UI overlay).
    for (const auto& up : objs) {
        auto* tr = up->GetComponent<TextRenderer>();
        if (!tr || !up->active || tr->screenSpace) continue;
        ImU32 col = ToColor(tr->color);
        ImU32 sh = ToColor(tr->shadowColor);
        ImVec2 o = worldToScreen(up->transform->Position());
        float px = tr->EffectivePixelSize() * scale;
        okay::TtfFont* fnt = tr->Font();
        if (tr->richText && okay::RichTextHasTags(tr->text)) {
            // Rich text (colour, bold, italic, size tags): each run in its own style, placed one after the other,
            // as the player draws it (ui2d::DrawWorldText). The 8x8 line advance; a line is as tall as the largest
            // size on it, and every run sits on its line's bottom (okay::RichLineScales).
            const okay::RichText rt = okay::ParseRichText(tr->text);
            const float glyphH = (float)okay::Font8x8::Height;
            const std::vector<float> lineScale = okay::RichLineScales(rt.plain, rt.styles);
            std::vector<float> lineTop(lineScale.size() + 1, 0.0f);   // the top of each line below the text's top, in screen px
            for (std::size_t k = 0; k < lineScale.size(); ++k) lineTop[k + 1] = lineTop[k] + okay::RichLineAdvance((glyphH + 1.0f) * px, 0.0f, lineScale[k]);
            int curLine = -1; float cx = o.x;
            for (const okay::RichRun& run : okay::RichTextRuns(rt)) {
                if (run.line != curLine) { curLine = run.line; cx = o.x + ui2d::UITextW(run.before, px); }
                const float s = run.style.size > 0.0f ? run.style.size : 1.0f, rpx = px * s;
                const float ry = o.y + lineTop[(std::size_t)run.line] + (run.lineScale - s) * glyphH * px;
                ImU32 rc = col;
                if (run.style.hasColor) rc = IM_COL32(run.style.r, run.style.g, run.style.b, (int)(run.style.a * tr->color.a));
                const bool it = tr->italic || run.style.italic;
                if (tr->shadow) DrawBitmapText(dl, run.text, cx + tr->shadowOffset.x * px, ry + tr->shadowOffset.y * px, rpx, sh, 0, 0, it, false, 0, fnt);
                DrawBitmapText(dl, run.text, cx, ry, rpx, rc, 0, 0, it, false, 0, fnt);
                if (tr->bold || run.style.bold) DrawBitmapText(dl, run.text, cx + (fnt ? 1.0f : rpx), ry, rpx, rc, 0, 0, it, false, 0, fnt);
                cx += ui2d::UITextW(run.text, rpx);
            }
            continue;
        }
        if (tr->shadow)
            DrawBitmapText(dl, tr->text, o.x + tr->shadowOffset.x * px,
                           o.y + tr->shadowOffset.y * px, px, sh, 0, 0, false, false, 0, fnt);
        DrawBitmapText(dl, tr->text, o.x, o.y, px, col, 0, 0, false, false, 0, fnt);
        if (tr->bold) DrawBitmapText(dl, tr->text, o.x + (fnt ? 1.0f : px), o.y, px, col, 0, 0, false, false, 0, fnt);  // faux-bold
    }

    // 2D collider wireframes, Scene view only.
    if (!gameView && g_showColliders) {
        const ImU32 cg = IM_COL32(90, 230, 120, 255);
        for (const auto& up : objs) {
            if (!up->active) continue;
            if (auto* bc = up->GetComponent<BoxCollider2D>()) {
                Vec2 c = bc->WorldCenter(), h = bc->HalfExtents();
                ImVec2 a = worldToScreen(Vec3{c.x - h.x, c.y - h.y, 0});
                ImVec2 b = worldToScreen(Vec3{c.x + h.x, c.y + h.y, 0});
                dl->AddRect(a, b, cg, 0, 0, 1.5f);
            }
            if (auto* cc = up->GetComponent<CircleCollider2D>())
                dl->AddCircle(worldToScreen(Vec3{cc->WorldCenter(), 0}),
                              cc->WorldRadius() * scale, cg, 28, 1.5f);
            if (auto* cap = up->GetComponent<CapsuleCollider2D>()) {
                Vec2 s0, s1; cap->Segment(s0, s1); float r = cap->WorldRadius();
                dl->AddCircle(worldToScreen(Vec3{s0, 0}), r * scale, cg, 20, 1.5f);
                dl->AddCircle(worldToScreen(Vec3{s1, 0}), r * scale, cg, 20, 1.5f);
                Vec2 n = (cap->direction == CapsuleCollider2D::Direction::Vertical)
                       ? Vec2{r, 0} : Vec2{0, r};
                dl->AddLine(worldToScreen(Vec3{s0 + n, 0}), worldToScreen(Vec3{s1 + n, 0}), cg, 1.5f);
                dl->AddLine(worldToScreen(Vec3{s0 - n, 0}), worldToScreen(Vec3{s1 - n, 0}), cg, 1.5f);
            }
            if (auto* poly = dynamic_cast<PolyShapeCollider2D*>(up->GetComponent<EdgeCollider2D>()
                                ? (Collider2D*)up->GetComponent<EdgeCollider2D>()
                                : (Collider2D*)up->GetComponent<PolygonCollider2D>())) {
                std::vector<Vec2> wp = poly->WorldPoints();
                std::size_t segs = poly->closedLoop() ? wp.size() : (wp.size() > 0 ? wp.size() - 1 : 0);
                for (std::size_t i = 0; i < segs; ++i)
                    dl->AddLine(worldToScreen(Vec3{wp[i], 0}),
                                worldToScreen(Vec3{wp[(i + 1) % wp.size()], 0}), cg, 1.5f);
                for (const Vec2& v : wp)
                    dl->AddCircleFilled(worldToScreen(Vec3{v, 0}), 2.5f, cg);
            }
        }
    }

    // Physics debug view (Scene AND Game view): 2D colliders (green solid, blue
    // trigger), this frame's contacts (red dot + normal) and rays cast by scripts.
    if (g_physDebug) {
        auto P = [&](const Vec2& p) { return worldToScreen(Vec3{p, 0}); };
        for (const auto& up : objs) {
            if (!up->active) continue;
            for (Collider2D* col : up->GetComponents<Collider2D>()) {
                if (!col->enabled) continue;
                ImU32 cc = col->isTrigger ? IM_COL32(90, 170, 255, 230) : IM_COL32(90, 230, 120, 230);
                if (auto* bx = dynamic_cast<BoxCollider2D*>(col)) {   // oriented box
                    Vec2 c = bx->WorldCenter(), h = bx->HalfExtents();
                    float a = bx->WorldAngle(), ca = Mathf::Cos(a), sa = Mathf::Sin(a);
                    Vec2 ax{ca * h.x, sa * h.x}, ay{-sa * h.y, ca * h.y};
                    ImVec2 q[4] = {P(c - ax - ay), P(c + ax - ay), P(c + ax + ay), P(c - ax + ay)};
                    dl->AddPolyline(q, 4, cc, ImDrawFlags_Closed, 1.5f);
                } else if (auto* ci = dynamic_cast<CircleCollider2D*>(col)) {
                    dl->AddCircle(P(ci->WorldCenter()), ci->WorldRadius() * scale, cc, 28, 1.5f);
                } else if (auto* cap = dynamic_cast<CapsuleCollider2D*>(col)) {
                    Vec2 s0, s1; cap->Segment(s0, s1); float r = cap->WorldRadius();
                    dl->AddCircle(P(s0), r * scale, cc, 20, 1.5f);
                    dl->AddCircle(P(s1), r * scale, cc, 20, 1.5f);
                } else if (auto* poly = dynamic_cast<PolyShapeCollider2D*>(col)) {
                    std::vector<Vec2> wp = poly->WorldPoints();
                    std::size_t segs = poly->closedLoop() ? wp.size() : (wp.empty() ? 0 : wp.size() - 1);
                    for (std::size_t i = 0; i < segs; ++i) dl->AddLine(P(wp[i]), P(wp[(i + 1) % wp.size()]), cc, 1.5f);
                }
            }
        }
        for (const PhysicsDebugContact2D& ct : ed.scene().physics().DebugContacts()) {
            ImU32 kc = ct.trigger ? IM_COL32(90, 170, 255, 255) : IM_COL32(255, 80, 70, 255);
            dl->AddLine(P(ct.point), P(ct.point + ct.normal * 0.5f), kc, 2.0f);
            dl->AddCircleFilled(P(ct.point), 3.5f, kc);
        }
        for (const PhysicsDebugRay2D& r : ed.scene().physics().DebugRays()) {
            if (r.hit) {
                dl->AddLine(P(r.from), P(r.point), IM_COL32(80, 230, 120, 255), 2.0f);
                dl->AddLine(P(r.point), P(r.point + r.normal * 0.4f), IM_COL32(255, 255, 255, 230), 1.5f);
                if (r.radius > 0.0f) dl->AddCircle(P(r.point + r.normal * r.radius), r.radius * scale, IM_COL32(80, 230, 120, 200), 20, 1.25f);
                dl->AddCircleFilled(P(r.point), 3.5f, IM_COL32(80, 230, 120, 255));
            } else {
                dl->AddLine(P(r.from), P(r.to), IM_COL32(255, 210, 80, 220), 1.5f);
            }
        }
    }

    // In-world UI projector for this (2D ortho) view, so world-space canvases sit on
    // their objects while editing. (Same helper EditUIWidgets used, so pick/drag and
    // rendering agree.)
    SetEditorWorldUIProjector(ed, canvasSize, /*view3D=*/false, gameView);

    // Screen-space UI (text, images, panels, bars, sliders, toggles, buttons).
    // UI lives in its OWN section — the dedicated UI Only mode / UI tab — never mixed
    // into the 3D or 2D scene while you edit world objects. So the Scene view never
    // overlays the Canvas; only the Game view (what the player sees) draws UI here.
    if (gameView || (g_showUIOverlay && !g_uiOnlyMode)) DrawUIOverlay(ed, dl, canvasPos, canvasSize, gameView);

    // Transform gizmo at the selection, reflecting the active tool (Move/Rotate/Scale).
    if (!gameView && ed.selected() && !IsUIElement(ed.selected())) {
        ImVec2 g = worldToScreen(ed.selected()->transform->Position());
        if (g_tool == Tool::Move) {
            dl->AddLine(g, ImVec2(g.x + 36, g.y), IM_COL32(230, 70, 70, 255), 2.0f);   // +X red
            dl->AddTriangleFilled(ImVec2(g.x + 36, g.y - 4), ImVec2(g.x + 36, g.y + 4),
                                  ImVec2(g.x + 44, g.y), IM_COL32(230, 70, 70, 255));
            dl->AddLine(g, ImVec2(g.x, g.y - 36), IM_COL32(80, 210, 90, 255), 2.0f);   // +Y green
            dl->AddTriangleFilled(ImVec2(g.x - 4, g.y - 36), ImVec2(g.x + 4, g.y - 36),
                                  ImVec2(g.x, g.y - 44), IM_COL32(80, 210, 90, 255));
        } else if (g_tool == Tool::Rotate) {
            dl->AddCircle(g, 34.0f, IM_COL32(90, 170, 240, 255), 32, 2.0f);
        } else { // Scale — axis lines capped with square handles
            dl->AddLine(g, ImVec2(g.x + 36, g.y), IM_COL32(230, 70, 70, 255), 2.0f);
            dl->AddRectFilled(ImVec2(g.x + 32, g.y - 4), ImVec2(g.x + 40, g.y + 4), IM_COL32(230, 70, 70, 255));
            dl->AddLine(g, ImVec2(g.x, g.y - 36), IM_COL32(80, 210, 90, 255), 2.0f);
            dl->AddRectFilled(ImVec2(g.x - 4, g.y - 40), ImVec2(g.x + 4, g.y - 32), IM_COL32(80, 210, 90, 255));
        }
    }

    // Resize handles for a selected 2D sprite: drag a corner/edge to change its
    // Size (the same 8-handle affordance UI widgets have, which sprites lacked).
    if (!gameView && ed.selected() && !IsUIElement(ed.selected())) {
        if (auto* sr = ed.selected()->GetComponent<SpriteRenderer>()) {
            Vec3 c = ed.selected()->transform->Position();
            Vec3 ls = ed.selected()->transform->LossyScale();
            float hx = sr->size.x * ls.x * 0.5f, hy = sr->size.y * ls.y * 0.5f;
            ImVec2 a = worldToScreen(Vec3{c.x - hx, c.y + hy, 0.0f});   // top-left (screen)
            ImVec2 b = worldToScreen(Vec3{c.x + hx, c.y - hy, 0.0f});   // bottom-right
            dl->AddRect(a, b, IM_COL32(255, 200, 0, 200), 0.0f, 0, 1.5f);
            ImVec2 h[8]; UIHandlePositions(a, b, h);
            for (int i = 0; i < 8; ++i)
                dl->AddRectFilled(ImVec2(h[i].x - 4, h[i].y - 4),
                                  ImVec2(h[i].x + 4, h[i].y + 4), IM_COL32(255, 200, 0, 255));
        }
    }

    dl->PopClipRect();

    if (gameView) return;   // the Game view is non-interactive

    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) g_spriteHandle = -1;

    if (hovered && !g_uiHandled && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        // A resize handle on the selected sprite takes priority over (re)selection.
        g_spriteHandle = -1;
        if (ed.selected() && !IsUIElement(ed.selected())) {
            if (auto* sr = ed.selected()->GetComponent<SpriteRenderer>()) {
                Vec3 c = ed.selected()->transform->Position();
                Vec3 ls = ed.selected()->transform->LossyScale();
                float hx = sr->size.x * ls.x * 0.5f, hy = sr->size.y * ls.y * 0.5f;
                ImVec2 a = worldToScreen(Vec3{c.x - hx, c.y + hy, 0.0f});
                ImVec2 b = worldToScreen(Vec3{c.x + hx, c.y - hy, 0.0f});
                ImVec2 h[8]; UIHandlePositions(a, b, h);
                for (int i = 0; i < 8; ++i) {
                    float dx = io.MousePos.x - h[i].x, dy = io.MousePos.y - h[i].y;
                    if (dx * dx + dy * dy <= 9.0f * 9.0f) { ed.PushUndo(); g_spriteHandle = i; break; }
                }
            }
        }
        if (g_spriteHandle < 0) {                       // no handle grabbed -> pick a sprite
            Vec2 world = screenToWorld(io.MousePos);
            GameObject* hit = nullptr;
            for (const auto& up : objs) {
                GameObject* go = up.get();
                auto* sr = go->GetComponent<SpriteRenderer>();
                if (!sr || !go->active || go->editorLocked) continue;   // locked: Hierarchy-only selection
                Vec3 wp = go->transform->Position();
                Vec3 ls = go->transform->LossyScale();
                float hx = sr->size.x * ls.x * 0.5f, hy = sr->size.y * ls.y * 0.5f;
                if (world.x >= wp.x - hx && world.x <= wp.x + hx &&
                    world.y >= wp.y - hy && world.y <= wp.y + hy)
                    hit = go;
            }
            ed.Select(hit);
        }
    }
    // Dragging a sprite resize handle changes its Size (opposite edge stays put).
    if (g_spriteHandle >= 0 && ed.selected() &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        Transform* t = ed.selected()->transform;
        if (auto* sr = ed.selected()->GetComponent<SpriteRenderer>()) {
            Vec3 ls = t->LossyScale();
            if (Mathf::Abs(ls.x) < 1e-4f) ls.x = 1.0f;
            if (Mathf::Abs(ls.y) < 1e-4f) ls.y = 1.0f;
            Vec3 c = t->Position();
            float hx = sr->size.x * ls.x * 0.5f, hy = sr->size.y * ls.y * 0.5f;
            float left = c.x - hx, right = c.x + hx, bottom = c.y - hy, top = c.y + hy;
            Vec2 mw = screenToWorld(io.MousePos);
            bool L = (g_spriteHandle == 0 || g_spriteHandle == 6 || g_spriteHandle == 7);
            bool R = (g_spriteHandle == 2 || g_spriteHandle == 3 || g_spriteHandle == 4);
            bool T = (g_spriteHandle == 0 || g_spriteHandle == 1 || g_spriteHandle == 2);
            bool B = (g_spriteHandle == 4 || g_spriteHandle == 5 || g_spriteHandle == 6);
            if (L) left   = Mathf::Min(mw.x, right - 0.01f);
            if (R) right  = Mathf::Max(mw.x, left + 0.01f);
            if (T) top    = Mathf::Max(mw.y, bottom + 0.01f);
            if (B) bottom = Mathf::Min(mw.y, top - 0.01f);
            sr->size.x = (right - left) / ls.x;
            sr->size.y = (top - bottom) / ls.y;
            t->localPosition.x += (left + right) * 0.5f - c.x;   // keep the opposite edge fixed
            t->localPosition.y += (bottom + top) * 0.5f - c.y;
            ed.dirty = true;
        }
    }
    // The name chip is a drag source for visual-script slots. Draw it before the
    // move drag so grabbing the name doesn't also slide the object.
    if (!gameView && ed.selected() && ed.selected()->transform)
        SceneObjectDragChip(ed.selected(), worldToScreen(ed.selected()->transform->Position()));
    // Selecting and dragging work in Play too.
    // Skipped while a UI widget or a sprite handle is being dragged.
    if (g_spriteHandle < 0 && ed.selected() && hovered && !g_uiHandled &&
        SceneRefDrag() != ed.selected() &&
        !IsUIElement(ed.selected()) &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        Transform* t = ed.selected()->transform;
        if (g_tool == Tool::Move) {
            Vec3& lp = t->localPosition;
            // Accumulate the true cursor position; snap only the output so slow,
            // sub-grid drags still track the mouse and snap crisply at grid lines.
            if (!g_dragRawValid) { g_dragRawPos = lp; g_dragRawValid = true; }
            g_dragRawPos.x += io.MouseDelta.x / scale;
            g_dragRawPos.y -= io.MouseDelta.y / scale;
            if ((g_snap || io.KeyCtrl) && g_snapSize > 0.0f) {
                lp.x = Mathf::Round(g_dragRawPos.x / g_snapSize) * g_snapSize;
                lp.y = Mathf::Round(g_dragRawPos.y / g_snapSize) * g_snapSize;
            } else {
                lp.x = g_dragRawPos.x;
                lp.y = g_dragRawPos.y;
            }
        } else if (g_tool == Tool::Rotate) {
            t->Rotate({0, 0, -io.MouseDelta.x * 0.5f});      // drag X to spin about Z
        } else { // Scale (uniform; horizontal drag grows/shrinks)
            float k = 1.0f + io.MouseDelta.x * 0.01f;
            t->localScale = t->localScale * k;
        }
        ed.dirty = true;
    }
    // End of a 2D transform drag: drop the raw accumulator so the next drag reseeds.
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_dragRawValid = false;
    {   // right-click (a click, not a drag, which pans) opens the "add here" menu
        SceneAddView av; av.is3D = false; av.canvasPos = canvasPos; av.canvasSize = canvasSize;
        av.center = center; av.camPos = camPos; av.scale = scale;
        SceneAddMenuTick(ed, hovered, io, av);
    }
}

// ---- Scene view overlays: stats line, camera readout, name labels -------------------------------
// The placement maths is in EditorLayoutMath.hpp (tested); this is the drawing side.
namespace {
using okay::edlayout::Rc;
using okay::edlayout::Pt;
} // namespace
// Text that stays readable on any background: a 1px dark outline round it, drawn at `alpha`.
void DrawOutlinedText(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text, float alpha, float scale) {
    const ImU32 shadow = IM_COL32(8, 10, 14, (int)(235.0f * alpha));
    ImU32 c = col;
    c = (c & 0x00FFFFFFu) | ((ImU32)((float)((c >> 24) & 0xFF) * alpha) << 24);
    ImFont* f = ImGui::GetFont();
    const float fs = ImGui::GetFontSize() * scale;
    static const float kOff[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (auto& o : kOff) dl->AddText(f, fs, ImVec2(pos.x + o[0], pos.y + o[1]), shadow, text);
    dl->AddText(f, fs, pos, c, text);
}
namespace {
// Where the Object / Edit mode pills sit (top centre of the view, while a mesh is selected); empty otherwise.
Rc ModePillsRect(const EditorState& ed, ImVec2 canvasPos, ImVec2 canvasSize) {
    if (!ed.selected() || !ed.selected()->GetComponent<MeshRenderer>()) return Rc{};
    static const char* kLabels[5] = {"Object", "Edit", "Vertex", "Edge", "Face"};
    const int n = (g_meshEdit && g_meshEditObj == ed.selected()) ? 5 : 2;
    float total = n > 2 ? 10.0f : 0.0f;
    for (int i = 0; i < n; ++i) total += ImGui::CalcTextSize(kLabels[i]).x + 18.0f + 4.0f;
    return okay::edlayout::MakeRc(canvasPos.x + (canvasSize.x - total) * 0.5f - 2.0f, canvasPos.y + 6.0f, total + 4.0f, ImGui::GetTextLineHeight() + 12.0f);
}
// "Cube | 3D | 5 objects | 25 FPS": the line at the top left of the Scene view. In a narrow view it gives up the
// selected name, then the object count, rather than run under the mode pills.
} // namespace
Rc SceneStatsLineRect(ImVec2 canvasPos, ImVec2 canvasSize, const std::string& text);
std::string SceneStatsLineText(const EditorState& ed, ImVec2 canvasPos, ImVec2 canvasSize) {
    char buf[200];
    const char* mode = ed.view3D ? "3D" : "2D";
    const Rc pills = ModePillsRect(ed, canvasPos, canvasSize);
    const Rc canvasRc{canvasPos.x, canvasPos.y, canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y};
    std::string best;
    for (int v = 0; v < 3; ++v) {
        if (v == 0) std::snprintf(buf, sizeof(buf), "%s  |  %d objects  |  %.0f FPS%s%s", mode, (int)ed.scene().Objects().size(), ImGui::GetIO().Framerate,
                                  ed.selected() ? "  |  " : "", ed.selected() ? ed.selected()->name.c_str() : "");
        else if (v == 1) std::snprintf(buf, sizeof(buf), "%s  |  %d objects  |  %.0f FPS", mode, (int)ed.scene().Objects().size(), ImGui::GetIO().Framerate);
        else std::snprintf(buf, sizeof(buf), "%.0f FPS", ImGui::GetIO().Framerate);
        best = buf;
        const Rc r = SceneStatsLineRect(canvasPos, canvasSize, best);
        if (r.x1 <= canvasRc.x1 && !okay::edlayout::Overlaps(r, pills)) break;
    }
    return best;
}
// Where that line sits (the camera readout and the labels keep clear of it): the top left, or the bottom left when
// the scene's own UI text is drawn at the top left (it used to be drawn straight over an example's instructions).
Rc SceneStatsLineRect(ImVec2 canvasPos, ImVec2 canvasSize, const std::string& text) {
    const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
    const Rc canvasRc{canvasPos.x, canvasPos.y, canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y};
    static const std::vector<Rc> kNone;
    const bool fresh = g_sceneUIRects.canvas.x == canvasPos.x && g_sceneUIRects.canvas.y == canvasPos.y &&
                       ImGui::GetFrameCount() - g_sceneUIRects.frame <= 1;
    return okay::edlayout::PlaceStatsLine(canvasRc, Pt{ts.x + 12.0f, ts.y + 6.0f}, 4.0f, 3.0f, 6.0f, fresh ? g_sceneUIRects.rects : kNone);
}
namespace {
// A name that wants a spot near a point of the Scene view; placed together once per frame.
struct SceneLabel { ImVec2 anchor; std::string text; ImU32 col; float keepOut; int priority; bool selected; ImVec2 size{0, 0}; };
// The camera inset's footprint (bottom right, with its caption), for things that must not cover it.
Rc CameraPreviewRect(ImVec2 canvasSize, ImVec2 canvasEnd) {
    const float pw = Mathf::Clamp(canvasSize.x * 0.28f, 140.0f, 320.0f), ph = pw * 9.0f / 16.0f;
    return okay::edlayout::MakeRc(canvasEnd.x - pw - 10, canvasEnd.y - ph - 28, pw, ph + 28);
}

// ---- Light and camera gizmos: the engine's components turned into editor/SceneGizmos.hpp inputs, and handle drags
// written back. A Light shines along +Z; a Camera looks down -Z of its eye matrix (which adds the dutch roll).
oked::gizmo::Frame LightGizmoFrame(const Transform& t) {
    oked::gizmo::Frame f;
    f.pos = t.Position(); f.right = t.Right().Normalized(); f.up = t.Up().Normalized(); f.fwd = t.Forward().Normalized();
    return f;
}
oked::gizmo::LightShape LightGizmoShape(const Light& l) {
    oked::gizmo::LightShape s;
    s.kind = (oked::gizmo::LightKind)(int)l.type;
    s.range = l.range; s.spotAngleDeg = l.spotAngle; s.spotSoftness = l.spotSoftness;
    s.areaW = l.areaWidth; s.areaH = l.areaHeight;
    return s;
}
oked::gizmo::Frame CameraGizmoFrame(const Camera& c) {
    const Mat4 m = c.EyeMatrix();
    oked::gizmo::Frame f;
    f.pos = m.MultiplyPoint(Vec3{0, 0, 0});
    f.right = m.MultiplyVector(Vec3{1, 0, 0}).Normalized();
    f.up = m.MultiplyVector(Vec3{0, 1, 0}).Normalized();
    f.fwd = m.MultiplyVector(Vec3{0, 0, -1}).Normalized();
    return f;
}
oked::gizmo::Lens CameraGizmoLens(const Camera& c) {
    oked::gizmo::Lens l;
    l.ortho = c.projection == Camera::Projection::Orthographic;
    l.aspect = c.viewportAspect > 0.05f ? c.viewportAspect : 16.0f / 9.0f;   // the aspect it last drew at (16:9 before that)
    l.vfovDeg = c.VerticalFovDegrees(l.aspect);
    l.orthoHalf = c.EffectiveOrthoSize();
    l.nearClip = c.nearClip; l.farClip = c.farClip;
    return l;
}
oked::gizmo::Values LightCamValues(GameObject* go) {
    oked::gizmo::Values v;
    if (auto* l = go ? go->GetComponent<Light>() : nullptr) {
        v.range = l->range; v.spotAngleDeg = l->spotAngle; v.spotSoftness = l->spotSoftness;
        v.areaW = l->areaWidth; v.areaH = l->areaHeight;
    }
    if (auto* c = go ? go->GetComponent<Camera>() : nullptr) {
        const oked::gizmo::Lens l = CameraGizmoLens(*c);
        v.vfovDeg = l.vfovDeg; v.orthoHalf = l.orthoHalf; v.nearClip = c->nearClip; v.farClip = c->farClip;
    }
    return v;
}
// Write the value handle `k` owns back to the component. The lens goes back into the field the camera really uses:
// the focal length for a physical camera, else the field of view (horizontal when that option is on), with zoom undone.
void ApplyLightCamHandle(GameObject* go, oked::gizmo::HandleKind k, const oked::gizmo::Values& v) {
    using HK = oked::gizmo::HandleKind;
    if (auto* l = go->GetComponent<Light>()) {
        switch (k) {
        case HK::Range: l->range = v.range; break;
        case HK::SpotOuter: l->spotAngle = v.spotAngleDeg; break;
        case HK::SpotInner: l->spotSoftness = v.spotSoftness; break;
        case HK::AreaWidth: l->areaWidth = v.areaW; break;
        case HK::AreaHeight: l->areaHeight = v.areaH; break;
        default: break;
        }
    }
    if (auto* c = go->GetComponent<Camera>()) {
        switch (k) {
        case HK::CamFov:
            if (c->physicalCamera && c->focalLength > 1e-3f) c->focalLength = oked::gizmo::FocalLengthFromVertical(v.vfovDeg, c->zoom, c->sensorHeight);
            else c->fieldOfView = oked::gizmo::FieldOfViewFromVertical(v.vfovDeg, c->zoom, c->fovAxisHorizontal, CameraGizmoLens(*c).aspect);
            break;
        case HK::CamOrthoSize: c->orthographicSize = v.orthoHalf * (c->zoom > 0.01f ? c->zoom : 0.01f); break;
        case HK::CamNear: c->nearClip = v.nearClip; break;
        case HK::CamFar: c->farClip = v.farClip; break;
        default: break;
        }
    }
}
// The label shown next to a handle while it is hovered or dragged.
std::string LightCamHandleLabel(GameObject* go, oked::gizmo::HandleKind k) {
    using HK = oked::gizmo::HandleKind;
    char b[96] = {0};
    const Light* l = go->GetComponent<Light>();
    const Camera* c = go->GetComponent<Camera>();
    switch (k) {
    case HK::Range: if (l) std::snprintf(b, sizeof(b), "Range %.2f m", l->range); break;
    case HK::SpotOuter: if (l) std::snprintf(b, sizeof(b), "Spot angle %.1f deg", l->spotAngle); break;
    case HK::SpotInner: if (l) std::snprintf(b, sizeof(b), "Inner %.1f deg (softness %.2f)",
                                            oked::gizmo::Rad2Deg(oked::gizmo::SpotInnerHalf(l->spotAngle, l->spotSoftness)) * 2.0f, l->spotSoftness); break;
    case HK::AreaWidth: if (l) std::snprintf(b, sizeof(b), "Width %.2f m", l->areaWidth); break;
    case HK::AreaHeight: if (l) std::snprintf(b, sizeof(b), "Height %.2f m", l->areaHeight); break;
    case HK::CamFov:
        if (c && c->physicalCamera) std::snprintf(b, sizeof(b), "Focal length %.1f mm", c->focalLength);
        else if (c) std::snprintf(b, sizeof(b), "%s %.1f deg", c->fovAxisHorizontal ? "Horizontal FOV" : "FOV", c->fieldOfView);
        break;
    case HK::CamOrthoSize: if (c) std::snprintf(b, sizeof(b), "Size %.2f", c->orthographicSize); break;
    case HK::CamNear: if (c) std::snprintf(b, sizeof(b), "Near %.3f m", c->nearClip); break;
    case HK::CamFar:
        if (c && c->farClip > oked::gizmo::kFrustumDrawCap) std::snprintf(b, sizeof(b), "Far %.0f m (drawn at %.0f m)", c->farClip, oked::gizmo::kFrustumDrawCap);
        else if (c) std::snprintf(b, sizeof(b), "Far %.2f m", c->farClip);
        break;
    }
    return b;
}

// The Camera Preview inset (slot 2) draws again only every few frames, or at once for another camera or a new size
// (perf::PreviewCadence); in between the Scene view shows its last picture (g_view3DTex[2]).
bool PreviewInsetDue(const GameObject* cam, int w, int h) {
    static okay::editor::perf::PreviewCadence cadence;
    const unsigned long long key = (unsigned long long)(std::uintptr_t)cam * 1000003ull ^ ((unsigned long long)w << 16) ^ (unsigned long long)h;
    return cadence.Due(key, g_view3DTex[2] != nullptr);
}
} // namespace

void DrawScene3D(EditorState& ed, ImDrawList* dl, ImVec2 canvasPos, ImVec2 canvasSize,
                 ImVec2 canvasEnd, bool hovered, ImGuiIO& io, bool gameView) {
    if (!gameView) g_sceneViewHovered = hovered;
    ImVec2 center(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + canvasSize.y * 0.5f);

    // Orbit controls (Scene view only).
    if (!gameView && hovered && io.MouseWheel != 0.0f && !io.KeyCtrl && g_ptool != PolyTool::LoopCut && g_ptool != PolyTool::Bevel)  // Ctrl+Wheel = UI zoom; loop cut / bevel: number of cuts / segments
        ed.camDist = Mathf::Clamp(ed.camDist * (1.0f - io.MouseWheel * 0.1f), 2.0f, 400.0f);
    if (!gameView && hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !ed.selected() && !oked::VolumeDrawActive()) {
        ed.camYaw   -= io.MouseDelta.x * 0.4f;
        ed.camPitch = Mathf::Clamp(ed.camPitch + io.MouseDelta.y * 0.4f, -85.0f, 85.0f);
    }
    if (!gameView && hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
        ed.camYaw   -= io.MouseDelta.x * 0.4f;
        ed.camPitch = Mathf::Clamp(ed.camPitch + io.MouseDelta.y * 0.4f, -85.0f, 85.0f);
    }
    // Fly the Scene camera with WASD while holding the right mouse button
    //; Q/E go down/up, Shift moves faster. Right-mouse gating keeps
    // the W/E/R tool shortcuts working normally when not flying.
    if (!gameView && ImGui::IsMouseDown(ImGuiMouseButton_Right) && !io.WantTextInput) {
        float yr = ed.camYaw * Mathf::Deg2Rad;
        Vec3 fwd{-Mathf::Sin(yr), 0.0f, -Mathf::Cos(yr)};   // ground-plane forward
        Vec3 right{Mathf::Cos(yr), 0.0f, -Mathf::Sin(yr)};
        float spd = ed.camDist * (io.KeyShift ? 3.5f : 1.6f) * io.DeltaTime;
        Vec3 mv{0, 0, 0};
        if (ImGui::IsKeyDown(ImGuiKey_W)) mv = mv + fwd;
        if (ImGui::IsKeyDown(ImGuiKey_S)) mv = mv - fwd;
        if (ImGui::IsKeyDown(ImGuiKey_D)) mv = mv + right;
        if (ImGui::IsKeyDown(ImGuiKey_A)) mv = mv - right;
        if (ImGui::IsKeyDown(ImGuiKey_E)) mv.y += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_Q)) mv.y -= 1.0f;
        ed.camTarget = ed.camTarget + mv * spd;
    }

    float yawR = ed.camYaw * Mathf::Deg2Rad, pitchR = ed.camPitch * Mathf::Deg2Rad;
    Vec3 dir{Mathf::Cos(pitchR) * Mathf::Sin(yawR), Mathf::Sin(pitchR),
             Mathf::Cos(pitchR) * Mathf::Cos(yawR)};
    Vec3 eye = ed.camTarget + dir * ed.camDist;
    Mat4 view = Mat4::LookAt(eye, ed.camTarget, Vec3::Up);
    Mat4 proj = LevelEditorProjection(g_editorFov, canvasSize.x / canvasSize.y, g_editorNear, 2000.0f, ed.camDist);
    // Where the 3D image is drawn within the panel. The Game view honors the main
    // camera's normalized viewport rect for split-screen /
    // mini-map / picture-in-picture; the Scene view always fills the panel.
    ImVec2 view3dMin = canvasPos, view3dMax = canvasEnd;
    // The Game view renders through the scene's main camera instead.
    if (gameView) {
        if (Camera* mc = SceneCamera(ed.scene())) {
            eye = mc->gameObject->transform->Position();
            view = mc->ViewMatrix();
            // Clamp the rect to 0..1 and compute the on-panel pixel rectangle. The
            // rect y is measured from the BOTTOM, so flip it for top-left screen space.
            float rw = Mathf::Clamp(mc->rectW, 0.01f, 1.0f), rh = Mathf::Clamp(mc->rectH, 0.01f, 1.0f);
            float rx = Mathf::Clamp(mc->rectX, 0.0f, 1.0f - rw), ry = Mathf::Clamp(mc->rectY, 0.0f, 1.0f - rh);
            view3dMin = ImVec2(canvasPos.x + rx * canvasSize.x,
                               canvasPos.y + (1.0f - ry - rh) * canvasSize.y);
            view3dMax = ImVec2(view3dMin.x + rw * canvasSize.x, view3dMin.y + rh * canvasSize.y);
            proj = mc->ProjectionMatrix((rw * canvasSize.x) / (rh * canvasSize.y));
        }
    }
    Mat4 vp = proj * view;
    if (!gameView) {   // remember this exact frame for the debug PNG capture
        g_lastSceneVP = vp; g_lastSceneEye = eye;
        g_lastSceneW = (int)canvasSize.x; g_lastSceneH = (int)canvasSize.y;
    }

    auto toScreen = [&](const Vec4& c, ImVec2& out) -> bool {
        if (c.w <= 0.05f) return false;
        out = ImVec2(center.x + (c.x / c.w) * canvasSize.x * 0.5f,
                     center.y - (c.y / c.w) * canvasSize.y * 0.5f);
        return true;
    };
    // Project an already-in-front clip-space point (w > 0) to the screen.
    auto projClip = [&](const Vec4& c) -> ImVec2 {
        return ImVec2(center.x + (c.x / c.w) * canvasSize.x * 0.5f,
                      center.y - (c.y / c.w) * canvasSize.y * 0.5f);
    };
    std::vector<SceneLabel> sceneLabels;   // names collected while drawing, placed together near the end (no overlaps)
    struct { bool valid = false; ImVec2 pos{0, 0}; float alpha = 1.0f; } chipPlan;   // where the selected object's draggable name chip goes
    // Draw a line from two CLIP-SPACE endpoints, clipped to the near plane. The
    // mesh renderer near-clips its triangles, but gizmo lines used to just DROP any
    // endpoint at/behind the camera (w <= eps) — so the selection box / grid lost
    // their near edges and no longer matched the geometry. Clipping the segment to
    // the near plane keeps the visible part and the outline aligned with the mesh.
    auto clipLine = [&](Vec4 a, Vec4 b, ImU32 col, float th = 1.5f) {
        // Clip to the TRUE near plane (z + w >= 0), exactly like the mesh renderer —
        // NOT w > small. Clipping on w alone left endpoints between the camera and
        // the near plane in play, where 1/w explodes; gizmo/grid lines then projected
        // to enormous coordinates and SNAPPED/SWUNG as the camera zoomed (glitchy
        // lines while moving). Clipping at the near plane lands endpoints at w≈near,
        // so coordinates stay sane and the lines move smoothly.
        float da = a.z + a.w, db = b.z + b.w;          // >0 = in front of near plane
        if (da <= 0.0f && db <= 0.0f) return;          // wholly clipped
        auto lerp = [](const Vec4& p, const Vec4& q, float t) {
            return Vec4{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t,
                        p.z + (q.z - p.z) * t, p.w + (q.w - p.w) * t};
        };
        float t = da / (da - db);                      // param a->b where z+w crosses 0
        if (da <= 0.0f)      a = lerp(a, b, t);
        else if (db <= 0.0f) b = lerp(a, b, t);
        dl->AddLine(projClip(a), projClip(b), col, th);
    };

    dl->PushClipRect(canvasPos, canvasEnd, true);

    // Skybox: a vertical sky gradient behind everything, using the scene's
    // render settings (these save with the scene, so the built game matches).
    // Drawn first so the grid and the transparent mesh layer sit on top of it.
    // A camera set to "Solid Color" clear flags suppresses the skybox in the
    // Game view (the camera's background color shows through instead).
    const auto& rs = ed.scene().renderSettings;
    bool solidClear = false;
    if (gameView) {
        if (Camera* gmc = SceneCamera(ed.scene()))
            solidClear = gmc->clearFlags == Camera::ClearFlags::SolidColor;
    }
    okay::SkyPassEnabled() = rs.skybox && !solidClear && (gameView || g_sceneSkybox);   // the GPU's procedural sky
    // The gradient colours: the authored ones, or the sun's palette in Procedural
    // mode (what the software renderer and GPU-less views show behind the scene).
    Vec3 skyTopC, skyHorC, skyBotC;
    okay::EffectiveSkyColors(rs, skyTopC, skyHorC, skyBotC);
    const Color skyHorizonCol{skyHorC.x, skyHorC.y, skyHorC.z, 1.0f};
    if (rs.skybox && !solidClear && (gameView || g_sceneSkybox)) {
        ImU32 top = ToColor(Color{skyTopC.x, skyTopC.y, skyTopC.z, 1.0f});
        ImU32 mid = ToColor(skyHorizonCol);
        ImU32 bot = ToColor(Color{skyBotC.x, skyBotC.y, skyBotC.z, 1.0f});
        float hp = rs.skyHorizonPos < 0.05f ? 0.05f : (rs.skyHorizonPos > 0.95f ? 0.95f : rs.skyHorizonPos);
        float midY = canvasPos.y + (canvasEnd.y - canvasPos.y) * hp;   // horizon band position
        ImVec2 cmid(canvasEnd.x, midY);
        dl->AddRectFilledMultiColor(canvasPos, cmid, top, top, mid, mid);
        dl->AddRectFilledMultiColor(ImVec2(canvasPos.x, cmid.y), canvasEnd, mid, mid, bot, bot);
        if (rs.skyStars && rs.skyMode != Scene::RenderSettings::SkyProcedural) {
            float H = canvasEnd.y - canvasPos.y, W = canvasEnd.x - canvasPos.x;
            for (const auto& st : okay::SkyStars(W, H, midY - canvasPos.y, rs.skyStarDensity, rs.skyStarBright))
                dl->AddCircleFilled(ImVec2(canvasPos.x + st.x, canvasPos.y + st.y),
                                    st.r, IM_COL32(255, 255, 255, st.a), 6);
        }
        // Atmospheric horizon haze: the sky pales/warms toward the horizon line
        // (aerial scattering). A soft bright band centered on the horizon.
        {
            float H = canvasEnd.y - canvasPos.y;
            ImU32 haze = ToColor(Color{
                std::fmin(skyHorizonCol.r * 1.15f + 0.12f, 1.0f),
                std::fmin(skyHorizonCol.g * 1.15f + 0.12f, 1.0f),
                std::fmin(skyHorizonCol.b * 1.10f + 0.10f, 1.0f), 1.0f});
            ImU32 haze0 = (haze & 0x00FFFFFF);              // same color, alpha 0
            float band = H * 0.10f;
            ImVec2 a0(canvasPos.x, midY - band), a1(canvasEnd.x, midY);
            ImVec2 b0(canvasPos.x, midY), b1(canvasEnd.x, midY + band);
            dl->AddRectFilledMultiColor(a0, a1, haze0, haze0, haze, haze);   // fade up into haze
            dl->AddRectFilledMultiColor(b0, b1, haze, haze, haze0, haze0);   // fade down out of haze
        }
        if (rs.skySun && rs.skyMode != Scene::RenderSettings::SkyProcedural) {
            float H = canvasEnd.y - canvasPos.y, W = canvasEnd.x - canvasPos.x;
            ImVec2 sc(canvasPos.x + rs.skySunX * W, canvasPos.y + rs.skySunY * H);
            float r = (rs.skySunSize < 0.005f ? 0.005f : rs.skySunSize) * H;
            const Color& sk = rs.skySunColor;
            int sr = (int)(sk.r * 255), sg = (int)(sk.g * 255), sb = (int)(sk.b * 255);
            // Broad sun-scattering glow: many faint warm rings brightening the sky
            // around the sun (largest drawn first so the centre accumulates).
            float glowR = H * 0.45f;
            for (int i = 12; i >= 1; --i) {
                float fr = (float)i / 12.0f;
                float rr = glowR * fr;
                int a = (int)(34.0f * (1.0f - fr) * (1.0f - fr));   // stronger toward the sun
                if (a > 0) dl->AddCircleFilled(sc, rr, IM_COL32(sr, sg, sb, a), 56);
            }
            for (int g = 4; g >= 1; --g)   // tight inner halo
                dl->AddCircleFilled(sc, r * (1.0f + g * 0.7f), IM_COL32(sr, sg, sb, 40 - g * 6), 40);
            dl->AddCircleFilled(sc, r, IM_COL32(sr, sg, sb, 255), 40);
        }
    }

    // Ground grid on the XZ plane (Scene view only; the Game view is clean).
    if (!gameView && g_showGrid)
    for (int i = -10; i <= 10; ++i) {
        clipLine(vp * Vec4{Vec3{(float)i, 0, -10}, 1},
                 vp * Vec4{Vec3{(float)i, 0, 10}, 1}, IM_COL32(50, 50, 64, 255), 1.0f);
        clipLine(vp * Vec4{Vec3{-10, 0, (float)i}, 1},
                 vp * Vec4{Vec3{10, 0, (float)i}, 1}, IM_COL32(50, 50, 64, 255), 1.0f);
    }
    // World axes at the origin (debug): X red, Y green, Z blue.
    if (!gameView && g_showWorldAxes) {
        clipLine(vp * Vec4{Vec3{0,0,0},1}, vp * Vec4{Vec3{5,0,0},1}, IM_COL32(230,70,70,255), 2.0f);
        clipLine(vp * Vec4{Vec3{0,0,0},1}, vp * Vec4{Vec3{0,5,0},1}, IM_COL32(90,220,90,255), 2.0f);
        clipLine(vp * Vec4{Vec3{0,0,0},1}, vp * Vec4{Vec3{0,0,5},1}, IM_COL32(90,150,255,255), 2.0f);
    }

    const auto& objs = ed.scene().Objects();

    // Editor gizmos for non-visual objects (Scene view only): a wireframe
    // frustum for cameras, a sun + direction arrow for lights, so you can see
    // and place them even though they don't render a mesh.
    // Light and camera icons drawn this frame, so a click on one selects it (before the mesh under it).
    std::vector<std::pair<GameObject*, oked::gizmo::IconHit>> gizmoIcons;
    // The icons to paint after the scene image (type -1 = camera, else the Light::Type).
    struct GizmoIconDraw { ImVec2 s; ImU32 col; int type; bool sel; float k; };
    std::vector<GizmoIconDraw> gizmoIconDraws;
    // A fixed-size camera glyph (body + lens) centered at screen point `s`.
    // `k` scales the icon (oked::gizmo::IconScale: a little bigger near, smaller far).
    auto paintCameraIcon = [&](ImVec2 s, ImU32 col, bool sel, float k = 1.0f) {
        float bw = 11.0f * k, bh = 8.0f * k;         // body half-size
        ImVec2 a(s.x - bw, s.y - bh), b(s.x + bw * 0.4f, s.y + bh);
        if (sel) dl->AddRectFilled(ImVec2(a.x-2,a.y-2), ImVec2(b.x+2,b.y+2), IM_COL32(255,220,90,60), 2.0f);
        dl->AddRectFilled(a, b, IM_COL32(30, 34, 42, 220), 2.0f);
        dl->AddRect(a, b, col, 2.0f, 0, 1.6f);
        ImVec2 lp[3] = { ImVec2(b.x, s.y - 5 * k), ImVec2(b.x + 7 * k, s.y - 8 * k), ImVec2(b.x + 7 * k, s.y + 8 * k) };
        dl->AddTriangleFilled(lp[0], lp[1], lp[2], IM_COL32(30, 34, 42, 220));
        dl->AddTriangle(lp[0], lp[1], lp[2], col, 1.4f);
    };
    // A fixed-size light glyph whose shape hints at the light type.
    auto paintLightIcon = [&](ImVec2 s, ImU32 col, int type, bool sel, float k = 1.0f) {
        float r = 6.0f * k;
        if (sel) dl->AddCircleFilled(s, r + 4.0f * k, IM_COL32(255, 220, 90, 60));
        if (type == (int)Light::Type::Directional) {   // sun: filled disc + 8 rays
            dl->AddCircleFilled(s, r, col, 16);
            for (int q = 0; q < 8; ++q) {
                float a = q / 8.0f * 6.2831853f;
                ImVec2 d(Mathf::Cos(a), Mathf::Sin(a));
                dl->AddLine(ImVec2(s.x + d.x * (r + 2 * k), s.y + d.y * (r + 2 * k)),
                            ImVec2(s.x + d.x * (r + 6 * k), s.y + d.y * (r + 6 * k)), col, 1.6f);
            }
        } else if (type == (int)Light::Type::Spot) {   // spotlight: bulb + downward cone
            dl->AddCircleFilled(s, r, col, 16);
            dl->AddTriangleFilled(ImVec2(s.x - r, s.y + r), ImVec2(s.x + r, s.y + r),
                                  ImVec2(s.x, s.y + r + 8 * k), IM_COL32(((col>>0)&0xFF),((col>>8)&0xFF),((col>>16)&0xFF),90));
        } else if (type == (int)Light::Type::Area) {    // area: a lit panel with a short beam
            const float hw = r * 1.1f, hh = r * 0.75f;
            dl->AddRectFilled(ImVec2(s.x - hw, s.y - hh), ImVec2(s.x + hw, s.y + hh), IM_COL32(30, 34, 42, 220), 1.5f);
            dl->AddRect(ImVec2(s.x - hw, s.y - hh), ImVec2(s.x + hw, s.y + hh), col, 1.5f, 0, 1.8f);
            for (int q = -1; q <= 1; ++q)
                dl->AddLine(ImVec2(s.x + q * hw * 0.6f, s.y + hh + 1.5f * k), ImVec2(s.x + q * hw * 0.6f, s.y + hh + 5.5f * k), col, 1.4f);
        } else {                                        // point: hollow bulb + base
            dl->AddCircleFilled(s, r, IM_COL32(30, 34, 42, 220), 16);
            dl->AddCircle(s, r, col, 16, 1.8f);
            dl->AddLine(ImVec2(s.x - 3 * k, s.y + r + 1), ImVec2(s.x + 3 * k, s.y + r + 1), col, 1.6f);
        }
    };
    // The overlay queues are rebuilt every frame: with Gizmos off they must not keep last frame's lines.
    g_skelDraw.clear();
    g_ikOverlay.clear();
    if (!gameView && g_showGizmos) {
        auto line = [&](const Vec3& a, const Vec3& b, ImU32 col, float th = 1.5f) {
            clipLine(vp * Vec4{a, 1}, vp * Vec4{b, 1}, col, th);   // near-clipped
        };
        // A ring of `seg` segments centered at c, in the plane spanned by u,v.
        auto ring = [&](const Vec3& c, const Vec3& u, const Vec3& v, float r,
                        ImU32 col, int seg = 24) {
            Vec3 prev = c + u * r;
            for (int k = 1; k <= seg; ++k) {
                float a = (float)k / seg * 6.2831853f;
                Vec3 cur = c + u * (r * Mathf::Cos(a)) + v * (r * Mathf::Sin(a));
                line(prev, cur, col, 1.0f);
                prev = cur;
            }
        };
        // Box wireframe (axis-aligned) from center + half extents.
        auto box = [&](const Vec3& c, const Vec3& h, ImU32 col) {
            Vec3 cr[8];
            for (int i = 0; i < 8; ++i)
                cr[i] = {c.x + ((i & 1) ? h.x : -h.x), c.y + ((i & 2) ? h.y : -h.y),
                         c.z + ((i & 4) ? h.z : -h.z)};
            static const int e[12][2] = {{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},
                                         {6,4},{0,4},{1,5},{2,6},{3,7}};
            for (auto& ed2 : e) line(cr[ed2[0]], cr[ed2[1]], col, 1.0f);
        };
        const ImU32 kColliderCol = IM_COL32(90, 230, 120, 255); // collider green

        // Project a world point to the screen if it's in front of the near plane.
        auto project = [&](const Vec3& wp, ImVec2& out) -> bool {
            Vec4 cs = vp * Vec4{wp, 1};
            if (cs.z + cs.w <= 0.0001f) return false;   // behind camera / near plane
            out = projClip(cs);
            return true;
        };
        // Light and camera icons are queued and painted after the scene image (with the other overlays), so a mesh
        // in front of or behind one on screen does not cover it, and a click on a visible icon is what selects it.
        auto cameraIcon = [&](ImVec2 sc, ImU32 col, bool sel, float k = 1.0f) { gizmoIconDraws.push_back({sc, col, -1, sel, k}); };
        auto lightIcon = [&](ImVec2 sc, ImU32 col, int type, bool sel, float k = 1.0f) { gizmoIconDraws.push_back({sc, col, type, sel, k}); };
        // A small name label under an icon.
        auto iconLabel = [&](ImVec2 s, const char* nm, ImU32 col) {
            if (!g_view.showNames) return;
            sceneLabels.push_back({s, nm, col, 14.0f, 10, false});   // drawn by the placement pass below
        };

        // ---- Skeletons: every bone of a skinned rig, drawn parent -> child as a
        // tapered bone with a joint at its head. Bones under the cursor highlight
        // and are picked before meshes (the mesh box covers the whole character).
        g_hoverBone = nullptr;
        if (g_skeletonMode > 0 && g_showGizmos) {
            auto topOf = [](Transform* t) { while (t && t->Parent()) t = t->Parent(); return t; };
            Transform* selTop = ed.selected() ? topOf(ed.selected()->transform) : nullptr;
            std::unordered_set<Transform*> bones;
            for (const auto& up : objs) {
                auto* sm = up->GetComponent<SkinnedMesh>();
                if (!sm || !up->active) continue;
                if (g_skeletonMode == 1 && topOf(up->transform) != selTop) continue;
                if (g_isolate && !up->IsSelfOrDescendantOf(g_isolate)) continue;
                sm->ResolveJoints();
                for (Transform* j : sm->joints) if (j && j->gameObject && j->gameObject->active) bones.insert(j);
            }
            if (!bones.empty()) {
                const ImU32 kFill = IM_COL32(150, 175, 215, 70), kEdge = IM_COL32(170, 195, 235, 230);
                const ImU32 kHot = IM_COL32(255, 255, 255, 255), kSel = IM_COL32(255, 175, 70, 255);
                float bestD = 7.0f * 7.0f;
                struct Seg { Transform* b; ImVec2 h, t; };
                std::vector<Seg> segs;
                for (Transform* b : bones) {
                    ImVec2 hs; if (!project(b->Position(), hs)) continue;
                    bool child = false;
                    for (Transform* c : b->Children()) {
                        if (!bones.count(c)) continue;
                        ImVec2 ts; if (!project(c->Position(), ts)) continue;
                        segs.push_back({b, hs, ts}); child = true;
                    }
                    if (!child) {   // leaf (head, fingertip, toe): a short stub along its parent's direction
                        Transform* p = b->Parent();
                        ImVec2 ps;
                        if (p && bones.count(p) && project(p->Position(), ps)) {
                            ImVec2 d(hs.x - ps.x, hs.y - ps.y);
                            segs.push_back({b, hs, ImVec2(hs.x + d.x * 0.35f, hs.y + d.y * 0.35f)});
                        } else segs.push_back({b, hs, hs});
                    }
                }
                ImVec2 mp = io.MousePos;
                for (const Seg& sg : segs) {
                    float vx = sg.t.x - sg.h.x, vy = sg.t.y - sg.h.y, l2 = vx * vx + vy * vy;
                    float u = l2 > 1e-4f ? ((mp.x - sg.h.x) * vx + (mp.y - sg.h.y) * vy) / l2 : 0.0f;
                    u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
                    float dx = sg.h.x + vx * u - mp.x, dy = sg.h.y + vy * u - mp.y, d2 = dx * dx + dy * dy;
                    if (hovered && d2 < bestD) { bestD = d2; g_hoverBone = sg.b->gameObject; }
                }
                for (const Seg& sg : segs) {
                    bool hot = g_hoverBone == sg.b->gameObject, sel = ed.IsSelected(sg.b->gameObject);
                    ImU32 edge = sel ? kSel : hot ? kHot : kEdge;
                    float vx = sg.t.x - sg.h.x, vy = sg.t.y - sg.h.y, len = std::sqrt(vx * vx + vy * vy);
                    SkelDraw d{};
                    d.head = sg.h; d.edge = edge; d.dot = sel || hot ? 3.5f : 2.5f; d.shape = false;
                    if (len > 2.0f) {
                        float w = Mathf::Clamp(len * 0.12f, 2.0f, 9.0f);
                        float nx = -vy / len * w, ny = vx / len * w;
                        ImVec2 m(sg.h.x + vx * 0.2f, sg.h.y + vy * 0.2f);
                        d.q[0] = sg.h; d.q[1] = ImVec2(m.x + nx, m.y + ny); d.q[2] = sg.t; d.q[3] = ImVec2(m.x - nx, m.y - ny);
                        d.shape = true;
                        d.fill = sel ? IM_COL32(255, 175, 70, 90) : hot ? IM_COL32(255, 255, 255, 90) : kFill;
                        d.thick = sel || hot ? 1.8f : 1.2f;
                    }
                    g_skelDraw.push_back(d);
                }
                if (g_hoverBone && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Right))
                    ImGui::SetTooltip("%s", g_hoverBone->name.c_str());
            }
        }

        for (const auto& up : objs) {
            if (!up->active) continue;
            // Isolate mode: gizmos follow the render — only the isolated subtree.
            if (g_isolate && !up->IsSelfOrDescendantOf(g_isolate)) continue;
            Transform* t = up->transform;
            Vec3 p = t->Position();

            // Edit mode: an IK Target and an Aim Offset keep showing the pose
            // while their object is moved. Play mode runs them with the scene.
            if (!ed.isPlaying()) {
                const float pdt = ImGui::GetIO().DeltaTime;
                if (auto* ikt = up->GetComponent<IKTarget>()) ikt->Preview(pdt);
                if (auto* ao = up->GetComponent<AimOffset>()) ao->Preview(pdt);
            }

            // ---- IK visualization for the selected object -------------------
            // Draw the IK bone chain, the target (orange crosshair) and the pole
            // hint (cyan), so an IK setup is visible and its draggable helper
            // objects are obvious in the Scene view. Resolves bones/targets by
            // name (component pointers are only wired at play time).
            if (up.get() == ed.selected() &&
                (up->GetComponent<LimbIK>() || up->GetComponent<ChainIK>() || up->GetComponent<FullBodyIK>() ||
                 up->GetComponent<LookAtIK>() || up->GetComponent<AimIK>() || up->GetComponent<FootIK>())) {
                auto scenePos = [&](const std::string& nm, Vec3& out) -> bool {
                    if (nm.empty()) return false;
                    for (const auto& o : objs)
                        if (o->transform && o->name == nm) { out = o->transform->Position(); return true; }
                    return false;
                };
                auto sceneTf = [&](const std::string& nm) -> Transform* {
                    if (nm.empty()) return nullptr;
                    for (const auto& o : objs)
                        if (o->transform && o->name == nm) return o->transform;
                    return nullptr;
                };
                auto boneP = [&](const std::string& nm, Vec3 fb) -> Vec3 { Vec3 o; return scenePos(nm, o) ? o : fb; };
                const ImU32 kBoneCol = IM_COL32(120, 220, 160, 255);
                const ImU32 kTgtCol  = IM_COL32(255, 170, 70, 255);
                const ImU32 kPoleCol = IM_COL32(90, 190, 255, 255);
                auto marker = [&](const Vec3& w, ImU32 col, float r) {
                    ImVec2 s; if (!project(w, s)) return;
                    dl->AddCircle(s, r, col, 20, 2.0f);
                    dl->AddLine(ImVec2(s.x - r - 3, s.y), ImVec2(s.x + r + 3, s.y), col, 1.4f);
                    dl->AddLine(ImVec2(s.x, s.y - r - 3), ImVec2(s.x, s.y + r + 3), col, 1.4f);
                };
                auto jointDot = [&](const Vec3& w) { ImVec2 s; if (project(w, s)) dl->AddCircleFilled(s, 3.5f, kBoneCol); };
                auto chain = [&](const std::vector<std::string>& names) {
                    Vec3 prev; bool have = false;
                    for (const auto& bn : names) { Vec3 bp; if (scenePos(bn, bp)) {
                        if (have) line(prev, bp, kBoneCol, 2.0f); jointDot(bp); prev = bp; have = true; } }
                };
                if (auto* lb = up->GetComponent<LimbIK>()) {
                    Vec3 u = boneP(lb->upperName, p), m = boneP(lb->lowerName, p), e = boneP(lb->endName, p);
                    line(u, m, kBoneCol, 2.0f); line(m, e, kBoneCol, 2.0f);
                    jointDot(u); jointDot(m); jointDot(e);
                    Vec3 tgt; marker(scenePos(lb->targetName, tgt) ? tgt : lb->target, kTgtCol, 7.0f);
                    Vec3 pol; if (scenePos(lb->poleName, pol)) { marker(pol, kPoleCol, 5.0f); line(m, pol, kPoleCol, 1.0f); }
                    // Joint-limit gizmos: the shoulder/hip swing cone and the
                    // elbow/knee bend arc, drawn from the current bone directions.
                    const ImU32 kLimCol = IM_COL32(250, 220, 90, 220);
                    const float ub = ((m - u)).Magnitude(), lo = ((e - m)).Magnitude();
                    if (lb->upperLimit.type == IKJointLimit::Type::Ball && ub > 1e-4f) {
                        const Vec3 d = (m - u) * (1.0f / ub);
                        Vec3 side = Vec3::Cross(d, Vec3::Up);
                        if (side.SqrMagnitude() < 1e-6f) side = Vec3::Cross(d, Vec3::Right);
                        side = side.Normalized();
                        const Vec3 up2 = Vec3::Cross(d, side);
                        const float sw = lb->upperLimit.swingMax * 0.01745329f, len = ub * 0.5f;
                        const float r = len * std::sin(sw), h = len * std::cos(sw);
                        Vec3 prev2; const int N = 24;
                        for (int s2 = 0; s2 <= N; ++s2) {
                            const float a2 = 6.2831853f * s2 / N;
                            const Vec3 p2 = u + d * h + (side * std::cos(a2) + up2 * std::sin(a2)) * r;
                            if (s2) line(prev2, p2, kLimCol, 1.0f);
                            if (s2 % 6 == 0) line(u, p2, kLimCol, 1.0f);
                            prev2 = p2;
                        }
                    }
                    if (lb->lowerLimit.type == IKJointLimit::Type::Hinge && ub > 1e-4f && lo > 1e-4f) {
                        // Bend 0 = straight on: sweep the allowed bend range in the
                        // limb's current bend plane.
                        const Vec3 straight = (m - u) * (1.0f / ub);
                        Vec3 ax = Vec3::Cross(m - u, e - m);
                        if (ax.SqrMagnitude() > 1e-8f) {
                            ax = ax.Normalized();
                            const float r = lo * 0.35f; Vec3 prev2; const int N = 20;
                            for (int s2 = 0; s2 <= N; ++s2) {
                                const float deg = lb->lowerLimit.hingeMin + (lb->lowerLimit.hingeMax - lb->lowerLimit.hingeMin) * s2 / N;
                                const Vec3 p2 = m + (Quat::AngleAxis(deg, ax) * straight) * r;
                                if (s2) line(prev2, p2, kLimCol, 1.0f); else line(m, p2, kLimCol, 1.0f);
                                prev2 = p2;
                            }
                            line(m, prev2, kLimCol, 1.0f);
                        }
                    }
                }
                if (auto* ci = up->GetComponent<ChainIK>()) {
                    chain(ci->boneNames);
                    Vec3 tgt; marker(scenePos(ci->targetName, tgt) ? tgt : ci->target, kTgtCol, 7.0f);
                    Vec3 pol; if (scenePos(ci->poleName, pol)) marker(pol, kPoleCol, 5.0f);
                }
                if (auto* fb = up->GetComponent<FullBodyIK>()) {
                    const auto& bn = fb->boneNames;
                    chain({bn[FullBodyIK::Hips], bn[FullBodyIK::Spine], bn[FullBodyIK::Chest], bn[FullBodyIK::Neck], bn[FullBodyIK::Head]});
                    for (int l = 0; l < FullBodyIK::LimbCount; ++l) {
                        int base = l == 0 ? FullBodyIK::LUpperArm : l == 1 ? FullBodyIK::RUpperArm : l == 2 ? FullBodyIK::LThigh : FullBodyIK::RThigh;
                        chain({bn[base], bn[base + 1], bn[base + 2]});
                        const auto& e = fb->effectors[l];
                        if (!e.enabled) continue;
                        Vec3 tgt; marker(scenePos(e.targetName, tgt) ? tgt : e.position, kTgtCol, 6.0f);
                        Vec3 h; if (scenePos(e.hintName, h)) marker(h, kPoleCol, 4.0f);
                    }
                    if (fb->lookEnabled) { Vec3 lt; if (scenePos(fb->lookTargetName, lt)) marker(lt, IM_COL32(230, 120, 230, 255), 6.0f); }
                }
                if (auto* la = up->GetComponent<LookAtIK>()) {
                    chain(la->chainNames);
                    Vec3 tgt; marker(scenePos(la->targetName, tgt) ? tgt : la->target, kTgtCol, 7.0f);
                    Transform* rootB = (!la->chain.empty() && la->chain.front()) ? la->chain.front()
                                     : (!la->chainNames.empty() ? sceneTf(la->chainNames.front()) : nullptr);
                    if (!rootB) rootB = t;
                    const Vec3 origin = rootB->Position();
                    Vec3 fwd = rootB->Rotation() * la->forwardAxis;
                    if (fwd.SqrMagnitude() > 1e-8f && la->clampAngle > 1.0f && la->clampAngle < 179.0f) {
                        fwd = fwd.Normalized();
                        Vec3 side = Vec3::Cross(fwd, Vec3::Up);
                        if (side.SqrMagnitude() < 1e-6f) side = Vec3::Cross(fwd, Vec3::Right);
                        side = side.Normalized();
                        const Vec3 up2 = Vec3::Cross(fwd, side);
                        const float sw = la->clampAngle * 0.01745329f;
                        const float len = 0.45f;
                        const float rad = len * std::sin(sw), h = len * std::cos(sw);
                        const ImU32 kCone = IM_COL32(190, 150, 255, 220);
                        Vec3 prev2; const int N = 20;
                        for (int s2 = 0; s2 <= N; ++s2) {
                            const float a2 = 6.2831853f * s2 / N;
                            const Vec3 p2 = origin + fwd * h + (side * std::cos(a2) + up2 * std::sin(a2)) * rad;
                            if (s2) QueueIkLine(prev2, p2, kCone, 1.2f);
                            if (s2 % 5 == 0) QueueIkLine(origin, p2, kCone, 1.0f);
                            prev2 = p2;
                        }
                    }
                    char buf[48];
                    std::snprintf(buf, sizeof(buf), "look %d%%", (int)std::lround(la->EffectiveWeight() * 100.0f));
                    QueueIkText(origin, IM_COL32(210, 180, 255, 255), 8.0f, -14.0f, buf);
                }
                if (auto* ft = up->GetComponent<FootIK>()) {
                    const ImU32 kRay = IM_COL32(120, 210, 255, 230);
                    const ImU32 kPlant = IM_COL32(80, 230, 140, 255);
                    const ImU32 kLock = IM_COL32(255, 210, 80, 255);
                    const char* sides[2] = {"L", "R"};
                    Transform* bones[2] = {ft->leftFoot, ft->rightFoot};
                    const std::string* names[2] = {&ft->leftFootName, &ft->rightFootName};
                    for (int leg = 0; leg < 2; ++leg) {
                        Vec3 foot;
                        bool have = false;
                        if (bones[leg]) { foot = bones[leg]->Position(); have = true; }
                        else have = scenePos(*names[leg], foot);
                        if (!have) continue;
                        QueueIkLine(Vec3{foot.x, foot.y + ft->maxRayUp, foot.z},
                                    Vec3{foot.x, foot.y - ft->maxRayDown, foot.z}, kRay, 1.5f);
                        if (ft->stepProbes && bones[leg]) {
                            Vec3 along = bones[leg]->Rotation() * Vec3{0, 0, 1};
                            if (along.SqrMagnitude() > 1e-6f) {
                                along = along.Normalized();
                                auto probe = [&](const Vec3& at) {
                                    QueueIkLine(Vec3{at.x, at.y + ft->maxRayUp, at.z},
                                                Vec3{at.x, at.y - ft->maxRayDown, at.z}, kRay, 1.0f);
                                };
                                probe(foot + along * ft->toeReach);
                                probe(foot - along * ft->heelReach);
                            }
                        }
                        if (ft->FootPlanted(leg)) QueueIkMarker(ft->FootPlantPos(leg), kPlant, 5.0f);
                        char buf[32];
                        std::snprintf(buf, sizeof(buf), "%s %s", sides[leg], ft->FootLocked(leg) ? "locked" : "free");
                        QueueIkText(foot, ft->FootLocked(leg) ? kLock : kRay, 6.0f, 0.0f, buf);
                    }
                }
                if (auto* ai = up->GetComponent<AimIK>()) {
                    Vec3 b = boneP(ai->boneName, p);
                    Vec3 tgt; if (!scenePos(ai->targetName, tgt)) tgt = ai->target;
                    line(b, tgt, kBoneCol, 1.5f); jointDot(b); marker(tgt, kTgtCol, 7.0f);
                }
            }

            // Camera gizmo (feature map 15.3.14): the real view frustum from the camera's lens
            // (perspective from its field of view, aspect, near and far; orthographic as a box from its size), the far
            // rectangle drawn no further than oked::gizmo::kFrustumDrawCap, with a small "up" triangle on top. Dim when
            // not selected. The shapes come from editor/SceneGizmos.hpp (tested).
            if (auto* camc = up->GetComponent<Camera>()) {
                const bool selc = (up.get() == ed.selected());
                const ImU32 col = selc ? IM_COL32(255, 220, 90, 255) : IM_COL32(120, 200, 255, 255);
                const ImU32 dim = selc ? IM_COL32(255, 220, 90, 150) : IM_COL32(120, 200, 255, 70);
                const oked::gizmo::Frame cf = CameraGizmoFrame(*camc);
                const oked::gizmo::Lens lens = CameraGizmoLens(*camc);
                for (const oked::gizmo::Seg& sg : oked::gizmo::CameraFrustum(cf, lens))   // on top of the meshes, like the icons
                    QueueIkLine(sg.a, sg.b, sg.strong ? (selc ? col : dim) : dim, selc ? 1.5f : 1.0f);
                ImVec2 sp;   // billboard icon + name at the camera's position
                if (project(p, sp)) {
                    const float k = oked::gizmo::IconScale((p - eye).Magnitude());
                    cameraIcon(sp, col, selc, k);
                    if (!selc) iconLabel(sp, up->name.c_str(), col);   // the selected one has its name chip
                    if (!up->editorLocked) gizmoIcons.push_back({up.get(), {sp.x, sp.y, 13.0f * k}});
                }
            }

            // Camera Rig gizmo (docs/gameplay/cameras.md): the shot's frustum, and for the selected rig its dead zone (green) and
            // soft zone (orange) on the picture, the wall probe from the target to the camera (green line, red where a wall
            // pulls it in), the circle round a group of targets, and the confine box. A Camera Room is a yellow box.
            if (auto* vcg = up->GetComponent<VirtualCamera>()) {
                const bool selv = (up.get() == ed.selected());
                const ImU32 col = selv ? IM_COL32(255, 220, 90, 255) : IM_COL32(140, 230, 150, 200);
                Vec3 ip = p; Quat irot = t->Rotation();
                if (selv && !ed.isPlaying()) vcg->IdealPose(ip, irot);   // not playing: where the shot would stand
                const Vec3 vf = (irot * Vec3{0.0f, 0.0f, -1.0f}), vr = irot * Vec3::Right, vu = irot * Vec3::Up;
                const float hv = Mathf::Clamp(vcg->fieldOfView, 5.0f, 170.0f) * Mathf::Deg2Rad * 0.5f;
                const float dd = 1.6f, hh = dd * Mathf::Tan(hv), ww = hh * 16.0f / 9.0f;
                auto rect = [&](float fw, float fh, ImU32 c2) {
                    Vec3 q[4] = { ip + vf * dd + vr * (ww * fw) + vu * (hh * fh), ip + vf * dd - vr * (ww * fw) + vu * (hh * fh),
                                  ip + vf * dd - vr * (ww * fw) - vu * (hh * fh), ip + vf * dd + vr * (ww * fw) - vu * (hh * fh) };
                    for (int i = 0; i < 4; ++i) line(q[i], q[(i + 1) % 4], c2);
                    return 0;
                };
                rect(1.0f, 1.0f, col);
                { Vec3 q[4] = { ip + vf * dd + vr * ww + vu * hh, ip + vf * dd - vr * ww + vu * hh, ip + vf * dd - vr * ww - vu * hh, ip + vf * dd + vr * ww - vu * hh };
                  for (int i = 0; i < 4; ++i) line(ip, q[i], col); }
                if (selv) {
                    if (vcg->useZones) {
                        rect(Mathf::Clamp(vcg->deadZoneW, 0.0f, 1.0f), Mathf::Clamp(vcg->deadZoneH, 0.0f, 1.0f), IM_COL32(110, 230, 120, 255));
                        rect(Mathf::Clamp(std::max(vcg->softZoneW, vcg->deadZoneW), 0.0f, 1.0f), Mathf::Clamp(std::max(vcg->softZoneH, vcg->deadZoneH), 0.0f, 1.0f), IM_COL32(255, 170, 60, 255));
                    }
                    GameObject* tgo = ed.scene().Find(vcg->lookAt.empty() ? vcg->follow : vcg->lookAt);
                    if (vcg->collision && tgo && tgo->transform) {
                        const Vec3 pv = tgo->transform->Position() + (vcg->lookAt.empty() ? Vec3{0, 0, 0} : vcg->lookAtOffset);
                        const Vec3 dv = ip - pv; const float dist = dv.Magnitude();
                        if (dist > 0.01f) {
                            const Vec3 dn = dv * (1.0f / dist);
                            GameObject* ig = vcg->follow.empty() ? tgo : ed.scene().Find(vcg->follow);
                            RaycastHit3D hit;
                            { Physics3D::IgnoreHierarchy own(ig);
                              hit = ed.scene().physics3D().SphereCast(ed.scene(), pv, dn, vcg->collisionRadius, dist + vcg->collisionSkin, ig, vcg->collisionMask, false); }
                            const Vec3 endp = hit.hit ? pv + dn * std::max(0.0f, hit.distance - vcg->collisionSkin) : ip;
                            line(pv, endp, IM_COL32(110, 230, 120, 255), 2.0f);
                            if (hit.hit) line(endp, ip, IM_COL32(235, 90, 90, 200), 1.0f);
                            ring(endp, vr, vu, std::max(0.05f, vcg->collisionRadius), hit.hit ? IM_COL32(255, 170, 60, 255) : IM_COL32(110, 230, 120, 255));
                        }
                    }
                    if (!vcg->groupTargets.empty()) {
                        std::vector<Vec3> gp;
                        if (GameObject* fo = vcg->follow.empty() ? nullptr : ed.scene().Find(vcg->follow)) if (fo->transform) gp.push_back(fo->transform->Position());
                        for (const std::string& gn : vcg->groupTargets)
                            if (GameObject* go2 = ed.scene().Find(gn)) if (go2->transform) gp.push_back(go2->transform->Position());
                        const okay::cam::GroupFrame gf = okay::cam::FrameGroup(gp.data(), (int)gp.size(), vcg->groupPadding);
                        if (gf.valid) {
                            ring(gf.center, Vec3{1, 0, 0}, Vec3{0, 1, 0}, gf.radius, IM_COL32(120, 200, 255, 220));
                            ring(gf.center, Vec3{1, 0, 0}, Vec3{0, 0, 1}, gf.radius, IM_COL32(120, 200, 255, 220));
                            for (const Vec3& m : gp) line(gf.center, m, IM_COL32(120, 200, 255, 160), 1.0f);
                        }
                    }
                    if (vcg->confine) {
                        const float z0 = p.z;
                        Vec3 q[4] = {{vcg->confineMin.x, vcg->confineMin.y, z0}, {vcg->confineMax.x, vcg->confineMin.y, z0},
                                     {vcg->confineMax.x, vcg->confineMax.y, z0}, {vcg->confineMin.x, vcg->confineMax.y, z0}};
                        if (std::fabs(vcg->confineMin.x) < 1e6f && std::fabs(vcg->confineMax.x) < 1e6f)
                            for (int i = 0; i < 4; ++i) line(q[i], q[(i + 1) % 4], IM_COL32(120, 200, 255, 220), 1.5f);
                    }
                }
                ImVec2 spv;
                if (project(ip, spv)) {
                    const float k = oked::gizmo::IconScale((ip - eye).Magnitude());
                    cameraIcon(spv, col, selv, k);
                    if (!selv) iconLabel(spv, up->name.c_str(), col);
                    if (!up->editorLocked && !up->GetComponent<Camera>()) gizmoIcons.push_back({up.get(), {spv.x, spv.y, 13.0f * k}});
                }
            }
            if (auto* czg = up->GetComponent<CameraZone>()) {
                const ImU32 zc = (up.get() == ed.selected()) ? IM_COL32(90, 230, 255, 255) : IM_COL32(70, 170, 200, 150);
                const Vec3 c0 = czg->Geometry().WorldCenter(*t);
                const Vec3 hx = t->Right() * (czg->size.x * 0.5f), hy = t->Up() * (czg->size.y * 0.5f), hz = t->Forward() * (czg->size.z * 0.5f);
                Vec3 cr[8];
                for (int i = 0; i < 8; ++i) cr[i] = c0 + hx * ((i & 1) ? 1.0f : -1.0f) + hy * ((i & 2) ? 1.0f : -1.0f) + hz * ((i & 4) ? 1.0f : -1.0f);
                for (int i = 0; i < 8; ++i) for (int b = 1; b < 8; b <<= 1) if (!(i & b)) line(cr[i], cr[i | b], zc, 1.5f);
            }
            if (auto* room = up->GetComponent<CameraRoom>()) {
                const okay::cam::Box2 b = room->Bounds();
                const ImU32 rc2 = (up.get() == ed.selected()) ? IM_COL32(255, 230, 90, 255) : IM_COL32(220, 190, 70, 150);
                const Vec3 q[4] = {{b.minX, b.minY, p.z}, {b.maxX, b.minY, p.z}, {b.maxX, b.maxY, p.z}, {b.minX, b.maxY, p.z}};
                for (int i = 0; i < 4; ++i) line(q[i], q[(i + 1) % 4], rc2, 2.0f);
            }

            if (auto* lod = up->GetComponent<LODGroup>(); lod && up.get() == ed.selected() && !lod->useScreenSize) {
                const ImU32 cols[4] = {IM_COL32(255, 90, 90, 180), IM_COL32(90, 220, 110, 160),
                                       IM_COL32(90, 150, 255, 140), IM_COL32(255, 210, 70, 120)};
                for (int i = 0; i < (int)lod->levels.size() && i < 4; ++i) {
                    const float rad = lod->levels[(std::size_t)i].distance;
                    if (rad <= 0.05f) continue;
                    const int N = 28;
                    Vec3 prev{0, 0, 0}; bool have = false;
                    for (int s = 0; s <= N; ++s) {
                        const float a = 6.2831853f * (float)s / (float)N;
                        Vec3 q{p.x + std::cos(a) * rad, p.y, p.z + std::sin(a) * rad};
                        if (have) line(prev, q, cols[i], 1.25f);
                        prev = q; have = true;
                    }
                }
            }

            // Light gizmo (feature map 15.3.14), tinted by the light's own colour and bright
            // when selected, dim otherwise: point = range sphere (three rings and the outline facing the view), spot = outer
            // cone with the inner (full-brightness) cone inside it, directional = arrow and parallel rays, area = the panel
            // with its facing arrow and the range sphere. The shapes come from editor/SceneGizmos.hpp (tested).
            if (auto* lt = up->GetComponent<Light>()) {
                const bool sell = (up.get() == ed.selected());
                auto chan = [](float v) { return (int)(Mathf::Clamp(v, 0.0f, 1.0f) * 185.0f) + 70; };
                const Color lc = lt->EffectiveColor();
                const int cr = chan(lc.r), cg = chan(lc.g), cb = chan(lc.b);
                const ImU32 col = IM_COL32(cr, cg, cb, sell ? 255 : 150);
                const ImU32 dim = IM_COL32(cr, cg, cb, sell ? 140 : 60);
                const oked::gizmo::Frame lf = LightGizmoFrame(*t);
                const oked::gizmo::LightShape ls = LightGizmoShape(*lt);
                for (const oked::gizmo::Seg& sg : oked::gizmo::LightGizmo(lf, ls, &eye))   // on top of the meshes, like the icons
                    QueueIkLine(sg.a, sg.b, sg.strong ? col : dim, sell ? 1.6f : 1.0f);
                ImVec2 sp;   // billboard icon + name at the light's position
                if (project(p, sp)) {
                    const float k = oked::gizmo::IconScale((p - eye).Magnitude());
                    lightIcon(sp, sell ? IM_COL32(255, 220, 90, 255) : IM_COL32(cr, cg, cb, 255), (int)lt->type, sell, k);
                    if (!sell) iconLabel(sp, up->name.c_str(), col);
                    if (!up->editorLocked && !up->GetComponent<Camera>()) gizmoIcons.push_back({up.get(), {sp.x, sp.y, 12.0f * k}});
                }
            }

            // 3D collider wireframes.
            if (g_showColliders) {
                const Vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
                (void)X; (void)Y; (void)Z;
                for (Collider3D* wcol : up->GetComponents<Collider3D>()) {     // every collider, drawn as the shape it really is
                    if (!wcol->enabled) continue;
                    DrawShapeWire(wcol, [&](const Vec3& a, const Vec3& b) { line(a, b, kColliderCol, 1.0f); });
                }
            }
            if (auto* seat = up->GetComponent<Seat>()) {
                const ImU32 scol = IM_COL32(80, 210, 140, 220);
                const Vec3 sit = seat->SitWorld();
                const Vec3 ex = seat->ExitWorld();
                line(sit, sit + Vec3{0, 0.35f, 0}, scol, 2.0f);
                const Vec3 fwd = seat->FaceWorld() * Vec3{0, 0, -1};
                const Vec3 tip = sit + Vec3{0, 0.08f, 0} + fwd * 0.55f;
                line(sit + Vec3{0, 0.08f, 0}, tip, scol, 2.0f);
                line(tip, tip - fwd * 0.12f + Vec3{fwd.z, 0, -fwd.x} * 0.08f, scol, 2.0f);
                line(tip, tip - fwd * 0.12f - Vec3{fwd.z, 0, -fwd.x} * 0.08f, scol, 2.0f);
                line(ex, ex + Vec3{0, 0.22f, 0}, IM_COL32(210, 190, 70, 200), 1.5f);
            }
            // Patrol route gizmo: the selected NPC's waypoints as an orange
            // polyline with numbered ticks (closed when the route loops) —
            // visible in edit mode so click-placement gives instant feedback.
            if (auto* wnc = up->GetComponent<NPCController>()) {
                // Vision gizmo (selected NPC): the sight cone as a yellow arc at
                // eye height with edge lines, plus a blue hearing ring — so
                // perception tuning is visual instead of guess-numbers-and-play.
                if (ed.selected() == up.get() && wnc->sightRange > 0.0f) {
                    Vec3 eye = p; eye.y += wnc->eyeHeight;
                    Vec3 fwd = t->Forward(); fwd.y = 0.0f;
                    float fl = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
                    if (fl < 1e-4f) fwd = Vec3{0, 0, 1}; else fwd = fwd * (1.0f / fl);
                    const ImU32 scol = IM_COL32(255, 205, 70, 200);
                    float fov  = Mathf::Clamp(wnc->fieldOfView, 4.0f, 360.0f);
                    float half = fov * 0.5f * Mathf::Deg2Rad;
                    float baseA = std::atan2(fwd.x, fwd.z);
                    int segs = (int)(fov / 8.0f) + 2;
                    Vec3 prevPt{0, 0, 0}; bool havePt = false;
                    for (int s = 0; s <= segs; ++s) {
                        float a = baseA - half + (half * 2.0f) * (float)s / (float)segs;
                        Vec3 q{eye.x + std::sin(a) * wnc->sightRange, eye.y,
                               eye.z + std::cos(a) * wnc->sightRange};
                        if (havePt) line(prevPt, q, scol, 1.5f);
                        prevPt = q; havePt = true;
                    }
                    if (fov < 359.0f) {
                        float a0 = baseA - half, a1 = baseA + half;
                        line(eye, Vec3{eye.x + std::sin(a0) * wnc->sightRange, eye.y,
                                       eye.z + std::cos(a0) * wnc->sightRange}, scol, 1.5f);
                        line(eye, Vec3{eye.x + std::sin(a1) * wnc->sightRange, eye.y,
                                       eye.z + std::cos(a1) * wnc->sightRange}, scol, 1.5f);
                    }
                    if (wnc->hearingRange > 0.0f)
                        ring(p, Vec3{1, 0, 0}, Vec3{0, 0, 1}, wnc->hearingRange,
                             IM_COL32(110, 175, 255, 150));
                }
                bool showRoute = (ed.selected() == up.get() || g_wpPlace == wnc) && !wnc->waypoints.empty();
                if (showRoute) {
                    const ImU32 wcol = IM_COL32(245, 165, 60, 230);
                    for (std::size_t i = 0; i < wnc->waypoints.size(); ++i) {
                        Vec3 w = wnc->waypoints[i]; w.y += 0.05f;
                        line(w, Vec3{w.x, w.y + 0.5f, w.z}, wcol, 2.0f);
                        if (i + 1 < wnc->waypoints.size()) {
                            Vec3 n2 = wnc->waypoints[i + 1]; n2.y += 0.05f;
                            line(w, n2, wcol, 2.0f);
                        }
                    }
                    if (wnc->patrolLoop && wnc->waypoints.size() > 2) {
                        Vec3 a = wnc->waypoints.back(), b = wnc->waypoints.front();
                        a.y += 0.05f; b.y += 0.05f;
                        line(a, b, wcol, 1.5f);
                    }
                }
            }
            // Spawner gizmo (selected): the scatter disc copies appear on.
            if (auto* sw = up->GetComponent<Spawner>()) {
                if (ed.selected() == up.get() && sw->spawnRadius > 0.0f) {
                    const ImU32 scol2 = IM_COL32(140, 235, 140, 190);
                    ring(p, Vec3{1, 0, 0}, Vec3{0, 0, 1}, sw->spawnRadius, scol2);
                    line(p, Vec3{p.x, p.y + 0.6f, p.z}, scol2, 2.0f);
                }
            }
            // Pathfinding debug: the planned A* route of a playing NPC or
            // click-to-move player, drawn as a cyan polyline with waypoint
            // ticks (done segments dimmed). Free visibility into why an agent
            // goes where it goes.
            if (ed.isPlaying()) {
                const std::vector<Vec3>* dbgPath = nullptr; int dbgIdx = 0;
                if (auto* nc = up->GetComponent<NPCController>()) { dbgPath = &nc->CurrentPath(); dbgIdx = nc->CurrentPathIndex(); }
                else if (auto* cc = up->GetComponent<ClickToMoveController>()) { dbgPath = &cc->CurrentPath(); dbgIdx = cc->CurrentPathIndex(); }
                if (dbgPath && dbgPath->size() > 1) {
                    const ImU32 done = IM_COL32(70, 140, 150, 120), todo = IM_COL32(70, 220, 235, 220);
                    for (std::size_t i = 0; i + 1 < dbgPath->size(); ++i) {
                        Vec3 a = (*dbgPath)[i], b = (*dbgPath)[i + 1];
                        a.y += 0.1f; b.y += 0.1f;
                        line(a, b, (int)i + 1 < dbgIdx ? done : todo, 2.0f);
                    }
                    for (std::size_t i = 0; i < dbgPath->size(); ++i) {
                        Vec3 w = (*dbgPath)[i]; w.y += 0.1f;
                        line(w, Vec3{w.x, w.y + 0.35f, w.z}, (int)i < dbgIdx ? done : todo, 2.0f);
                    }
                }
            }
        }
    }

    // Solid meshes: render z-buffered into a texture (correct per-pixel
    // occlusion) and blit it; transparent where empty so the grid shows through.
    // In the Game view, honor the active camera's ignoreObject (first-person body);
    // the Scene view always shows everything (ignore = null).
    const GameObject* viewIgnore = nullptr;
    if (gameView) {
        if (Camera* gc = SceneCamera(ed.scene())) {
            // While playing, trust ignoreObject. Guessing a hide from Show Body
            // during play made a third-person toggle erase the whole character.
            viewIgnore = GameViewBodyIgnore(gc, ed.isPlaying());
        }
    }
    // Render the 3D view at the display's TRUE physical pixel resolution. On a
    // high-DPI / Windows-scaled display, ImGui coords are logical pixels but the
    // renderer scales to physical pixels (SDL_RenderSetScale by the framebuffer
    // scale). Rendering the 3D texture at logical size left it to be LINEARLY
    // upscaled to physical — blurry, and it shimmers/crawls while the camera moves
    // (the resample shifts each frame). Rendering at physical size maps it 1:1, so
    // it's sharp and stable in motion. The texture is still drawn to the logical
    // canvas rect (AddImage), and SDL's scale maps that to the same physical area.
    float dpi = ImGui::GetIO().DisplayFramebufferScale.x;
    if (dpi < 1.0f || dpi > 4.0f) dpi = 1.0f;
    // The Game view honors the main camera's layer culling mask; the Scene view
    // always shows every layer so you can edit hidden objects.
    RenderCullingMask() = (gameView && SceneCamera(ed.scene())) ? SceneCamera(ed.scene())->cullingMask : ~0;
    float v3w = view3dMax.x - view3dMin.x, v3h = view3dMax.y - view3dMin.y;
    // Isolate mode (Scene view only): validate the target still exists, then
    // temporarily hide everything outside its subtree for this render (lights
    // stay on so the shading matches) — the same trick the Animation preview uses.
    if (g_isolate) {
        bool alive = false;
        for (const auto& up : ed.scene().Objects()) if (up.get() == g_isolate) { alive = true; break; }
        if (!alive) g_isolate = nullptr;
    }
    std::vector<GameObject*> isoHidden;
    if (g_isolate && !gameView) {
        for (const auto& up : ed.scene().Objects()) {
            GameObject* g = up.get();
            if (!g || !g->active || g->IsSelfOrDescendantOf(g_isolate)) continue;
            if (g->GetComponent<Light>()) continue;
            isoHidden.push_back(g);
            g->active = false;
        }
    }
    if (gameView) {
        if (Camera* fovCam = SceneCamera(ed.scene()))
            okay::visibility::RenderViewFovY() = fovCam->projection == Camera::Projection::Perspective
                ? fovCam->VerticalFovDegrees(v3h > 1.0f ? v3w / v3h : 1.0f) : 60.0f;
    } else {
        okay::visibility::RenderViewFovY() = g_editorFov;
    }
    okay::ui2d::Tex stackTex = nullptr;
    // An emulated device renders the game at its own resolution (scaled to the view), into its own texture slot.
    int devW = 0, devH = 0;
    const bool devRes = gameView && DevEmuRenderSize(canvasSize.x, canvasSize.y, dpi, devW, devH);
    const int gameSlot = gameView ? DevEmuRenderSlot() : 0;
    if (gameView) {
        const int fw = devRes ? devW : std::max(1, (int)(canvasSize.x * dpi));
        const int fh = devRes ? devH : std::max(1, (int)(canvasSize.y * dpi));
        stackTex = RenderCameraStackView(ed.scene(), fw, fh, gameSlot, viewIgnore);
    }
    if (stackTex)
        dl->AddImage((ImTextureID)stackTex, canvasPos, canvasEnd);
    else if (okay::ui2d::Tex tex = Render3DTexture(ed.scene(), vp, eye,
                                           devRes ? devW : (int)(v3w * dpi), devRes ? devH : (int)(v3h * dpi),
                                           gameSlot, viewIgnore))
        dl->AddImage((ImTextureID)tex, view3dMin, view3dMax);
    // The OpenGL renderer drew this view's particles inside the frame (read now: the camera previews below render again).
    const bool gpuParticles = !stackTex && g_view3DGpuParticles;
    for (GameObject* g : isoHidden) g->active = true;
    // Reference images (blueprint planes): each one a flat picture in the world (front, side or top), drawn over the view
    // at its opacity so a model can be traced. Corners are projected through the camera like everything else.
    if (!gameView && !ed.scene().refImages.empty()) {
        for (const RefImage& ri : ed.scene().refImages) {
            if (!ri.visible || ri.path.empty() || !(ri.width > 0.0f)) continue;
            okay::ui2d::Tex rt = GetThumb(ri.path);
            if (!rt) continue;
            int iw = 0, ih = 0; okay::pb::QueryTexture(g_sdlRenderer, rt, &iw, &ih);
            if (iw <= 0 || ih <= 0) continue;
            const std::array<Vec3, 4> c4 = okay::modeling::RefPlaneCorners((okay::modeling::RefPlane)std::clamp(ri.plane, 0, 2), ri.centre, ri.width, (float)ih / (float)iw, ri.flipX);
            ImVec2 sp[4]; bool ok = true;
            for (int k = 0; k < 4; ++k) { Vec4 cc = vp * Vec4{c4[k], 1}; if (!toScreen(cc, sp[k])) ok = false; }
            if (!ok) continue;                                           // a corner is behind the camera: skip this frame
            dl->AddImageQuad((ImTextureID)rt, sp[0], sp[1], sp[2], sp[3], ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1),
                             IM_COL32(255, 255, 255, (int)(std::clamp(ri.opacity, 0.0f, 1.0f) * 255.0f)));
        }
    }
    // The Bezier curve being built (Modeling > Generate): its line and control points, so you see what the Make buttons will use.
    if (!gameView && g_curveShow && g_curvePts.size() >= 2 && g_showGizmos) {
        const okay::modeling::BezierCurve bc = okay::modeling::CurveThrough(g_curvePts, g_curveClosed, g_curveTension);
        const std::vector<Vec3> line = okay::modeling::SampleCurve(bc, 12);
        ImVec2 pa{0, 0}; bool havePa = false;
        for (const Vec3& q : line) {
            ImVec2 sp; const bool ok = toScreen(vp * Vec4{q, 1}, sp);
            if (ok && havePa) dl->AddLine(pa, sp, IM_COL32(255, 170, 60, 230), 2.0f);
            pa = sp; havePa = ok;
        }
        if (g_curveClosed && line.size() > 1) { ImVec2 s0, s1; if (toScreen(vp * Vec4{line.back(), 1}, s0) && toScreen(vp * Vec4{line.front(), 1}, s1)) dl->AddLine(s0, s1, IM_COL32(255, 170, 60, 230), 2.0f); }
        for (const Vec3& q : g_curvePts) { ImVec2 sp; if (toScreen(vp * Vec4{q, 1}, sp)) dl->AddCircleFilled(sp, 4.0f, IM_COL32(255, 220, 120, 255)); }
    }
    // The Animation window's onion skin, on top of the meshes like the skeleton
    // overlay below: the rig at the keys around the playhead.
    if (!gameView && g_showGizmos)
        for (const AnimSceneLine& l : g_animSceneLines) clipLine(vp * Vec4{l.a, 1}, vp * Vec4{l.b, 1}, l.col, l.th);
    // The Navigation window's overlay (navmesh polygons, agent paths, obstacles), on top of the meshes too.
    if (!gameView && g_showGizmos)
        DrawNavigationOverlay(ed, dl, vp, center, canvasSize, canvasPos,
                              hovered && !g_uiHandled && !g_gizmoGrab && ed.view3D, io);
    // Splines: every curve, and the selected one's points, handles and point gizmo.
    if (!gameView && g_showGizmos)
        DrawSplineOverlay(ed, dl, vp, eye, center, canvasSize, canvasPos,
                          hovered && !g_uiHandled && !g_gizmoGrab && ed.view3D, io);
    // Level tools: foliage / terrain-layer brushes, the measuring tool, the decal box, the orthographic label.
    if (!gameView) {
        HandleLevelKeys(ed, hovered);
        DrawLevelOverlay(ed, dl, vp, center, canvasSize, hovered && !g_uiHandled && !g_gizmoGrab && ed.view3D, io);
    }
    // Volumes: every region as a translucent shape, the selected one's resize handles, and the draw-by-drag tool.
    if (!gameView && ed.view3D) {
        if (oked::DrawVolumeOverlay(ed, dl, vp, eye, center, canvasSize, canvasPos,
                                    hovered && !g_uiHandled && !g_gizmoGrab, io))
            g_uiHandled = true;
        oked::DrawWindOverlay(ed, dl, vp, center, canvasSize, canvasPos);   // wind zones and arrows
    }
    // Skeleton overlay on top of the meshes (built with the gizmos above).
    if (!gameView) {
        for (const SkelDraw& d : g_skelDraw) {
            if (d.shape) {
                dl->AddConvexPolyFilled(d.q, 4, d.fill);
                dl->AddPolyline(d.q, 4, d.edge, ImDrawFlags_Closed, d.thick);
            }
            dl->AddCircleFilled(d.head, d.dot, d.edge);
        }
        for (const IkOverlay& o : g_ikOverlay) {
            if (o.kind == 0) {
                clipLine(vp * Vec4{o.a, 1}, vp * Vec4{o.b, 1}, o.col, o.th);
                continue;
            }
            Vec4 c = vp * Vec4{o.a, 1};
            if (c.z + c.w <= 0.0001f) continue;
            ImVec2 s = projClip(c);
            if (o.kind == 1) {
                dl->AddText(ImVec2(s.x + o.dx, s.y + o.dy), o.col, o.text);
            } else {
                dl->AddCircle(s, o.th, o.col, 20, 2.0f);
                dl->AddLine(ImVec2(s.x - o.th - 3.0f, s.y), ImVec2(s.x + o.th + 3.0f, s.y), o.col, 1.4f);
                dl->AddLine(ImVec2(s.x, s.y - o.th - 3.0f), ImVec2(s.x, s.y + o.th + 3.0f), o.col, 1.4f);
            }
        }
        for (const GizmoIconDraw& gi : gizmoIconDraws) {   // light and camera icons, over their own lines
            if (gi.type < 0) paintCameraIcon(gi.s, gi.col, gi.sel, gi.k);
            else paintLightIcon(gi.s, gi.col, gi.type, gi.sel, gi.k);
        }
    }
    // Banner so an "empty" viewport is never a mystery.
    if (g_isolate && !gameView) {
        char ib[128];
        std::snprintf(ib, sizeof(ib), "Isolating: %s   (Esc, Shift+I or the Isolate button to exit)",
                      g_isolate->name.c_str());
        ImVec2 its = ImGui::CalcTextSize(ib);
        ImVec2 ip((view3dMin.x + view3dMax.x - its.x) * 0.5f, view3dMin.y + 8.0f);
        dl->AddRectFilled(ImVec2(ip.x - 8, ip.y - 4), ImVec2(ip.x + its.x + 8, ip.y + its.y + 4),
                          IM_COL32(0, 0, 0, 160), 5.0f);
        dl->AddText(ip, ImGui::GetColorU32(AccentCol(1.0f)), ib);
    }

    // Highlight the selection with a clean yellow bounding box (12 edges).
    if (!gameView && g_showGizmos && ed.selected()) {
        if (auto* mr = ed.selected()->GetComponent<MeshRenderer>()) {
            Mat4 m = vp * ed.selected()->transform->LocalToWorldMatrix();
            Vec3 lo, hi; mr->DisplayMesh().Bounds(lo, hi);
            Vec4 corner[8];   // keep clip-space so the edges can be near-clipped
            for (int ci = 0; ci < 8; ++ci)
                corner[ci] = m * Vec4{Vec3{(ci & 1) ? hi.x : lo.x,
                                           (ci & 2) ? hi.y : lo.y,
                                           (ci & 4) ? hi.z : lo.z}, 1};
            static const int edges[12][2] = {
                {0,1},{1,3},{3,2},{2,0}, {4,5},{5,7},{7,6},{6,4}, {0,4},{1,5},{2,6},{3,7}};
            ImU32 y = IM_COL32(255, 200, 0, 220);
            for (auto& e : edges) clipLine(corner[e[0]], corner[e[1]], y, 1.5f);
        }
    }

    // Wireframe meshes (wireframe == true), plus the debug "Wireframe (all meshes)"
    // toggle which draws EVERY mesh as edges in the Scene view. Edges only, over the
    // solids, near-plane clipped so close-up geometry stays correct.
    for (const auto& up : objs) {
        GameObject* go = up.get();
        auto* mr = go->GetComponent<MeshRenderer>();
        if (!mr || !go->active) continue;
        if (!mr->wireframe && !(g_wireframeAll && !gameView)) continue;
        Mat4 m = vp * go->transform->LocalToWorldMatrix();
        ImU32 col = (go == ed.selected()) ? IM_COL32(255, 200, 0, 255) : ToColor(mr->color);
        const auto& v = mr->mesh.vertices;
        // Draw quad/feature edges only — hide flat triangulation diagonals so a
        // subdivided box reads as a clean grid, not a field of triangles (Blender-style).
        for (const auto& e : mr->mesh.VisibleEdges()) {
            Vec4 a = m * Vec4{v[e.first], 1}, b = m * Vec4{v[e.second], 1};
            clipLine(a, b, col, 1.0f);
        }
    }

    // Camera overlay (Scene view): the orbit camera's zoom / angle / position, so a screenshot says exactly where
    // you were looking from. Optional (Scene view menu), collapsible, semi-transparent, anchored to a corner and
    // stepped clear of the stats line, the camera inset and the isolation banner. Editor-only.
    Rc hudRect{}; bool hudDrawn = false;
    std::vector<Rc> hudAvoid;
    if (!gameView) {
        if (g_view.statsLine) hudAvoid.push_back(SceneStatsLineRect(canvasPos, canvasSize, SceneStatsLineText(ed, canvasPos, canvasSize)));
        if (canvasSize.x > 160.0f && canvasSize.y > 120.0f)   // the view-axis gizmo in the top-right corner (drawn after this, in DrawViewport)
            hudAvoid.push_back(okay::edlayout::MakeRc(canvasEnd.x - 94.0f, canvasPos.y + 2.0f, 92.0f, 92.0f));
        if (ed.selected() && ed.selected()->GetComponent<Camera>())   // the Camera Preview inset (any projection)
            hudAvoid.push_back(CameraPreviewRect(canvasSize, canvasEnd));
        { const Rc pr = ModePillsRect(ed, canvasPos, canvasSize); if (pr.Area() > 0.0f) hudAvoid.push_back(pr); }   // the Object / Edit mode pills, top centre
        if (g_isolate) {
            char ib[128];
            std::snprintf(ib, sizeof(ib), "Isolating: %s   (Esc, Shift+I or the Isolate button to exit)", g_isolate->name.c_str());
            const ImVec2 its = ImGui::CalcTextSize(ib);
            hudAvoid.push_back(okay::edlayout::MakeRc((canvasPos.x + canvasEnd.x - its.x) * 0.5f - 10, canvasPos.y + 4, its.x + 20, its.y + 8));
        }
    }
    if (!gameView && g_view.camHud) {
        char l1[64], l2[64], l3[80], l4[80], l5[48];
        std::snprintf(l1, sizeof(l1), "Zoom (dist): %.1f", ed.camDist);
        std::snprintf(l2, sizeof(l2), "Yaw: %.0f%s  Pitch: %.0f%s",
                      ed.camYaw, "\xc2\xb0", ed.camPitch, "\xc2\xb0");
        std::snprintf(l3, sizeof(l3), "Eye: (%.1f, %.1f, %.1f)", eye.x, eye.y, eye.z);
        std::snprintf(l4, sizeof(l4), "Target: (%.1f, %.1f, %.1f)",
                      ed.camTarget.x, ed.camTarget.y, ed.camTarget.z);
        std::snprintf(l5, sizeof(l5), "FOV: %.0f%s", g_editorFov, "\xc2\xb0");
        const char* lines[5] = {l1, l2, l3, l4, l5};
        const bool collapsed = g_view.camHudCollapsed;
        char title[64];
        if (collapsed) std::snprintf(title, sizeof(title), "Camera  dist %.1f", ed.camDist);
        else std::snprintf(title, sizeof(title), "Camera");
        const float lh = ImGui::GetTextLineHeight();
        const float headH = lh + 8.0f;
        float tw = ImGui::CalcTextSize(title).x + lh * 1.6f;
        if (!collapsed) for (const char* l : lines) tw = std::max(tw, ImGui::CalcTextSize(l).x + 16.0f);
        const Pt size{std::max(tw + 8.0f, 120.0f), collapsed ? headH : headH + lh * 5 + 12.0f};
        const auto pl = okay::edlayout::PlaceOverlay(Rc{canvasPos.x, canvasPos.y, canvasEnd.x, canvasEnd.y}, size,
                                                     (okay::edlayout::Corner)g_view.camHudCorner, 8.0f, hudAvoid);
        if (pl.visible) {
            hudRect = pl.rect; hudDrawn = true;
            const int bgA = (int)(2.3f * g_view.camHudOpacityPct);   // 20..100 % -> a see-through panel
            const ImVec2 a(pl.rect.x0, pl.rect.y0), b(pl.rect.x1, pl.rect.y1);
            dl->AddRectFilled(a, b, IM_COL32(12, 14, 20, bgA), 5.0f);
            dl->AddRect(a, b, IM_COL32(120, 230, 150, 70), 5.0f);
            const ImVec2 hmax(b.x, a.y + headH);
            const bool overHead = hovered && ImGui::IsMouseHoveringRect(a, hmax);
            if (overHead) dl->AddRectFilled(a, hmax, IM_COL32(255, 255, 255, 24), 5.0f);
            {   // fold arrow: down = open, right = collapsed
                const float r = lh * 0.28f; const ImVec2 c(a.x + 10.0f, a.y + headH * 0.5f);
                const ImU32 ac = IM_COL32(120, 230, 150, 255);
                if (collapsed) dl->AddTriangleFilled(ImVec2(c.x - r * 0.6f, c.y - r), ImVec2(c.x - r * 0.6f, c.y + r), ImVec2(c.x + r, c.y), ac);
                else dl->AddTriangleFilled(ImVec2(c.x - r, c.y - r * 0.6f), ImVec2(c.x + r, c.y - r * 0.6f), ImVec2(c.x, c.y + r), ac);
            }
            DrawOutlinedText(dl, ImVec2(a.x + 10.0f + lh * 0.7f, a.y + 4.0f), IM_COL32(150, 240, 175, 255), title);
            if (!collapsed)
                for (int i = 0; i < 5; ++i)
                    DrawOutlinedText(dl, ImVec2(a.x + 10.0f, a.y + headH + 2.0f + lh * i), IM_COL32(120, 230, 150, 255), lines[i]);
            if (overHead) {
                ImGui::SetTooltip(collapsed ? "Camera overlay: click to expand" : "Camera overlay: click to collapse\n(corner, opacity and on / off: the ... menu above the view)");
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { g_view.camHudCollapsed = !collapsed; g_uiHandled = true; SaveSettings(); }
            }
        }
    }

    // Names near objects: the selected object's draggable name chip, then camera and light names. Each takes a spot
    // clear of the gizmo handles, the stats line, the camera overlay and the other names; a crowded view fades the
    // camera and light names. (Off with "Object names": the Hierarchy rows still drag an object into a script slot.)
    if (!gameView && g_view.showNames) {
        int selReq = -1;
        Rc selBody{}; std::vector<okay::edlayout::Seg> selAvoid; float selAvoidPad = 0.0f;   // the selected object's outline and gizmo lines
        if (GameObject* sel = ed.selected(); sel && sel->transform) {
            const Vec3 P = sel->transform->Position();
            ImVec2 sp;
            if (toScreen(vp * Vec4{P, 1}, sp)) {
                // Handles reach about camDist * 0.18 in world units: measure that on screen.
                float gz = g_showGizmos ? 0.0f : 6.0f;
                if (g_showGizmos) {
                    const float L = ed.camDist * 0.18f;
                    for (const Vec3& ax : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
                        ImVec2 q;
                        if (toScreen(vp * Vec4{P + ax * L, 1}, q)) gz = std::max(gz, std::sqrt((q.x - sp.x) * (q.x - sp.x) + (q.y - sp.y) * (q.y - sp.y)));
                    }
                    gz = Mathf::Clamp(gz, 24.0f, 150.0f) + 6.0f;
                }
                selReq = (int)sceneLabels.size();
                SceneLabel sl{sp, "", 0, gz, 100, true};
                sl.size = SceneObjectChipSize(sel);
                sceneLabels.push_back(sl);

                // The object's outline on screen (its mesh bounds, else a small box at its origin), so the name sits
                // just above it. It used to sit outside the whole gizmo circle, a gizmo's length to the right, which
                // put A's name on the next cube over.
                selBody = okay::edlayout::MakeRc(sp.x - 6.0f, sp.y - 6.0f, 12.0f, 12.0f);
                if (auto* mr = sel->GetComponent<MeshRenderer>()) {
                    Vec3 lo, hi; mr->DisplayMesh().Bounds(lo, hi);
                    const Mat4 m = vp * sel->transform->LocalToWorldMatrix();
                    okay::edlayout::Rc box{1e30f, 1e30f, -1e30f, -1e30f}; bool all = true;
                    for (int ci = 0; ci < 8 && all; ++ci) {
                        ImVec2 c;
                        all = toScreen(m * Vec4{Vec3{(ci & 1) ? hi.x : lo.x, (ci & 2) ? hi.y : lo.y, (ci & 4) ? hi.z : lo.z}, 1}, c);
                        box.x0 = std::min(box.x0, c.x); box.y0 = std::min(box.y0, c.y);
                        box.x1 = std::max(box.x1, c.x); box.y1 = std::max(box.y1, c.y);
                    }
                    if (all && hi.x >= lo.x) selBody = box;   // a corner behind the camera: keep the small box
                }
                // The transform gizmo's handles, worked out as the gizmo draws them further down: the name must not
                // cover an arm (or a ring for Rotate), or a click on the name would land on the handle's grab zone.
                const bool gizmoDrawn = g_showGizmos && !(g_meshEdit && g_meshEditObj == sel && sel->GetComponent<MeshRenderer>()) &&
                                        !(g_colliderEdit && ColliderHandlesFor(sel)) && !SplinePointPicked(ed);
                if (gizmoDrawn) {
                    Transform* t = sel->transform;
                    const bool noScale = sel->GetComponent<Camera>() != nullptr;
                    const Tool tool = (noScale && g_tool == Tool::Scale) ? Tool::Move : g_tool;
                    const float L = ed.camDist * 0.18f;
                    Vec3 axis[3] = {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};
                    if (g_gizmoLocal || tool == Tool::Scale) { axis[0] = t->Right(); axis[1] = t->Up(); axis[2] = t->Forward(); }
                    const okay::edlayout::Pt o{sp.x, sp.y};
                    selAvoid.push_back({o, o});                                     // the centre dot
                    if (tool == Tool::Rotate) {
                        const Vec3 vdir = (eye - P).Normalized();
                        const Vec3 vright = Vec3::Cross(Vec3::Up, vdir).Normalized(), vup = Vec3::Cross(vdir, vright);
                        const int seg = 32;
                        for (int i = 0; i < 4; ++i) {
                            const Vec3 u = i < 3 ? axis[(i + 1) % 3] : vright, v = i < 3 ? axis[(i + 2) % 3] : vup;
                            const float rad = i < 3 ? L : L * 1.2f;
                            ImVec2 prev; bool prevOk = toScreen(vp * Vec4{P + u * rad, 1}, prev);
                            for (int k = 1; k <= seg; ++k) {
                                const float a = (float)k / seg * 2.0f * Mathf::PI;
                                ImVec2 cur; const bool curOk = toScreen(vp * Vec4{P + (u * Mathf::Cos(a) + v * Mathf::Sin(a)) * rad, 1}, cur);
                                if (prevOk && curOk) selAvoid.push_back({{prev.x, prev.y}, {cur.x, cur.y}});
                                prev = cur; prevOk = curOk;
                            }
                        }
                        selAvoidPad = 8.0f;                                         // the ring grab distance
                    } else {
                        for (int i = 0; i < 3; ++i) {
                            ImVec2 tip;
                            if (toScreen(vp * Vec4{P + axis[i] * L, 1}, tip)) selAvoid.push_back({o, {tip.x, tip.y}});
                        }
                        selAvoidPad = 11.0f;                                        // the arm grab distance (covers the knobs)
                    }
                }
            }
        }
        if (!sceneLabels.empty()) {
            std::vector<okay::edlayout::LabelReq> reqs;
            for (const SceneLabel& l : sceneLabels) {
                const ImVec2 ts = l.selected ? l.size : ImGui::CalcTextSize(l.text.c_str());
                okay::edlayout::LabelReq q; q.anchor = {l.anchor.x, l.anchor.y}; q.size = {ts.x, ts.y};
                q.keepOut = l.keepOut; q.priority = l.priority;
                if ((int)reqs.size() == selReq) { q.hasBody = true; q.body = selBody; q.avoid = selAvoid; q.avoidPad = selAvoidPad; }
                reqs.push_back(q);
            }
            std::vector<Rc> obstacles = hudAvoid;
            if (hudDrawn) obstacles.push_back(hudRect);
            const Rc canvasRc{canvasPos.x, canvasPos.y, canvasEnd.x, canvasEnd.y};
            const auto placed = okay::edlayout::PlaceLabels(reqs, canvasRc, obstacles);
            const float fade = okay::edlayout::CrowdFade((int)sceneLabels.size(), canvasSize.x * canvasSize.y);
            for (std::size_t i = 0; i < sceneLabels.size(); ++i) {
                const SceneLabel& l = sceneLabels[i]; const auto& pl = placed[i];
                if (!pl.visible) continue;
                if (l.anchor.x < canvasPos.x || l.anchor.x > canvasEnd.x || l.anchor.y < canvasPos.y || l.anchor.y > canvasEnd.y) continue;
                const float a = pl.alpha * (l.selected ? 1.0f : fade);
                if (pl.leader) dl->AddLine(l.anchor, ImVec2((pl.rect.x0 + pl.rect.x1) * 0.5f, (pl.rect.y0 + pl.rect.y1) * 0.5f),
                                           IM_COL32(255, 255, 255, (int)(110 * a)), 1.0f);
                if ((int)i == selReq) { chipPlan.valid = true; chipPlan.pos = ImVec2(pl.rect.x0 + 2.0f, pl.rect.y0 + 2.0f); chipPlan.alpha = std::max(0.55f, a); continue; }
                const ImVec2 tp(pl.rect.x0 + 2.0f, pl.rect.y0 + 2.0f);
                dl->AddRectFilled(ImVec2(pl.rect.x0, pl.rect.y0), ImVec2(pl.rect.x1, pl.rect.y1), IM_COL32(12, 14, 20, (int)(120 * a)), 3.0f);
                DrawOutlinedText(dl, tp, l.col, l.text.c_str(), a, pl.scale);
            }
        }
    }

    // In-world UI projector for this (perspective) view, matching the view*projection
    // the scene is rendered with (same helper EditUIWidgets used, so pick/drag and
    // rendering agree). This is what lets you see and grab in-world UI while editing.
    SetEditorWorldUIProjector(ed, canvasSize, /*view3D=*/true, gameView);

    // Screen-space UI draws on top of the 3D view too, so UI added to a 3D
    // project (HUD, menus, buttons) is visible here and in the Game view.
    // UI lives in its OWN section — the dedicated UI Only mode / UI tab — never mixed
    // into the 3D or 2D scene while you edit world objects. So the Scene view never
    // overlays the Canvas; only the Game view (what the player sees) draws UI here.
    if (gameView || (g_showUIOverlay && !g_uiOnlyMode)) DrawUIOverlay(ed, dl, canvasPos, canvasSize, gameView);

    // Camera Preview: when a Camera is selected (perspective or orthographic), show what
    // it sees in a small inset in the corner of the Scene view (slot 2 so it
    // doesn't clobber the Scene/Game textures).
    if (!gameView && ed.selected()) {
        if (auto* pc = ed.selected()->GetComponent<Camera>()) {
            float pw = Mathf::Clamp(canvasSize.x * 0.28f, 140.0f, 320.0f);
            float ph = pw * 9.0f / 16.0f;
            ImVec2 pmin(canvasEnd.x - pw - 10, canvasEnd.y - ph - 10);
            ImVec2 pmax(canvasEnd.x - 10, canvasEnd.y - 10);
            Color bg = pc->backgroundColor;
            dl->AddRectFilled(pmin, pmax, IM_COL32((int)(bg.r * 255), (int)(bg.g * 255),
                                                   (int)(bg.b * 255), 255));
            Mat4 cvp = pc->ProjectionMatrix(pw / ph) * pc->ViewMatrix();
            Vec3 ceye = ed.selected()->transform->Position();
            // Drawn again every few frames (or at once for another camera or size); the last picture in between.
            okay::ui2d::Tex ptex = PreviewInsetDue(ed.selected(), (int)pw, (int)ph)
                ? Render3DTexture(ed.scene(), cvp, ceye, (int)pw, (int)ph, 2, pc->ignoreObject) : g_view3DTex[2];
            if (ptex) dl->AddImage((ImTextureID)ptex, pmin, pmax);
            dl->AddRect(pmin, pmax, IM_COL32(255, 255, 255, 180));
            dl->AddText(ImVec2(pmin.x + 4, pmin.y - 16), IM_COL32(220, 220, 230, 255),
                        "Camera Preview");
        }
    }

    // Camera Preview for a selected camera rig: what the shot sees, from where it would stand (while playing, from where it is).
    if (!gameView && ed.selected() && !ed.selected()->GetComponent<Camera>()) {
        if (auto* pv = ed.selected()->GetComponent<VirtualCamera>(); pv && ed.selected()->transform) {
            float pw = Mathf::Clamp(canvasSize.x * 0.28f, 140.0f, 320.0f);
            float ph = pw * 9.0f / 16.0f;
            ImVec2 pmin(canvasEnd.x - pw - 10, canvasEnd.y - ph - 10);
            ImVec2 pmax(canvasEnd.x - 10, canvasEnd.y - 10);
            Vec3 ppos = ed.selected()->transform->Position(); Quat prot = ed.selected()->transform->Rotation();
            if (!ed.isPlaying()) pv->IdealPose(ppos, prot);
            dl->AddRectFilled(pmin, pmax, IM_COL32(49, 77, 121, 255));
            const Mat4 view = (Mat4::Translate(ppos) * Mat4::Rotate(prot)).Inverse();
            const Mat4 cvp = Mat4::Perspective(Mathf::Clamp(pv->fieldOfView, 5.0f, 170.0f), pw / ph, 0.3f, 4000.0f) * view;
            okay::ui2d::Tex ptex = PreviewInsetDue(ed.selected(), (int)pw, (int)ph)
                ? Render3DTexture(ed.scene(), cvp, ppos, (int)pw, (int)ph, 2, nullptr) : g_view3DTex[2];
            if (ptex) dl->AddImage((ImTextureID)ptex, pmin, pmax);
            dl->AddRect(pmin, pmax, IM_COL32(255, 255, 255, 180));
            dl->AddText(ImVec2(pmin.x + 4, pmin.y - 16), IM_COL32(220, 220, 230, 255), "Camera Preview (this rig)");
            if (pv->useZones) {   // the dead zone (green) and soft zone (orange) drawn on the picture itself
                const float cx = 0.5f * (pmin.x + pmax.x), cy = 0.5f * (pmin.y + pmax.y);
                auto zr = [&](float zw, float zh, ImU32 c3) {
                    dl->AddRect(ImVec2(cx - zw * pw * 0.5f, cy - zh * ph * 0.5f), ImVec2(cx + zw * pw * 0.5f, cy + zh * ph * 0.5f), c3);
                };
                zr(Mathf::Clamp(pv->deadZoneW, 0.0f, 1.0f), Mathf::Clamp(pv->deadZoneH, 0.0f, 1.0f), IM_COL32(110, 230, 120, 255));
                zr(Mathf::Clamp(std::max(pv->softZoneW, pv->deadZoneW), 0.0f, 1.0f), Mathf::Clamp(std::max(pv->softZoneH, pv->deadZoneH), 0.0f, 1.0f), IM_COL32(255, 170, 60, 255));
            }
        }
    }

    // Raycast visual feedback: for the selected object, draw any Action List
    // raycast (condition or instruction) as a line in the chosen direction, doing a
    // live edit-time cast so you SEE where it points and what it hits. Green to the
    // hit point (with a marker), faded red beyond; solid yellow when it hits nothing.
    if (!gameView && g_showGizmos && ed.selected() && ed.selected()->transform) {
        GameObject* sel = ed.selected();
        auto resolveDir = [&](const std::string& tok) -> Vec3 {
            Transform* t = sel->transform;
            if (tok == "forward") return t->Forward();
            if (tok == "back")    return t->Forward() * -1.0f;
            if (tok == "up")      return t->Up();
            if (tok == "down")    return t->Up() * -1.0f;
            if (tok == "right")   return t->Right();
            if (tok == "left")    return t->Right() * -1.0f;
            if (tok.rfind("toward:", 0) == 0) {
                if (GameObject* tg = ed.scene().Find(tok.substr(7)))
                    if (tg->transform) {
                        Vec3 d = tg->transform->Position() - t->Position();
                        if (d.SqrMagnitude() > 1e-8f) return d.Normalized();
                    }
            }
            return t->Forward();
        };
        auto C = [&](const Vec3& p) { return vp * Vec4{p.x, p.y, p.z, 1.0f}; };
        for (const PlayerGizmo::Seg& sg : PlayerGizmo::Lines(sel))   // a selected player: feet ring, slope limit spokes, step height ring
            clipLine(C(sg.a), C(sg.b), sg.kind == 1 ? IM_COL32(255, 190, 60, 230) : sg.kind == 2 ? IM_COL32(120, 220, 120, 230) : IM_COL32(90, 200, 255, 230), 1.5f);
        auto drawRay = [&](const ActionList::Item& it) {
            if (it.op.rfind("raycast", 0) != 0) return;
            std::size_t dirIdx = (it.op == "raycast_tag" || it.op == "raycast_name") ? 1 : 0;
            std::string tok = dirIdx < it.args.size() ? it.args[dirIdx] : std::string("forward");
            float dist = (dirIdx + 1 < it.args.size()) ? (float)std::atof(it.args[dirIdx + 1].c_str()) : 100.0f;
            if (dist <= 0.0f) dist = 100.0f;
            Vec3 o = sel->transform->Position();
            Vec3 d = resolveDir(tok).Normalized();
            Vec3 end = o + d * dist;
            RaycastHit3D h = ed.scene().physics3D().Raycast(ed.scene(), o, d, dist, sel);
            if (h.hit) {
                clipLine(C(o), C(h.point), IM_COL32(80, 230, 120, 255), 2.5f);
                clipLine(C(h.point), C(end), IM_COL32(230, 90, 90, 110), 1.0f);
                ImVec2 sp; if (toScreen(C(h.point), sp)) {
                    dl->AddCircleFilled(sp, 4.0f, IM_COL32(80, 230, 120, 255));
                    dl->AddCircle(sp, 6.5f, IM_COL32(255, 255, 255, 220), 0, 1.5f);
                }
            } else {
                clipLine(C(o), C(end), IM_COL32(255, 210, 80, 255), 2.0f);
                ImVec2 sp; if (toScreen(C(end), sp)) dl->AddCircle(sp, 4.0f, IM_COL32(255, 210, 80, 200));
            }
        };
        for (ActionList* al : sel->GetComponents<ActionList>()) {
            for (auto& c : al->conditions)   drawRay(c);
            for (auto& i : al->instructions) drawRay(i);
            for (auto& h : al->extraHandlers) {
                for (auto& c : h.conditions)   drawRay(c);
                for (auto& i : h.instructions) drawRay(i);
            }
        }
    }

    // Physics debug view (Scene AND Game view, so you can watch it while playing):
    // every 3D collider by its true shape (green solid, blue trigger, grey asleep),
    // joints (orange line, red when broken), this frame's contacts (red dot + normal) and the rays scripts cast (green to
    // the hit with a white normal, yellow on a miss). Off = nothing is drawn and the
    // physics records nothing.
    if (g_physDebug) {
        auto C = [&](const Vec3& p) { return vp * Vec4{p.x, p.y, p.z, 1.0f}; };
        auto line = [&](const Vec3& a, const Vec3& b, ImU32 col, float th = 1.5f) { clipLine(C(a), C(b), col, th); };
        auto ring = [&](const Vec3& c, const Vec3& u, const Vec3& v, float r, ImU32 col) {
            Vec3 prev = c + u * r;
            for (int k = 1; k <= 24; ++k) {
                float a = (float)k / 24.0f * 6.2831853f;
                Vec3 cur = c + u * (r * Mathf::Cos(a)) + v * (r * Mathf::Sin(a));
                line(prev, cur, col, 1.25f);
                prev = cur;
            }
        };
        // Two unit vectors perpendicular to n (for rings around an axis).
        auto basis = [](const Vec3& n, Vec3& u, Vec3& v) {
            Vec3 t = Mathf::Abs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
            u = Vec3::Cross(n, t).Normalized(); v = Vec3::Cross(n, u);
        };
        for (const auto& up : objs) {
            if (!up->active) continue;
            auto* rb = up->GetComponent<Rigidbody3D>();
            for (Collider3D* col : up->GetComponents<Collider3D>()) {
                if (!col->enabled) continue;
                ImU32 cc = col->isTrigger ? IM_COL32(90, 170, 255, 230)
                         : (rb && rb->sleeping) ? IM_COL32(140, 150, 140, 200) : IM_COL32(90, 230, 120, 230);
                if (auto* mcol = dynamic_cast<MeshCollider3D*>(col); mcol && mcol->HasTriangles()) {
                    // The real collision geometry: exact triangles, or the convex hull on a dynamic body.
                    const TriMesh& tm = mcol->UsesConvexHull() ? mcol->HullTris() : mcol->Tris();
                    Mat4 w = mcol->WorldMatrix();
                    int nt = tm.TriangleCount();
                    int stride = std::max(1, nt / 1500);
                    for (int ti = 0; ti < nt; ti += stride) {
                        Vec3 a, b, c; tm.Triangle(ti, a, b, c);
                        a = w.MultiplyPoint(a); b = w.MultiplyPoint(b); c = w.MultiplyPoint(c);
                        line(a, b, cc, 1.0f); line(b, c, cc, 1.0f); line(c, a, cc, 1.0f);
                    }
                } else {   // every other shape, drawn as the shape it really is (an oriented box, rings, hull edges, a grid ...)
                    DrawShapeWire(col, [&](const Vec3& a, const Vec3& b) { line(a, b, cc, 1.25f); });
                }
            }
        }
        for (const auto& up : objs) {   // velocity arrows (cyan): how fast and which way each awake body moves
            if (!up->active) continue;
            auto* vrb = up->GetComponent<Rigidbody3D>();
            if (!vrb || vrb->bodyType == Rigidbody3D::BodyType::Static || vrb->sleeping || !up->transform) continue;
            const float sp2 = vrb->velocity.SqrMagnitude();
            if (!(sp2 > 0.04f)) continue;
            const Vec3 from = up->transform->Position(), to = from + vrb->velocity * 0.3f;
            const ImU32 vc = IM_COL32(60, 220, 240, 255);
            line(from, to, vc, 2.0f);
            const Vec3 dirn = vrb->velocity.Normalized(); Vec3 hu, hv; basis(dirn, hu, hv);
            line(to, to - dirn * 0.25f + hu * 0.1f, vc, 2.0f); line(to, to - dirn * 0.25f - hu * 0.1f, vc, 2.0f);
        }
        {   // the stats readout: what the last physics step did
            const PhysicsStepStats& ps = ed.scene().physics3D().Stats();
            char buf[160];
            std::snprintf(buf, sizeof buf, "Physics: %d bodies (%d awake, %d asleep), %d contacts, %d groups, %d fast bodies swept",
                          ps.bodies, ps.awake, ps.asleep, ps.contacts, ps.islands, ps.sweeps);
            dl->AddText(ImVec2(view3dMin.x + 8.0f, view3dMin.y + 8.0f), IM_COL32(255, 255, 255, 230), buf);
        }
        for (const PhysicsDebugContact3D& ct : ed.scene().physics3D().DebugContacts()) {
            ImU32 kc = ct.trigger ? IM_COL32(90, 170, 255, 255) : IM_COL32(255, 80, 70, 255);
            line(ct.point, ct.point + ct.normal * 0.5f, kc, 2.0f);
            ImVec2 sp; if (toScreen(C(ct.point), sp)) dl->AddCircleFilled(sp, 3.5f, kc);
        }
        for (const PhysicsDebugJoint3D& jt : ed.scene().physics3D().DebugJoints()) {   // joints: orange line between what they hold, red when broken
            const ImU32 jc = jt.broken ? IM_COL32(255, 60, 60, 255) : IM_COL32(255, 160, 40, 255);
            line(jt.a, jt.b, jc, 2.0f);
            ImVec2 sa, sb; if (toScreen(C(jt.a), sa)) dl->AddCircleFilled(sa, 3.0f, jc); if (toScreen(C(jt.b), sb)) dl->AddCircleFilled(sb, 3.0f, jc);
        }
        for (const PhysicsDebugRay3D& r : ed.scene().physics3D().DebugRays()) {
            if (r.hit) {
                line(r.from, r.point, IM_COL32(80, 230, 120, 255), 2.0f);
                line(r.point, r.point + r.normal * 0.4f, IM_COL32(255, 255, 255, 230), 1.5f);
                if (r.radius > 0.0f) {   // the cast ball where it stopped
                    Vec3 u, v, c = r.point + r.normal * r.radius; basis(r.normal, u, v);
                    ring(c, u, v, r.radius, IM_COL32(80, 230, 120, 200));
                }
                ImVec2 sp; if (toScreen(C(r.point), sp)) dl->AddCircleFilled(sp, 3.5f, IM_COL32(80, 230, 120, 255));
            } else {
                line(r.from, r.to, IM_COL32(255, 210, 80, 220), 1.5f);
            }
        }
    }

    // GPU frames do not read depth back. When something is drawn on top of the
    // picture (particles, lines, trails), fill a half-resolution depth buffer the
    // same way the player does so those ribbons hide behind solid meshes.
    if (!okay::SceneOcclusionDepth().valid) {
        const bool overlay = okay::SceneHasOverlayNeedingDepth(ed.scene(), gpuParticles);   // live particles (unless on the GPU), lines or trails
        if (overlay && v3w > 2.0f && v3h > 2.0f) {
            static Raster occWork; static std::vector<std::uint32_t> occDown;
            const int hw = std::max(1, std::min((int)(v3w * dpi) / 2, 427)), hh = std::max(1, hw * (int)(v3h * dpi) / std::max(1, (int)(v3w * dpi)));   // half resolution, never above 427 wide
            FillOcclusionDepth(occWork, occDown, ed.scene(), vp, eye, hw, hh, viewIgnore);
        }
    }
    // Particles: camera-facing billboards projected with the 3D camera. Collected,
    // depth-sorted back-to-front, and drawn as soft volumetric puffs (a faint outer
    // halo + bright core) so the now-3D particle motion reads as real depth. This
    // runs BEFORE the gameView early-return below, so particles show in the Game
    // view + during Play (they're a visual, not an interactive, element).
    // Not when the OpenGL renderer drew them inside the frame (gpuParticles).
    if (!gpuParticles) {
        // ax/ay are the half-extent screen axes of the billboard (length, width).
        struct PP { float depth; ImVec2 sp, ax, ay; float rad; ImU32 col; ImTextureID tex; bool stretch; };
        static std::vector<PP> pp; pp.clear();
        for (const auto& up : objs) {
            auto* ps = up->GetComponent<ParticleSystem>();
            if (!ps || !up->active) continue;
            ImTextureID ptex = ps->texture.empty() ? (ImTextureID)0
                               : (ImTextureID)GetThumb(ps->texture);   // sprite handle (0 = soft puff)
            const bool stretchMode = ps->renderMode == ParticleSystem::RenderMode::Stretch;
            for (const auto& p : ps->Particles()) {
                if (!p.alive) continue;
                Vec4 c = vp * Vec4{p.position, 1.0f};
                if (c.w <= 0.05f) continue;
                ImVec2 sp(center.x + (c.x / c.w) * canvasSize.x * 0.5f,
                          center.y - (c.y / c.w) * canvasSize.y * 0.5f);
                if (okay::SceneOcclusionDepth().valid) {
                    const float vw = std::max(1.0f, view3dMax.x - view3dMin.x);
                    const float vh = std::max(1.0f, view3dMax.y - view3dMin.y);
                    if (okay::ParticleOccluded((sp.x - view3dMin.x) / vw, (sp.y - view3dMin.y) / vh, c.w)) continue;
                }
                float rad = p.size * 0.5f / c.w * canvasSize.x * 0.5f;   // perspective size
                if (rad < 1.0f) rad = 1.0f; if (rad > 200.0f) rad = 200.0f;
                // Long axis: spin angle for billboards, screen-projected velocity for stretch.
                float ux, uy; bool stretched = false;
                float speed = std::sqrt(p.velocity.x*p.velocity.x + p.velocity.y*p.velocity.y + p.velocity.z*p.velocity.z);
                if (stretchMode && speed > 1e-3f) {
                    Vec3 vn = p.velocity * (1.0f / speed);
                    Vec4 c2 = vp * Vec4{p.position + vn, 1.0f};
                    if (c2.w > 0.05f) {
                        ImVec2 sp2(center.x + (c2.x / c2.w) * canvasSize.x * 0.5f,
                                   center.y - (c2.y / c2.w) * canvasSize.y * 0.5f);
                        float dx = sp2.x - sp.x, dy = sp2.y - sp.y, dl2 = std::sqrt(dx*dx + dy*dy);
                        if (dl2 > 1e-3f) { ux = dx / dl2; uy = dy / dl2; stretched = true; }
                    }
                }
                float len = rad, wid = rad;
                if (stretched) len = rad * (1.0f + ps->stretchScale * speed);
                else { float a = p.rotation * 0.01745329f; ux = std::cos(a); uy = std::sin(a); }
                ImVec2 ax(ux * len, uy * len), ay(-uy * wid, ux * wid);
                pp.push_back({c.w, sp, ax, ay, rad, ToColor(p.color), ptex, stretched});
            }
        }
        std::sort(pp.begin(), pp.end(), [](const PP& a, const PP& b) { return a.depth > b.depth; });
        for (const PP& q : pp) {
            ImVec2 p1(q.sp.x - q.ax.x - q.ay.x, q.sp.y - q.ax.y - q.ay.y);
            ImVec2 p2(q.sp.x + q.ax.x - q.ay.x, q.sp.y + q.ax.y - q.ay.y);
            ImVec2 p3(q.sp.x + q.ax.x + q.ay.x, q.sp.y + q.ax.y + q.ay.y);
            ImVec2 p4(q.sp.x - q.ax.x + q.ay.x, q.sp.y - q.ax.y + q.ay.y);
            if (q.tex) {
                dl->AddImageQuad(q.tex, p1, p2, p3, p4,
                                 ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), q.col);
            } else if (q.stretch) {
                dl->AddQuadFilled(p1, p2, p3, p4, q.col);   // untextured streak
            } else {
                ImU32 halo = (q.col & 0x00FFFFFFu) | ((((q.col >> 24) & 0xFF) / 3) << 24);  // 1/3 alpha
                dl->AddCircleFilled(q.sp, q.rad * 1.6f, halo, 12);   // soft outer glow
                dl->AddCircleFilled(q.sp, q.rad, q.col, 12);          // bright core
            }
        }
    }
    // Line and Trail Renderers: ribbons built on the CPU, blended over the image like the particles.
    DrawLinesAndTrails(ed, dl, vp, eye, view3dMin, view3dMax, viewIgnore, RenderCullingMask(),
                       okay::SceneOcclusionDepth().valid ? &ParticleOccluded : nullptr);

    dl->PopClipRect();

    if (gameView) return;   // the Game view is non-interactive

    // ---- Terrain sculpt brush: drag on the terrain to raise it (Shift lowers).
    //      Unprojects the cursor to a world ray and intersects the terrain's
    //      ground plane, then raises heights within the brush radius. ----
    if (ed.selected() && g_terrainSculpt && hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left) && !LevelBrushActive(ed)) {
        if (auto* terr = ed.selected()->GetComponent<Terrain>()) {
            float ndcx = 2.0f * (io.MousePos.x - canvasPos.x) / canvasSize.x - 1.0f;
            float ndcy = 1.0f - 2.0f * (io.MousePos.y - canvasPos.y) / canvasSize.y;
            Mat4 inv = vp.Inverse();
            Vec4 pn = inv * Vec4{ndcx, ndcy, -1.0f, 1.0f};
            Vec4 pf = inv * Vec4{ndcx, ndcy,  1.0f, 1.0f};
            Vec3 a{pn.x / pn.w, pn.y / pn.w, pn.z / pn.w};
            Vec3 b{pf.x / pf.w, pf.y / pf.w, pf.z / pf.w};
            Vec3 rdir = (b - a).Normalized();
            Vec3 op = ed.selected()->transform->Position();
            // The brush lands where the cursor meets the terrain's surface (a hill, not the flat plane
            // at the object's height); the plane is the fallback when the ray misses the terrain.
            Vec3 hit{0, 0, 0};
            bool haveHit = terr->Raycast(a, rdir, 8000.0f, hit);
            if (!haveHit && Mathf::Abs(rdir.y) > 1e-5f) {
                float t = (op.y - a.y) / rdir.y;
                if (t > 0.0f) { hit = a + rdir * t; haveHit = true; }
            }
            if (haveHit) {
                {
                    float lx = hit.x - op.x, lz = hit.z - op.z;
                    float dt = io.DeltaTime, sign = io.KeyShift ? -1.0f : 1.0f;
                    switch (g_terrainBrush) {
                        case 1:  // Smooth
                            terr->SmoothAt(lx, lz, g_terrainRadius, std::min(1.0f, g_terrainStrength * dt), g_terrainHardness);
                            break;
                        case 2:  // Flatten: pull toward the height under the cursor
                            terr->FlattenAt(lx, lz, g_terrainRadius, terr->SampleHeight(lx, lz),
                                            std::min(1.0f, g_terrainStrength * dt), g_terrainHardness);
                            break;
                        case 3:  // Set Height: pull toward the explicit target
                            terr->FlattenAt(lx, lz, g_terrainRadius, g_terrainFlattenH,
                                            std::min(1.0f, g_terrainStrength * dt), g_terrainHardness);
                            break;
                        case 4:  // Noise: paint fractal detail
                            terr->NoiseAt(lx, lz, g_terrainRadius, g_terrainStrength * dt,
                                          (unsigned)(ImGui::GetTime() * 997.0), g_terrainHardness);
                            break;
                        case 5:  // Erode: localized hydraulic weathering
                            terr->ErodeAt(lx, lz, g_terrainRadius, std::min(1.0f, g_terrainStrength * dt));
                            break;
                        default: // Raise / Lower
                            terr->RaiseAt(lx, lz, g_terrainRadius, g_terrainStrength * dt * sign, g_terrainHardness);
                            break;
                    }
                    terr->Apply();
                    ed.dirty = true;
                }
            }
            g_uiHandled = true;   // consume the drag: no gizmo / pick this frame
            return;
        }
    }

    // ---- Mesh edit mode: select & move vertices/faces, sculpt the surface ----
    // When editing a mesh we take over the viewport interaction (the transform
    // gizmo below is suppressed) so clicks pick geometry instead of the object.
    // ---- Object / Edit mode: Tab switches, and a header at the top of the view
    //      shows the mode (and, while editing, Vertex / Edge / Face: keys 1 2 3). ----
    if (!gameView && ed.selected() && ed.selected()->GetComponent<MeshRenderer>()) {
        GameObject* mo = ed.selected();
        const bool editingThis = g_meshEdit && g_meshEditObj == mo;
        const bool keysOk = hovered && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !g_meModal.Active() && g_ptool == PolyTool::None;
        if (keysOk && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
            SetMeshEditMode(ed, mo, !editingThis);
            ConsoleLog(editingThis ? "Object mode" : "Edit mode: G move, R rotate, S scale the selection");
        }
        if (editingThis && keysOk) {
            if (ImGui::IsKeyPressed(ImGuiKey_1, false)) g_meshSelMode = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_2, false)) g_meshSelMode = 2;
            if (ImGui::IsKeyPressed(ImGuiKey_3, false)) g_meshSelMode = 1;
            if (ImGui::IsKeyPressed(ImGuiKey_Period, false)) {   // '.' cycles what R / S turn around
                g_mePivot = (std::clamp(g_mePivot, 0, 2) + 1) % 3;
                ConsoleLog(std::string("Pivot: ") + okay::modeling::EditPivotName((okay::modeling::EditPivot)g_mePivot));
            }
        }
        struct Pill { const char* label; bool on; int id; };
        std::vector<Pill> pills = {{"Object", !(g_meshEdit && g_meshEditObj == mo), 0}, {"Edit", g_meshEdit && g_meshEditObj == mo, 1}};
        if (g_meshEdit && g_meshEditObj == mo) {
            pills.push_back({"Vertex", g_meshSelMode == 0, 2});
            pills.push_back({"Edge", g_meshSelMode == 2, 3});
            pills.push_back({"Face", g_meshSelMode == 1, 4});
        }
        const float pad = 9.0f, gap = 4.0f, lh = ImGui::GetTextLineHeight(), hgt = lh + 8.0f;
        float total = 0.0f;
        for (const Pill& p : pills) total += ImGui::CalcTextSize(p.label).x + pad * 2.0f + gap;
        if (pills.size() > 2) total += 10.0f;   // a gap between the mode and the select mode
        float x = canvasPos.x + (canvasSize.x - total) * 0.5f;
        const float y = canvasPos.y + 8.0f;
        for (std::size_t i = 0; i < pills.size(); ++i) {
            const Pill& p = pills[i];
            if (i == 2) x += 10.0f;
            const float w = ImGui::CalcTextSize(p.label).x + pad * 2.0f;
            ImVec2 a(x, y), b(x + w, y + hgt);
            const bool over = io.MousePos.x >= a.x && io.MousePos.x < b.x && io.MousePos.y >= a.y && io.MousePos.y < b.y;
            dl->AddRectFilled(a, b, p.on ? IM_COL32(60, 120, 205, 235) : over ? IM_COL32(70, 74, 86, 230) : IM_COL32(32, 35, 42, 215), 4.0f);
            dl->AddText(ImVec2(a.x + pad, a.y + 4.0f), p.on ? IM_COL32(255, 255, 255, 255) : IM_COL32(200, 204, 212, 255), p.label);
            if (over && hovered) {
                const char* tip = p.id == 0 ? "Object mode: move the whole object (Tab)"
                                : p.id == 1 ? "Edit mode: select and move vertices, edges and faces (Tab)"
                                : p.id == 2 ? "Select vertices (1)" : p.id == 3 ? "Select edges (2)" : "Select faces (3)";
                ImGui::SetTooltip("%s", tip);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !g_meModal.Active()) {
                    if (p.id == 0 && editingThis) SetMeshEditMode(ed, mo, false);
                    else if (p.id == 1 && !editingThis) SetMeshEditMode(ed, mo, true);
                    else if (p.id == 2) g_meshSelMode = 0;
                    else if (p.id == 3) g_meshSelMode = 2;
                    else if (p.id == 4) g_meshSelMode = 1;
                    g_uiHandled = true;   // the click was for the header, not the scene
                }
            }
            x += w + gap;
        }
    }

    bool meshEditActive = !gameView && g_meshEdit && ed.selected() && g_meshEditObj == ed.selected()
                          && ed.selected()->GetComponent<MeshRenderer>();
    if (meshEditActive) {
        GameObject* meo = ed.selected();
        Mesh& mesh = meo->GetComponent<MeshRenderer>()->mesh;
        Mat4 M = meo->transform->LocalToWorldMatrix();
        Mat4 Minv = M.Inverse();
        auto vWorld  = [&](int vi) { return M.MultiplyPoint(mesh.vertices[vi]); };
        auto vScreen = [&](int vi, ImVec2& out) { return toScreen(vp * Vec4{vWorld(vi), 1}, out); };

        mesh.SyncVertexColors();   // tools that add vertices (extrude, inset) leave the paint list short: pad it
        // The vertices a transform should move: the selected verts, or (face mode)
        // the unique verts of the selected faces.
        std::set<int> affSet;
        if (g_meshSelMode == 0) affSet.insert(g_meshSelVerts.begin(), g_meshSelVerts.end());
        else if (g_meshSelMode == 2)
            for (const auto& e : g_meshSelEdges) {
                if (e.first >= 0 && e.first < (int)mesh.vertices.size()) affSet.insert(e.first);
                if (e.second >= 0 && e.second < (int)mesh.vertices.size()) affSet.insert(e.second);
            }
        else for (int f : g_meshSelFaces) for (int k = 0; k < 3; ++k)
                 if (f >= 0 && f < mesh.TriangleCount()) affSet.insert(mesh.triangles[f * 3 + k]);
        std::vector<int> affected(affSet.begin(), affSet.end());

        // The polygon wireframe: the edges of the quads and n-gons, not the triangles
        // they're drawn with.
        std::set<std::pair<int, int>> creaseSet;
        for (const EdgeCrease& c : mesh.creases) creaseSet.insert({std::min(c.a, c.b), std::max(c.a, c.b)});
        std::set<std::pair<int, int>> bevelSet;
        for (const auto& c : mesh.bevelWeights) bevelSet.insert({std::min(c.a, c.b), std::max(c.a, c.b)});
        for (const auto& e : EditPolyEdges(mesh)) {
            ImVec2 a, b;
            if (vScreen(e.first, a) && vScreen(e.second, b)) {
                const std::pair<int, int> key{std::min(e.first, e.second), std::max(e.first, e.second)};
                const bool cr = !creaseSet.empty() && creaseSet.count(key);
                const bool bw = !bevelSet.empty() && bevelSet.count(key);
                // creases are pink, bevel weights are green (an edge with both is pink with a green core)
                dl->AddLine(a, b, cr ? IM_COL32(235, 90, 200, 235) : bw ? IM_COL32(70, 220, 120, 235) : IM_COL32(150, 172, 205, 150), (cr || bw) ? 2.5f : 1.0f);
                if (cr && bw) dl->AddLine(a, b, IM_COL32(70, 220, 120, 235), 1.0f);
            }
        }
        // UV seams, in red (Modeling > Edit Mesh > UVs & Seams).
        for (const auto& e : mesh.seams) {
            if (e.first < 0 || e.second < 0 || e.first >= (int)mesh.vertices.size() || e.second >= (int)mesh.vertices.size()) continue;
            ImVec2 a, b;
            if (vScreen(e.first, a) && vScreen(e.second, b)) dl->AddLine(a, b, IM_COL32(235, 70, 60, 235), 2.5f);
        }
        // Draw all vertices; selected verts/faces highlighted.
        for (int i = 0; i < (int)mesh.vertices.size(); ++i) {
            ImVec2 sp; if (vScreen(i, sp)) dl->AddCircleFilled(sp, 2.5f, IM_COL32(120, 180, 255, 170));
        }
        if (g_meshSelMode == 0) {
            for (int vi : g_meshSelVerts) { ImVec2 sp; if (vi >= 0 && vi < (int)mesh.vertices.size() && vScreen(vi, sp)) dl->AddCircleFilled(sp, 4.5f, IM_COL32(255, 170, 40, 255)); }
        } else if (g_meshSelMode == 2) {
            for (const auto& e : g_meshSelEdges) {
                if (e.first < 0 || e.first >= (int)mesh.vertices.size() ||
                    e.second < 0 || e.second >= (int)mesh.vertices.size()) continue;
                ImVec2 a, b;
                if (vScreen(e.first, a) && vScreen(e.second, b))
                    dl->AddLine(a, b, IM_COL32(255, 170, 40, 255), 4.0f);
            }
        } else {
            // Highlight selected faces as a translucent fill only — no per-triangle
            // outline, which would draw the diagonal across a quad and make it look
            // triangulated. The quad wireframe above already shows the edges.
            for (int f : g_meshSelFaces) {
                if (f < 0 || f >= mesh.TriangleCount()) continue;
                ImVec2 a, b, c;
                if (vScreen(mesh.triangles[f*3], a) && vScreen(mesh.triangles[f*3+1], b) && vScreen(mesh.triangles[f*3+2], c))
                    dl->AddTriangleFilled(a, b, c, IM_COL32(255, 170, 40, 80));
            }
        }

        if (g_meshSculpt) {
            // Sculpt: drag over the mesh; the nearest vertex under the cursor is the
            // brush center. Grab pulls toward the camera; Inflate/Smooth use normals.
            if (hovered && !g_uiHandled && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                EditUndoPoint(ed, meo->GetComponent<MeshRenderer>());   // one undo step per stroke
            if (hovered && !g_uiHandled && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                float best = 1e9f; int bv = -1;
                for (int i = 0; i < (int)mesh.vertices.size(); ++i) {
                    ImVec2 sp; if (!vScreen(i, sp)) continue;
                    float dx = sp.x - io.MousePos.x, dy = sp.y - io.MousePos.y, d = dx*dx + dy*dy;
                    if (d < best) { best = d; bv = i; }
                }
                if (bv >= 0 && best < 80.0f * 80.0f) {
                    Vec3 dirW = (eye - vWorld(bv)).Normalized();    // toward camera
                    Vec3 dirL = Minv.MultiplyVector(dirW);
                    Vec3 c = mesh.vertices[bv];                     // before the brush moves it
                    // Live X symmetry: the stroke is mirrored across the YZ plane in the same pass.
                    mesh.SculptBrush(c, dirL, g_sculptRadius, g_sculptStrength, g_sculptMode, g_meshSymX);
                    ed.dirty = true;
                }
                g_uiHandled = true;     // consume so the object isn't orbited/moved
            }
        } else if (g_meshPaint) {
            // Paint: drag over the mesh; faces near the vertex under the cursor
            // blend toward the brush color.
            if (hovered && !g_uiHandled && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                EditUndoPoint(ed, meo->GetComponent<MeshRenderer>());   // one undo step per stroke
            if (hovered && !g_uiHandled && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                float best = 1e9f; int bv = -1;
                for (int i = 0; i < (int)mesh.vertices.size(); ++i) {
                    ImVec2 sp; if (!vScreen(i, sp)) continue;
                    float dx = sp.x - io.MousePos.x, dy = sp.y - io.MousePos.y, d = dx*dx + dy*dy;
                    if (d < best) { best = d; bv = i; }
                }
                if (bv >= 0 && best < 80.0f * 80.0f) {
                    Color pc{g_paintColor[0], g_paintColor[1], g_paintColor[2], g_paintColor[3]};
                    Vec3 c = mesh.vertices[bv];
                    if (g_paintVertex) {                          // smooth colours on the vertices
                        mesh.PaintVertices(c, g_paintRadius, pc, g_paintBlend, g_paintHardness);
                        if (g_meshSymX) mesh.PaintVertices(Vec3{-c.x, c.y, c.z}, g_paintRadius, pc, g_paintBlend, g_paintHardness);
                    } else {
                        mesh.PaintFaces(c, g_paintRadius, pc, g_paintBlend);
                        if (g_meshSymX)
                            mesh.PaintFaces(Vec3{-c.x, c.y, c.z}, g_paintRadius, pc, g_paintBlend);
                    }
                    ed.dirty = true;
                }
                g_uiHandled = true;     // consume so the object isn't orbited/moved
            }
        } else {
            // ---- G / R / S: Blender-style modal move / rotate / scale ----
            namespace mdl = okay::modeling;
            auto mouseRay = [&](ImVec2 m) {
                float ndcx = 2.0f * (m.x - canvasPos.x) / canvasSize.x - 1.0f;
                float ndcy = 1.0f - 2.0f * (m.y - canvasPos.y) / canvasSize.y;
                Mat4 inv = vp.Inverse();
                Vec4 pn = inv * Vec4{ndcx, ndcy, -1.0f, 1.0f};
                Vec4 pf = inv * Vec4{ndcx, ndcy,  1.0f, 1.0f};
                Vec3 a{pn.x / pn.w, pn.y / pn.w, pn.z / pn.w};
                Vec3 b{pf.x / pf.w, pf.y / pf.w, pf.z / pf.w};
                return mdl::Ray{a, (b - a).Normalized()};
            };
            const bool keysFree = !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper;
            if (g_meModal.Active() && g_meModalObj != meo) { g_meModal.Confirm(); g_meModalObj = nullptr; }
            auto beginModal = [&](mdl::EditXform kind) {
                mdl::EditTransformOptions o;
                o.softRadius = g_meshSoftSel ? g_meshSoftRadius : 0.0f;
                o.mirrorX = g_meshSymX; o.mirrorY = g_meshSymY; o.mirrorZ = g_meshSymZ;
                o.pivot = (mdl::EditPivot)std::clamp(g_mePivot, 0, 2);
                if (g_meshSelMode == 1) o.faces = &g_meshSelFaces;        // Individual Origins: parts joined only through the picked faces
                else if (g_meshSelMode == 2) o.edges = &g_meshSelEdges;   // ... or the picked edges
                // The active vertex: the last vertex picked (or the end of the last edge, or a corner of the last face).
                o.activeVertex = g_meshSelMode == 0 ? (g_meshSelVerts.empty() ? -1 : g_meshSelVerts.back())
                               : g_meshSelMode == 2 ? (g_meshSelEdges.empty() ? -1 : g_meshSelEdges.back().second)
                               : (!g_meshSelFaces.empty() && g_meshSelFaces.back() >= 0 && g_meshSelFaces.back() < mesh.TriangleCount() ? mesh.triangles[(std::size_t)g_meshSelFaces.back() * 3] : -1);
                g_meModal.Begin(mesh, kind, affected, M, o);
                if (!g_meModal.Active()) return;
                g_meModalObj = meo; g_meModalObjGuid = meo ? meo->Guid() : std::string();
                g_meModalMouse0 = g_meModalPrevMouse = io.MousePos;
                g_meModalRay0 = mouseRay(io.MousePos);
            };
            // ---- Edge-loop tools: Ctrl+R loop cut, GG edge slide, Ctrl+B bevel, K knife ----
            MeshRenderer* emr = meo->GetComponent<MeshRenderer>();
            auto statusLine = [&](const std::string& line, const char* help) {
                ImVec2 ts = ImGui::CalcTextSize(line.c_str()), hs = ImGui::CalcTextSize(help);
                float w = std::max(ts.x, hs.x) + 20.0f, lh = ImGui::GetTextLineHeight();
                ImVec2 p0(std::max(canvasPos.x + 4.0f, canvasPos.x + (canvasSize.x - w) * 0.5f), canvasPos.y + canvasSize.y - lh * 2.0f - 22.0f);   // a narrow view: keep the start (tool, value) in sight, the help runs off the right
                dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + lh * 2.0f + 14.0f), IM_COL32(20, 22, 28, 215), 5.0f);
                dl->AddText(ImVec2(p0.x + 10, p0.y + 5), IM_COL32(255, 200, 90, 255), line.c_str());
                dl->AddText(ImVec2(p0.x + 10, p0.y + 8 + lh), IM_COL32(190, 195, 205, 255), help);
            };
            auto typeInto = [&](okay::modeling::NumericInput& in) {
                if (io.WantTextInput) return;
                for (int d = 0; d <= 9; ++d)
                    if (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_0 + d), false) || ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_Keypad0 + d), false))
                        in.Type((char)('0' + d));
                if (ImGui::IsKeyPressed(ImGuiKey_Period, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadDecimal, false)) in.Type('.');
                if (ImGui::IsKeyPressed(ImGuiKey_Minus, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false)) in.Type('-');
                if (ImGui::IsKeyPressed(ImGuiKey_Backspace, true)) in.Backspace();
            };
            // The polygon edge nearest the mouse (and where along it, 0..1).
            auto edgeUnderMouse = [&](float& along) {
                float best = 14.0f;
                std::pair<int, int> pe{-1, -1};
                for (const auto& e : EditPolyEdges(mesh)) {
                    ImVec2 a, b;
                    if (!vScreen(e.first, a) || !vScreen(e.second, b)) continue;
                    const float d = SegDistPx(io.MousePos, a, b);
                    if (d >= best) continue;
                    best = d; pe = e;
                    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
                    along = l2 > 1e-6f ? std::clamp(((io.MousePos.x - a.x) * dx + (io.MousePos.y - a.y) * dy) / l2, 0.0f, 1.0f) : 0.5f;
                }
                return pe;
            };
            const bool confirmKey = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
            const bool cancelKey = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right));
            auto startSlide = [&](const okay::modeling::EdgeList& loop, bool afterCut) {
                if (loop.empty()) { ConsoleLog("Edge slide: select an edge loop first", 1); return; }
                g_slideLoop = loop;
                g_slideFrom = mesh.vertices;
                g_slidePoly = okay::modeling::PolyMesh::FromMesh(mesh, {false, true, 1.0f}, &g_slideTriFace);
                g_slideUVFrom = mesh.uvs;
                g_slideCornerUVFrom = mesh.cornerUVs;
                g_slideAfterCut = afterCut;
                g_ptoolMouse0 = io.MousePos;
                g_ptoolTyped.Clear();
                g_ptool = PolyTool::Slide;
            };
            auto startBevel = [&]() {
                okay::modeling::EdgeList edges = SelectedPolyEdges(mesh);
                if (edges.empty()) { ConsoleLog("Bevel: select the edges to bevel first (Edge mode, or faces / vertices around them)", 1); return; }
                g_bevelStart = mesh;
                g_bevelSelVerts = g_meshSelVerts; g_bevelSelFaces = g_meshSelFaces; g_bevelSelEdges = g_meshSelEdges;
                g_bevelEdges = edges;
                Vec3 c{0, 0, 0};
                for (const auto& e : edges) c += mesh.vertices[e.first] + mesh.vertices[e.second];
                g_bevelPivot = c * (0.5f / (float)edges.size());
                // Pixels per object-space unit at the pivot, across the view.
                const Vec3 pw = M.MultiplyPoint(g_bevelPivot);
                Vec3 right = Vec3::Cross(pw - eye, Vec3{0, 1, 0});
                if (right.SqrMagnitude() < 1e-8f) right = Vec3{1, 0, 0};
                const Vec3 localRight = Minv.MultiplyVector(right.Normalized());
                ImVec2 a, b;
                g_bevelPxPerUnit = 100.0f;
                if (localRight.SqrMagnitude() > 1e-12f && toScreen(vp * Vec4{pw, 1}, a) &&
                    toScreen(vp * Vec4{M.MultiplyPoint(g_bevelPivot + localRight.Normalized()), 1}, b))
                    g_bevelPxPerUnit = std::max(1.0f, std::hypot(b.x - a.x, b.y - a.y));
                g_ptoolMouse0 = io.MousePos;
                g_ptoolTyped.Clear();
                g_ptool = PolyTool::Bevel;
            };
            if (g_ptool != PolyTool::None && g_meModal.Active()) EndPolyTool(true);
            const bool toolKeys = hovered && !io.WantTextInput && !g_meModal.Active() && g_ptool == PolyTool::None && !io.KeyShift && !io.KeyAlt;
            if (toolKeys && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false)) { g_ptool = PolyTool::LoopCut; g_uiHandled = true; }
            else if (toolKeys && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_B, false)) startBevel();
            else if (toolKeys && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K, false)) { g_ptool = PolyTool::Knife; g_knifePts.clear(); g_knifePos.clear(); }
            // A tool started from the Edit Mesh page waits for the mouse to come to the view.
            if (g_ptool == PolyTool::Slide && g_slideFrom.empty() && hovered) startSlide(SelectedPolyEdges(mesh), false);
            if (g_ptool == PolyTool::Bevel && g_bevelEdges.empty() && hovered) startBevel();
            if (g_ptool == PolyTool::Slide && !g_slideFrom.empty() && g_slideFrom.size() != mesh.vertices.size()) EndPolyTool(true);

            if (g_ptool == PolyTool::LoopCut) {
                if (hovered && io.MouseWheel != 0.0f) g_loopCuts = std::clamp(g_loopCuts + (io.MouseWheel > 0 ? 1 : -1), 1, 32);
                if (ImGui::IsKeyPressed(ImGuiKey_Equal, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, true)) g_loopCuts = std::min(32, g_loopCuts + 1);
                if (ImGui::IsKeyPressed(ImGuiKey_Minus, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, true)) g_loopCuts = std::max(1, g_loopCuts - 1);
                float along = 0.5f;
                const std::pair<int, int> pe = hovered ? edgeUnderMouse(along) : std::pair<int, int>{-1, -1};
                int ringEdges = 0;
                if (pe.first >= 0) {
                    // Preview: the new loops across the ring through this edge.
                    const okay::modeling::PolyMesh& pm = EditPoly(mesh);
                    const okay::modeling::EdgeList ring = okay::modeling::EdgeRing(pm, pe.first, pe.second);
                    ringEdges = (int)ring.size();
                    bool closed = false;
                    if (ring.size() > 2) {
                        const auto& a = ring.front();
                        const auto& b = ring.back();
                        for (const auto& f : pm.faces) {
                            if (f.Size() != 4) continue;
                            int hit = 0;
                            for (int v : f.verts) if (v == a.first || v == a.second || v == b.first || v == b.second) ++hit;
                            if (hit == 4) { closed = true; break; }
                        }
                    }
                    for (int k = 1; k <= g_loopCuts; ++k) {
                        const float t = (float)k / (float)(g_loopCuts + 1);
                        const int segs = closed ? (int)ring.size() : (int)ring.size() - 1;
                        for (int i = 0; i < segs; ++i) {
                            const auto& e0 = ring[i];
                            const auto& e1 = ring[(i + 1) % ring.size()];
                            ImVec2 a, b;
                            const Vec3 pa = M.MultiplyPoint(mesh.vertices[e0.first] + (mesh.vertices[e0.second] - mesh.vertices[e0.first]) * t);
                            const Vec3 pb = M.MultiplyPoint(mesh.vertices[e1.first] + (mesh.vertices[e1.second] - mesh.vertices[e1.first]) * t);
                            if (toScreen(vp * Vec4{pa, 1}, a) && toScreen(vp * Vec4{pb, 1}, b)) dl->AddLine(a, b, IM_COL32(255, 220, 60, 255), 2.0f);
                        }
                    }
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        okay::modeling::EdgeList made;
                        const int cuts = g_loopCuts;
                        std::string why;                 // the engine's reason when no cut was made
                        const bool ok = ApplyPoly(ed, emr, [&](okay::modeling::PolyMesh& p) {
                            made = okay::modeling::LoopCut(p, pe.first, pe.second, cuts, 0.5f, &why);
                            if (made.empty()) return false;
                            g_meshSelEdges = made; g_meshSelVerts.clear(); g_meshSelMode = 2;
                            return true;
                        });
                        g_ptool = PolyTool::None;
                        if (ok) {
                            ConsoleLog("Loop cut: " + std::to_string(cuts) + " new loop(s) of " + std::to_string(made.size() / cuts) + " edges");
                            if (cuts == 1) startSlide(g_meshSelEdges, true);   // then slide it into place
                        } else ConsoleLog("Loop cut: " + (why.empty() ? std::string("no ring of quads through that edge") : why), 1);
                    }
                }
                char buf[160];
                std::snprintf(buf, sizeof(buf), "Loop cut: %d cut%s%s", g_loopCuts, g_loopCuts == 1 ? "" : "s",
                              pe.first < 0 ? "   (point at an edge)" : ringEdges ? "" : "   (no quads to cut here)");
                statusLine(buf, "Point at an edge  -  scroll or + / - for more cuts  -  click to cut (one cut: then move to slide it)  -  Esc or right-click to cancel");
                if (cancelKey) g_ptool = PolyTool::None;
                g_uiHandled = true;
            } else if (g_ptool == PolyTool::Slide) {
                typeInto(g_ptoolTyped);
                // Which way the mouse slides: where the first loop vertex goes at +1.
                okay::modeling::PolyMesh probe = g_slidePoly;
                probe.verts = g_slideFrom;
                okay::modeling::EdgeSlide(probe, g_slideLoop, 1.0f, &g_slideFrom);
                const int v0 = g_slideLoop[0].first;
                ImVec2 a, b;
                float amount = 0.0f;
                if (g_ptoolTyped.Active()) amount = std::clamp(g_ptoolTyped.Value(0.0f), -1.0f, 1.0f);
                else if (toScreen(vp * Vec4{M.MultiplyPoint(g_slideFrom[v0]), 1}, a) && toScreen(vp * Vec4{M.MultiplyPoint(probe.verts[v0]), 1}, b)) {
                    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
                    if (l2 > 1.0f) amount = std::clamp(((io.MousePos.x - g_ptoolMouse0.x) * dx + (io.MousePos.y - g_ptoolMouse0.y) * dy) / l2, -1.0f, 1.0f);
                    if (g_snap || io.KeyCtrl) amount = okay::modeling::SnapTo(amount, 0.1f);
                }
                okay::modeling::PolyMesh pm = g_slidePoly;
                pm.verts = g_slideFrom;
                okay::modeling::EdgeSlide(pm, g_slideLoop, amount, &g_slideFrom);
                for (std::size_t i = 0; i < pm.verts.size() && i < mesh.vertices.size(); ++i) mesh.vertices[i] = pm.verts[i];
                // The UVs slide with the vertices (each face keeps its own mapping, seams stay split).
                if ((int)g_slideTriFace.size() == mesh.TriangleCount()) {
                    const bool perCorner = g_slideCornerUVFrom.size() == mesh.triangles.size() && !g_slideCornerUVFrom.empty();
                    const bool perVertex = g_slideUVFrom.size() == mesh.vertices.size() && !g_slideUVFrom.empty();
                    for (int t = 0; t < mesh.TriangleCount() && (perCorner || perVertex); ++t) {
                        const int f = g_slideTriFace[(std::size_t)t];
                        if (f < 0 || f >= (int)pm.faces.size() || pm.faces[(std::size_t)f].uvs.size() != pm.faces[(std::size_t)f].verts.size()) continue;
                        const okay::modeling::PolyFace& F = pm.faces[(std::size_t)f];
                        for (int k = 0; k < 3; ++k) {
                            const int v = mesh.triangles[(std::size_t)t * 3 + k];
                            for (int c = 0; c < F.Size(); ++c)
                                if (F.verts[(std::size_t)c] == v) {
                                    if (perCorner) mesh.cornerUVs[(std::size_t)t * 3 + k] = F.uvs[(std::size_t)c];
                                    else if (v >= 0 && v < (int)mesh.uvs.size()) mesh.uvs[(std::size_t)v] = F.uvs[(std::size_t)c];
                                    break;
                                }
                        }
                    }
                }
                mesh.normals.clear();
                ed.dirty = true;
                char buf[160];
                std::snprintf(buf, sizeof(buf), "Edge slide %.3f%s", amount, g_ptoolTyped.Active() ? ("  typed " + g_ptoolTyped.Text()).c_str() : "");
                statusLine(buf, "Move the mouse along the edges  -  type a value (-1 to 1)  -  Ctrl snaps  -  Enter or click to confirm, Esc or right-click to cancel");
                if (cancelKey) EndPolyTool(false);
                else if (confirmKey || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
                    if (!g_slideAfterCut) {   // its own undo step (after a loop cut, the cut's step covers both)
                        const std::vector<Vec3> result = mesh.vertices;
                        const std::vector<Vec2> resultUV = mesh.uvs, resultCornerUV = mesh.cornerUVs;
                        mesh.vertices = g_slideFrom;
                        mesh.uvs = g_slideUVFrom;
                        mesh.cornerUVs = g_slideCornerUVFrom;
                        EditUndoPoint(ed, emr);
                        mesh.vertices = result;
                        mesh.uvs = resultUV;
                        mesh.cornerUVs = resultCornerUV;
                    }
                    EndPolyTool(true);
                }
                g_uiHandled = true;
            } else if (g_ptool == PolyTool::Bevel) {
                typeInto(g_ptoolTyped);
                if (hovered && io.MouseWheel != 0.0f) g_bevelSegments = std::clamp(g_bevelSegments + (io.MouseWheel > 0 ? 1 : -1), 1, 32);
                ImVec2 ps;
                float width = 0.0f;
                const bool psOk = toScreen(vp * Vec4{M.MultiplyPoint(g_bevelPivot), 1}, ps);
                if (g_ptoolTyped.Active()) width = std::max(0.0f, g_ptoolTyped.Value(0.0f));
                else if (psOk) {
                    const float d0 = std::hypot(g_ptoolMouse0.x - ps.x, g_ptoolMouse0.y - ps.y);
                    const float d1 = std::hypot(io.MousePos.x - ps.x, io.MousePos.y - ps.y);
                    width = std::max(0.0f, (d1 - d0) / g_bevelPxPerUnit);
                    if (g_snap || io.KeyCtrl) width = okay::modeling::SnapTo(width, 0.05f);
                }
                mesh = g_bevelStart;
                g_meshSelEdges = g_bevelSelEdges; g_meshSelVerts = g_bevelSelVerts; g_meshSelFaces = g_bevelSelFaces;
                std::string err;
                bool shown = false;
                if (width > 1e-5f) {
                    const okay::modeling::EdgeList edges = g_bevelEdges;
                    const int segs = g_bevelSegments;
                    const float prof = g_bevelProfile;
                    shown = ApplyPoly(ed, emr, [&](okay::modeling::PolyMesh& p) { return okay::modeling::BevelEdges(p, edges, width, &err, segs, prof) > 0; }, false);
                }
                if (psOk) dl->AddLine(ps, io.MousePos, IM_COL32(255, 255, 255, 120), 1.0f);
                char buf[200];
                std::snprintf(buf, sizeof(buf), "Bevel width %.3f  %d segment%s  (%d edge%s)%s%s", width, g_bevelSegments, g_bevelSegments == 1 ? "" : "s",
                              (int)g_bevelEdges.size(), g_bevelEdges.size() == 1 ? "" : "s",
                              g_ptoolTyped.Active() ? ("  typed " + g_ptoolTyped.Text()).c_str() : "", err.empty() ? "" : ("   " + err).c_str());
                statusLine(buf, "Move the mouse away from the edges for a wider bevel  -  scroll for more segments  -  type a width  -  Ctrl snaps  -  Enter or click to confirm, Esc to cancel");
                if (cancelKey) EndPolyTool(false);
                else if (confirmKey || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
                    if (shown) {
                        Mesh result = mesh;
                        mesh = g_bevelStart;
                        g_meshSelEdges = g_bevelSelEdges; g_meshSelVerts = g_bevelSelVerts; g_meshSelFaces = g_bevelSelFaces;
                        EditUndoPoint(ed, emr);
                        mesh = std::move(result);
                        g_meshSelEdges.clear(); g_meshSelVerts.clear(); g_meshSelFaces.clear();
                        char wb[32]; std::snprintf(wb, sizeof(wb), "%.3f", width);
                        ConsoleLog("Bevel: " + std::to_string(g_bevelEdges.size()) + " edge(s), width " + wb);
                        g_ptool = PolyTool::None;
                        g_bevelEdges.clear();
                        g_ptoolTyped.Clear();
                    } else {
                        if (!err.empty()) ConsoleLog("Bevel: " + err, 1);
                        EndPolyTool(false);
                    }
                }
                g_uiHandled = true;
            } else if (g_ptool == PolyTool::Knife) {
                // Snap to a vertex near the mouse, else to the nearest edge.
                okay::modeling::KnifePoint kp;
                Vec3 kpos{0, 0, 0};
                bool have = false;
                if (hovered) {
                    float best = 10.0f * 10.0f;
                    for (int i = 0; i < (int)mesh.vertices.size(); ++i) {
                        ImVec2 sp; if (!vScreen(i, sp)) continue;
                        const float dx = sp.x - io.MousePos.x, dy = sp.y - io.MousePos.y, d = dx * dx + dy * dy;
                        if (d < best) { best = d; kp = {i, -1, 0.0f}; kpos = mesh.vertices[i]; have = true; }
                    }
                    if (!have) {
                        float along = 0.5f;
                        const auto pe = edgeUnderMouse(along);
                        if (pe.first >= 0) {
                            kp = {pe.first, pe.second, along};
                            kpos = mesh.vertices[pe.first] + (mesh.vertices[pe.second] - mesh.vertices[pe.first]) * along;
                            have = true;
                        }
                    }
                }
                ImVec2 prev, sp;
                for (std::size_t i = 0; i < g_knifePos.size(); ++i) {
                    if (!toScreen(vp * Vec4{M.MultiplyPoint(g_knifePos[i]), 1}, sp)) continue;
                    if (i > 0 && toScreen(vp * Vec4{M.MultiplyPoint(g_knifePos[i - 1]), 1}, prev)) dl->AddLine(prev, sp, IM_COL32(255, 90, 90, 255), 2.0f);
                    dl->AddCircleFilled(sp, 4.0f, IM_COL32(255, 90, 90, 255));
                }
                if (have && toScreen(vp * Vec4{M.MultiplyPoint(kpos), 1}, sp)) {
                    if (!g_knifePos.empty() && toScreen(vp * Vec4{M.MultiplyPoint(g_knifePos.back()), 1}, prev))
                        dl->AddLine(prev, sp, IM_COL32(255, 150, 150, 160), 1.5f);
                    dl->AddCircle(sp, 6.0f, IM_COL32(255, 230, 230, 255), 0, 1.5f);
                }
                if (have && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { g_knifePts.push_back(kp); g_knifePos.push_back(kpos); }
                if (ImGui::IsKeyPressed(ImGuiKey_Backspace, true) && !g_knifePts.empty()) { g_knifePts.pop_back(); g_knifePos.pop_back(); }
                char buf[120];
                std::snprintf(buf, sizeof(buf), "Knife: %d point%s", (int)g_knifePts.size(), g_knifePts.size() == 1 ? "" : "s");
                statusLine(buf, "Click on edges or vertices along the cut (each step within one face)  -  Backspace removes a point  -  Enter to cut, Esc or right-click to cancel");
                if (cancelKey) EndPolyTool(false);
                else if (confirmKey || ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
                    std::string err;
                    const std::vector<okay::modeling::KnifePoint> pts = g_knifePts;
                    okay::modeling::EdgeList cut;
                    const bool ok = pts.size() >= 2 && ApplyPoly(ed, emr, [&](okay::modeling::PolyMesh& p) {
                        cut = okay::modeling::KnifeCut(p, pts, &err);
                        if (cut.empty()) return false;
                        g_meshSelEdges = cut; g_meshSelVerts.clear(); g_meshSelMode = 2;
                        return true;
                    });
                    if (ok) ConsoleLog("Knife: cut " + std::to_string(cut.size()) + " new edge(s)");
                    else ConsoleLog("Knife: " + (err.empty() ? std::string("click at least two points") : err), 1);
                    EndPolyTool(ok);
                }
                g_uiHandled = true;
            }

            // ---- Faster modeling: quick toolbar, right-click menu, command palette (Ctrl+K), repeat last (Shift+R), hint bar ----
            {
                MeshRenderer* cmr = meo->GetComponent<MeshRenderer>();
                const std::vector<ModelCmd> cmds = BuildModelCmds(ed, cmr);
                auto findCmd = [&](const std::string& n) -> const ModelCmd* { for (const ModelCmd& c : cmds) if (c.name == n) return &c; return nullptr; };
                const bool idle = g_ptool == PolyTool::None && !g_meModal.Active() && !g_meEditGrab;
                if (ImGui::IsPopupOpen("##meshcmdpal") || ImGui::IsPopupOpen("##meshctx")) g_uiHandled = true;   // a click in the menu must not select or orbit
                if (hovered) { const mdl::Ray cr = mouseRay(io.MousePos); g_cursorOrigin = cr.origin; g_cursorDir = cr.direction; }   // where "at cursor" adds go
                if (idle && hovered && !io.WantTextInput && g_selTool == 0) {
                    // Single keys (no Ctrl): the commands that have one.
                    auto key = [&](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
                    const char* want = nullptr;
                    if (!io.KeyCtrl && !io.KeyAlt && !io.KeyShift) {
                        if (key(ImGuiKey_H)) want = "Hide Selected";
                        else if (key(ImGuiKey_Slash)) want = "Isolate Selection (Local View)";
                        else if (key(ImGuiKey_B)) want = "Box Select";
                        else if (key(ImGuiKey_C)) want = "Circle Select";
                        else if (key(ImGuiKey_L)) want = "Lasso Select";
                        else if (key(ImGuiKey_E)) want = "Extrude and Move";
                    } else if (!io.KeyCtrl && !io.KeyAlt && io.KeyShift) {
                        if (key(ImGuiKey_D)) want = "Duplicate and Move";
                        else if (key(ImGuiKey_H)) want = "Hide Unselected";
                    } else if (!io.KeyCtrl && io.KeyAlt && !io.KeyShift) {
                        if (key(ImGuiKey_H)) want = "Reveal Hidden";
                        else if (key(ImGuiKey_Z)) want = "Toggle X-ray Select";
                    }
                    if (want) { if (const ModelCmd* c = findCmd(want)) RunModelCmd(*c); g_uiHandled = true; }
                    if (!io.KeyCtrl && !io.KeyAlt && !io.KeyShift && key(ImGuiKey_I)) {
                        if (g_meshSelFaces.empty()) ConsoleLog("Inset (drag): select faces first (key 3)", 1);
                        else {
                            s_insActive = true; s_insStart = mesh; s_insFaces = g_meshSelFaces;
                            Vec3 c{0, 0, 0};
                            for (int t : s_insFaces) if (t >= 0 && t < mesh.TriangleCount()) for (int k = 0; k < 3; ++k) c += vWorld(mesh.triangles[t * 3 + k]);
                            c = c * (1.0f / (3.0f * (float)s_insFaces.size()));
                            ImVec2 sc; s_insC = toScreen(vp * Vec4{c, 1}, sc) ? sc : io.MousePos;
                            s_insD0 = std::max(30.0f, std::hypot(io.MousePos.x - s_insC.x, io.MousePos.y - s_insC.y));
                            g_uiHandled = true;
                        }
                    }
                }
                if (idle && hovered && !io.WantTextInput) {
                    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_K, false)) g_cmdPaletteRequest = true;
                    if (io.KeyShift && !io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_R, false)) {
                        if (const ModelCmd* c = findCmd(g_lastCmdName)) RunModelCmd(*c);
                        else ConsoleLog("Repeat Last: nothing to repeat yet (use a tool first)", 1);
                        g_uiHandled = true;
                    }
                }
                // ---- Live inset (I): move the mouse towards the middle of the faces to inset them, click or Enter to keep ----
                if (s_insActive) {
                    g_uiHandled = true;
                    const float d = std::hypot(io.MousePos.x - s_insC.x, io.MousePos.y - s_insC.y);
                    const float amt = std::clamp((s_insD0 - d) / s_insD0, 0.0f, 0.95f);
                    mesh = s_insStart;
                    mesh.InsetFaces(s_insFaces, amt);
                    ed.dirty = true;
                    char b2[96]; std::snprintf(b2, sizeof(b2), "Inset %.0f%%  -  move toward the middle for more, click or Enter to keep, Esc to cancel", amt * 100.0f);
                    dl->AddText(ImVec2(canvasPos.x + 12.0f, canvasPos.y + canvasSize.y - 40.0f), IM_COL32(255, 200, 90, 255), b2);
                    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))) { mesh = s_insStart; s_insActive = false; }
                    else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
                        const Mesh result = mesh;
                        mesh = s_insStart; g_nextUndoLabel = "Inset (drag)"; EditUndoPoint(ed, meo->GetComponent<MeshRenderer>());
                        mesh = result; s_insActive = false;
                    }
                }
                // ---- Box / circle / lasso select (B, C, L): drag in the 3D view; Shift adds; Alt+Z turns X-ray on or off ----
                if (g_selTool != 0) {
                    g_uiHandled = true;
                    std::vector<mdl::ScreenPoint> proj(mesh.vertices.size());
                    for (int i = 0; i < (int)mesh.vertices.size(); ++i) { ImVec2 sp; const bool ok = vScreen(i, sp); proj[i] = {sp.x, sp.y, ok}; }
                    const Vec3 eyeL = Minv.MultiplyPoint(eye);
                    auto apply = [&](const mdl::SelectShape& sh, bool add) {
                        if (g_meshSelMode == 0) {
                            std::vector<int> r = mdl::SelectVerticesIn(mesh, proj, sh, g_meshXray, eyeL);
                            if (add) for (int v : g_meshSelVerts) r.push_back(v);
                            std::sort(r.begin(), r.end()); r.erase(std::unique(r.begin(), r.end()), r.end());
                            g_meshSelVerts = r;
                        } else if (g_meshSelMode == 1) {
                            EditPoly(mesh);                                // keeps polyFace current so a quad is picked whole
                            std::vector<int> r = mdl::SelectFacesIn(mesh, proj, sh, g_meshXray, eyeL);
                            if (add) for (int f : g_meshSelFaces) r.push_back(f);
                            std::sort(r.begin(), r.end()); r.erase(std::unique(r.begin(), r.end()), r.end());
                            g_meshSelFaces = r;
                        } else {
                            std::vector<std::pair<int, int>> r = mdl::SelectEdgesIn(mesh, EditPolyEdges(mesh), proj, sh, g_meshXray, eyeL);
                            if (add) for (const auto& e : g_meshSelEdges) if (std::find(r.begin(), r.end(), e) == r.end()) r.push_back(e);
                            g_meshSelEdges = r;
                        }
                    };
                    const char* toolName = g_selTool == 1 ? "Box select" : g_selTool == 2 ? "Circle select" : "Lasso select";
                    std::string tip = std::string(toolName) + (g_meshXray ? " (X-ray: through the mesh)" : " (front faces only; Alt+Z for X-ray)") +
                                      (g_selTool == 2 ? "  -  paint with the mouse, wheel = size, Enter or Esc to finish" : "  -  drag, Shift adds, Esc cancels");
                    dl->AddText(ImVec2(canvasPos.x + 12.0f, canvasPos.y + canvasSize.y - 40.0f), IM_COL32(255, 200, 90, 255), tip.c_str());
                    const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right));
                    if (cancel || (g_selTool == 2 && ImGui::IsKeyPressed(ImGuiKey_Enter, false))) { g_selTool = 0; s_selDrag = false; s_lasso.clear(); }
                    else if (g_selTool == 2) {
                        if (hovered && io.MouseWheel != 0.0f) g_circleRadius = std::clamp(g_circleRadius * (io.MouseWheel > 0 ? 1.1f : 0.9f), 6.0f, 400.0f);
                        dl->AddCircle(io.MousePos, g_circleRadius, IM_COL32(255, 220, 120, 230), 48, 1.5f);
                        if (hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                            const bool first = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
                            apply(mdl::SelectShape::Circle({io.MousePos.x, io.MousePos.y}, g_circleRadius), io.KeyShift || !first);
                        }
                    } else {
                        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { s_selDrag = true; s_selStart = io.MousePos; s_lasso.clear(); }
                        if (s_selDrag) {
                            if (g_selTool == 3) { if (s_lasso.empty() || std::hypot(io.MousePos.x - s_lasso.back().x, io.MousePos.y - s_lasso.back().y) > 3.0f) s_lasso.push_back(io.MousePos); }
                            if (g_selTool == 1) dl->AddRect(s_selStart, io.MousePos, IM_COL32(255, 220, 120, 240), 0.0f, 0, 1.5f);
                            else for (std::size_t i = 0; i + 1 < s_lasso.size(); ++i) dl->AddLine(s_lasso[i], s_lasso[i + 1], IM_COL32(255, 220, 120, 240), 1.5f);
                            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                                if (g_selTool == 1) apply(mdl::SelectShape::Box({s_selStart.x, s_selStart.y}, {io.MousePos.x, io.MousePos.y}), io.KeyShift);
                                else { std::vector<Vec2> o; for (const ImVec2& q : s_lasso) o.push_back({q.x, q.y}); apply(mdl::SelectShape::Lasso(o), io.KeyShift); }
                                s_selDrag = false; s_lasso.clear(); g_selTool = 0;
                            }
                        }
                    }
                }
                // Shift+D / E asked for a move to start: begin it now that the new selection is in place.
                if (g_pendingMove && idle && !affected.empty()) {
                    beginModal(mdl::EditXform::Move);
                    if (g_pendingMove == 2 && g_meModal.Active()) {       // E: slide along the selection's normal when that is (nearly) a world axis
                        Vec3 n{0, 0, 0};
                        for (int t : g_meshSelFaces) if (t >= 0 && t < mesh.TriangleCount()) n += M.MultiplyVector(mesh.FaceNormal(t));
                        if (n.SqrMagnitude() > 1e-12f) {
                            n = n.Normalized();
                            for (int a = 0; a < 3; ++a) if (std::fabs((&n.x)[a]) > 0.95f) g_meModal.lock.axis = a;
                        }
                    }
                    g_pendingMove = 0;
                }
                // The quick toolbar under the mode pills: the most-used tools for the current select mode.
                {
                    std::vector<std::string> names;
                    if (g_meshSelMode == 1) names = {"Extrude Faces", "Inset Faces", "Subdivide Selection", "Delete Faces", "Grow Selection", "Select Similar: Facing"};
                    else if (g_meshSelMode == 2) names = {"Bevel Edges", "Round Edges (how do I)", "Dissolve Edges"};
                    else names = {"Grow Selection", "Shrink Selection", "Merge by Distance"};
                    names.push_back("Repair Mesh");
                    struct Q { std::string label, tip; bool ok, on; std::string cmd; int act; };
                    std::vector<Q> qs;
                    for (const std::string& n : names) if (const ModelCmd* c = findCmd(n)) {
                        std::string lab = n; const std::size_t pr = lab.find(" (how do I)"); if (pr != std::string::npos) lab.resize(pr);
                        qs.push_back({lab, c->hint + (c->ok ? "" : "  [" + c->why + "]"), c->ok, false, n, 0});
                    }
                    qs.push_back({"Box", "Box select (B): drag a rectangle.", true, g_selTool == 1, "Box Select", 0});
                    qs.push_back({"Circle", "Circle select (C): paint with a circle, wheel changes the size.", true, g_selTool == 2, "Circle Select", 0});
                    qs.push_back({"Lasso", "Lasso select (L): draw a loop round what you want.", true, g_selTool == 3, "Lasso Select", 0});
                    qs.push_back({"X-ray", "Select through the mesh with Box / Circle / Lasso (Alt+Z).", true, g_meshXray, "Toggle X-ray Select", 0});
                    for (const char* nm : {"Hide Selected", "Reveal Hidden", "Isolate Selection (Local View)"})
                        if (const ModelCmd* c = findCmd(nm)) {
                            std::string lab = nm; if (lab == "Hide Selected") lab = "Hide"; else if (lab == "Reveal Hidden") lab = "Reveal"; else lab = "Isolate";
                            qs.push_back({lab, c->hint + (c->ok ? "  [" + c->keys + "]" : "  [" + c->why + "]"), c->ok, nm == std::string("Isolate Selection (Local View)") && g_isolating, nm, 0});
                        }
                    qs.push_back({"Sym X", "Mirror every G / R / S move across the local X = 0 plane.", true, g_meshSymX, "Toggle Symmetry X", 0});
                    qs.push_back({"Y", "Symmetry across the local Y = 0 plane.", true, g_meshSymY, "Toggle Symmetry Y", 0});
                    qs.push_back({"Z", "Symmetry across the local Z = 0 plane.", true, g_meshSymZ, "Toggle Symmetry Z", 0});
                    qs.push_back({"Snap", "Snap moves, turns and scales (Ctrl also snaps while held). Set what it snaps to in Fix the surface > Snapping and measuring.", true, g_snap, "Toggle Snap", 0});
                    qs.push_back({"Repeat", "Run the last tool again (Shift+R): " + (g_lastCmdName.empty() ? std::string("none yet") : g_lastCmdName), !g_lastCmdName.empty(), false, "", 1});
                    qs.push_back({"Find... (Ctrl+K)", "Search every modeling tool by name and run it.", true, false, "", 2});
                    const float pad = 7.0f, gap = 4.0f, lh2 = ImGui::GetTextLineHeight(), hgt2 = lh2 + 6.0f;
                    float x2 = canvasPos.x + 8.0f, y2 = canvasPos.y + 8.0f + lh2 + 14.0f;
                    for (const Q& q : qs) {
                        const float w = ImGui::CalcTextSize(q.label.c_str()).x + pad * 2.0f;
                        if (x2 + w > canvasPos.x + canvasSize.x - 8.0f) { x2 = canvasPos.x + 8.0f; y2 += hgt2 + gap; }
                        const ImVec2 a(x2, y2), b(x2 + w, y2 + hgt2);
                        const bool over = io.MousePos.x >= a.x && io.MousePos.x < b.x && io.MousePos.y >= a.y && io.MousePos.y < b.y;
                        dl->AddRectFilled(a, b, q.on ? ImGui::GetColorU32(AccentCol(0.92f)) : over && q.ok ? IM_COL32(70, 74, 86, 230) : IM_COL32(32, 35, 42, 205), 4.0f);
                        dl->AddText(ImVec2(a.x + pad, a.y + 3.0f), q.ok ? IM_COL32(225, 228, 235, 255) : IM_COL32(120, 124, 134, 255), q.label.c_str());
                        if (over && hovered && idle) {
                            ImGui::SetTooltip("%s", q.tip.c_str());
                            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                                g_uiHandled = true;
                                if (q.act == 2) g_cmdPaletteRequest = true;
                                else if (q.act == 1) { if (const ModelCmd* c = findCmd(g_lastCmdName)) RunModelCmd(*c); }
                                else if (const ModelCmd* c = findCmd(q.cmd)) RunModelCmd(*c);
                            }
                        }
                        x2 += w + gap;
                    }
                }
                // Right-click (a click, not a drag, which orbits the camera): the tools that fit the selection.
                if (idle && hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x * ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x +
                        ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).y * ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).y < 16.0f)
                    ImGui::OpenPopup("##meshctx");
                if (ImGui::BeginPopup("##meshctx")) {
                    const char* modeName = g_meshSelMode == 0 ? "Vertices" : g_meshSelMode == 2 ? "Edges" : "Faces";
                    ImGui::TextDisabled("%s: %d verts, %d edges, %d faces selected", modeName, (int)g_meshSelVerts.size(), (int)g_meshSelEdges.size(), (int)g_meshSelFaces.size());
                    ImGui::Separator();
                    bool anyShown = false;
                    for (const ModelCmd& c : cmds) {
                        if (c.group == "Switch" || !c.ok || (c.group == "Select" && c.name != "Select All" && c.name != "Select None" && c.name.find("Grow") == std::string::npos
                                                              && c.name.find("Shrink") == std::string::npos && c.name.find("Similar") == std::string::npos)) continue;
                        if (c.group == "Select" && (c.name == "Select All" || c.name == "Select None")) continue;
                        anyShown = true;
                        if (ImGui::MenuItem(c.name.c_str(), c.keys.empty() ? nullptr : c.keys.c_str())) RunModelCmd(c);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", c.hint.c_str());
                    }
                    if (!anyShown) ImGui::TextDisabled("Select something to see tools for it.");
                    ImGui::Separator();
                    if (ImGui::MenuItem("Find a tool...", "Ctrl+K")) g_cmdPaletteRequest = true;
                    if (ImGui::MenuItem("Repeat last", "Shift+R", false, !g_lastCmdName.empty())) { if (const ModelCmd* c = findCmd(g_lastCmdName)) RunModelCmd(*c); }
                    ImGui::EndPopup();
                }
                // The command palette: type part of a name ("bevel", "extrude"), Enter runs the first match.
                if (g_cmdPaletteRequest) { g_cmdPaletteRequest = false; g_cmdFilter[0] = '\0'; g_cmdPaletteSel = 0; ImGui::OpenPopup("##meshcmdpal"); }
                ImGui::SetNextWindowPos(ImVec2(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + 60.0f), ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
                ImGui::SetNextWindowSize(ImVec2(std::min(460.0f, canvasSize.x - 20.0f), 0.0f));
                if (ImGui::BeginPopup("##meshcmdpal")) {
                    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                    ImGui::SetNextItemWidth(-1);
                    ImGui::InputTextWithHint("##cmdfilter", "Type a tool: bevel, extrude, similar, table...", g_cmdFilter, sizeof(g_cmdFilter));
                    auto lower = [](std::string t) { for (char& ch : t) ch = (char)std::tolower((unsigned char)ch); return t; };
                    const std::string f = lower(g_cmdFilter);
                    std::vector<const ModelCmd*> hits;
                    for (const ModelCmd& c : cmds) {
                        if (f.empty() || lower(c.name).find(f) != std::string::npos || lower(c.group).find(f) != std::string::npos || lower(c.hint).find(f) != std::string::npos)
                            hits.push_back(&c);
                    }
                    // Names that start with the text come first, then enabled ones.
                    std::stable_sort(hits.begin(), hits.end(), [&](const ModelCmd* a, const ModelCmd* b) {
                        const bool pa = lower(a->name).find(f) == 0, pb = lower(b->name).find(f) == 0;
                        if (pa != pb) return pa;
                        return a->ok && !b->ok;
                    });
                    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) ++g_cmdPaletteSel;
                    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) --g_cmdPaletteSel;
                    g_cmdPaletteSel = hits.empty() ? 0 : std::clamp(g_cmdPaletteSel, 0, (int)hits.size() - 1);
                    const ModelCmd* run = nullptr;
                    ImGui::BeginChild("##cmdlist", ImVec2(0, std::min(UiPx(320.0f), UiPx(22.0f) * (float)std::max<std::size_t>(1, hits.size()) + UiPx(6.0f))), false);
                    for (int hi = 0; hi < (int)hits.size(); ++hi) {
                        const ModelCmd* c = hits[hi];
                        ImGui::BeginDisabled(!c->ok);
                        if (ImGui::Selectable((c->name + "##cmd" + std::to_string(hi)).c_str(), hi == g_cmdPaletteSel, ImGuiSelectableFlags_AllowOverlap)) run = c;
                        ImGui::EndDisabled();
                        if (!c->keys.empty()) { ImGui::SameLine(ImGui::GetWindowWidth() - 90.0f); ImGui::TextDisabled("%s", c->keys.c_str()); }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s%s", c->hint.c_str(), c->ok ? "" : ("\n[" + c->why + "]").c_str());
                        if (hi == g_cmdPaletteSel && ImGui::IsKeyPressed(ImGuiKey_Enter) && c->ok) run = c;
                    }
                    if (hits.empty()) ImGui::TextDisabled("No tool matches \"%s\".", g_cmdFilter);
                    ImGui::EndChild();
                    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
                    if (run) { ImGui::CloseCurrentPopup(); RunModelCmd(*run); }
                    ImGui::EndPopup();
                }
                // Hint bar: what to do now, and the keys.
                if (idle && !ImGui::IsPopupOpen("##meshcmdpal")) {
                    const char* mode = g_meshSelMode == 1 ? "Face mode: click faces (Shift+click adds)" : g_meshSelMode == 2 ? "Edge mode: click edges (Alt+click a whole loop)" : "Vertex mode: click vertices (Shift+click adds)";
                    std::string hint = mode;
                    const bool any = !g_meshSelFaces.empty() || !g_meshSelVerts.empty() || !g_meshSelEdges.empty();
                    hint += any ? ".  G move, R rotate, S scale.  Right-click for tools for this selection." : ".  Select something, then G / R / S, or Ctrl+K and type a tool name.";
                    if (!g_lastCmdName.empty()) hint += "  Shift+R repeats " + g_lastCmdName + ".";
                    const float lh3 = ImGui::GetTextLineHeight();
                    const ImVec2 ts = ImGui::CalcTextSize(hint.c_str());
                    const ImVec2 p0(canvasPos.x + 8.0f, canvasPos.y + canvasSize.y - lh3 - 14.0f);
                    dl->AddRectFilled(p0, ImVec2(p0.x + std::min(ts.x, canvasSize.x - 16.0f) + 12.0f, p0.y + lh3 + 8.0f), IM_COL32(20, 22, 28, 170), 4.0f);
                    dl->PushClipRect(p0, ImVec2(canvasPos.x + canvasSize.x - 8.0f, p0.y + lh3 + 8.0f), true);
                    dl->AddText(ImVec2(p0.x + 6.0f, p0.y + 4.0f), IM_COL32(205, 210, 220, 235), hint.c_str());
                    dl->PopClipRect();
                }
            }
            if (g_ptool == PolyTool::None && !g_meModal.Active() && !g_meEditGrab && hovered && keysFree && !affected.empty()) {
                if (ImGui::IsKeyPressed(ImGuiKey_G, false)) beginModal(mdl::EditXform::Move);
                else if (ImGui::IsKeyPressed(ImGuiKey_R, false) && !io.KeyShift) beginModal(mdl::EditXform::Rotate);
                else if (ImGui::IsKeyPressed(ImGuiKey_S, false)) beginModal(mdl::EditXform::Scale);
            } else if (g_ptool == PolyTool::None && !g_meModal.Active() && hovered && keysFree && affected.empty() &&
                       (ImGui::IsKeyPressed(ImGuiKey_G, false) || ImGui::IsKeyPressed(ImGuiKey_R, false) || ImGui::IsKeyPressed(ImGuiKey_S, false))) {
                ConsoleLog("Select some vertices, edges or faces first (G / R / S move, rotate and scale the selection)", 1);
            }
            if (g_meModal.Active()) {
                // Switch tool mid-way (Blender does): start over from the original positions.
                if (keysFree) {
                    mdl::EditXform next = g_meModal.Kind();
                    if (ImGui::IsKeyPressed(ImGuiKey_G, false) && g_meModal.Kind() == mdl::EditXform::Move) {
                        // G again (GG): slide the selected edges along the mesh instead.
                        g_meModal.Cancel(mesh);
                        g_meModalObj = nullptr;
                        startSlide(SelectedPolyEdges(mesh), false);
                    } else if (ImGui::IsKeyPressed(ImGuiKey_G, false)) next = mdl::EditXform::Move;
                    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) next = mdl::EditXform::Rotate;
                    if (ImGui::IsKeyPressed(ImGuiKey_S, false)) next = mdl::EditXform::Scale;
                    if (g_meModal.Active() && next != g_meModal.Kind()) { g_meModal.Cancel(mesh); beginModal(next); }
                }
            }
            if (g_meModal.Active()) {
                // Axis lock (Shift = the plane of the other two) and typed values.
                if (!io.WantTextInput) {
                    if (ImGui::IsKeyPressed(ImGuiKey_X, false)) g_meModal.lock.Press(0, io.KeyShift);
                    if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) g_meModal.lock.Press(1, io.KeyShift);
                    if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) g_meModal.lock.Press(2, io.KeyShift);
                    for (int d = 0; d <= 9; ++d)
                        if (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_0 + d), false) || ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_Keypad0 + d), false))
                            g_meModal.typed.Type((char)('0' + d));
                    if (ImGui::IsKeyPressed(ImGuiKey_Period, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadDecimal, false)) g_meModal.typed.Type('.');
                    if (ImGui::IsKeyPressed(ImGuiKey_Minus, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false)) g_meModal.typed.Type('-');
                    if (ImGui::IsKeyPressed(ImGuiKey_Backspace, true)) g_meModal.typed.Backspace();
                }
                const Vec3 pivot = g_meModal.PivotWorld();
                const mdl::Ray rayNow = mouseRay(io.MousePos);
                const Vec3 viewDir = mouseRay(ImVec2(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + canvasSize.y * 0.5f)).direction;
                const bool snap = g_snap || io.KeyCtrl;
                ImVec2 ps; const bool psOk = toScreen(vp * Vec4{pivot, 1}, ps);
                const mdl::AxisLock lock = g_meModal.lock;
                const bool typed = g_meModal.typed.Active();
                Mat4 W = Mat4::Identity();
                std::string readout;
                char buf[160];
                switch (g_meModal.Kind()) {
                    case mdl::EditXform::Move: {
                        Vec3 off;
                        if (typed) {
                            // A typed distance goes along the locked axis (X when free,
                            // the first axis of a locked plane).
                            int a = lock.Free() ? 0 : lock.plane ? (lock.axis == 0 ? 1 : 0) : lock.axis;
                            off = Vec3{0, 0, 0}; (&off.x)[a] = g_meModal.typed.Value(0.0f);
                            W = Mat4::Translate(off);
                        } else {
                            off = mdl::MoveFromRays(lock, pivot, viewDir, g_meModalRay0, rayNow);
                            bool stuck = false;
                            if (snap && g_snapTarget > 0) {
                                // Stick the selection's centre to the nearest vertex / edge / face of this mesh.
                                const float reach = std::max(0.001f, ed.camDist * g_snapRadiusPct * 0.01f);
                                const Vec3 want = Minv.MultiplyPoint(mdl::MoveMatrix(off, lock).MultiplyPoint(pivot));
                                const float scl = std::max(1e-4f, M.MultiplyVector({1, 0, 0}).Magnitude());
                                const mdl::SnapHit hit = mdl::SnapToGeometry(mesh, want, (mdl::SnapTarget)g_snapTarget, reach / scl, affected);
                                if (hit.found) {
                                    off = M.MultiplyPoint(hit.point) - pivot;
                                    stuck = true;
                                    ImVec2 sp2;
                                    if (toScreen(vp * Vec4{M.MultiplyPoint(hit.point), 1}, sp2)) dl->AddCircle(sp2, 8.0f, IM_COL32(255, 220, 60, 255), 0, 2.0f);
                                }
                            }
                            if (snap && !stuck && g_snapTarget == 0) { off.x = mdl::SnapTo(off.x, g_snapSize); off.y = mdl::SnapTo(off.y, g_snapSize); off.z = mdl::SnapTo(off.z, g_snapSize); }
                            W = mdl::MoveMatrix(off, lock);
                        }
                        std::snprintf(buf, sizeof(buf), "D: %.3f  %.3f  %.3f", off.x, off.y, off.z);
                        readout = buf;
                        break;
                    }
                    case mdl::EditXform::Rotate: {
                        if (psOk) g_meModal.accumulatedDegrees += mdl::ScreenAngleDelta(ps.x, ps.y, g_meModalPrevMouse.x, g_meModalPrevMouse.y, io.MousePos.x, io.MousePos.y);
                        float deg = typed ? g_meModal.typed.Value(0.0f) : g_meModal.accumulatedDegrees;
                        if (snap && !typed) deg = mdl::SnapTo(deg, g_rotSnapDeg);
                        // Turn about the locked axis (or the view axis when free), signed
                        // so the mesh follows the mouse round the pivot on screen.
                        Vec3 toCam = (eye - pivot).Normalized();
                        Vec3 ax = toCam;
                        if (!lock.Free()) {
                            ax = Vec3{lock.axis == 0 ? 1.0f : 0.0f, lock.axis == 1 ? 1.0f : 0.0f, lock.axis == 2 ? 1.0f : 0.0f};
                            if (!typed && Vec3::Dot(ax, toCam) < 0.0f) ax = ax * -1.0f;
                        }
                        W = mdl::RotateMatrix(pivot, ax, deg);
                        std::snprintf(buf, sizeof(buf), "%.2f%s", deg, "\xc2\xb0");
                        readout = buf;
                        break;
                    }
                    case mdl::EditXform::Scale: {
                        float f = 1.0f;
                        if (typed) f = g_meModal.typed.Value(1.0f);
                        else if (psOk) {
                            float d0 = std::hypot(g_meModalMouse0.x - ps.x, g_meModalMouse0.y - ps.y);
                            float d1 = std::hypot(io.MousePos.x - ps.x, io.MousePos.y - ps.y);
                            f = d0 > 4.0f ? d1 / d0 : 1.0f;
                            if (snap) f = mdl::SnapTo(f, 0.1f);
                        }
                        W = mdl::ScaleMatrix(pivot, lock, f);
                        std::snprintf(buf, sizeof(buf), "Scale %.3f", f);
                        readout = buf;
                        break;
                    }
                }
                g_meModalPrevMouse = io.MousePos;
                g_meModal.Apply(mesh, W);
                ed.dirty = true;

                // The locked axis through the pivot, and a line from the pivot to the mouse.
                if (!lock.Free() && !lock.plane) {
                    ImU32 axc[3] = {IM_COL32(230, 80, 80, 220), IM_COL32(90, 210, 100, 220), IM_COL32(90, 150, 240, 220)};
                    Vec3 ax{lock.axis == 0 ? 1.0f : 0.0f, lock.axis == 1 ? 1.0f : 0.0f, lock.axis == 2 ? 1.0f : 0.0f};
                    ImVec2 a, b;
                    if (toScreen(vp * Vec4{pivot - ax * 1000.0f, 1}, a) && toScreen(vp * Vec4{pivot + ax * 1000.0f, 1}, b))
                        dl->AddLine(a, b, axc[lock.axis], 1.5f);
                }
                if (psOk && g_meModal.Kind() != mdl::EditXform::Move)
                    dl->AddLine(ps, io.MousePos, IM_COL32(255, 255, 255, 120), 1.0f);

                // Status line: what's happening and how to steer it.
                {
                    std::string line = std::string(mdl::EditXformName(g_meModal.Kind()));
                    if (!lock.Free()) line += "  along " + lock.Label();
                    if (g_mePivot != 0 && g_meModal.Kind() != mdl::EditXform::Move) line += std::string("  about ") + mdl::EditPivotName((mdl::EditPivot)std::clamp(g_mePivot, 0, 2));
                    line += "   " + (typed ? std::string("typed ") + g_meModal.typed.Text() : readout);
                    if (snap) line += g_snapTarget > 0 && g_meModal.Kind() == mdl::EditXform::Move ? std::string("   (snapping to ") + mdl::SnapTargetName((mdl::SnapTarget)g_snapTarget) + ")" : std::string("   (snapping)");
                    const char* help = "X / Y / Z lock an axis, Shift+X/Y/Z a plane  -  type a value  -  Ctrl snaps  -  Enter or click to confirm, Esc or right-click to cancel";
                    ImVec2 ts = ImGui::CalcTextSize(line.c_str()), hs = ImGui::CalcTextSize(help);
                    float w = std::max(ts.x, hs.x) + 20.0f, lh = ImGui::GetTextLineHeight();
                    ImVec2 p0(std::max(canvasPos.x + 4.0f, canvasPos.x + (canvasSize.x - w) * 0.5f), canvasPos.y + canvasSize.y - lh * 2.0f - 22.0f);   // a narrow view: keep the start (tool, value) in sight, the help runs off the right
                    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + lh * 2.0f + 14.0f), IM_COL32(20, 22, 28, 215), 5.0f);
                    dl->AddText(ImVec2(p0.x + 10, p0.y + 5), IM_COL32(255, 200, 90, 255), line.c_str());
                    dl->AddText(ImVec2(p0.x + 10, p0.y + 8 + lh), IM_COL32(190, 195, 205, 255), help);
                }

                // Confirm: keep the result as one undo step. Cancel: back to where it started.
                const bool confirm = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                                     (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left));
                const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right));
                if (cancel) {
                    g_meModal.Cancel(mesh);
                    g_meModalObj = nullptr;
                } else if (confirm) {
                    const std::vector<Vec3> result = mesh.vertices;
                    const std::string resultName = mesh.name;
                    const std::vector<Vec3> resultNormals = mesh.normals;
                    g_meModal.Cancel(mesh);   // back to the start for the undo snapshot...
                    EditUndoPoint(ed, meo->GetComponent<MeshRenderer>());
                    mesh.vertices = result;   // ...then the result on top of it
                    mesh.name = resultName;
                    mesh.normals = resultNormals;
                    g_meModalObj = nullptr;
                    ed.dirty = true;
                }
                g_uiHandled = true;   // the mouse belongs to the transform, not picking or the camera
            }

            // Move handles (3 world axes) at the selection centroid.
            Vec3 cen{0, 0, 0};
            for (int vi : affected) cen += vWorld(vi);
            if (!affected.empty()) cen = cen * (1.0f / (float)affected.size());
            Vec3 axisW[3] = {{1,0,0},{0,1,0},{0,0,1}};
            ImU32 col[3] = {IM_COL32(230,80,80,255), IM_COL32(90,210,100,255), IM_COL32(90,150,240,255)};
            float L = ed.camDist * 0.16f;
            ImVec2 so; bool oOk = !affected.empty() && !g_meModal.Active() && g_ptool == PolyTool::None && toScreen(vp * Vec4{cen, 1}, so);
            ImVec2 tip[3]; bool tipOk[3] = {false,false,false};
            if (oOk) for (int i = 0; i < 3; ++i) {
                tipOk[i] = toScreen(vp * Vec4{cen + axisW[i] * L, 1}, tip[i]);
                if (tipOk[i]) dl->AddLine(so, tip[i], col[i], (g_meEditGrab && g_meEditAxis == i) ? 4.0f : 2.5f);
            }
            // Grab an axis on press.
            bool grabbedHandle = false;
            if (oOk && hovered && !g_uiHandled && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                float best = 10.0f; int pick = -1;
                for (int i = 0; i < 3; ++i) if (tipOk[i]) { float d = SegDistPx(io.MousePos, so, tip[i]); if (d < best) { best = d; pick = i; } }
                if (pick >= 0) {
                    EditUndoPoint(ed, meo->GetComponent<MeshRenderer>()); g_meEditGrab = true; g_meEditAxis = pick; grabbedHandle = true; g_uiHandled = true;
                    okay::modeling::EditTransformOptions ho;
                    ho.softRadius = g_meshSoftSel ? g_meshSoftRadius : 0.0f;
                    ho.mirrorX = g_meshSymX; ho.mirrorY = g_meshSymY; ho.mirrorZ = g_meshSymZ;
                    g_meHandle.Begin(mesh, okay::modeling::EditXform::Move, affected, M, ho);
                    g_meHandleOff = Vec3{0, 0, 0};
                }
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { g_meEditGrab = false; g_meEditAxis = -1; g_meHandle.Confirm(); }
            // Drag the grabbed axis: project mouse motion onto it, move the selection.
            if (g_meEditGrab && g_meEditAxis >= 0 && oOk && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                int i = g_meEditAxis;
                ImVec2 sdir{tip[i].x - so.x, tip[i].y - so.y};
                float slen = Mathf::Sqrt(sdir.x*sdir.x + sdir.y*sdir.y);
                if (slen > 1e-3f) {
                    float along = (io.MouseDelta.x * sdir.x + io.MouseDelta.y * sdir.y) / slen;
                    float amt = along * (L / slen);             // screen px -> world units
                    // The drag goes through the same session as G, so Soft Select and Symmetry X / Y / Z
                    // all apply. (It used to mirror across X only, and searched every vertex for each moved
                    // vertex's partner on every frame, which froze big meshes.)
                    g_meHandleOff += axisW[i] * amt;
                    if (g_meHandle.Active()) g_meHandle.Apply(mesh, Mat4::Translate(g_meHandleOff));
                    mesh.normals.clear();        // keep flat (faceted) shading while editing
                    ed.dirty = true;
                }
                g_uiHandled = true;
            }
            // Click empty geometry to pick a vertex/face (Shift adds to the selection).
            if (!grabbedHandle && !g_meEditGrab && hovered && !g_uiHandled && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                bool add = io.KeyShift;
                if (g_meshSelMode == 0) {
                    float best = 12.0f * 12.0f; int pv = -1;
                    for (int i = 0; i < (int)mesh.vertices.size(); ++i) {
                        ImVec2 sp; if (!vScreen(i, sp)) continue;
                        float dx = sp.x - io.MousePos.x, dy = sp.y - io.MousePos.y, d = dx*dx + dy*dy;
                        if (d < best) { best = d; pv = i; }
                    }
                    if (io.KeyCtrl && !io.KeyAlt && pv >= 0 && !g_meshSelVerts.empty()) {
                        // Ctrl+click: add the shortest path along the edges from the last vertex picked.
                        const std::vector<int> path = okay::modeling::ShortestVertPath(EditPoly(mesh), g_meshSelVerts.back(), pv);
                        for (int v : path)
                            if (std::find(g_meshSelVerts.begin(), g_meshSelVerts.end(), v) == g_meshSelVerts.end()) g_meshSelVerts.push_back(v);
                        g_meshSelVerts.erase(std::remove(g_meshSelVerts.begin(), g_meshSelVerts.end(), pv), g_meshSelVerts.end());
                        g_meshSelVerts.push_back(pv);   // the clicked one is the active vertex now
                        if (path.empty()) ConsoleLog("No path along the edges joins those two vertices (separate parts)", 1);
                    } else {
                    if (!add) g_meshSelVerts.clear();
                    if (pv >= 0) {
                        auto it = std::find(g_meshSelVerts.begin(), g_meshSelVerts.end(), pv);
                        if (it != g_meshSelVerts.end()) { if (add) g_meshSelVerts.erase(it); }
                        else g_meshSelVerts.push_back(pv);
                    }
                    }
                } else if (g_meshSelMode == 2) {
                    // Pick the nearest polygon edge by screen distance to its segment.
                    float best = 10.0f; std::pair<int,int> pe{-1, -1};
                    for (const auto& e : EditPolyEdges(mesh)) {
                        ImVec2 a, b;
                        if (!vScreen(e.first, a) || !vScreen(e.second, b)) continue;
                        float d = SegDistPx(io.MousePos, a, b);
                        if (d < best) { best = d; pe = e; }
                    }
                    const bool pathClick = io.KeyCtrl && !io.KeyAlt && pe.first >= 0 && !g_meshSelEdges.empty();
                    if (!add && !pathClick) g_meshSelEdges.clear();
                    if (pathClick) {
                        // Ctrl+click: join the last edge picked to this one by the shortest path along the edges.
                        const okay::modeling::PolyMesh& pm = EditPoly(mesh);
                        const std::pair<int, int> last = g_meshSelEdges.back();
                        std::vector<int> best;
                        for (int a : {last.first, last.second}) for (int b : {pe.first, pe.second}) {
                            std::vector<int> p = okay::modeling::ShortestVertPath(pm, a, b);
                            if (!p.empty() && (best.empty() || p.size() < best.size())) best = std::move(p);
                        }
                        auto addEdge = [&](int a, int b) {
                            for (const auto& s : g_meshSelEdges) if ((s.first == a && s.second == b) || (s.first == b && s.second == a)) return;
                            g_meshSelEdges.push_back({a, b});
                        };
                        for (std::size_t i = 1; i < best.size(); ++i) addEdge(best[i - 1], best[i]);
                        g_meshSelEdges.erase(std::remove_if(g_meshSelEdges.begin(), g_meshSelEdges.end(), [&](const std::pair<int, int>& s) {
                            return (s.first == pe.first && s.second == pe.second) || (s.first == pe.second && s.second == pe.first); }), g_meshSelEdges.end());
                        g_meshSelEdges.push_back(pe);   // the clicked edge is the last one picked
                        if (best.empty()) ConsoleLog("No path along the edges joins those two edges (separate parts)", 1);
                    } else if (pe.first >= 0) {
                        if (io.KeyAlt || ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {   // double-click does the same as Alt+click
                            // Alt+Click: the edge loop through this edge (across 4-way
                            // vertices); Ctrl+Alt+Click: the ring of edges across the
                            // quads beside it. Where the polygons give no loop (a
                            // triangle mesh), fall back to the straightest path.
                            const okay::modeling::PolyMesh& pm = EditPoly(mesh);
                            std::vector<std::pair<int, int>> picked = io.KeyCtrl ? okay::modeling::EdgeRing(pm, pe.first, pe.second)
                                                                                 : okay::modeling::EdgeLoop(pm, pe.first, pe.second);
                            if (!io.KeyCtrl && picked.size() <= 1) picked = mesh.EdgeLoop(pe.first, pe.second);
                            for (const auto& le : picked) {
                                bool dup = false;
                                for (const auto& s : g_meshSelEdges)
                                    if ((s.first == le.first && s.second == le.second) ||
                                        (s.first == le.second && s.second == le.first)) { dup = true; break; }
                                if (!dup) g_meshSelEdges.push_back(le);
                            }
                        } else {
                            auto same = [&](const std::pair<int,int>& x) {
                                return (x.first == pe.first && x.second == pe.second)
                                    || (x.first == pe.second && x.second == pe.first);
                            };
                            auto it = std::find_if(g_meshSelEdges.begin(), g_meshSelEdges.end(), same);
                            if (it != g_meshSelEdges.end()) { if (add) g_meshSelEdges.erase(it); }
                            else g_meshSelEdges.push_back(pe);
                        }
                    }
                } else {
                    // Pick the front-most triangle whose projected area contains the cursor.
                    int pf = -1; float nearest = 1e9f;
                    auto inTri = [](ImVec2 p, ImVec2 a, ImVec2 b, ImVec2 c) {
                        auto sign = [](ImVec2 p, ImVec2 a, ImVec2 b) { return (p.x-b.x)*(a.y-b.y) - (a.x-b.x)*(p.y-b.y); };
                        float d1 = sign(p,a,b), d2 = sign(p,b,c), d3 = sign(p,c,a);
                        bool neg = (d1<0)||(d2<0)||(d3<0), pos = (d1>0)||(d2>0)||(d3>0);
                        return !(neg && pos);
                    };
                    for (int f = 0; f < mesh.TriangleCount(); ++f) {
                        ImVec2 a, b, c;
                        if (!vScreen(mesh.triangles[f*3], a) || !vScreen(mesh.triangles[f*3+1], b) || !vScreen(mesh.triangles[f*3+2], c)) continue;
                        if (!inTri(io.MousePos, a, b, c)) continue;
                        float depth = (vWorld(mesh.triangles[f*3]) - eye).SqrMagnitude();
                        if (depth < nearest) { nearest = depth; pf = f; }
                    }
                    // The coplanar triangle sharing this one's longest edge (its
                    // diagonal) — selecting both makes a "face" a whole quad, so the
                    // highlight is a square and Extrude/Subdivide act on the quad.
                    auto quadSibling = [&](int f) -> int {
                        if (f < 0 || f >= mesh.TriangleCount()) return -1;
                        int v[3] = {mesh.triangles[f*3], mesh.triangles[f*3+1], mesh.triangles[f*3+2]};
                        auto el = [&](int a, int b) { return (mesh.vertices[a] - mesh.vertices[b]).SqrMagnitude(); };
                        int ea = v[0], eb = v[1]; float bl = el(v[0], v[1]);
                        if (el(v[1], v[2]) > bl) { bl = el(v[1], v[2]); ea = v[1]; eb = v[2]; }
                        if (el(v[2], v[0]) > bl) { bl = el(v[2], v[0]); ea = v[2]; eb = v[0]; }
                        Vec3 pa = mesh.vertices[ea], pb = mesh.vertices[eb];
                        Vec3 nf = Vec3::Cross(mesh.vertices[v[1]]-mesh.vertices[v[0]], mesh.vertices[v[2]]-mesh.vertices[v[0]]);
                        float nm = nf.Magnitude(); if (nm > 1e-8f) nf = nf * (1.0f/nm);
                        for (int g = 0; g < mesh.TriangleCount(); ++g) {
                            if (g == f) continue;
                            int w[3] = {mesh.triangles[g*3], mesh.triangles[g*3+1], mesh.triangles[g*3+2]};
                            auto has = [&](const Vec3& p) { return (mesh.vertices[w[0]]-p).SqrMagnitude()<1e-8f || (mesh.vertices[w[1]]-p).SqrMagnitude()<1e-8f || (mesh.vertices[w[2]]-p).SqrMagnitude()<1e-8f; };
                            if (!has(pa) || !has(pb)) continue;
                            Vec3 ng = Vec3::Cross(mesh.vertices[w[1]]-mesh.vertices[w[0]], mesh.vertices[w[2]]-mesh.vertices[w[0]]);
                            float gm = ng.Magnitude(); if (gm > 1e-8f) ng = ng * (1.0f/gm);
                            if (nf.x*ng.x + nf.y*ng.y + nf.z*ng.z > 0.95f) return g;   // coplanar sibling
                        }
                        return -1;
                    };
                    EditPoly(mesh);
                    const bool polysKnown = (int)mesh.polyFace.size() == mesh.TriangleCount();
                    const int lastTri = g_meshSelFaces.empty() ? -1 : g_meshSelFaces.back();
                    if (io.KeyCtrl && !io.KeyAlt && pf >= 0 && polysKnown && lastTri >= 0 && lastTri < mesh.TriangleCount()) {
                        // Ctrl+click: the shortest path of faces from the last face picked to this one.
                        const std::vector<int> path = okay::modeling::ShortestFacePath(EditPoly(mesh), mesh.polyFace[lastTri], mesh.polyFace[pf]);
                        std::set<int> want(path.begin(), path.end());
                        std::set<int> have(g_meshSelFaces.begin(), g_meshSelFaces.end());
                        std::vector<int> clickedTris;
                        for (int t = 0; t < mesh.TriangleCount(); ++t) {
                            if (mesh.polyFace[t] == mesh.polyFace[pf]) { clickedTris.push_back(t); continue; }
                            if (want.count(mesh.polyFace[t]) && !have.count(t)) g_meshSelFaces.push_back(t);
                        }
                        for (int t : clickedTris) {   // the clicked face goes last: it is the one the next Ctrl+click starts from
                            g_meshSelFaces.erase(std::remove(g_meshSelFaces.begin(), g_meshSelFaces.end(), t), g_meshSelFaces.end());
                            g_meshSelFaces.push_back(t);
                        }
                        if (path.empty()) ConsoleLog("No path of faces joins those two faces (separate parts)", 1);
                        pf = -1;   // handled
                    } else if (!add) g_meshSelFaces.clear();
                    if (pf >= 0) {
                        auto toggleFace = [&](int fc) {
                            if (fc < 0 || fc >= mesh.TriangleCount()) return;
                            auto it = std::find(g_meshSelFaces.begin(), g_meshSelFaces.end(), fc);
                            if (it != g_meshSelFaces.end()) { if (add) g_meshSelFaces.erase(it); }
                            else g_meshSelFaces.push_back(fc);
                        };
                        // The whole polygon (every triangle of the quad / n-gon it's part of).
                        EditPoly(mesh);
                        if ((int)mesh.polyFace.size() == mesh.TriangleCount()) {
                            const int poly = mesh.polyFace[pf];
                            for (int t = 0; t < mesh.TriangleCount(); ++t) if (mesh.polyFace[t] == poly) toggleFace(t);
                        } else {
                            toggleFace(pf);
                            toggleFace(quadSibling(pf));   // grab the rest of the quad
                        }
                    }
                }
                g_uiHandled = true;
            }
        }
    }

    // ---- Collider edit: drag the 6 face handles of the selected Box collider to
    //      hand-fit it to the model ("Edit Collider"). Suppresses the
    //      transform gizmo while active, like mesh-edit mode. ----
    bool colliderEditActive = !gameView && g_colliderEdit && ColliderHandlesFor(ed.selected());
    // Moving a collider's centre by a world-space step: Classic keeps the offset in world units, Improved in the object's own.
    auto shiftColliderOffset = [&](Collider3D* col, const Vec3& worldMove) {
        Transform* tr = col->transform;
        if (tr) {
            Vec3 loc = tr->Rotation().Inverse() * worldMove; Vec3 ls = tr->LossyScale();
            col->offset = col->offset + Vec3{loc.x / (Mathf::Abs(ls.x) > 1e-4f ? ls.x : 1.0f), loc.y / (Mathf::Abs(ls.y) > 1e-4f ? ls.y : 1.0f), loc.z / (Mathf::Abs(ls.z) > 1e-4f ? ls.z : 1.0f)};
        } else col->offset = col->offset + worldMove;
    };
    if (colliderEditActive && ed.selected()->GetComponent<BoxCollider3D>()) {
        auto* bc = ed.selected()->GetComponent<BoxCollider3D>();
        Vec3 c = bc->WorldCenter();
        Vec3 h = bc->HalfExtents();
        Vec3 lossy = ed.selected()->transform ? ed.selected()->transform->LossyScale() : Vec3::One;
        Vec3 ax[3]; bc->WorldAxes(ax[0], ax[1], ax[2]);   // the box's own axes: the handles turn with the object
        ImU32 axc[3] = {IM_COL32(230, 90, 90, 255), IM_COL32(100, 220, 110, 255), IM_COL32(100, 160, 240, 255)};
        // Box wireframe (visible even without Show Colliders).
        {
            Vec3 cr[8];
            for (int i = 0; i < 8; ++i)
                cr[i] = c + ax[0] * ((i & 1) ? h.x : -h.x) + ax[1] * ((i & 2) ? h.y : -h.y) + ax[2] * ((i & 4) ? h.z : -h.z);
            static const int e[12][2] = {{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7}};
            for (auto& ed2 : e) {
                ImVec2 pa, pb;
                if (toScreen(vp * Vec4{cr[ed2[0]], 1}, pa) && toScreen(vp * Vec4{cr[ed2[1]], 1}, pb))
                    dl->AddLine(pa, pb, IM_COL32(90, 230, 120, 220), 1.5f);
            }
        }
        // 6 face-center handles (world pos + screen projection).
        struct FH { int axis, sign; ImVec2 sp; bool ok; };
        FH fh[6]; int n = 0;
        for (int a = 0; a < 3; ++a) for (int s = -1; s <= 1; s += 2) {
            float he = (a == 0 ? h.x : a == 1 ? h.y : h.z);
            Vec3 wp = c + ax[a] * (float)(s * he);
            ImVec2 sp; bool ok = toScreen(vp * Vec4{wp, 1}, sp);
            fh[n].axis = a; fh[n].sign = s; fh[n].sp = sp; fh[n].ok = ok; ++n;
        }
        if (g_colliderDragAxis < 0) {   // idle: click a handle to grab it
            if (hovered && !g_uiHandled && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                float best = 11.0f * 11.0f; int bi = -1;
                for (int i = 0; i < 6; ++i) {
                    if (!fh[i].ok) continue;
                    float dx = io.MousePos.x - fh[i].sp.x, dy = io.MousePos.y - fh[i].sp.y;
                    if (dx*dx + dy*dy < best) { best = dx*dx + dy*dy; bi = i; }
                }
                if (bi >= 0) { ed.PushUndo(); g_colliderDragAxis = fh[bi].axis; g_colliderDragSign = fh[bi].sign; g_uiHandled = true; }
            }
        } else {                         // dragging: map mouse to world movement along the axis
            int a = g_colliderDragAxis, s = g_colliderDragSign;
            ImVec2 cs1, cs2; bool ok1 = toScreen(vp * Vec4{c, 1}, cs1), ok2 = toScreen(vp * Vec4{c + ax[a], 1}, cs2);
            if (ok1 && ok2) {
                float sdx = cs2.x - cs1.x, sdy = cs2.y - cs1.y, sl = std::sqrt(sdx*sdx + sdy*sdy);
                if (sl > 1e-3f) {
                    float dpx = (io.MouseDelta.x * sdx + io.MouseDelta.y * sdy) / sl;   // px along axis
                    float dw = dpx / sl;                                                // world units (1 unit = sl px)
                    float scv = (a == 0 ? lossy.x : a == 1 ? lossy.y : lossy.z);
                    if (Mathf::Abs(scv) < 1e-4f) scv = 1.0f;
                    // Move the grabbed face by dw; the opposite face stays put:
                    //   center += dw/2 on the axis;  size += sign*dw/|scale| on the axis.
                    float* siz = (a == 0 ? &bc->size.x   : a == 1 ? &bc->size.y   : &bc->size.z);
                    shiftColliderOffset(bc, ax[a] * (dw * 0.5f));
                    *siz += s * dw / Mathf::Abs(scv);
                    if (*siz < 0.001f) *siz = 0.001f;
                    ed.dirty = true;
                }
            }
            g_uiHandled = true;
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_colliderDragAxis = -1;
        }
        for (int i = 0; i < 6; ++i) {
            if (!fh[i].ok) continue;
            bool cur = (g_colliderDragAxis == fh[i].axis && g_colliderDragSign == fh[i].sign);
            dl->AddCircleFilled(fh[i].sp, cur ? 7.0f : 5.0f, axc[fh[i].axis]);
            dl->AddCircle(fh[i].sp, cur ? 7.0f : 5.0f, IM_COL32(255, 255, 255, 210), 12, 1.5f);
        }
    } else if (colliderEditActive) {
        // Sphere, Capsule, Cylinder, Cone: drag a dot to change the radius or pull an end to change the height.
        Collider3D* rc = RoundShapeFor(ed.selected());
        struct RH { Vec3 pos, dir; bool isRadius; ImVec2 sp; bool ok; };
        std::vector<RH> hs;
        Quat rq = rc && rc->transform ? rc->transform->Rotation() : Quat::Identity;
        Vec3 lossyR = rc && rc->transform ? rc->transform->LossyScale() : Vec3::One;
        float* radiusP = nullptr; float* heightP = nullptr; float radiusScale = 1.0f, alongScale = 1.0f; Vec3 axisDir{0, 1, 0};
        if (auto* sph = dynamic_cast<SphereCollider3D*>(rc)) {
            radiusP = &sph->radius; radiusScale = sph->radius > 1e-6f ? sph->WorldRadius() / sph->radius : 1.0f;
            const Vec3 d6[6] = {rq * Vec3{1, 0, 0}, rq * Vec3{-1, 0, 0}, rq * Vec3{0, 1, 0}, rq * Vec3{0, -1, 0}, rq * Vec3{0, 0, 1}, rq * Vec3{0, 0, -1}};
            for (const Vec3& d : d6) hs.push_back({sph->WorldCenter() + d * sph->WorldRadius(), d, true, {}, false});
        } else if (auto* cap = dynamic_cast<CapsuleCollider3D*>(rc)) {   // capsule and cylinder
            radiusP = &cap->radius; heightP = &cap->height; radiusScale = cap->radius > 1e-6f ? cap->WorldRadius() / cap->radius : 1.0f;
            axisDir = cap->WorldAxisDir();
            alongScale = cap->axis == 0 ? Mathf::Abs(lossyR.x) : cap->axis == 2 ? Mathf::Abs(lossyR.z) : Mathf::Abs(lossyR.y);
            Vec3 pu, pv; { Vec3 t = Mathf::Abs(axisDir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}; pu = Vec3::Cross(axisDir, t).Normalized(); pv = Vec3::Cross(axisDir, pu); }
            Vec3 c = cap->WorldCenter(); float halfLen = cap->height * alongScale * 0.5f;
            hs.push_back({c + axisDir * halfLen, axisDir, false, {}, false});
            hs.push_back({c - axisDir * halfLen, axisDir * -1.0f, false, {}, false});
            for (const Vec3& d : {pu, pu * -1.0f, pv, pv * -1.0f}) hs.push_back({c + d * cap->WorldRadius(), d, true, {}, false});
        } else if (auto* cone = dynamic_cast<ConeCollider3D*>(rc)) {
            radiusP = &cone->radius; heightP = &cone->height;
            axisDir = rq * (cone->axis == 0 ? Vec3{1, 0, 0} : cone->axis == 2 ? Vec3{0, 0, 1} : Vec3{0, 1, 0});
            alongScale = cone->axis == 0 ? Mathf::Abs(lossyR.x) : cone->axis == 2 ? Mathf::Abs(lossyR.z) : Mathf::Abs(lossyR.y);
            float perpScale = cone->axis == 1 ? Mathf::Max(Mathf::Abs(lossyR.x), Mathf::Abs(lossyR.z)) : cone->axis == 0 ? Mathf::Max(Mathf::Abs(lossyR.y), Mathf::Abs(lossyR.z)) : Mathf::Max(Mathf::Abs(lossyR.x), Mathf::Abs(lossyR.y));
            radiusScale = perpScale;
            Vec3 pu, pv; { Vec3 t = Mathf::Abs(axisDir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}; pu = Vec3::Cross(axisDir, t).Normalized(); pv = Vec3::Cross(axisDir, pu); }
            Vec3 c = cone->WorldCenter(); float halfLen = cone->height * alongScale * 0.5f;
            hs.push_back({c + axisDir * halfLen, axisDir, false, {}, false});            // the tip
            hs.push_back({c - axisDir * halfLen, axisDir * -1.0f, false, {}, false});    // the base
            for (const Vec3& d : {pu, pu * -1.0f, pv, pv * -1.0f}) hs.push_back({c - axisDir * halfLen + d * (cone->radius * perpScale), d, true, {}, false});
        }
        if (rc && radiusP) {
            for (RH& h : hs) h.ok = toScreen(vp * Vec4{h.pos, 1}, h.sp);
            DrawShapeWire(rc, [&](const Vec3& a, const Vec3& b) {
                ImVec2 pa, pb; if (toScreen(vp * Vec4{a, 1}, pa) && toScreen(vp * Vec4{b, 1}, pb)) dl->AddLine(pa, pb, IM_COL32(90, 230, 120, 220), 1.5f);
            });
            if (g_colliderDragAxis < 0) {
                if (hovered && !g_uiHandled && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    float best = 11.0f * 11.0f; int bi = -1;
                    for (int i = 0; i < (int)hs.size(); ++i) {
                        if (!hs[(std::size_t)i].ok) continue;
                        float dx = io.MousePos.x - hs[(std::size_t)i].sp.x, dy = io.MousePos.y - hs[(std::size_t)i].sp.y;
                        if (dx * dx + dy * dy < best) { best = dx * dx + dy * dy; bi = i; }
                    }
                    if (bi >= 0) { ed.PushUndo(); g_colliderDragAxis = bi; g_uiHandled = true; }
                }
            } else if (g_colliderDragAxis < (int)hs.size()) {
                const RH& h = hs[(std::size_t)g_colliderDragAxis];
                ImVec2 s2; bool ok2 = toScreen(vp * Vec4{h.pos + h.dir, 1}, s2);
                if (h.ok && ok2) {
                    float sdx = s2.x - h.sp.x, sdy = s2.y - h.sp.y, sl = std::sqrt(sdx * sdx + sdy * sdy);
                    if (sl > 1e-3f) {
                        float dw = ((io.MouseDelta.x * sdx + io.MouseDelta.y * sdy) / sl) / sl;   // world units outward along the handle
                        if (h.isRadius) {
                            *radiusP = Mathf::Max(0.001f, *radiusP + dw / (radiusScale > 1e-4f ? radiusScale : 1.0f));
                        } else if (heightP) {
                            *heightP = Mathf::Max(0.001f, *heightP + dw / (alongScale > 1e-4f ? alongScale : 1.0f));
                            shiftColliderOffset(rc, h.dir * (dw * 0.5f));   // the other end stays where it was
                        }
                        ed.dirty = true;
                    }
                }
                g_uiHandled = true;
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_colliderDragAxis = -1;
            } else g_colliderDragAxis = -1;
            for (int i = 0; i < (int)hs.size(); ++i) {
                const RH& h = hs[(std::size_t)i];
                if (!h.ok) continue;
                bool cur = g_colliderDragAxis == i;
                dl->AddCircleFilled(h.sp, cur ? 7.0f : 5.0f, h.isRadius ? IM_COL32(100, 160, 240, 255) : IM_COL32(100, 220, 110, 255));
                dl->AddCircle(h.sp, cur ? 7.0f : 5.0f, IM_COL32(255, 255, 255, 210), 12, 1.5f);
            }
        }
    } else if (g_colliderDragAxis >= 0) {
        g_colliderDragAxis = -1;   // selection changed mid-drag
    }

    // ---- Light and camera handles (feature map 15.3.14): on the selected light, dots to
    // drag its range, spot outer and inner angle, and area panel width and height; on the selected camera, dots for near,
    // far and the field of view (orthographic: the size). Grabbing one pushes one undo step (the same as the collider
    // handles above); the value shows next to it while hovered or dragged. The mouse ray is matched to the closest point
    // on the handle's line, so the handle stays under the cursor (editor/SceneGizmos.hpp).
    {
        GameObject* lcSel = (!gameView && g_showGizmos && !meshEditActive && !colliderEditActive) ? ed.selected() : nullptr;
        if (lcSel && (!lcSel->transform || (!lcSel->GetComponent<Light>() && !lcSel->GetComponent<Camera>()))) lcSel = nullptr;
        if (g_lcDrag.obj && g_lcDrag.obj != lcSel) g_lcDrag.obj = nullptr;   // selection changed mid-drag
        if (lcSel) {
            std::vector<oked::gizmo::Handle> hs;
            float camDraw = 0.0f;
            if (auto* l = lcSel->GetComponent<Light>()) hs = oked::gizmo::LightHandles(LightGizmoFrame(*lcSel->transform), LightGizmoShape(*l));
            if (auto* c = lcSel->GetComponent<Camera>()) {
                const oked::gizmo::Lens lens = CameraGizmoLens(*c);
                camDraw = oked::gizmo::DrawFar(lens.ortho ? 0.0f : std::max(lens.nearClip, 1e-3f), lens.farClip);
                for (const auto& h : oked::gizmo::CameraHandles(CameraGizmoFrame(*c), lens)) hs.push_back(h);
            }
            std::vector<ImVec2> hsp(hs.size());
            std::vector<char> hok(hs.size(), 0);
            for (std::size_t i = 0; i < hs.size(); ++i) hok[i] = toScreen(vp * Vec4{hs[i].pos, 1}, hsp[i]) ? 1 : 0;
            // The mouse as a world ray (the same unprojection the waypoint tool uses).
            auto mouseRay = [&](Vec3& ro, Vec3& rd) {
                const float nx = (io.MousePos.x - canvasPos.x) / canvasSize.x * 2.0f - 1.0f;
                const float ny = 1.0f - (io.MousePos.y - canvasPos.y) / canvasSize.y * 2.0f;
                const Mat4 inv = vp.Inverse();
                ro = inv.MultiplyPoint({nx, ny, -1.0f});
                rd = (inv.MultiplyPoint({nx, ny, 1.0f}) - ro).Normalized();
            };
            int hover = -1;
            if (!g_lcDrag.obj && hovered && !g_uiHandled && !g_gizmoGrab) {
                float best = 9.0f * 9.0f;
                for (std::size_t i = 0; i < hs.size(); ++i) {
                    if (!hok[i]) continue;
                    const float dx = io.MousePos.x - hsp[i].x, dy = io.MousePos.y - hsp[i].y;
                    if (dx * dx + dy * dy < best) { best = dx * dx + dy * dy; hover = (int)i; }
                }
                if (hover >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    ed.PushUndo();
                    const auto& h = hs[(std::size_t)hover];
                    g_lcDrag.obj = lcSel; g_lcDrag.kind = h.kind; g_lcDrag.axisO = h.axisOrigin; g_lcDrag.axisD = h.axisDir;
                    g_lcDrag.start = LightCamValues(lcSel); g_lcDrag.drawDist = camDraw; g_lcDrag.index = hover;
                    g_uiHandled = true;
                }
            }
            if (g_lcDrag.obj) {
                Vec3 ro, rd; mouseRay(ro, rd);
                bool ok = false;
                const float tp = oked::gizmo::ClosestParamToRay(g_lcDrag.axisO, g_lcDrag.axisD, ro, rd, &ok);
                if (ok) {
                    const oked::gizmo::Values nv = oked::gizmo::ValueFromAxisParam(g_lcDrag.kind, g_lcDrag.start, tp, g_lcDrag.drawDist);
                    ApplyLightCamHandle(lcSel, g_lcDrag.kind, nv);
                    ed.dirty = true;
                }
                g_uiHandled = true;
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_lcDrag.obj = nullptr;
            }
            for (std::size_t i = 0; i < hs.size(); ++i) {
                if (!hok[i]) continue;
                const bool cur = (g_lcDrag.obj && hs[i].kind == g_lcDrag.kind) || (int)i == hover;
                const ImU32 fill = (hs[i].kind == oked::gizmo::HandleKind::SpotInner) ? IM_COL32(255, 190, 90, 255)
                                 : (hs[i].kind == oked::gizmo::HandleKind::CamNear || hs[i].kind == oked::gizmo::HandleKind::CamFar) ? IM_COL32(120, 200, 255, 255)
                                 : IM_COL32(255, 225, 110, 255);
                dl->AddCircleFilled(hsp[i], cur ? 6.5f : 4.5f, fill);
                dl->AddCircle(hsp[i], cur ? 6.5f : 4.5f, IM_COL32(20, 20, 24, 230), 12, 1.5f);
            }
            // The value beside the handle being dragged, else the one under the mouse.
            int lab = -1;
            if (g_lcDrag.obj) {
                if (g_lcDrag.index >= 0 && g_lcDrag.index < (int)hs.size() && hok[(std::size_t)g_lcDrag.index] && hs[(std::size_t)g_lcDrag.index].kind == g_lcDrag.kind) lab = g_lcDrag.index;
                else for (std::size_t i = 0; i < hs.size(); ++i) if (hs[i].kind == g_lcDrag.kind && hok[i]) { lab = (int)i; break; }
            }
            else lab = hover;
            if (lab >= 0) {
                const std::string txt = LightCamHandleLabel(lcSel, hs[(std::size_t)lab].kind);
                if (!txt.empty()) {
                    const ImVec2 at(hsp[(std::size_t)lab].x + 10.0f, hsp[(std::size_t)lab].y - 22.0f);
                    const ImVec2 ts = ImGui::CalcTextSize(txt.c_str());
                    dl->AddRectFilled(ImVec2(at.x - 4, at.y - 2), ImVec2(at.x + ts.x + 4, at.y + ts.y + 2), IM_COL32(20, 22, 28, 220), 3.0f);
                    dl->AddText(at, IM_COL32(255, 240, 200, 255), txt.c_str());
                }
            }
        }
    }

    // ---- Transform gizmo: 3 colored axis handles at the selected object
    //. Grab a handle and drag to move/rotate/scale on that
    //      axis. X=red, Y=green, Z=blue. ----
    GameObject* sel = (meshEditActive || colliderEditActive || SplinePointPicked(ed)) ? nullptr : ed.selected();
    bool grabbedThisClick = false;
    // The transform gizmo works in Play too, so you can move/rotate/scale a
    // selection live.
    if (sel) {
        Transform* t = sel->transform;
        // Cameras may be moved/rotated but not scaled (scaling a camera warps the
        // view and flickers the scene), so the Scale tool falls back to Move.
        bool noScale = sel->GetComponent<Camera>() != nullptr;
        Tool tool = (noScale && g_tool == Tool::Scale) ? Tool::Move : g_tool;
        Vec3 o = t->Position();
        float L = ed.camDist * 0.18f;                 // arm length, screen-stable
        // World axes by default; Local mode (and Scale, which is inherently local)
        // uses the object's own right/up/forward so the handles follow rotation.
        Vec3 axis[3];
        if (g_gizmoLocal || tool == Tool::Scale) {
            axis[0] = t->Right(); axis[1] = t->Up(); axis[2] = t->Forward();
        } else {
            axis[0] = {1, 0, 0}; axis[1] = {0, 1, 0}; axis[2] = {0, 0, 1};
        }
        ImU32 col[3] = {IM_COL32(230, 80, 80, 255), IM_COL32(90, 210, 100, 255),
                        IM_COL32(90, 150, 240, 255)};
        ImVec2 so; bool oOk = toScreen(vp * Vec4{o, 1}, so);
        ImVec2 tip[3]; bool tipOk[3];
        for (int i = 0; i < 3; ++i) tipOk[i] = toScreen(vp * Vec4{o + axis[i] * L, 1}, tip[i]);

        // View basis at the object (camera-facing) for the screen-aligned ring
        // and for fading the back half of each ring.
        Vec3 vToCam = eye - o;
        Vec3 vdir   = vToCam.Normalized();
        Vec3 vright = Vec3::Cross(Vec3::Up, vdir).Normalized();
        Vec3 vup    = Vec3::Cross(vdir, vright);

        // Rotate uses rings: a circle per axis (X/Y/Z) plus an outer
        // screen-aligned ring (i==3) for view-axis "trackball" spin. Move/Scale
        // use straight arms with knobs.
        const int RING_SEG = 64;
        const float VIEW_RAD = L * 1.2f;
        auto rotAxisOf = [&](int i) -> Vec3 { return i < 3 ? axis[i] : vdir; };
        auto ringPt = [&](int i, float ang, ImVec2& out) -> bool {
            Vec3 u, v; float rad;
            if (i < 3) { u = axis[(i + 1) % 3]; v = axis[(i + 2) % 3]; rad = L; }
            else       { u = vright;            v = vup;              rad = VIEW_RAD; }
            Vec3 p = o + (u * Mathf::Cos(ang) + v * Mathf::Sin(ang)) * rad;
            return toScreen(vp * Vec4{p, 1}, out);
        };
        // Is the ring point at this angle on the camera-facing half?
        auto ringFront = [&](int i, float ang) -> bool {
            if (i >= 3) return true;
            Vec3 u = axis[(i + 1) % 3], v = axis[(i + 2) % 3];
            Vec3 rel = u * Mathf::Cos(ang) + v * Mathf::Sin(ang);
            return (rel.x * vToCam.x + rel.y * vToCam.y + rel.z * vToCam.z) >= 0.0f;
        };
        // Closest screen distance (px) from the mouse to ring i, plus the angle there.
        auto ringPick = [&](int i, float& bestAng) -> float {
            float best = 1e30f; bestAng = 0.0f;
            ImVec2 prev; bool prevOk = ringPt(i, 0.0f, prev);
            for (int s = 1; s <= RING_SEG; ++s) {
                float a = (float)s / RING_SEG * 2.0f * Mathf::PI;
                ImVec2 cur; bool curOk = ringPt(i, a, cur);
                if (prevOk && curOk) {
                    float d = SegDistPx(io.MousePos, prev, cur);
                    if (d < best) { best = d; bestAng = a - (Mathf::PI / RING_SEG); }
                }
                prev = cur; prevOk = curOk;
            }
            return best;
        };

        // Hover detection for rotate (highlight the ring under the cursor before
        // you grab it). Skipped while already dragging a handle.
        g_gizmoHover = -1;
        if (oOk && tool == Tool::Rotate && hovered && !g_uiHandled && !g_gizmoGrab) {
            float best = 8.0f, a;
            for (int i = 0; i < 4; ++i) { float d = ringPick(i, a); if (d < best) { best = d; g_gizmoHover = i; } }
        }

        if (oOk && tool == Tool::Rotate) {
            ImU32 colA[4] = {col[0], col[1], col[2], IM_COL32(210, 210, 215, 255)};
            // Faint silhouette sphere behind the rings (radius = projected view ring).
            ImVec2 vr; if (ringPt(3, 0.0f, vr)) {
                float sr = Mathf::Sqrt((vr.x - so.x) * (vr.x - so.x) + (vr.y - so.y) * (vr.y - so.y));
                dl->AddCircleFilled(so, sr, IM_COL32(120, 130, 145, 22), 48);
            }
            for (int i = 3; i >= 0; --i) {   // view ring first (behind), axes on top
                bool active = (g_gizmoGrab && g_gizmoAxis == i);
                bool hot    = active || g_gizmoHover == i;
                ImU32 base  = hot ? IM_COL32(255, 230, 90, 255) : colA[i];
                float th    = hot ? 3.5f : 2.5f;
                ImVec2 prev; bool prevOk = ringPt(i, 0.0f, prev);
                bool prevFront = ringFront(i, 0.0f);
                for (int s = 1; s <= RING_SEG; ++s) {
                    float a = (float)s / RING_SEG * 2.0f * Mathf::PI;
                    ImVec2 cur; bool curOk = ringPt(i, a, cur);
                    bool front = ringFront(i, a);
                    if (prevOk && curOk) {
                        // Dim the back-facing half so the ring reads as 3D.
                        ImU32 c = (front && prevFront)
                                  ? base
                                  : (base & 0x00FFFFFF) | (hot ? 0x70000000u : 0x40000000u);
                        dl->AddLine(prev, cur, c, th);
                    }
                    prev = cur; prevOk = curOk; prevFront = front;
                }
            }
            // While dragging: a translucent wedge from the grab angle to the
            // current angle, plus a live degree readout near the pivot.
            if (g_gizmoGrab && g_gizmoAxis >= 0) {
                int i = g_gizmoAxis;
                float sweep = g_rotTotal * Mathf::Deg2Rad;
                int steps = (int)(Mathf::Abs(sweep) / (2.0f * Mathf::PI) * RING_SEG) + 1;
                if (steps > RING_SEG * 3) steps = RING_SEG * 3;
                ImU32 fill = IM_COL32(255, 230, 90, 70);
                ImVec2 a0; bool a0ok = ringPt(i, g_rotStartAng, a0);
                for (int s = 0; s < steps; ++s) {
                    float f0 = (float)s / steps, f1 = (float)(s + 1) / steps;
                    ImVec2 p0, p1;
                    if (ringPt(i, g_rotStartAng + sweep * f0, p0) &&
                        ringPt(i, g_rotStartAng + sweep * f1, p1))
                        dl->AddTriangleFilled(so, p0, p1, fill);
                }
                if (a0ok) dl->AddLine(so, a0, IM_COL32(255, 230, 90, 200), 1.5f);
                ImVec2 aN; if (ringPt(i, g_rotStartAng + sweep, aN))
                    dl->AddLine(so, aN, IM_COL32(255, 230, 90, 200), 1.5f);
                char hud[32]; std::snprintf(hud, sizeof(hud), "%.1f\xc2\xb0", g_rotTotal);
                dl->AddText(ImVec2(so.x + 12, so.y - 24), IM_COL32(255, 255, 255, 255), hud);
            }
            dl->AddCircleFilled(so, 3.0f, IM_COL32(230, 230, 230, 255));
        } else if (oOk) {
            for (int i = 0; i < 3; ++i) {
                if (!tipOk[i]) continue;
                ImU32 c = (g_gizmoGrab && g_gizmoAxis == i) ? IM_COL32(255, 230, 90, 255) : col[i];
                dl->AddLine(so, tip[i], c, 3.0f);
                if (tool == Tool::Scale)
                    dl->AddRectFilled(ImVec2(tip[i].x - 5, tip[i].y - 5),
                                      ImVec2(tip[i].x + 5, tip[i].y + 5), c);   // scale cube
                else
                    dl->AddCircleFilled(tip[i], 5.0f, c);                       // move knob
            }
            dl->AddCircleFilled(so, 3.0f, IM_COL32(230, 230, 230, 255));
        }

        // Grab the closest handle (ring for Rotate, arm for Move/Scale) on press.
        // (Not while V is held — that's a vertex-snap drag, handled below.)
        if (hovered && oOk && !g_uiHandled && !ImGui::IsKeyDown(ImGuiKey_V) &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            int pick = -1; float pickAng = 0.0f;
            if (tool == Tool::Rotate) {
                float best = 8.0f, a;
                for (int i = 0; i < 4; ++i) { float d = ringPick(i, a); if (d < best) { best = d; pick = i; pickAng = a; } }
            } else {
                float best = 11.0f;
                for (int i = 0; i < 3; ++i)
                    if (tipOk[i]) { float d = SegDistPx(io.MousePos, so, tip[i]); if (d < best) { best = d; pick = i; } }
            }
            if (pick >= 0) { ed.PushUndo(); g_gizmoAxis = pick; g_gizmoGrab = true; grabbedThisClick = true;
                             g_rotAccum = 0.0f; g_rotApplied = 0.0f;
                             g_rotTotal = 0.0f; g_rotStartAng = pickAng;
                             // Seed pre-snap accumulators from the object so grid
                             // snapping doesn't discard sub-grid drag motion.
                             g_dragRawPos = t->localPosition; g_dragRawScale = t->localScale;
                             g_ikTarget = t->Position(); g_ikEndLocal = t->localPosition; }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { g_gizmoGrab = false; g_gizmoAxis = -1; }

        // Drag the grabbed handle.
        if (g_gizmoGrab && g_gizmoAxis >= 0 && oOk && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            int i = g_gizmoAxis;
            if (tool == Tool::Rotate) {
                // Spin about the grabbed axis (X/Y/Z or the view axis) by dragging
                // tangent to its ring: find the ring point nearest the cursor, take
                // its screen-space tangent, and project the mouse motion onto it.
                Vec3 rax = rotAxisOf(i);
                float a; ringPick(i, a);
                ImVec2 p0, p1;
                if (ringPt(i, a - 0.06f, p0) && ringPt(i, a + 0.06f, p1)) {
                    ImVec2 tg{p1.x - p0.x, p1.y - p0.y};
                    float tl = Mathf::Sqrt(tg.x * tg.x + tg.y * tg.y);
                    if (tl > 1e-3f) {
                        tg.x /= tl; tg.y /= tl;
                        float deg = (io.MouseDelta.x * tg.x + io.MouseDelta.y * tg.y) * 0.5f;
                        if ((g_snap || io.KeyCtrl) && g_rotSnapDeg > 0.0f) {
                            // Detents: apply only whole snapped steps as we cross them.
                            g_rotAccum += deg;
                            float snapped = Mathf::Round(g_rotAccum / g_rotSnapDeg) * g_rotSnapDeg;
                            float step = snapped - g_rotApplied;
                            if (step != 0.0f) { t->Rotate(rax * step); g_rotApplied = snapped; g_rotTotal = snapped; }
                        } else {
                            t->Rotate(rax * deg);
                            g_rotTotal += deg;
                        }
                        ed.dirty = true;
                    }
                }
            } else if (tipOk[i]) {
                ImVec2 sdir{tip[i].x - so.x, tip[i].y - so.y};
                float slen = Mathf::Sqrt(sdir.x * sdir.x + sdir.y * sdir.y);
                if (slen > 1e-3f) {
                    float along = (io.MouseDelta.x * sdir.x + io.MouseDelta.y * sdir.y) / slen;
                    float amt = along * (L / slen);       // screen px -> world units along axis
                    // The handles are world-space directions; a child's position is in
                    // its parent's space (rotated / scaled), so convert the drag.
                    Vec3 worldStep = axis[i] * amt;
                    Vec3 localStep = t->Parent() ? t->Parent()->LocalToWorldMatrix().Inverse().MultiplyVector(worldStep) : worldStep;
                    if (tool == Tool::Move && g_ikPose && IkPoseable(t)) {
                        // IK posing: move the goal, keep the bone attached, bend the limb.
                        g_ikTarget += worldStep;
                        t->localPosition = g_ikEndLocal;
                        g_dragRawPos = g_ikEndLocal;
                        okay::PoseTwoBoneChain(t, g_ikTarget);
                    } else if (tool == Tool::Move) {
                        // Accumulate the true position; snap only the output so the
                        // handle tracks the cursor and snaps cleanly at grid lines.
                        g_dragRawPos += localStep;
                        if ((g_snap || io.KeyCtrl) && g_snapSize > 0.0f) {
                            t->localPosition.x = Mathf::Round(g_dragRawPos.x / g_snapSize) * g_snapSize;
                            t->localPosition.y = Mathf::Round(g_dragRawPos.y / g_snapSize) * g_snapSize;
                            t->localPosition.z = Mathf::Round(g_dragRawPos.z / g_snapSize) * g_snapSize;
                        } else {
                            t->localPosition = g_dragRawPos;
                        }
                    } else { // Scale
                        g_dragRawScale.x += (i == 0) ? amt : 0.0f;
                        g_dragRawScale.y += (i == 1) ? amt : 0.0f;
                        g_dragRawScale.z += (i == 2) ? amt : 0.0f;
                        Vec3 sc = g_dragRawScale;
                        if ((g_snap || io.KeyCtrl) && g_snapSize > 0.0f) {      // snap scale to the increment
                            sc.x = Mathf::Round(sc.x / g_snapSize) * g_snapSize;
                            sc.y = Mathf::Round(sc.y / g_snapSize) * g_snapSize;
                            sc.z = Mathf::Round(sc.z / g_snapSize) * g_snapSize;
                        }
                        sc.x = Mathf::Max(0.01f, sc.x); sc.y = Mathf::Max(0.01f, sc.y); sc.z = Mathf::Max(0.01f, sc.z);
                        t->localScale = sc;
                    }
                    ed.dirty = true;
                }
            }
        }
    }

    // ---- Vertex snapping: hold V and drag the selected mesh — the
    // vertex of it nearest the cursor glues to the nearest vertex of any OTHER
    // mesh under the cursor. Large meshes are stride-sampled to stay responsive.
    static bool s_vSnapDragging = false;
    bool vHeld = !gameView && ImGui::IsKeyDown(ImGuiKey_V) && !io.WantTextInput;
    if (vHeld && hovered && ed.selected() && ed.selected()->GetComponent<MeshRenderer>()) {
        GameObject* selGo = ed.selected();
        // Nearest-to-cursor vertex of a mesh, in world space + screen distance.
        auto nearestVert = [&](GameObject* g, Vec3& outWorld, float& outD2) -> bool {
            auto* mr = g->GetComponent<MeshRenderer>();
            if (!mr || mr->DisplayMesh().vertices.empty()) return false;
            Mat4 model = g->transform->LocalToWorldMatrix();
            const auto& vs = mr->DisplayMesh().vertices;
            std::size_t stride = vs.size() > 20000 ? vs.size() / 20000 : 1;
            bool found = false;
            for (std::size_t vi = 0; vi < vs.size(); vi += stride) {
                Vec3 w = model.MultiplyPoint(vs[vi]);
                ImVec2 sp;
                if (!toScreen(vp * Vec4{w, 1}, sp)) continue;
                float dx = io.MousePos.x - sp.x, dy = io.MousePos.y - sp.y;
                float d2 = dx * dx + dy * dy;
                if (!found || d2 < outD2) { outD2 = d2; outWorld = w; found = true; }
            }
            return found;
        };
        Vec3 srcW; float srcD2 = 0.0f;
        if (nearestVert(selGo, srcW, srcD2)) {
            // Mark the source vertex so the user sees what will be glued.
            ImVec2 sp;
            if (toScreen(vp * Vec4{srcW, 1}, sp))
                dl->AddCircle(sp, 6.0f, IM_COL32(120, 220, 255, 255), 0, 2.0f);
            // Nearest target vertex across every other visible mesh.
            Vec3 tgtW{}; float tgtD2 = 0.0f; bool tgtOk = false;
            for (const auto& up : objs) {
                GameObject* g = up.get();
                if (g == selGo || !g->active || g->IsSelfOrDescendantOf(selGo)) continue;
                Vec3 w; float d2;
                if (nearestVert(g, w, d2) && (!tgtOk || d2 < tgtD2)) { tgtW = w; tgtD2 = d2; tgtOk = true; }
            }
            if (tgtOk && tgtD2 < 30.0f * 30.0f) {
                ImVec2 tp;
                if (toScreen(vp * Vec4{tgtW, 1}, tp))
                    dl->AddCircle(tp, 6.0f, IM_COL32(255, 210, 90, 255), 0, 2.0f);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { ed.PushUndo(); s_vSnapDragging = true; }
                if (s_vSnapDragging && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    Vec3 delta = tgtW - srcW;
                    selGo->transform->SetPosition(selGo->transform->Position() + delta);
                    ed.dirty = true;
                }
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                s_vSnapDragging = true;   // started a V-drag with no target yet
                ed.PushUndo();
            }
            dl->AddText(ImVec2(canvasPos.x + 10, canvasEnd.y - 24),
                        IM_COL32(180, 220, 255, 220),
                        "Vertex snap: drag near another mesh's vertex to glue");
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !vHeld) s_vSnapDragging = false;

    // Click-select (skipped when a gizmo handle was just grabbed): pick the
    // nearest mesh whose projected bounding box contains the cursor.
    // Waypoint placement mode: clicks drop patrol points on the ground instead
    // of selecting (Esc or the inspector button ends it; deleted NPC self-heals).
    if (g_wpPlace) {
        bool alive = false;
        for (const auto& up : objs) if (up && up->GetComponent<NPCController>() == g_wpPlace) { alive = true; break; }
        if (!alive) g_wpPlace = nullptr;
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) g_wpPlace = nullptr;
    }
    // Guided modeling: click-to-draw path for a fence or wall (Modeling > Guided > Draw in the Scene view).
    const bool guidedPathDraw = oked::guided_ui::PathDrawing(ed.selected());
    if (guidedPathDraw && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) oked::guided_ui::PathDrawStop();
    if ((g_wpPlace || guidedPathDraw) && hovered && !g_uiHandled && !g_gizmoGrab && ed.view3D &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        float nx = (io.MousePos.x - canvasPos.x) / canvasSize.x * 2.0f - 1.0f;
        float ny = 1.0f - (io.MousePos.y - canvasPos.y) / canvasSize.y * 2.0f;
        Mat4 inv = vp.Inverse();
        Vec3 p0 = inv.MultiplyPoint({nx, ny, -1.0f});
        Vec3 p1 = inv.MultiplyPoint({nx, ny, 1.0f});
        Vec3 rd = (p1 - p0).Normalized();
        RaycastHit3D rh = ed.scene().physics3D().Raycast(ed.scene(), p0, rd, 800.0f, nullptr);
        Vec3 at;
        if (rh.hit) at = rh.point;
        else if (Mathf::Abs(rd.y) > 1e-4f) at = p0 + rd * (-p0.y / rd.y);   // y=0 plane fallback
        else at = p0 + rd * 10.0f;
        if (guidedPathDraw) oked::guided_ui::PathDrawClick(at);
        else {
            ed.PushUndo();
            g_wpPlace->waypoints.push_back(at);
            ed.dirty = true;
        }
    } else if (hovered && !g_uiHandled && !g_gizmoGrab && !grabbedThisClick && !s_vSnapDragging && !vHeld && !g_axisGizmoHot &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        GameObject* hit = g_hoverBone;   // a bone under the cursor wins over the mesh around it
        if (!hit && !gizmoIcons.empty()) {   // then a light or camera icon: it is drawn on top, so it wins over the mesh behind
            std::vector<oked::gizmo::IconHit> ih;
            ih.reserve(gizmoIcons.size());
            for (const auto& gi : gizmoIcons) ih.push_back(gi.second);
            const int pi = oked::gizmo::PickIcon(ih, io.MousePos.x, io.MousePos.y);
            if (pi >= 0) hit = gizmoIcons[(std::size_t)pi].first;
        }
        float bestDepth = hit ? -1.0f : 1e30f;
        for (const auto& up : objs) {
            if (hit && bestDepth < 0.0f) break;
            GameObject* go = up.get();
            auto* mr = go->GetComponent<MeshRenderer>();
            if (!mr || !go->active || go->editorLocked) continue;   // locked: Hierarchy-only selection
            Mat4 model = go->transform->LocalToWorldMatrix();
            Vec3 lo, hi; mr->DisplayMesh().Bounds(lo, hi);
            float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
            bool any = false;
            for (int ci = 0; ci < 8; ++ci) {
                Vec3 corner{(ci & 1) ? hi.x : lo.x, (ci & 2) ? hi.y : lo.y, (ci & 4) ? hi.z : lo.z};
                ImVec2 sp;
                if (!toScreen(vp * Vec4{model.MultiplyPoint(corner), 1}, sp)) continue;
                any = true;
                minx = Mathf::Min(minx, sp.x); maxx = Mathf::Max(maxx, sp.x);
                miny = Mathf::Min(miny, sp.y); maxy = Mathf::Max(maxy, sp.y);
            }
            if (!any) continue;
            if (io.MousePos.x >= minx && io.MousePos.x <= maxx &&
                io.MousePos.y >= miny && io.MousePos.y <= maxy) {
                float depth = (go->transform->Position() - eye).SqrMagnitude();
                if (depth < bestDepth) { bestDepth = depth; hit = go; }
            }
        }
        // Non-visual objects (Camera, Light, empties) have no mesh to box-pick, so
        // when nothing solid is under the cursor, select the nearest one whose
        // gizmo/origin is within a small pixel radius of the click.
        if (!hit) {
            float best = 16.0f * 16.0f;
            for (const auto& up : objs) {
                GameObject* go = up.get();
                if (!go->active || go->editorLocked || go->GetComponent<MeshRenderer>()) continue;
                ImVec2 sp;
                if (!toScreen(vp * Vec4{go->transform->Position(), 1}, sp)) continue;
                float dx = io.MousePos.x - sp.x, dy = io.MousePos.y - sp.y, d2 = dx * dx + dy * dy;
                if (d2 < best) { best = d2; hit = go; }
            }
        }
        ed.Select(hit);   // hit may be null -> clicking empty space deselects (matches 2D)
    }
    if (!gameView && chipPlan.valid && ed.selected() && ed.selected()->transform)
        SceneObjectDragChipAt(ed.selected(), chipPlan.pos, chipPlan.alpha);   // placed by the label pass above
    if (!gameView) {   // right-click (a click, not a drag) opens the "add here" menu
        SceneAddView av; av.is3D = true; av.canvasPos = canvasPos; av.canvasSize = canvasSize; av.vp = vp; av.eye = eye;
        SceneAddMenuTick(ed, hovered, io, av);
    }
}

} // namespace oked
