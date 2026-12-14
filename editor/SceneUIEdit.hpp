#pragma once
// UI overlay and UI widget editing in the Scene view (SceneUIEdit.cpp). Moved out of main.cpp unchanged
// (docs/engine/modularization_plan.md Part B, move 8).
#include "EditorState.hpp"
#include "EditorLayoutMath.hpp"   // okay::edlayout::Rc
#include "imgui.h"
#include <string>
#include <vector>

namespace okay { class TtfFont; class LoadingScreen; class Camera; class Scene; }

namespace oked {

// Draw a string with the engine's bitmap font (or the TTF atlas when `ttf` is a loaded font) into a draw list.
void DrawBitmapText(ImDrawList* dl, const std::string& text, float ox, float oy,
                    float px, ImU32 col, float letterSp = 0.0f, float lineSp = 0.0f,
                    bool italic = false, bool gradient = false, ImU32 col2 = 0,
                    okay::TtfFont* ttf = nullptr);
// The eight resize handles of the rect (a, b).
void UIHandlePositions(ImVec2 a, ImVec2 b, ImVec2 out[8]);
// The camera the game renders with (okay::PickRenderCamera's choice), or null.
okay::Camera* SceneCamera(okay::Scene& s);
// The loading screen's draw commands at (pos, size); previewTime >= 0 animates the preview.
void DrawLoadingScreenCmds(ImDrawList* dl, const okay::LoadingScreen& ls, ImVec2 pos, ImVec2 size,
                                  float previewTime = -1.0f);
// Where this frame's DrawUIOverlay drew the game's UI, so the views' labels keep off it.
struct SceneUIRects { ImVec2 canvas{-1e9f, -1e9f}; int frame = -10; std::vector<okay::edlayout::Rc> rects; };
extern SceneUIRects g_sceneUIRects;
extern SceneUIRects g_gameUIRects;
// The game's UI drawn over the Scene / Game view canvas.
void DrawUIOverlay(okay::editor::EditorState& ed, ImDrawList* dl, ImVec2 canvasPos,
                   ImVec2 canvasSize, bool gameView);
// Point the world-space UI at the camera the view renders with.
void SetEditorWorldUIProjector(okay::editor::EditorState& ed, ImVec2 canvasSize,
                                      bool view3D, bool gameView);
// Align (mode: left, centre, right, top, middle, bottom) or distribute the selected UI widgets.
void AlignUISelection(okay::editor::EditorState& ed, int mode, float W, float H);
void DistributeUISelection(okay::editor::EditorState& ed, bool horiz, float W, float H);
// Pick, drag and resize UI widgets on the canvas (sets g_uiHandled when the UI took the click).
void EditUIWidgets(okay::editor::EditorState& ed, ImVec2 canvasPos, ImVec2 canvasSize,
                   bool hovered, ImGuiIO& io, bool uiOnly = false);

} // namespace oked
