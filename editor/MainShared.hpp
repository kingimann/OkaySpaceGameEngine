#pragma once
// Functions and state still defined in main.cpp that the split-out panels use.
// This list shrinks as main.cpp is split further; each entry moves to the
// header of the module that ends up owning it.
#include "imgui.h"
#include "okay/UI/UIPainter.hpp"   // okay::ui2d::Tex
#include "FileDialog.hpp"            // okay::filedialog::Callback
#include "okay/Math/Mat4.hpp"        // Render3DTexture
#include "okay/Math/Vec2.hpp"        // g_lastUICanvas
#include "PainterBridge.hpp"         // okay::pb::Renderer
#include "ScriptIde.hpp"             // scriptide::QuickFix (ScriptLint)
#include "CrashContext.hpp"           // okaycrash::ctx::Breadcrumb (OKAY_BREADCRUMB)
#include "EditorLayoutMath.hpp"       // okay::edlayout::ViewPrefs (g_view)
#include "EditorWidgets.hpp"          // EmptyState_Fill (kEmptyPanel)
#include "ToolbarState.hpp"           // oked::toolbar::Tool (g_tool); not ToolbarModel.hpp, whose Play controls need the real EditorState
#include "okay/Math/Vec3.hpp"         // g_curvePts
#include "okay/Render/Mesh.hpp"       // okay::Mesh (the mesh edit mode)
#include "okay/Modeling/EditTransform.hpp"   // EditTransformSession (g_meModal)
#include "okay/Modeling/MeshUndo.hpp"        // MeshUndoStep
#include "okay/Modeling/PolyMesh.hpp"        // okay::modeling::PolyMesh (EditPoly)
#include "okay/Modeling/PolyOps.hpp"         // okay::modeling::EdgeList
#include "okay/Modeling/Reference.hpp"       // RefImageRecord
#include "okay/Modeling/ShapeOps.hpp"        // okay::modeling::ShapeOp
#include <unordered_map>
#include <unordered_set>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace okay { class GameObject; namespace editor { class EditorState; } }
namespace okay { class Scene; }
namespace okay { struct ItemTip; class TtfFont; }
namespace okay { class Component; struct Color; }
namespace okay { class Image; }
namespace okay { class MeshRenderer; }
namespace okay { class Collider3D; class Transform; class NPCController; }

// The Script Editor's live (unsaved) text for a script, or null (main.cpp).
const char* PeekCodeBuffer(void* key);
// Script lint, the live script buffers and the Play pointer decisions (main.cpp, outside namespace oked); the self-test
// (EditorSelfTest.cpp) checks them.
struct ScriptLint {
    int line;
    std::string msg;
    // Machine-applicable quick-fix (empty = none): replace whole-word `bad` with
    // `fix` on `line` — powers the editor's click-to-fix gutter action.
    std::string bad, fix;
    int column = 0;   ///< 1-based, 0 = the whole line
    std::vector<scriptide::QuickFix> fixes;   ///< more fixes (the built-in checks' and plugins'), shown by Alt+Enter
};
std::vector<ScriptLint> AnalyzeScriptWarnings(
        const std::string& src,
        const std::unordered_set<std::string>& known,
        const std::unordered_map<std::string, int>& maxArgs);
void SetCodeBuffer(void* key, const std::string& text);
void CompileOpenScriptBuffers(okay::Scene& scene);
bool ReleasePlayCursor(bool playing, bool wantText, bool escapeDown, bool& released);
struct PlayPointerFrame {
    bool released = false;
    bool editorSeesMouse = true;
    bool feedEscapeToGame = false;
    /// This frame entered Play, or the user clicked the Game view, while a
    /// text field still owned the keyboard. Clear it and feed the game.
    bool clearTextFocus = false;
    /// Keys and mouse go to the game. False while the user is typing in a
    /// field they clicked during Play.
    bool feedGame = false;
};
PlayPointerFrame DecidePlayPointer(bool playing, bool wantText, bool escapeEdge,
                                         bool escapeHeld, bool wasReleased, bool grabbed,
                                         bool gameClicked = false, bool playStarted = false);
