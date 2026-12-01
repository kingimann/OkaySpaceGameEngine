#pragma once
// The editor's toolbar and the Scene view's tools as data (no ImGui): the transform tool (Move, Rotate, Scale), snapping
// and its grid step, the gizmo's axes (world or the object's own), and the Play controls (Play, Stop, Pause, Step,
// Build). main.cpp keeps its tool state HERE (g_tool, g_snap, g_snapSize and g_gizmoLocal are references into State()),
// so the toolbar, the W/E/R keys and the automation ops (AutomationOps.cpp reads Entries() as the "toolbar" menu: one
// op.<id> per entry) all change the same flags. Run() does what an entry's click does on the editor's state; Play and
// Stop and Build are aliases of play.start, play.stop and File > Build Settings (op.file.build).
//
// Written for this engine from the toolbar code that was in main.cpp; no code from another project.
#include "EditorState.hpp"
#include "MenuBarModel.hpp"

#include <string>
#include <vector>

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

/// The toolbar and the Scene view tools as menu entries (ids "toolbar.*" and "tools.*"), greyed out with the reason the
/// buttons are. With `all`, every entry enabled (the state that shows the most: what becomes an op).
inline std::vector<menubar::Entry> Entries(const okay::editor::EditorState& ed, bool all) {
    using menubar::Item;
    using menubar::Toggle;
    const bool playing = ed.isPlaying();
    const std::string blocked = ed.PlayBlockedReason();
    std::vector<menubar::Entry> play;
    play.push_back(Item("toolbar.play", "Play", "Ctrl+P", "Run the scene as the game; Stop brings the scene back as it was."));
    if (!all && (playing || !blocked.empty())) { play.back().enabled = false; play.back().reason = playing ? "The game is already playing." : blocked; }
    play.push_back(Item("toolbar.stop", "Stop", "", "Stop the game; the scene goes back to how it was before Play."));
    if (!all && !playing) { play.back().enabled = false; play.back().reason = "The game is not playing."; }
    play.push_back(Toggle("toolbar.pause", "Pause", "Hold the game still (its clocks stop); untick to go on."));
    if (!all && !playing) { play.back().enabled = false; play.back().reason = "The game is not playing."; }
    play.push_back(Item("toolbar.step", "Step", "", "Pause, then run exactly one frame (1/60 s)."));
    if (!all && !playing) { play.back().enabled = false; play.back().reason = "The game is not playing."; }
    play.push_back(Item("toolbar.build", "Build", menubar::key::Build, "Build Settings: make the game for a platform."));
    std::vector<menubar::Entry> tools;
    tools.push_back(Item("tools.move", "Move tool", "W", "Drag the gizmo's arrows to move the selected object."));
    tools.push_back(Item("tools.rotate", "Rotate tool", "E", "Drag the gizmo's rings to turn the selected object."));
    tools.push_back(Item("tools.scale", "Scale tool", "R", "Drag the gizmo's handles to resize the selected object."));
    tools.push_back(Toggle("tools.snap", "Snap to grid", "Moves, turns and scales jump in grid steps (also while Ctrl is held)."));
    tools.push_back(Toggle("tools.local", "Gizmo in object's axes", "The gizmo follows the object's own rotation (local axes); off, it uses the world's axes."));
    if (!all && playing) for (auto& e : tools) { e.enabled = false; e.reason = "Stop the game first: the scene tools edit the scene."; }
    return {menubar::Sub("toolbar", "Toolbar", std::move(play)), menubar::Sub("scenetools", "Scene view tools", std::move(tools))};
}

/// A toggle's live flag (null for an id that is not a toggle here). Pause is not a flag: Run handles it.
inline bool* Flag(const std::string& id) {
    if (id == "tools.snap") return &Current().snap;
    if (id == "tools.local") return &Current().gizmoLocal;
    return nullptr;
}

/// Do what clicking the entry does. False for an id this model does not run itself (Play, Stop and Build are aliases
/// of richer commands; a toggle's flag is set by the caller).
inline bool Run(okay::editor::EditorState& ed, const std::string& id, const bool* on = nullptr) {
    if (id == "tools.move") { Current().tool = Tool::Move; return true; }
    if (id == "tools.rotate") { Current().tool = Tool::Rotate; return true; }
    if (id == "tools.scale") { Current().tool = Tool::Scale; return true; }
    if (id == "toolbar.pause") { ed.SetPaused(on ? *on : !ed.paused()); return true; }
    if (id == "toolbar.step") { ed.StepFrame(); return true; }
    return false;
}

} // namespace oked::toolbar
