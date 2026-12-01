#pragma once
// The player as a function: what main() runs (player/main.cpp, a thin wrapper), what Android's okay_player_main runs
// (platform/android compiles main.cpp with main renamed), and what the mobile app's in-app player calls with options
// instead of a command line. One run at a time per process.
//
//     okay::player::RunOptions o;
//     o.gameDir = "/data/MyProject";   // an exported game's data folder, or a project folder (ProjectSettings/project.okayproj)
//     o.headless = true;               // no window, renderer or sound: scripts, physics and the scene only
//     o.frames = 120;                  // stop after 120 frames (0: until the game quits)
//     o.onFrame = [](const okay::player::FrameStats& s) { show(s.overlayLines); return true; };   // false stops the run
//     int code = okay::player::Run(o);
//
// While a run goes on, a touch screen (or anything else) can show and hide the debug views without F keys:
// SetOverlay / CycleOverlay (F3's two pages), ToggleConsole (the ` console), SetErrorListOpen (the on-screen error list,
// drawn with OkayUI). Errors() reads that list: script errors with their line and column, scenes that did not load,
// missing files, from the engine log (okay::ConsoleModel), the last ones first-in, with repeats counted once.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace okay::player {

/// What one frame measured. `overlayLines` is the F3 frame page's text (okay/Core/FrameOverlay.hpp, the editor's Game view
/// shows the same); `systems` the F3 systems page's rows (okay/Core/SystemCost.hpp: milliseconds per system, averaged over
/// the last frames, and the peak).
struct FrameStats {
    struct System { std::string name; double avgMs = 0.0, peakMs = 0.0; };
    std::uint64_t frame = 0;   ///< frames run so far (1 on the first)
    float dt = 0.0f;           ///< the step this frame took (seconds)
    std::vector<std::string> overlayLines;
    std::vector<System> systems;
};

struct RunOptions {
    std::string gameDir;      ///< an exported game's data folder (or the folder holding it), or a project folder; "" = beside the program
    std::string scene;        ///< a scene file to start on; "" = the game's start scene (a project: its main scene)
    bool headless = false;    ///< no window, renderer, sound or controllers: the scene, scripts and physics only
    int frames = 0;           ///< stop after this many frames; 0 = until the game quits
    float frameSeconds = 1.0f / 60.0f;   ///< the step of a headless frame (a window's frames take the real time)
    bool console = false;     ///< allow the ` console in a shipped game too (--console)
    std::function<bool(const FrameStats&)> onFrame;   ///< after every frame; return false to stop the run
    std::vector<std::string> args;   ///< more player flags, as on the command line (--save-dir DIR, --cvar NAME=VALUE ...)
    std::string programName = "okay-player";   ///< argv[0] (names the development log)
};

/// Run a game until it quits, `frames` have run, or onFrame says stop. The exit code main() would return.
int Run(const RunOptions& options);
/// The command line player (`okay-player [scene] [--game-dir DIR] [--server ...]`, see --help): what main() calls.
int RunCommandLine(int argc, char** argv);

// ---- the debug views, without F keys ----------------------------------------------------------------------------
enum class Overlay { Off, Frame, Systems };   ///< F3: off, the frame page, the systems page
void SetOverlay(Overlay page);
Overlay CurrentOverlay();
Overlay CycleOverlay();                ///< off -> frame -> systems -> off, as F3 does; returns the new page
/// The ` console. It opens only where the console is allowed (a development build, RunOptions::console, --console or
/// OKAY_CONSOLE=1); elsewhere the request is ignored. Returns whether it is open now.
bool ToggleConsole();
void SetConsoleOpen(bool open);
bool ConsoleOpen();
/// The on-screen error list (an OkayUI window over the game).
void SetErrorListOpen(bool open);
bool ErrorListOpen();

/// The last frame's numbers (empty before the first frame).
FrameStats LastStats();

// ---- the error list -------------------------------------------------------------------------------------------
struct ErrorItem {
    enum class Kind { Script, Load, MissingAsset, Other };
    Kind kind = Kind::Other;
    bool warning = false;     ///< a warning (else an error)
    std::string message;      ///< as logged
    std::string file;         ///< the file it names, when it names one
    int line = 0, column = 0; ///< a script error's line and column (0 = not known)
    int repeat = 1;           ///< how many times it was logged
};
/// Sort a log line into a kind (the rules the list uses): OkayScript and [script] lines are script errors, a scene or file
/// that could not be loaded is a load error (whatever the reason), else a file that is missing, not found or cannot be
/// opened is a missing asset.
ErrorItem::Kind ClassifyError(const std::string& message);
/// The list now: errors and warnings since the run started (at most `max`, the newest kept), oldest first.
std::vector<ErrorItem> Errors(std::size_t max = 64);
void ClearErrors();
const char* KindName(ErrorItem::Kind kind);   ///< "Script", "Load", "Missing file", "Other"

}  // namespace okay::player
