#pragma once
// Functions and state still defined in main.cpp that the split-out panels use.
// This list shrinks as main.cpp is split further; each entry moves to the
// header of the module that ends up owning it.
#include "imgui.h"
#include "okay/UI/UIPainter.hpp"   // okay::ui2d::Tex
#include "FileDialog.hpp"            // okay::filedialog::Callback
#include "okay/Math/Vec3.hpp"        // AnimSceneLine
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace okay { class GameObject; namespace editor { class EditorState; } }
namespace okay { class Character; class AnimationClip; class Transform; }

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

// The timeline widgets the Animation window's editors share (main.cpp): the
// Timeline window draws its transport, ruler, playhead and keys with the same
// ones, so the two tools read alike.
// A square toolbar button with a drawn glyph. `kind`: 0 record, 1 play, 2 pause,
// 3 go to start, 4 previous key, 5 next key, 6 add key, 7 preview, 8 event flag,
// 9 curves, 10 more, 11 presets, 12 go to end, 13 loop, 14 onion skin, 15 fit,
// 16 key rows. An active button uses the accent, or `activeCol` when given.
bool AnimGlyphButton(const char* id, int kind, const char* tip, bool active, ImU32 activeCol = 0);
// The transport: go to start, previous key, play / pause, next key, go to end.
// Returns 0..4 for the button pressed (in that order), -1 for none.
int AnimTransport(bool playing);
// The visible stretch of a timeline: `start` seconds at the left edge and `len`
// seconds across (0 = not set yet: fit the clip).
struct AnimTimeView { float start = 0.0f, len = 0.0f; };
void AnimTimeViewFit(AnimTimeView& v, float clipLen);
// Wheel zooms about the cursor (`mouseT` is the time under it), middle-drag pans.
void AnimTimeViewInput(AnimTimeView& v, float pxPerSec, float mouseT);
// A time ruler across the rect from `o`, `W` wide and `h` tall, with grid lines
// down to `gridBottom` and the stretch past `clipLen` shaded; `pad` is the margin
// the times are inset by.
void AnimDrawRuler(ImDrawList* dl, ImVec2 o, float W, float h, float gridBottom,
                   const AnimTimeView& v, float pad, float clipLen, int fps);
// The playhead: a line from `top` to `bottom` with a flag at the top; red while recording.
void AnimDrawPlayhead(ImDrawList* dl, float x, float top, float bottom, bool recording);
// A key diamond of radius `r` at `c`: filled in `col` or hollow; white while hovered
// or selected, outlined when it sits under the playhead.
void AnimDrawDiamond(ImDrawList* dl, ImVec2 c, float r, ImU32 col, bool filled, bool hot, bool selected, bool atHead);

// Script Editor: open a script file in a tab, scrolled to `line` (1-based).
void OpenScriptFileInEditorAt(const std::string& path, int line);
// Attach a script file (.okay, .lua, .js) to an object as a new Script component, one undo step (main.cpp).
bool AttachScriptAsset(okay::editor::EditorState& ed, okay::GameObject* go, const std::string& path);

// "Add animations from file...": pick clip files (FBX, glTF, DAE, BVH) and add
// every clip to the Model Animator on `modelRoot`.
// onDone runs after clips were added (the picker may answer on a later frame, so work that depends on the result goes there).
void AddAnimationsFromFilesUI(okay::editor::EditorState& ed, okay::GameObject* modelRoot, std::function<void()> onDone = {});

// Scene-view snapping (Snap toggle, or Ctrl held) and gizmo axes; the spline point
// gizmo follows them like the move gizmo does.
extern bool&  g_snap;        // references into oked::toolbar::Current() (ToolbarModel.hpp)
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
} // namespace extide
// The open project's settings (main.cpp; the struct is in ProjectState.hpp).
struct ProjectSettings;
extern ProjectSettings g_project;
// The game's name now (main.cpp): Build Settings' product name when set, else the open project's folder name, else "".
// Read it when it is needed (a project opened later changes it).
std::string CurrentGameName();
// The Animation tab's live previews, its 3D preview, the Character clip editor, the clip sampler and the onion skin
// (main.cpp; the Animation window that draws them is AnimationTab.cpp).
extern bool g_showAnimation;
extern okay::Character* g_animPreview;
extern okay::Character* g_livePrevCh;
void StopAnimPreview();
void StopLivePreview(okay::editor::EditorState& ed);
// The embedded 3D preview (defined below the clip editor, which draws it in its right column).
void DrawAnimPreview(okay::editor::EditorState& ed, okay::GameObject* go,
                            const std::function<void()>& pose = {}, const std::function<void()>& restore = {},
                            bool poseUnchanged = false, ImVec2 size = ImVec2(0, 0));
void DrawCharacterAnim(okay::editor::EditorState& ed, okay::GameObject* go, okay::Character* ch, int focusBone = -1);
void ApplyClipToTransform(const okay::AnimationClip& clip, okay::Transform* tr, float time, bool loop);
struct AnimSceneLine { okay::Vec3 a, b; ImU32 col; float th; };
extern std::vector<AnimSceneLine> g_animSceneLines;
// File picker for any importable model (multi-select hands every chosen path to the callback) (main.cpp).
void OpenModelFileDialog(const char* title, bool multi, okay::filedialog::Callback cb);
#if defined(OKAY_XBOX_UWP_EXPORT)
// The last Xbox export's result (main.cpp), set by Build Game's Xbox export.
extern bool g_xboxExportOk;
extern std::vector<std::string> g_xboxExportWarnings;
#endif

} // namespace oked
