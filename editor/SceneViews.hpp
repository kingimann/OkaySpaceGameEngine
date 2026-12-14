#pragma once
// The Scene views (SceneViews.cpp): the "add here" menu, the 2D and 3D scene views, their overlays and the light and
// camera gizmos. Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 16).
#include "EditorState.hpp"
#include "EditorLayoutMath.hpp"   // okay::edlayout::Rc
#include "imgui.h"
#include <string>

namespace oked {

// The Scene view drawn into a canvas, 2D or 3D (gameView: drawn for the Game view / UI preview, no editing).
void DrawScene2D(okay::editor::EditorState& ed, ImDrawList* dl, ImVec2 canvasPos, ImVec2 canvasSize,
                 ImVec2 canvasEnd, bool hovered, ImGuiIO& io, bool gameView = false);
void DrawScene3D(okay::editor::EditorState& ed, ImDrawList* dl, ImVec2 canvasPos, ImVec2 canvasSize,
                 ImVec2 canvasEnd, bool hovered, ImGuiIO& io, bool gameView = false);
// Run an "add here" menu item (a creator id) at the clicked spot.
void SceneAddRun(okay::editor::EditorState& ed, const std::string& id, const std::string& label);
// The overlays' rectangles, the stats line at the top left and outlined text.
using okay::edlayout::Rc;   // a rectangle on the screen (EditorLayoutMath.hpp)
std::string SceneStatsLineText(const okay::editor::EditorState& ed, ImVec2 canvasPos, ImVec2 canvasSize);
Rc SceneStatsLineRect(ImVec2 canvasPos, ImVec2 canvasSize, const std::string& text);   // where that line sits
void DrawOutlinedText(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text, float alpha = 1.0f, float scale = 1.0f);

} // namespace oked
