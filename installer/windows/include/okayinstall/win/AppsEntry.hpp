#pragma once
// The Apps & features entry (the list in Settings > Apps and in Control Panel > Programs and Features) of an install.
//
// Written from Microsoft's documentation: "Uninstall Registry Key" (Windows Installer: the values under
// Software\Microsoft\Windows\CurrentVersion\Uninstall\<key>: DisplayName, DisplayVersion, Publisher, VersionMajor,
// VersionMinor, InstallDate as YYYYMMDD, InstallLocation, EstimatedSize as a DWORD of kilobytes, HelpLink, URLInfoAbout,
// ModifyPath, UninstallString), and the app-registration values the same list reads for programs that are not Windows
// Installer packages (DisplayIcon, QuietUninstallString, NoModify, NoRepair). A per-user install writes its entry under
// HKEY_CURRENT_USER and needs no administrator rights; an install for everyone writes under HKEY_LOCAL_MACHINE (64-bit
// view) and needs them.
//
// Decisions (safe defaults, docs/engine/okayinstaller_plan.md section 11):
//   * One entry per install folder, so side-by-side versions each get their own line. The key name is
//     "OkayInstaller.<product>.<12 hex digits of the SHA-256 of the lower-case folder path>": stable for a folder, and
//     never the NSIS Setup's key ("OkaySpace").
//   * NoModify = 0 with ModifyPath, so "Modify" / "Change" opens OkayInstaller's Modify page. NoRepair = 1: Windows only
//     offers its own Repair button for Windows Installer packages, so OkayInstaller's Repair is reached from its Modify
//     page instead (this differs from the first plan text, which said NoRepair = 0).
//   * Every command line is quoted with CommandLine.hpp, so a folder with spaces or non-ASCII letters comes back whole.
//
// Pure code; the Windows registry is behind Registry.hpp. Unverified on real Windows: how Settings shows the entry.
#include <cstdint>
#include <string>

#include "okayinstall/Common.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/win/Registry.hpp"

namespace okayinstall::win {

inline constexpr const char* kUninstallRoot = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";

struct AppsEntryInfo {
    std::string product;            ///< the manifest's product id
    std::string displayName;        ///< "OkaySpace"
    std::string version;            ///< "2.905.0"
    std::string publisher;          ///< "OkaySpace"
    Scope scope = Scope::PerUser;
    fs::path root;                  ///< the install folder (absolute)
    fs::path installerExe;          ///< OkayInstaller.exe that handles --uninstall / --modify (absolute)
    std::string iconRel;            ///< the program whose icon is shown, relative to root ("OkaySpace.exe"); "" = none
    std::uint64_t installedBytes = 0;
    std::string installDate;        ///< YYYYMMDD; "" = today (UTC)
    std::string helpLink, aboutUrl; ///< optional
    bool sideBySide = false;        ///< several versions installed: the version goes into the shown name
};

/// HKCU for a per-user install, HKLM for everyone.
Hive HiveFor(Scope s);
/// "OkayInstaller.<product>.<12 hex>" (see the top of the file).
std::string AppsEntryKeyName(const std::string& product, const fs::path& root);
/// kUninstallRoot + "\\" + name.
std::string AppsEntryKeyPath(const std::string& keyName);
/// The values of the entry. False with a reason (an empty name, a relative folder, a program path with a quote).
bool BuildAppsEntry(const AppsEntryInfo& info, RegValues& out, std::string& err);
/// Long paths (stage 8). Paths in the entry are the ordinary form (never "\\?\"): Apps & features and Explorer read
/// them as they are. The values ("InstallLocation", "DisplayIcon", "UninstallString") whose path is MAX_PATH (260)
/// characters or longer, counted as Windows counts (on every OS): Windows may not open those without the PC's
/// LongPathsEnabled setting. Empty for an ordinary install.
std::vector<std::string> EntryValuesPastMaxPath(const AppsEntryInfo& info);
/// "2.905.0" -> major 2, minor 905. False when the text does not start with a number.
bool VersionParts(const std::string& version, std::uint32_t& major, std::uint32_t& minor);
/// Kilobytes, rounded up and capped at the largest DWORD.
std::uint32_t KilobytesOf(std::uint64_t bytes);

}  // namespace okayinstall::win
