#pragma once
// The editor's side of script live sync (shared/ScriptLiveSync.hpp holds the decisions and is tested): the Script Editor and Visual
// Script programs save script and graph files on their own; the editor notices within about a second, loads the file again in every
// object that runs it, checks it (a file with an error is shown in the Console and the last working version keeps running), asks
// before it replaces unsaved work in its own Visual Script window, waits for the end of Play where a script would have to start
// over, and tells the programs when the Project panel renames, moves or deletes a script or graph.
#include "EditorState.hpp"

#include <string>
#include <utility>
#include <vector>

namespace oked {

/// Every frame (edit and play), from main: reads the stamps of the few files the scene's objects and the open graphs use about
/// once a second, and applies what the programs saved.
void ScriptLiveSyncTick(okay::editor::EditorState& ed);
/// The "changed outside the editor" question (Keep Mine / Use Theirs / Compare), drawn while one is waiting.
void ScriptLiveSyncDrawPrompt();
/// The Project panel renamed or moved files / folders (old -> new), or deleted them: open programs are told, so they do not save to
/// the old path, and no "deleted" message is made for what the editor did itself.
void ScriptLiveSyncNotifyMoved(const std::string& projectRoot, const std::vector<std::pair<std::string, std::string>>& moved);
void ScriptLiveSyncNotifyRemoved(const std::string& projectRoot, const std::vector<std::string>& paths);

} // namespace oked
