#pragma once
// The installer program around the pages and the jobs: reading the command line, this machine's platform, facts and
// Windows backend, finding the source, the elevated relaunch for an install for everyone, and the unattended (--quiet)
// run with its exit code. main.cpp calls these; the window (ui/InstallerUI.hpp) uses the same ProgramState.
//
// Windows: the Apps & features entry and shortcuts are the stage 2 steps (installer/windows WindowsSteps.hpp) with the
// real registry (RegistryWin32.cpp) and the Shell Link object (ShellWin32.cpp); an install for everyone from a process
// without administrator rights starts one elevated copy of this program for that job (Elevation.hpp: ShellExecuteExW
// "runas") and returns its exit code. None of this was run on a real Windows PC (unverified).
#include <memory>
#include <string>
#include <vector>

#include "okayinstall/app/Args.hpp"
#include "okayinstall/app/Session.hpp"
#include "okayinstall/app/Source.hpp"
#include "okayinstall/sdk/Sdk.hpp"

namespace okayinstall::win {
class Registry;
class Shell;
struct WindowsSetup;
}  // namespace okayinstall::win

namespace okayinstall::app {

struct ProgramState {
    ProgramState();
    ~ProgramState();
    ProgramState(const ProgramState&) = delete;
    ProgramState& operator=(const ProgramState&) = delete;

    Options options;
    std::vector<std::string> args;        ///< as given (without the program)
    std::unique_ptr<Platform> platform;
    Environment env;
    Source source;
    std::string sourceError;              ///< a source was named or found but refused ("" = none)
    bool elevated = false;
    // Windows backend (null elsewhere)
    std::unique_ptr<win::Registry> registry;
    std::unique_ptr<win::Shell> shell;
    std::unique_ptr<win::WindowsSetup> windows;
};

/// The program's own path.
fs::path SelfExecutable(const char* argv0);
/// The arguments (without the program) as UTF-8: on Windows from the wide command line (GetCommandLineW and
/// CommandLineToArgvW; argv is in the ANSI code page there and loses letters such as "é"), elsewhere argv as it is.
std::vector<std::string> ProgramArguments(int argc, char** argv);

/// Everything before a job: the platform, the facts, the Windows backend, the source. False with `err` only for a
/// problem that stops the program (no platform); a refused source is kept in state.sourceError.
bool PrepareProgram(const std::vector<std::string>& args, const fs::path& selfExe, ProgramState& state, std::string& err);

/// The shortcuts a product gets: OkaySpace -> "OkaySpace" to OkaySpace.exe; other products: their first program at the top.
std::vector<std::string> ShortcutTargets(const Manifest& m);

/// An install for everyone from a process without administrator rights: on Windows, start the elevated copy for `o` and
/// return its exit code (kExitElevation when the person said No). Elsewhere: -1 (not handled; the core then refuses).
int RelaunchElevatedIfNeeded(const ProgramState& state, const Options& o);

/// The --quiet run (and --list, --help, --version): prints plain lines to stdout / stderr, returns the exit code.
int RunUnattended(ProgramState& state);

/// The development tools check on this machine (stage 5; installer/sdk): the registry, folders, PATH and vswhere through
/// okayinstall::sdk::MakeHostView. May wait for vswhere (at most 5 seconds): the window runs it on a worker thread.
sdk::Report CheckDevelopmentTools(const fs::path& userData, unsigned targets);
/// What --sdks prints: the report as text (or JSON with --json) for --targets, or for the targets saved by the page.
std::string SdksText(const ProgramState& state, const Options& o);

/// The JobRequest the command line asks for.
JobRequest JobFromOptions(const Options& o);

}  // namespace okayinstall::app