bool PlayStopShortcut(bool ctrl, bool keyPressed);

namespace oked {

// Window visibility and play-mode flags (main.cpp).
extern bool g_showConsole;
extern bool g_paused;              // the simulation is paused while staying in Play
extern bool g_clearConsoleOnPlay;  // wipe the Console each time Play starts
extern bool g_consoleCollapse;     // Console 'Collapse' toggle: merge identical messages into one row with a count (okay_settings.txt)
void SaveSettings();               // writes okay_settings.txt
extern float g_editorFov;          // the Scene view's vertical field of view (degrees)
extern float g_uiScale;            // the display's UI scale (1.0 = 100%), from its DPI
extern float g_uiScaleAll;         // what the UI is scaled by in the end: g_uiScale x Edit > Appearance > UI scale (sizes drawn by hand use this)

// Script Editor: open a script file in a tab, scrolled to `line` (1-based).
void OpenScriptFileInEditorAt(const std::string& path, int line);
// Attach a script file (.okay, .lua, .js) to an object as a new Script component, one undo step (main.cpp).
bool AttachScriptAsset(okay::editor::EditorState& ed, okay::GameObject* go, const std::string& path);

// Scene-view snapping (Snap toggle, or Ctrl held) and gizmo axes; the spline point
// gizmo follows them like the move gizmo does.
extern bool&  g_snap;        // references into oked::toolbar::Current() (ToolbarState.hpp)
extern float& g_snapSize;
extern bool&  g_gizmoLocal;
// An image file (or "proc:" texture) as a cached painter texture, null when it can't load.
okay::ui2d::Tex GetThumb(const std::string& path);

// Run a shell command without flashing a console window (main.cpp); returns the exit code like std::system.
int SysNoWindow(const std::string& cmd);
// The Scripting Reference window's visibility (Help > Scripting Reference, the Script Editor's Docs), the Script
// Editor's monospace face, and the accent-ticked section heading every panel uses (main.cpp).
extern bool g_showScriptDocs;
// The main dockspace, and the Script Editor's float / dock request applied before its window begins (0 none, 1 float, 2 dock).
extern ImGuiID g_dockspaceId;
extern int g_scriptDockReq;
extern ImFont* g_codeFont;
void SectionHeader(const char* label);
// Panel and window visibility the split-out windows read or set (main.cpp).
extern bool g_showProject;
extern bool g_showAssetManager;
extern bool g_showPluginManager;
// The Project panel scrolls to, selects and flashes this asset path next frame, then clears it (main.cpp).
extern std::string g_pingAsset;
// The folder the editor executable lives in (main.cpp).
std::string OkayExeDir();
// A model file extension the importer reads (lower case, with the dot) (main.cpp).
bool IsModelExt(const std::string& extLower);
// External-IDE helpers (main.cpp, namespace extide): write and read a text file, show a path in the file manager.
namespace extide {
bool WriteFile(const std::string& path, const std::string& text);
std::string ReadFile(const std::string& path);
void RevealInFiles(const std::string& path);
void OpenExternal(const std::string& path);   // in a text editor of the system (never "open" for a script)
const char* StarterScript(const std::string& lang);
std::string ClassIdent(const std::string& stem);
std::string RenameScriptClass(const std::string& src, const std::string& newName);
} // namespace extide
// The open project's settings (main.cpp; the struct is in ProjectState.hpp).
struct ProjectSettings;
extern ProjectSettings g_project;
// The game's name now (main.cpp): Build Settings' product name when set, else the open project's folder name, else "".
// Read it when it is needed (a project opened later changes it).
std::string CurrentGameName();
// The Animation window's visibility (main.cpp; the window is AnimationTab.cpp).
extern bool g_showAnimation;
// One render target per 3D view slot (0 = Scene viewport, 1 = Game view, 3 = Animation preview...) (main.cpp).
extern okay::ui2d::Tex g_view3DTex[];
// Render the scene's solid meshes (z-buffered) at w*h into the slot's texture;
// transparent where nothing is drawn (so a grid/background shows through) (main.cpp).
okay::ui2d::Tex Render3DTexture(const okay::Scene& scene, const okay::Mat4& vp, const okay::Vec3& eye,
                                int w, int h, int slot = 0, const okay::GameObject* ignore = nullptr);
// The Inspector's queued adds, applied after its component walk (ApplyPendingInspectorAdds, ActionsTable.cpp) (main.cpp).
struct PendingCharacterModel { okay::GameObject* go = nullptr; std::string path; };
extern std::vector<PendingCharacterModel> sPendingCharacterModels;
extern bool sPendingPlayable;
extern std::string sPendingPlayablePath;
extern okay::GameObject* sPendingPlayableOnto;
extern okay::GameObject* sPendingFitCollider;
extern okay::GameObject* sPendingMeshPhysics;
extern okay::GameObject* sPendingHumanoidIK;
void EditorApplyMakePlayable(okay::editor::EditorState& ed, const std::string& path, okay::GameObject* onto);
void EditorAttachCharacterModel(okay::editor::EditorState& ed, okay::GameObject* target, const std::string& path);
// One click for an imported humanoid: Foot IK and Full Body IK with movable hand targets (main.cpp).
void SetupHumanoidIK(okay::editor::EditorState& ed, okay::GameObject* root);
// The pixel size of the canvas the UI overlay last laid out against (main.cpp).
extern okay::Vec2 g_lastUICanvas;
// The data asset and material editor windows' state, and the Services, Stats and Save Manager windows' visibility
// (main.cpp; the windows are ProjectWindows.cpp).
extern bool g_dataAssetOpen;
extern std::string g_dataAssetPath;
extern bool g_matAssetOpen;
extern std::string g_matAssetPath;
extern bool g_showServices;
extern bool g_showStats;
extern bool g_showSaveManager;
// The editor's painter (main.cpp).
extern okay::pb::Renderer* g_sdlRenderer;
// The Scene-view camera's near clip (main.cpp).
extern float g_editorNear;
// The UI editor's state in the Scene view (main.cpp): snapping, the subdivision grid, the authoring zoom and pan,
// the alignment guides, the move / resize drags and the marquee (the UI overlay and widget editing are SceneUIEdit.cpp).
extern bool g_uiSmartSnap;
extern bool g_uiShowSubdiv;
extern int  g_uiSubdivX;
extern int  g_uiSubdivY;
extern int   g_uiGrid;
extern float g_uiSnapDist;
extern float g_uiEditZoom;
extern ImVec2 g_uiEditPan;
// Transform an incoming (pos,size) canvas by the UI authoring zoom about its center.
inline void ApplyUIEditZoom(ImVec2& pos, ImVec2& size) {
    if (g_uiEditZoom == 1.0f && g_uiEditPan.x == 0.0f && g_uiEditPan.y == 0.0f) return;
    ImVec2 c(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
    size.x *= g_uiEditZoom; size.y *= g_uiEditZoom;
    pos.x = c.x - size.x * 0.5f + g_uiEditPan.x;
    pos.y = c.y - size.y * 0.5f + g_uiEditPan.y;
}
extern float g_uiGuideX;
extern float g_uiGuideY;
extern bool  g_uiDragRawValid;
extern bool  g_uiResizeRawValid;
extern float g_uiResizeRaw[4];
extern okay::Vec2  g_uiDragRaw;
extern okay::GameObject* g_uiDragTarget;
extern std::string g_uiDragTargetGuid;
extern bool  g_uiHandled;
extern int   g_uiResizeHandle;
extern bool   g_uiMarquee;
extern bool   g_uiMarqueeAdd;
extern ImVec2 g_uiMarqueeA, g_uiMarqueeB;
// An item's icon, an item picture (or a colour tile with initials) and an item tooltip, drawn with Dear ImGui (main.cpp).
okay::ui2d::Tex ItemThumb(const std::string& path);
void DrawItemIconIm(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const std::string& folder, const std::string& item);
void DrawItemTipIm(ImDrawList* dl, ImVec2 origin, okay::Vec2 m, const okay::ItemTip& tip,
                          ImU32 bg, ImU32 text, float viewW = 0.0f, float viewH = 0.0f);
// What the Inspector loop set for the component the Character Model manages, shown by its header (main.cpp).
extern const char* sManagedNote;
extern const okay::Component* sManagedFor;
// The project folder the object / prefab pickers list (set each frame by main) and the tag, clip and key pickers
// the Actions editors share with the rule cards (main.cpp).
extern std::string g_pickerProjectDir;
bool TagPicker(const char* id, std::string& value, okay::Scene* scene);
bool ClipPicker(const char* id, std::string& value, okay::Scene* scene);
bool KeyPicker(const char* id, std::string& key, bool& dirty);
// A Color as a packed Dear ImGui colour (main.cpp).
ImU32 ToColor(const okay::Color& c);
// Panel visibility flags (main.cpp; the panel table and the layouts are PanelLayout.cpp).
extern bool g_showHierarchy, g_showInspector, g_showProblems, g_showGame, g_showProfiler, g_showCrashLog;
extern bool g_showInputActions, g_showInputDebug, g_showCommandLine, g_showAudioMixer, g_showSpriteEditor;
extern bool g_showUIThemer, g_showModeling, g_showUVEditor, g_showHistory, g_showSceneSettings, g_showUIEditor;
extern bool g_showVisualScript;
// Layout requests and state (main.cpp): rebuild, a preset to build, a saved layout's ini text, the layout's name,
// whether the start-up layout was decided, the side tabs and the Scene dock node.
extern bool g_resetLayout;
extern int  g_layoutRequest;
extern std::string g_layoutPendingIni;
extern std::string g_layoutName;
extern bool g_layoutSettled;
extern int  g_sideTabs;
extern ImGuiID g_sceneDockId;
// A file in the editor's own per-user folder (main.cpp).
std::string EditorFile(const char* name);
// The "Save Layout" dialog, drawn once per frame (main.cpp).
void DrawLayoutPopups();
// File picker for any importable model (multi-select hands every chosen path to the callback) (main.cpp).
void OpenModelFileDialog(const char* title, bool multi, okay::filedialog::Callback cb);
// Crash breadcrumbs: OKAY_BREADCRUMB("step") records which step the editor is on (main.cpp explains it).
inline void OkayTrace(const char* s) { okaycrash::ctx::Breadcrumb(s); }
#define OKAY_BREADCRUMB(s) OkayTrace(s)
// What the Project panel (ProjectPanel.cpp) uses from main.cpp: the import kind of a file, the thumbnail renders,
// the Script Editor, scene loading and merging, prefab mode, Build Settings, the playable avatar and model reports.
const char* ImportKindLabel(const std::string& extLower);
okay::Image RenderPrefabImage(const std::string& path);
okay::Image RenderSceneImage(const std::string& path);
okay::Image RenderMaterialImage(const std::string& path);
okay::Image RenderMeshFileImage(const std::string& path);
okay::Image RenderModelImage(const std::string& path);
void OpenScriptFileInEditor(const std::string& path);
void RequestLoad(okay::editor::EditorState& ed, const std::string& path);
void MergeSceneIntoCurrent(okay::editor::EditorState& ed, const std::string& path);
void OpenPrefabMode(okay::editor::EditorState& ed, const std::string& path);
struct BuildSettings;
extern BuildSettings g_build;
bool SaveBuildLive(okay::editor::EditorState& ed);
extern okay::edlayout::ViewPrefs g_view;
okay::GameObject* SelectedPlayableAvatar(okay::editor::EditorState& ed);
void LogModelReport(okay::editor::EditorState& ed, okay::GameObject* root);
std::string ModelImportFailLine(const std::string& what, const std::string& path);
void DrawMaterialBall(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, const ImVec4& col);
void PushHeadingFont();
void PopHeadingFont();
// The mesh edit mode and the Modeling window's helpers (main.cpp), which the Modeling window and the UV Editor
// (ModelingWindow.cpp) drive: the tool and its snapping, the edit-mode state and selection, the brushes, the curve
// being built, the edge-loop tools, the mesh undo, the polygon view, the modeling commands and the selection tools.
static constexpr int kEmptyPanel = oked::EmptyState_Fill | oked::EmptyState_Mark;   // a whole panel: centred, with the mark
using Tool = oked::toolbar::Tool;
using RefImage = okay::modeling::RefImageRecord;   // saved in the scene (Scene::refImages)
enum class PolyTool { None, LoopCut, Slide, Bevel, Knife };
static const char* const kNeedFaces = "Select faces first: Face mode (key 3), then click faces in the 3D view.";
static const char* const kNeedVerts = "Select vertices first: Vertex mode (key 1), then click vertices in the 3D view.";
static const char* const kNeedEdges = "Select edges first: Edge mode (key 2), then click edges in the 3D view.";
using MeshUndoStep = okay::modeling::MeshUndoStep;   // engine/include/okay/Modeling/MeshUndo.hpp (tested headless)
struct ModelCmd {
    std::string name, keys, group, hint;
    bool ok = true;                  // can it run on the current selection?
    std::string why;                 // what to do first, when it cannot
    std::function<void()> run;
};
extern Tool& g_tool;
extern float g_rotSnapDeg;
extern int   g_snapTarget;
extern float g_snapRadiusPct;
extern int  g_symDefaultMask;
extern bool  g_terrainSculpt;
extern float g_terrainRadius;
extern float g_terrainStrength;
extern bool  g_meshEdit;
extern okay::GameObject* g_meshEditObj;
extern int   g_meshSelMode;
extern std::vector<int> g_meshSelVerts;
extern std::vector<int> g_meshSelFaces;
extern std::vector<std::pair<int,int>> g_meshSelEdges;
extern float g_extrudeDist;
extern float g_insetAmt;
extern bool  g_meshSculpt;
extern int   g_sculptMode;
extern float g_sculptRadius, g_sculptStrength;
extern bool  g_meshSymX;
extern bool  g_meshSymY;
extern bool  g_meshSymZ;
extern int   g_mePivot;
extern bool  g_paintVertex;
extern float g_paintHardness;
extern std::vector<okay::Vec3> g_curvePts;
extern bool  g_curveClosed;
extern float g_curveTension;
extern bool  g_curveShow;
extern bool  g_meshSoftSel;
extern float g_meshSoftRadius;
extern bool  g_meshPaint;
extern float g_paintColor[4];
extern float g_paintRadius, g_paintBlend;
extern PolyTool g_ptool;
extern int   g_bevelSegments;
extern float g_bevelProfile;
extern okay::modeling::EditTransformSession g_meModal;
extern std::vector<std::string> g_recentTools;
extern std::string g_mdlFind, g_mdlHint;
extern int g_mdlCurPage;
extern const ImGuiWindow* g_mdlRoot;
extern std::vector<MeshUndoStep> g_meshUndo, g_meshRedo;
extern std::string g_lastCmdName;
extern bool g_cmdPaletteRequest;
extern float g_reduceRatio;
extern int   g_quadTarget;
extern bool  g_quadAllQuads;
extern float g_bevelWeight;
extern float g_creaseW;
extern float g_wrapOffset;
bool ApplyPoly(okay::editor::EditorState& ed, okay::MeshRenderer* mr, const std::function<bool(okay::modeling::PolyMesh&)>& op, bool undo = true);
std::vector<ModelCmd> BuildModelCmds(okay::editor::EditorState& ed, okay::MeshRenderer* mr);
bool CheckerDeselectNow(okay::Mesh& m);
const okay::modeling::PolyMesh& EditPoly(okay::Mesh& m);
const std::vector<std::pair<int, int>>& EditPolyEdges(okay::Mesh& m);
void EditUndoPoint(okay::editor::EditorState& ed, okay::MeshRenderer* mr);
okay::MeshRenderer* EditedRenderer();
void EndPolyTool(bool keep);
void FlipNormalsNow(okay::Mesh& m);
okay::ui2d::Tex GetPrimitiveThumb(const char* name);
void LoadMeshFileInto(okay::editor::EditorState& ed, okay::MeshRenderer* mr);
void MdlMark(const char* label);
bool MeshUndo(bool redo);
bool ModelOp(okay::editor::EditorState& ed, okay::MeshRenderer* mr, const char* label, const std::function<void(okay::Mesh&)>& fn);
std::uint64_t PolyTopologyKey(const okay::Mesh& m);
okay::ui2d::Tex RenderObjectThumb(okay::Scene& sc, okay::GameObject* root);
void SaveMeshAssetButton(okay::editor::EditorState& ed, okay::GameObject* go, okay::MeshRenderer* mr);
void SaveMeshAssetNow(okay::editor::EditorState& ed, okay::GameObject* go, okay::MeshRenderer* mr);
int SelectBoundaryLoopNow(okay::Mesh& m);
int SelectProblemEdgesNow(okay::Mesh& m, bool borders, bool nonManifold);
okay::modeling::EdgeList SelectedPolyEdges(okay::Mesh& m);
void SetMeshEditMode(okay::editor::EditorState& ed, okay::GameObject* go, bool on);
void ShapeOpButton(okay::editor::EditorState& ed, okay::MeshRenderer* mr, okay::modeling::ShapeOp op, bool smallButton, const char* idSuffix);
bool ToolButton(const char* label, bool ok, const char* why, bool smallButton = false);
void RunModelCmd(const ModelCmd& c);
// What the Scene views (SceneViews.cpp) use from main.cpp: the creators, the IK overlay queue, collider shapes, the
// scene chips, the transform gizmo and drag state, the mesh edit mode's tools and live state, and the view toggles.
struct IkOverlay {
    int kind = 0;   // 0 line, 1 text, 2 marker
    okay::Vec3 a{}, b{};
    ImU32 col = 0;
    float th = 1.0f;
    float dx = 0.0f, dy = 0.0f;
    char text[48]{};
};
okay::GameObject* AddAudioSourceObject(okay::editor::EditorState& ed);
okay::GameObject* AddCharacterObject(okay::editor::EditorState& ed);
okay::GameObject* AddLightObject(okay::editor::EditorState& ed, int kind);
okay::GameObject* AddMusicPlayerObject(okay::editor::EditorState& ed);
okay::GameObject* AddParticleObject(okay::editor::EditorState& ed);
okay::GameObject* AddPlayerControllerObject(okay::editor::EditorState& ed);
okay::GameObject* AddTerrainObject(okay::editor::EditorState& ed);
okay::GameObject* AddTilemapObject(okay::editor::EditorState& ed);
okay::GameObject* AddWaterObject(okay::editor::EditorState& ed, int preset = 1);
bool ColliderHandlesFor(okay::GameObject* g);
okay::GameObject* CreatePrimitiveByName(okay::editor::EditorState& ed, const std::string& mesh, const std::string& label);
void DrawCreateSlot(okay::editor::EditorState& ed, const std::string& id, okay::GameObject* parent);
void FocusSelected(okay::editor::EditorState& ed);
void HierEmptyAction(okay::editor::EditorState& ed, const std::string& id);
bool IkPoseable(okay::Transform* t);
void QueueIkLine(const okay::Vec3& a, const okay::Vec3& b, ImU32 col, float th);
void QueueIkMarker(const okay::Vec3& at, ImU32 col, float r);
void QueueIkText(const okay::Vec3& at, ImU32 col, float dx, float dy, const char* s);
okay::ui2d::Tex RenderCameraStackView(const okay::Scene& scene, int w, int h, int slot, const okay::GameObject* playIgnore);
okay::Collider3D* RoundShapeFor(okay::GameObject* g);
ImVec2 SceneObjectChipSize(const okay::GameObject* go);
void SceneObjectDragChip(okay::GameObject* go, ImVec2 screen);
void SceneObjectDragChipAt(okay::GameObject* go, ImVec2 topLeft, float alpha);
okay::GameObject*& SceneRefDrag();
float SegDistPx(ImVec2 p, ImVec2 a, ImVec2 b);
extern bool g_axisGizmoHot;
extern okay::modeling::EdgeList g_bevelEdges;
extern okay::Vec3 g_bevelPivot;
extern float g_bevelPxPerUnit;
extern std::vector<std::pair<int, int>> g_bevelSelEdges;
extern std::vector<int> g_bevelSelVerts, g_bevelSelFaces;
extern okay::Mesh g_bevelStart;
extern float g_circleRadius;
extern std::string g_clipboard;
extern char g_cmdFilter[64];
extern int g_cmdPaletteSel;
extern int g_colliderDragAxis;
extern int g_colliderDragSign;
extern bool g_colliderEdit;
extern okay::Vec3 g_cursorOrigin, g_cursorDir;
extern okay::Vec3 g_dragRawPos;
extern okay::Vec3 g_dragRawScale;
extern bool g_dragRawValid;
extern int g_gizmoAxis;
extern bool g_gizmoGrab;
extern int g_gizmoHover;
extern okay::GameObject* g_hoverBone;
extern okay::Vec3 g_ikTarget, g_ikEndLocal;
extern std::vector<IkOverlay> g_ikOverlay;
extern bool g_ikPose;
extern okay::GameObject* g_isolate;
extern bool g_isolating;
extern std::vector<okay::Vec3> g_knifePos;
extern std::vector<okay::modeling::KnifePoint> g_knifePts;
extern okay::Mat4 g_lastSceneVP;
extern okay::Vec3 g_lastSceneEye;
extern int g_lastSceneW, g_lastSceneH;
extern int g_loopCuts;
extern int g_meEditAxis;
extern bool g_meEditGrab;
extern okay::modeling::EditTransformSession g_meHandle;
extern okay::Vec3 g_meHandleOff;
extern ImVec2 g_meModalMouse0, g_meModalPrevMouse;
extern okay::GameObject* g_meModalObj;
extern std::string g_meModalObjGuid;
extern okay::modeling::Ray g_meModalRay0;
extern bool g_meshXray;
extern std::string g_nextUndoLabel;
extern int g_pendingMove;
extern bool g_physDebug;
extern ImVec2 g_ptoolMouse0;
extern okay::modeling::NumericInput g_ptoolTyped;
extern float g_rotAccum;
extern float g_rotApplied;
extern float g_rotStartAng;
extern float g_rotTotal;
extern bool g_sceneSkybox;
extern bool g_sceneViewHovered;
extern int g_selTool;
extern bool g_showColliders;
extern bool g_showGizmos;
extern bool g_showGrid;
extern bool g_showUIOverlay;
extern bool g_showWorldAxes;
extern int g_skeletonMode;
extern bool g_slideAfterCut;
extern std::vector<okay::Vec2> g_slideUVFrom, g_slideCornerUVFrom;
extern std::vector<okay::Vec3> g_slideFrom;
extern okay::modeling::EdgeList g_slideLoop;
extern okay::modeling::PolyMesh g_slidePoly;
extern std::vector<int> g_slideTriFace;
extern int g_spriteHandle;
extern int g_terrainBrush;
extern float g_terrainFlattenH;
extern float g_terrainHardness;
extern bool g_uiOnlyMode;
extern bool g_view3DGpuParticles;
extern bool g_wireframeAll;
extern okay::NPCController* g_wpPlace;
extern bool s_insActive;
extern okay::Mesh s_insStart;
extern std::vector<int> s_insFaces;
extern ImVec2 s_insC;
extern float s_insD0;
extern bool s_selDrag;
extern ImVec2 s_selStart;
extern std::vector<ImVec2> s_lasso;
#if defined(OKAY_XBOX_UWP_EXPORT)
// The last Xbox export's result (main.cpp), set by Build Game's Xbox export.
extern bool g_xboxExportOk;
extern std::vector<std::string> g_xboxExportWarnings;
#endif

} // namespace oked
