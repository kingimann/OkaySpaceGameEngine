// When to ask for administrator rights (Elevation.hpp), the pure half. Our own code.
#include "okayinstall/win/Elevation.hpp"

#include <algorithm>

namespace okayinstall::win {

ElevationDecision DecideElevation(const ElevationInput& in) {
    ElevationDecision d;
    if (in.scope == Scope::PerUser) {
        // A per-user install never asks for rights. A folder this person cannot write is the wrong folder.
        if (!in.targetWritable) {
            d.action = ElevationAction::Refuse;
            d.reason = "You cannot write to that folder. Choose a folder of your own, or install for everyone.";
            return d;
        }
        d.action = ElevationAction::RunHere;
        d.reason = in.elevated ? "installing for this person (already running as administrator)" : "installing for this person";
        return d;
    }
    // For everyone: Program Files and HKEY_LOCAL_MACHINE need administrator rights, even if the folder could be written.
    if (in.elevated) {
        d.action = ElevationAction::RunHere;
        d.reason = "installing for everyone with administrator rights";
        return d;
    }
    if (in.isElevatedCopy) {
        d.action = ElevationAction::Refuse;
        d.reason = "Windows did not give the installer administrator rights, so it cannot install for everyone. Install "
                   "for yourself only, or ask an administrator.";
        return d;
    }
    d.action = ElevationAction::RelaunchElevated;
    d.reason = "installing for everyone needs administrator rights; Windows will ask";
    return d;
}

bool HasElevatedMarker(const std::vector<std::string>& args) {
    return std::find(args.begin(), args.end(), std::string(kElevatedMarker)) != args.end();
}

std::vector<std::string> ElevatedArgs(const std::vector<std::string>& args) {
    std::vector<std::string> out = args;
    if (!HasElevatedMarker(out)) out.push_back(kElevatedMarker);
    return out;
}

std::string RelaunchFailureText(std::uint32_t winError) {
    switch (winError) {
    case 1223: return "You said No to the administrator prompt. Nothing was changed.";   // ERROR_CANCELLED
    case 2:
    case 3: return "The installer could not find itself to start with administrator rights.";   // FILE / PATH_NOT_FOUND
    case 5: return "Windows refused to start the installer with administrator rights.";         // ERROR_ACCESS_DENIED
    case 1155: return "Windows has no program to start the installer with.";                    // ERROR_NO_ASSOCIATION
    default: return "The installer could not start with administrator rights (Windows error " + std::to_string(winError) + ").";
    }
}

#if !defined(_WIN32)
RelaunchResult RelaunchElevated(const std::string&, const std::vector<std::string>&) {
    RelaunchResult r;
    r.error = "asking for administrator rights is only possible on Windows";
    return r;
}
#endif

}  // namespace okayinstall::win
