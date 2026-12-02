#pragma once
// Finding installs (owner request 2026-11-30: "detect existing installations and installed versions", "allow multiple
// engine versions to remain installed simultaneously", per-user and system-wide).
//
// Every install made by the core is listed in an index per scope, <IndexFolder(scope)>/installs.json, written with
// WriteDurable, and keeps its own record in <root>/.okayinstall/record.json. Detect reads both indexes and checks each
// entry against its record, so a folder someone deleted by hand shows as "missing" and an install whose change was
// interrupted shows as "pending". Several entries may name the same product with different versions in different
// folders (side by side); two entries never share a folder.
//
// Installs made before OkayInstaller (the NSIS Setup, an unzipped copy) have no record: DetectLegacy recognises them by
// their files. Reading the NSIS registry keys (HKCU\Software\OkaySpace, the Apps & features entry) and taking such
// an install over is the Windows backend's (installer/windows/include/okayinstall/win/Takeover.hpp, stage 2).
// Our own design.
#include <string>
#include <string_view>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Platform.hpp"

namespace okayinstall {

struct IndexEntry {
    std::string product, displayName, version;
    Channel channel = Channel::Stable;
    Scope scope = Scope::PerUser;
    fs::path root;
    bool pending = false;   ///< written before a fresh install starts; cleared when it commits
};

struct Index {
    std::vector<IndexEntry> entries;
    const IndexEntry* Find(const fs::path& root) const;
    /// Add or replace the entry for `e.root`.
    void Upsert(const IndexEntry& e);
    bool Remove(const fs::path& root);
};

fs::path IndexFile(const fs::path& indexFolder);   ///< <folder>/installs.json
/// A missing file is an empty index (true). False with a reason for a damaged one (then `out` is empty).
bool LoadIndex(const fs::path& indexFolder, Index& out, std::string& err);
bool SaveIndex(const fs::path& indexFolder, const Index& index, std::string& err);

enum class InstallState {
    Installed,   ///< the record is there and matches the index
    Pending,     ///< a change was interrupted (its journal is there) or a fresh install never committed
    Missing,     ///< the folder or its record is gone
    Damaged      ///< the record cannot be read or names another product
};
const char* InstallStateName(InstallState s);

struct Installation {
    IndexEntry entry;
    InstallState state = InstallState::Missing;
    Record record;           ///< when state is Installed (or Pending with a readable record)
    std::string problem;     ///< plain words when not Installed (or when a full check is owed)
    bool journalDamaged = false;   ///< Pending, and its journal cannot be read: only "set it aside and check all files" helps
    fs::path journalFile;          ///< the damaged journal file
    bool fullCheckOwed = false;    ///< a damaged journal was set aside and the full check has not finished yet
};

/// Every install in the given index folders (normally IndexFolder(platform, PerUser) and IndexFolder(platform,
/// AllUsers)), optionally of one product, sorted by product then version (newest first).
std::vector<Installation> Detect(const std::vector<fs::path>& indexFolders, std::string_view product = {});
/// The same for this machine's two scopes.
std::vector<Installation> DetectAll(const Platform& platform, std::string_view product = {});

struct LegacyInstall {
    fs::path root;
    std::string version;     ///< "" when the folder does not say
};
/// Folders among `candidates` that hold every file in `markers` (for OkaySpace: "OkaySpace.exe" and
/// "Tools/OkayEngine.exe") and have no install record. `versionFile`, when not empty, is read for the version (one line).
std::vector<LegacyInstall> DetectLegacy(const std::vector<fs::path>& candidates, const std::vector<std::string>& markers,
                                        const std::string& versionFile = {});

}  // namespace okayinstall
