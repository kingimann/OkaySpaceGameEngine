#pragma once
// Taking over an install made by the old NSIS Setup (scripts/okayspace-installer.nsi).
//
// What the NSIS Setup leaves, read from its own script: a per-user folder (by default %LOCALAPPDATA%\OkaySpace), the
// value HKCU\Software\OkaySpace\InstallDir, an Apps & features entry HKCU\...\Uninstall\OkaySpace (DisplayName,
// DisplayVersion, Publisher, DisplayIcon, InstallLocation, UninstallString = <folder>\Uninstall.exe, NoModify, NoRepair),
// shortcuts, and its own Uninstall.exe in the folder (which deletes a fixed list of files).
//
// The takeover, in order (each step only when the one before succeeded):
//   1. ReadNsisFacts: read those two keys (a snapshot of each, so they can be put back).
//   2. PlanAdopt (pure): the folder must be named by the entry and/or InstallDir (the same folder when both are there),
//      exist, hold the OkaySpace programs (the core's DetectLegacy markers) and have no install record yet. It counts
//      which files of the manifest are already right, changed or missing, and lists the NSIS files to drop.
//   3. AdoptNsis: an Install of the manifest INTO that folder (Operations.hpp). The core puts only the files that differ
//      (backing up the old ones in the journal), writes the install record, the list of installs, our own Apps &
//      features entry and shortcuts (when WindowsSteps are attached). Files the manifest does not list (projects,
//      saves, anything else) are not touched. A failure rolls everything back and the NSIS install stays as it was.
//   4. Only after step 3 succeeded: the NSIS Apps & features entry and HKCU\Software\OkaySpace are deleted, and the
//      NSIS Uninstall.exe is removed (it would delete our files without updating our record). A failure here is
//      reported; the install is ours either way.
// Our own design, from the NSIS script in this repository (our file) and the registry pages named in Registry.hpp.
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/win/Registry.hpp"

namespace okayinstall::win {

inline constexpr const char* kNsisAppKey = "Software\\OkaySpace";
inline constexpr const char* kNsisUninstallKey = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OkaySpace";

struct NsisFacts {
    bool found = false;               ///< either key is there
    KeySnapshot appKey, uninstallKey; ///< as read (for putting back and for the log)
    fs::path installDir;              ///< Software\OkaySpace InstallDir
    fs::path installLocation;         ///< the entry's InstallLocation
    std::string version;              ///< the entry's DisplayVersion
    std::string uninstallString;      ///< the entry's UninstallString
};
/// Read the NSIS keys (HKCU). False with a reason when the registry cannot be read.
bool ReadNsisFacts(Registry& reg, NsisFacts& out, std::string& err);

enum class FileMatch { Same, Changed, Missing };
/// Tells how a file on the disk compares with a manifest entry (tests pass a fake; AdoptNsis hashes).
using FileComparer = std::function<FileMatch(const fs::path& file, const FileEntry& entry)>;
FileComparer HashComparer();

struct AdoptPlan {
    bool ok = false;
    std::string reason;               ///< why not, plain words
    fs::path root;
    std::string nsisVersion;          ///< what the entry said ("" when unknown)
    std::size_t same = 0, changed = 0, missing = 0;   ///< files of the selected components
    fs::path nsisUninstaller;         ///< the NSIS Uninstall.exe to remove afterwards ("" when none inside root)
};

/// `markers` are the files that say "this is OkaySpace" ("OkaySpace.exe", "Tools/OkayEngine.exe").
AdoptPlan PlanAdopt(const NsisFacts& facts, const Manifest& m, const std::set<std::string>& selection,
                    const std::vector<std::string>& markers, const FileComparer& compare);

struct AdoptResult {
    bool adopted = false;             ///< the install is ours now (record written)
    bool nsisRemoved = false;         ///< the NSIS keys (and its uninstaller) are gone
    OpReport install;                 ///< the core's report of step 3
    std::vector<std::string> notes;   ///< plain sentences (what was removed, what could not be)
    std::string error;
};

/// Steps 3 and 4 (see the top of the file). `ctx` is a normal core context (with WindowsSteps attached for our own
/// Apps & features entry and shortcuts). Per-user only (the NSIS Setup only installed per user).
AdoptResult AdoptNsis(const NsisFacts& facts, const AdoptPlan& plan, const Manifest& m,
                      const std::vector<std::string>& components, Registry& reg, Context& ctx);

}  // namespace okayinstall::win
