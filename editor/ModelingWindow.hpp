#pragma once
// The 3D Modeling window and the UV Editor (ModelingWindow.cpp). Moved out of main.cpp unchanged
// (docs/engine/modularization_plan.md Part B, move 15b).
#include "EditorState.hpp"

namespace oked {

// The 3D Modeling window and the UV Editor, drawn once per frame while open.
void DrawModeling(okay::editor::EditorState& ed);
void DrawUVEditor(okay::editor::EditorState& ed);
} // namespace oked
