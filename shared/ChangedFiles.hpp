// Which published program files really differ from the installed ones (owner, 2026-12-05: "only update when you're updating the
// actual engine"). One decision for the launcher's update check, the editor's update check and OkayInstaller's Update, so the
// three never disagree:
//
//   * the published list (versions.json, or OkayInstaller's manifest) gives each file's size and SHA-256;
//   * each installed file is compared with it (the caller's own hash helper does the reading: okayversions::VerifyFile in the
//     launcher and the editor, the installer core's size-and-hash check in OkayInstaller);
//   * no file differs: NothingChanged, so there is nothing to download and no update prompt; some differ: SomeChanged, and only
//     those are downloaded (each one still checked against its SHA-256 by the existing download code);
//   * a missing or empty list, or a file in it without a usable SHA-256: Unknown. Unknown is never "nothing changed": the
//     caller asks or installs exactly as it did before this check existed. A file that is missing or cannot be read counts as changed.
//
// Header only, standard library only (the installer core may include it: installer/core/tests/check_no_engine.cmake). Written for
// this project from the rules above; our own code.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace okaychanged {

/// One published file: the name callers know it by ("OkayEngine.exe", "Tools/OkayEngine.exe"), its size and SHA-256 (64 hex digits).
struct Published {
    std::string name;
    std::uint64_t size = 0;
    std::string sha256;
};

/// What the caller found for one installed file.
enum class InstalledFile {
    Same,        ///< there, same size and SHA-256 as published
    Changed,     ///< there, but another size or SHA-256
    Missing,     ///< not installed
    Unreadable,  ///< there, but could not be read (counted as changed: downloading it again is the safe side)
};

enum class Verdict {
    NothingChanged,   ///< every published file is installed byte for byte: no prompt, no download
    SomeChanged,      ///< `changed` lists the files to download
    Unknown,          ///< the list is missing or wrong (`why`): decide as before, never skip silently
};

struct Decision {
    Verdict verdict = Verdict::Unknown;
    std::vector<std::string> changed;   ///< SomeChanged: the names of the files that differ, in list order
    std::string why;                    ///< Unknown: plain words saying what is wrong with the list
    bool Changed(const std::string& name) const {
        for (const std::string& n : changed) if (n == name) return true;
        return false;
    }
};

/// 64 hex digits (either case).
inline bool UsableChecksum(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    return true;
}

/// Decide from the published `list` (`listLoaded` false: the list could not be read at all) and the caller's look at each installed
/// file. `look` is called once per file, in list order, and only when the list itself is usable.
inline Decision Decide(const std::vector<Published>& list, bool listLoaded, const std::function<InstalledFile(const Published&)>& look) {
    Decision d;
    if (!listLoaded) { d.why = "the checksum list could not be read"; return d; }
    if (list.empty()) { d.why = "the checksum list names no program files"; return d; }
    for (const Published& p : list) {
        if (p.name.empty()) { d.why = "the checksum list has a file without a name"; return d; }
        if (!UsableChecksum(p.sha256)) { d.why = "the checksum list has no usable SHA-256 for " + p.name; return d; }
    }
    if (!look) { d.why = "the installed files could not be looked at"; return d; }
    for (const Published& p : list)
        if (look(p) != InstalledFile::Same) d.changed.push_back(p.name);
    d.verdict = d.changed.empty() ? Verdict::NothingChanged : Verdict::SomeChanged;
    return d;
}

/// The one log line for a decision, for okay_update.log and the installer's log:
///   "update check: v2.910.0 has no changed program files; nothing to download"
///   "update check: v2.910.0 changes 2 program files: OkayEngine.exe, OkaySpace.exe"
///   "update check: v2.910.0 could not be compared (the checksum list could not be read); asking as before"
inline std::string DecisionLogLine(const std::string& version, const Decision& d) {
    const std::string v = version.empty() || version[0] == 'v' ? version : "v" + version;
    switch (d.verdict) {
        case Verdict::NothingChanged: return "update check: " + v + " has no changed program files; nothing to download";
        case Verdict::SomeChanged: {
            std::string names;
            for (std::size_t i = 0; i < d.changed.size(); ++i) names += (i ? ", " : "") + d.changed[i];
            return "update check: " + v + " changes " + std::to_string(d.changed.size()) + " program file" +
                   (d.changed.size() == 1 ? "" : "s") + ": " + names;
        }
        case Verdict::Unknown: break;
    }
    return "update check: " + v + " could not be compared (" + d.why + "); asking as before";
}

}  // namespace okaychanged
