#pragma once
// The Animator window (AnimatorWindow.cpp): the state-machine graph editor.
#include "EditorState.hpp"

#include <string>

namespace okay { class AnimStateMachine; }

namespace oked {

// Window visibility flag (defined in main.cpp with the other window flags).
extern bool g_showAnimatorGraph;

// Draw the Animator window for the selected object's state machine (no-op while hidden).
void DrawAnimatorGraph(okay::editor::EditorState& ed);

// True while the Animator window (or a panel inside it) has keyboard focus, so
// its Delete, Ctrl+C/V/D and F act on states, not on the scene selection.
bool AnimatorGraphFocused();

// A small sample state machine for screenshots and the OKAY_UI_ANIMGRAPH developer setting: parameters speed / jump / grounded,
// states Idle (clip `idleClip`), Locomotion (a blend tree of idle / walk / run on speed) and Jump (clip `jumpClip`), the
// transitions between them and an Any State transition to Jump on the jump trigger. Replaces what `m` held.
void FillSampleAnimGraph(okay::AnimStateMachine& m, const std::string& idleClip, const std::string& walkClip,
                         const std::string& runClip, const std::string& jumpClip);

} // namespace oked
