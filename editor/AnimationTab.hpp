#pragma once
// The Animation tab (AnimationTab.cpp): the window, imported-model clips and the Object Animator timeline.
// AnimationTabCharacter.cpp: the live preview, the shared timeline widgets, the Character clip editor, the 3D preview.
// Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 4).
#include "EditorState.hpp"
#include "imgui.h"
#include "okay/Components/AnimClip.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Math/Quat.hpp"
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay { class ModelAnimator; }
namespace okay { class Character; class AnimationClip; class Transform; class GameObject; }

namespace oked {

// The model whose clip is left posed in the Scene view ("Preview in Scene view"), null when none.
extern okay::ModelAnimator* g_maScenePrev;
// Put the Scene-view clip preview's model back in its pose from before the preview (Play, scene changes, closing).
void StopModelScenePreview(okay::editor::EditorState& ed);
// Draws the Animation window while it is shown (every frame, from main).
void DrawAnimationEditor(okay::editor::EditorState& ed);

// The timeline widgets the Animation window's editors share (AnimationTabCharacter.cpp): the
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

// "Add animations from file...": pick clip files (FBX, glTF, DAE, BVH) and add
// every clip to the Model Animator on `modelRoot`.
// onDone runs after clips were added (the picker may answer on a later frame, so work that depends on the result goes there).
void AddAnimationsFromFilesUI(okay::editor::EditorState& ed, okay::GameObject* modelRoot, std::function<void()> onDone = {});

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

// The editor whose scene the previews live in (main sets it every frame); whether a Character is still in that scene.
extern okay::editor::EditorState* g_previewEd;
bool CharacterInScene(okay::Character* ch);
// The live built-in preview's animation, time, speed, clip and the retargeted rig's bind pose (main ticks it).
extern int g_livePrevAnim;
extern float g_livePrevT;
extern float g_livePrevSpeed;
extern std::string g_livePrevClip;
struct LivePrevBase { okay::GameObject* go; okay::Vec3 p; okay::Quat r; okay::Vec3 s; };
extern std::vector<LivePrevBase> g_livePrevBase;
// A Character's own clip by name, else the default library's.
const okay::AnimClip* BodyClip(okay::Character* ch, const std::string& name);
// The Character clip editor's drafts, one per object path (the Inspector's "Edit" button fills one).
struct AnimDraft {
    okay::AnimClip clip;
    std::vector<okay::Vec3> pose;      // the pose being authored at the playhead
    okay::Vec3  root{0, 0, 0};         // the body offset being authored (rig units; keyed onto the root track)
    float t = 0.0f;
    int bone = 0;
    bool playing = false;
    bool playOnStart = false;    // Apply also sets autoPlayClip (+ overrideMovement)
    std::vector<int> sel;        // selected keys (indices into clip.keys, ascending)
    bool  dragKeys = false; float dragFrom = 0.0f, dragDelta = 0.0f;   // dragging the selection along the rows
    bool  boxing = false; ImVec2 boxFrom;                              // box-selecting across the rows
    // The views and the tools around the dope sheet.
    bool  record = false;        // changing a bone keys it at the playhead
    int   fps = 30; bool snap = true;
    bool  curves = false;        // the curve editor instead of the key rows
    bool  chan[3] = {true, true, true};   // which Euler channels the curves show
    bool  curveRoot = false;     // the root track is picked instead of a bone
    bool  onion = false; int onionN = 1;  // onion skin in the Scene view, keys each side
    bool  showPreview = false;   // the inset preview pane (the Scene view shows the pose anyway)
    float viewStart = 0.0f, viewLen = 0.0f;   // the visible stretch of the timeline (0 = fit)
    std::vector<okay::Vec3> previewed; int previewFrame = -1;   // the pose last sent to the rig: a part the gizmo turned since differs
    bool  gizmoUndo = false;     // an undo step was taken for the gizmo drag in progress
    int   menuBone = -1;         // the bone row a key menu was opened from
    int   evDrag = -1; float evDragT = 0.0f; int evEdit = -1; int evMenu = -1; char evName[48] = {0};
    int   cvKey = -1; int cvChan = 0; bool cvDrag = false;   // the curve point being dragged
    char  search[48] = {0};      // the clip list's filter
    char  renameBuf[48] = {0}; std::string renameFrom;
};
extern std::unordered_map<std::string, AnimDraft> g_animDrafts;
std::string AnimDraftKey(okay::GameObject* go);
void PushAnimDraftUndo(okay::editor::EditorState& ed, const std::string& key, const AnimDraft& before);

} // namespace oked
