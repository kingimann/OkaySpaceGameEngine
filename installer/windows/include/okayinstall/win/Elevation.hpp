#pragma once
// Asking for administrator rights only for an install for everyone.
//
// OkayInstaller.exe runs as the person who started it (its manifest asks for "asInvoker", stage 3). A per-user install
// never asks for more rights. An install for everyone writes under Program Files and HKEY_LOCAL_MACHINE, so when the
// process is not elevated it starts one elevated copy of itself for that job (ShellExecuteExW with the "runas" verb,
// SEE_MASK_NOCLOSEPROCESS, then WaitForSingleObject and GetExitCodeProcess), passes the same arguments plus a marker,
// and waits for it. Windows shows its own consent prompt; nothing here touches UAC settings. The elevated copy sees the
// marker: if it is somehow still not elevated it stops instead of asking again (no loop).
//
// Written from Microsoft's pages for ShellExecuteExW and SHELLEXECUTEINFOW ("runas" verb, SEE_MASK_NOCLOSEPROCESS,
// SEE_MASK_NOASYNC), WaitForSingleObject, GetExitCodeProcess, and the system error codes (ERROR_CANCELLED 1223 when the
// person says No). DecideElevation and the command line are pure and tested on Linux. RelaunchElevated is Windows only,
// compiled with MinGW, NOT run on Windows (unverified; Wine has no consent prompt).
#include <cstdint>
#include <string>
#include <vector>

#include "okayinstall/Manifest.hpp"

namespace okayinstall::win {

/// The argument the elevated copy gets in addition to the original ones.
inline constexpr const char* kElevatedMarker = "--okayinstall-elevated";

enum class ElevationAction {
    RunHere,             ///< go ahead in this process
    RelaunchElevated,    ///< start an elevated copy for this job and wait for it
    Refuse               ///< stop, with `reason`
};

struct ElevationInput {
    Scope scope = Scope::PerUser;
    bool elevated = false;           ///< Platform::IsElevated()
    bool targetWritable = true;      ///< Platform::CanWrite(install folder) for this process
    bool isElevatedCopy = false;     ///< the marker is among this process's arguments
};

struct ElevationDecision {
    ElevationAction action = ElevationAction::RunHere;
    std::string reason;              ///< plain words, for the log and the page
};

ElevationDecision DecideElevation(const ElevationInput& in);

/// The arguments for the elevated copy: `args` (without the program) with the marker added once.
std::vector<std::string> ElevatedArgs(const std::vector<std::string>& args);
/// True when `args` hold the marker.
bool HasElevatedMarker(const std::vector<std::string>& args);
/// A plain sentence for a failed relaunch (a Windows error code from ShellExecuteExW).
std::string RelaunchFailureText(std::uint32_t winError);

struct RelaunchResult {
    bool started = false;            ///< the elevated copy ran
    bool declined = false;           ///< the person said No at the prompt (nothing was changed)
    std::uint32_t exitCode = 0;      ///< the copy's exit code (when started)
    std::string error;
};
/// Windows only: start `program` with `args` elevated and wait for it. Elsewhere: not started, with a reason.
RelaunchResult RelaunchElevated(const std::string& program, const std::vector<std::string>& args);

}  // namespace okayinstall::win
