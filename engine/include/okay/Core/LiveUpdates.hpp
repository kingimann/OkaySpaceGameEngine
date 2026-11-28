#pragma once
// Live Updates as the engine's scripts see them (feature map 18.11, docs/design/live_updates.md). The system itself lives in shared/
// (ContentSync.hpp and friends; the running game's part is okaycontent::LiveUpdates in shared/GameContent.hpp) and the engine does not
// include it: the exported game (player/main.cpp) fills these hooks at start-up, and the shared script table (ScriptApiCore.cpp,
// "LiveUpdate.*" / live_update_*) calls them, so OkayScript, the typed language (C#), Visual Script and every later language get one
// binding. With no hooks set (the editor, a game without a content source) every call answers "off" and the fallback value.
// Header only, no threads: the hooks are set once before the first frame and called on the game thread.
#include <functional>
#include <string>

namespace okay::liveupdates {

struct Hooks {
    std::function<std::string()> state;          ///< "off", "up-to-date", "checking", "downloading", "ready", "offline", "failed"
    std::function<float()> progress;             ///< 0..1 of the download in progress (1 when nothing is downloading)
    std::function<double()> version;             ///< the content version the game shows (0 = only the installed files)
    std::function<double()> pending;             ///< a downloaded, checked version waiting to be applied (0 = none)
    std::function<std::string()> message;        ///< the last plain status line
    std::function<bool()> applyNow;              ///< the game is at a safe point: apply a waiting version now if its policy allows
    std::function<void()> checkNow;              ///< look for a new version now instead of at the next scheduled check
    std::function<void(bool)> setInMatch;        ///< the game says a match / round is (not) being played (for "between-matches")
    std::function<std::string(const std::string& key, const std::string& fallback)> value;   ///< live config value now
    std::function<bool(const std::string& key, bool fallback)> isOn;                         ///< live feature toggle now
};

/// The one set of hooks of this program.
inline Hooks& Current() { static Hooks h; return h; }

}  // namespace okay::liveupdates
