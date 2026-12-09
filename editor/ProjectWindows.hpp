#pragma once
// Project windows (ProjectWindows.cpp): Services, the data asset editor, the Save Manager, the Material editor, Stats.
// Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 7). main draws them every frame.
#include "EditorState.hpp"

namespace oked {

void DrawServices(okay::editor::EditorState& ed);
void DrawDataAssetEditor();
void DrawSaveManager(okay::editor::EditorState& ed);
void DrawMaterialEditor(okay::editor::EditorState& ed);
void DrawStats(okay::editor::EditorState& ed);

} // namespace oked
