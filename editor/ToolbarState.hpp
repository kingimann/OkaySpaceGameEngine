#pragma once
// The toolbar's tool state alone (no EditorState, no ImGui): the transform tool, snapping and its grid step, and the
// gizmo's axes. It is the part of ToolbarModel.hpp that needs nothing from the editor's state, kept apart so a panel
// that only reads the tool flags (MainShared.hpp: g_tool, g_snap, g_snapSize, g_gizmoLocal) does not pull in the Play
// controls, which call the real EditorState. The headless panel tests build over a small stand-in EditorState
// (okayui/tests/shadow/EditorState.hpp) that has no Play loop, and they include MainShared.hpp.
// ToolbarModel.hpp includes this file and adds Entries() and Run().
//
// Written for this engine (moved out of ToolbarModel.hpp); no code from another project.
#include <string>

namespace oked::toolbar {

enum class Tool { Move, Rotate, Scale };

struct State {
    Tool tool = Tool::Move;
    bool snap = false;          ///< snap moves, turns and scales (also while Ctrl is held)
    float snapSize = 1.0f;      ///< the grid step snapping uses
    bool gizmoLocal = false;    ///< the gizmo's axes follow the object's rotation (off: the world's axes)
};

/// The one copy main.cpp draws and the ops change.
inline State& Current() {
    static State s;
    return s;
}

inline const char* ToolName(Tool t) { return t == Tool::Move ? "Move" : t == Tool::Rotate ? "Rotate" : "Scale"; }

/// A toggle's live flag (null for an id that is not a toggle here). Pause is not a flag: Run handles it.
inline bool* Flag(const std::string& id) {
    if (id == "tools.snap") return &Current().snap;
    if (id == "tools.local") return &Current().gizmoLocal;
    return nullptr;
}

} // namespace oked::toolbar
