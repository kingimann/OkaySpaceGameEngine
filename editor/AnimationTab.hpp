#pragma once
// The Animation tab (AnimationTab.cpp): the window, imported-model clips and the Object Animator timeline.
// Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 4).
#include "EditorState.hpp"

namespace okay { class ModelAnimator; }

namespace oked {

// The model whose clip is left posed in the Scene view ("Preview in Scene view"), null when none.
extern okay::ModelAnimator* g_maScenePrev;
// Put the Scene-view clip preview's model back in its pose from before the preview (Play, scene changes, closing).
void StopModelScenePreview(okay::editor::EditorState& ed);
// Draws the Animation window while it is shown (every frame, from main).
void DrawAnimationEditor(okay::editor::EditorState& ed);
} // namespace oked
