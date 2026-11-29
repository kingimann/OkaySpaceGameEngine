#pragma once
// A project's upgrade backups: what one holds (its manifest), finding them, putting one back, and deleting one when the
// person says yes. Header only, with no editor, ImGui or engine library code, so the editor (File > Project Upgrade...)
// and the launcher (a project card's More > Backups...) list, restore and delete with exactly the same rules.
// See docs/editor/project_upgrade.md, "Backups". Written for this engine; the hashes are the engine's own SHA-256
// (okay/Crypto/Sha256.hpp) and, for reading backups made by older editors, the 64-bit FNV-1a they recorded.
//
// Two kinds exist:
//   - an upgrade backup (since 2026-11-29): <project>/.okay/backups/<YYYY-MM-DD HH-MM-SS> format N to M/ holding only the files
//     the upgrade changed, under files/<path>, and okay_backup.txt (manifest version 2: each file's size and SHA-256);
//   - an old full copy: a sibling folder "<Name> (backup v2.895.0)" (also "(backup before tidy)"), with
//     .okay/upgrade_backup.txt (manifest version 1: the files that upgrade rewrote, size and FNV-1a). Never moved or deleted
//     on its own; listed so it can be restored, opened, or deleted after the person's yes.
// Nothing here deletes a backup except DeleteBackup, which only the person's answer calls.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>
#include "ProjectVersion.hpp"
#include "okay/Core/FileCopy.hpp"
#include "okay/Crypto/Sha256.hpp"

namespace okayup {
namespace fs = std::filesystem;

/// A hook for tests: called before each step that touches the disk with a stage name and what it is about; returning true
/// makes that step fail as if the disk had refused.
using FailHook = std::function<bool(const char* stage, const std::string& what)>;

constexpr const char* kBackupMagic = "okayspace-upgrade-backup 2";         ///< the first line of okay_backup.txt
constexpr const char* kLegacyBackupMagic = "okayspace-upgrade-backup 1";   ///< the first line of an old full copy's manifest
inline const char* BackupManifestName() { return "okay_backup.txt"; }
inline const char* BackupFilesDirName() { return "files"; }
/// Where an old full copy (and the tidy's backup) keeps its manifest, inside the copy. Also the marker that tells the
/// launcher's project list a folder is a backup, not a project (okayproj::IsUpgradeBackup).
inline const char* LegacyManifestRel() { return ".okay/upgrade_backup.txt"; }
/// <project>/.okay/backups: upgrade backups, and the restore-N copies a restore keeps.
inline fs::path BackupsDir(const fs::path& projectRoot) { return projectRoot / ".okay" / "backups"; }

// ---- hashes and paths in a manifest ------------------------------------------------------------------------------------

/// SHA-256 of `bytes` as 64 lowercase hex digits (the engine's okay::crypto::Sha256Hash).
inline std::string Sha256Hex(const std::string& bytes) {
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    static const char* digits = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 32; ++i) { out[2 * i] = digits[d[i] >> 4]; out[2 * i + 1] = digits[d[i] & 15]; }
    return out;
}
/// The checksum a version-1 manifest records: 64-bit FNV-1a over the bytes, 16 lowercase hex digits. Kept only to check
/// backups older editors made (and the tidy's, which still writes version 1).
inline std::string LegacyHash(const std::string& bytes) {
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : bytes) { h ^= c; h *= 1099511628211ull; }
    char b[24];
    std::snprintf(b, sizeof(b), "%016llx", static_cast<unsigned long long>(h));
    return b;
}
/// The checksum of `bytes` the way a manifest of `version` records it.
inline std::string BackupHash(int version, const std::string& bytes) { return version >= 2 ? Sha256Hex(bytes) : LegacyHash(bytes); }

/// A path in a manifest: only '%', CR and LF need escaping.
inline std::string EscapeManifestPath(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '%') o += "%25"; else if (c == '\n') o += "%0A"; else if (c == '\r') o += "%0D"; else o += c;
    }
    return o;
}
inline std::string UnescapeManifestPath(const std::string& s) {
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            const std::string h = s.substr(i + 1, 2);
            if (h == "25") { o += '%'; i += 2; continue; }
            if (h == "0A") { o += '\n'; i += 2; continue; }
            if (h == "0D") { o += '\r'; i += 2; continue; }
        }
        o += s[i];
    }
    return o;
}

/// The date as UTC text: "2026-11-29T14:03:22Z" (`forName`: "2026-11-29 14-03-22", which every file system accepts).
inline std::string UtcText(std::time_t t, bool forName = false) {
    std::tm tmv{};
#if defined(_WIN32)
    if (gmtime_s(&tmv, &t) != 0) return {};
#else
    if (!gmtime_r(&t, &tmv)) return {};
#endif
    char b[32] = "";
    std::strftime(b, sizeof(b), forName ? "%Y-%m-%d %H-%M-%S" : "%Y-%m-%dT%H:%M:%SZ", &tmv);
    return b;
}

// ---- the manifest ------------------------------------------------------------------------------------------------------

struct BackupFile {
    std::string rel;              ///< project-relative, '/' separators
    std::uint64_t size = 0;
    std::string hash;             ///< BackupHash(version, original bytes)
};
struct BackupManifest {
    bool ok = false;
    int version = 2;              ///< 2: an upgrade backup; 1: an old full copy, or the tidy's backup
    std::string project, fromVersion, toVersion, made, mode;   ///< mode: "upgrade", "tidy", "backup" (an old "Open anyway" copy)
    int fromFormat = 0, toFormat = 0;   ///< project formats (version 2 only; 0 = not recorded)
    std::uint64_t files = 0, bytes = 0;
    std::vector<BackupFile> changed;      ///< the originals of the files the upgrade changed
    std::vector<std::string> created;     ///< files the upgrade made (a restore removes them)
    std::vector<std::string> steps;       ///< version 2: the format steps' one-line summaries
};

inline std::string ManifestText(const BackupManifest& m) {
    std::string t = std::string(m.version >= 2 ? kBackupMagic : kLegacyBackupMagic) + "\n";
    t += "project=" + m.project + "\n";
    t += "from=" + m.fromVersion + "\n";
    t += "to=" + m.toVersion + "\n";
    if (m.version >= 2) {
        t += "from_format=" + std::to_string(m.fromFormat) + "\n";
        t += "to_format=" + std::to_string(m.toFormat) + "\n";
    }
    t += "mode=" + m.mode + "\n";
    t += "made=" + m.made + "\n";
    t += "files=" + std::to_string(m.files) + "\n";
    t += "bytes=" + std::to_string(m.bytes) + "\n";
    for (const std::string& s : m.steps) t += "step=" + EscapeManifestPath(s) + "\n";
    for (const BackupFile& f : m.changed) t += "changed=" + std::to_string(f.size) + " " + f.hash + " " + EscapeManifestPath(f.rel) + "\n";
    for (const std::string& c : m.created) t += "created=" + EscapeManifestPath(c) + "\n";
    return t;
}

inline BackupManifest ParseManifest(const std::string& text) {
    BackupManifest m;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line)) return m;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line == kBackupMagic) m.version = 2;
    else if (line == kLegacyBackupMagic) m.version = 1;
    else return m;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "project") m.project = v;
        else if (k == "from") m.fromVersion = v;
        else if (k == "to") m.toVersion = v;
        else if (k == "from_format") m.fromFormat = okayver::ParseFormat(v);
        else if (k == "to_format") m.toFormat = okayver::ParseFormat(v);
        else if (k == "made") m.made = v;
        else if (k == "mode") m.mode = v;
        else if (k == "files") m.files = std::strtoull(v.c_str(), nullptr, 10);
        else if (k == "bytes") m.bytes = std::strtoull(v.c_str(), nullptr, 10);
        else if (k == "step") m.steps.push_back(UnescapeManifestPath(v));
        else if (k == "changed") {   // <size> <hash> <path>
            const std::size_t a = v.find(' '), b = a == std::string::npos ? a : v.find(' ', a + 1);
            if (b == std::string::npos) continue;
            BackupFile f;
            f.size = std::strtoull(v.substr(0, a).c_str(), nullptr, 10);
            f.hash = v.substr(a + 1, b - a - 1);
            for (char& c : f.hash) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            f.rel = UnescapeManifestPath(v.substr(b + 1));
            if (!f.rel.empty()) m.changed.push_back(f);
        } else if (k == "created") {
            if (!v.empty()) m.created.push_back(UnescapeManifestPath(v));
        }
    }
    m.ok = true;
    return m;
}

/// The manifest of the backup folder `dir`: okay_backup.txt, else an old full copy's .okay/upgrade_backup.txt. `ok` false
/// when it has neither (or they are not ours).
inline BackupManifest ReadBackupManifest(const fs::path& dir) {
    std::string text;
    if (okayproj::ReadText((dir / BackupManifestName()).string(), text)) {
        BackupManifest m = ParseManifest(text);
        if (m.ok && m.version >= 2) return m;
    }
    if (okayproj::ReadText((dir / LegacyManifestRel()).string(), text)) {
        BackupManifest m = ParseManifest(text);
        if (m.ok && m.version == 1) return m;
    }
    return {};
}
/// Where the backed-up files sit inside a backup folder: files/ for an upgrade backup, the folder itself for an old copy.
inline fs::path BackupFilesDir(const fs::path& dir, int manifestVersion) { return manifestVersion >= 2 ? dir / BackupFilesDirName() : dir; }

/// The folder name of a new upgrade backup: "2026-11-29 14-03-22 format 1 to 2".
inline std::string UpgradeBackupName(std::time_t when, int fromFormat, int toFormat) {
    return UtcText(when, true) + " format " + std::to_string(fromFormat) + " to " + std::to_string(toFormat);
}

// ---- listing -----------------------------------------------------------------------------------------------------------

struct BackupInfo {
    fs::path dir;
    std::string name;                 ///< the folder's name
    std::string fromVersion, toVersion, made, mode;
    int fromFormat = 0, toFormat = 0;
    int manifestVersion = 0;          ///< 2, 1, or 0 (not made by an editor: no manifest)
    std::uint64_t files = 0, bytes = 0;
    std::vector<std::string> changed, created;   ///< project-relative: files the upgrade changed, files it made
    std::vector<std::string> steps;   ///< what the upgrade changed, one plain line per format step
    bool legacy = false;              ///< a full copy next to the project, made by an editor before 2026-11-29 (or the tidy's)
    bool restorable = false;          ///< it has a manifest this editor reads, and something to put back
    bool deletable = false;           ///< it is a backup an editor made (never a folder someone named "(backup ...)" by hand)
};

namespace backupdetail {
inline bool EndsWith(const std::string& s, const std::string& end) { return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0; }
inline fs::path CleanRoot(const std::string& projectDir) {
    fs::path root = okayproj::Absolute(fs::path(projectDir)).lexically_normal();
    if (root.filename().empty()) root = root.parent_path();
    return root;
}
inline BackupInfo InfoFrom(const fs::path& dir, const BackupManifest& m, bool legacy) {
    BackupInfo b;
    b.dir = dir;
    b.name = dir.filename().string();
    b.legacy = legacy;
    b.manifestVersion = m.ok ? m.version : 0;
    b.fromVersion = m.fromVersion; b.toVersion = m.toVersion; b.made = m.made; b.mode = m.mode;
    b.fromFormat = m.fromFormat; b.toFormat = m.toFormat;
    b.files = m.files; b.bytes = m.bytes;
    for (const BackupFile& f : m.changed) b.changed.push_back(f.rel);
    b.created = m.created;
    b.steps = m.steps;
    b.deletable = m.ok;
    b.restorable = m.ok && m.mode != "backup" && (!m.changed.empty() || !m.created.empty());
    return b;
}
}  // namespace backupdetail

/// Every backup of the project in `projectDir`: first its upgrade backups (inside .okay/backups, oldest first), then the old
/// sibling full copies "<Name> (backup ...)" (by name). An unfinished one (".partial") is never listed.
inline std::vector<BackupInfo> ListBackups(const std::string& projectDir) {
    std::vector<BackupInfo> out;
    if (projectDir.empty()) return out;
    const fs::path root = backupdetail::CleanRoot(projectDir);
    std::error_code ec;
    for (fs::directory_iterator it(BackupsDir(root), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_directory(e2)) continue;
        const std::string nm = it->path().filename().string();
        if (backupdetail::EndsWith(nm, ".partial")) continue;
        const BackupManifest m = ReadBackupManifest(it->path());
        if (!m.ok || m.version < 2) continue;   // restore-N copies and anything else in there are not upgrade backups
        out.push_back(backupdetail::InfoFrom(it->path(), m, false));
    }
    std::sort(out.begin(), out.end(), [](const BackupInfo& a, const BackupInfo& b) { return a.name < b.name; });
    const std::size_t firstLegacy = out.size();
    const std::string prefix = root.filename().string() + " (backup";
    ec.clear();
    for (fs::directory_iterator it(root.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_directory(e2)) continue;
        const std::string nm = it->path().filename().string();
        if (nm.compare(0, prefix.size(), prefix) != 0 || backupdetail::EndsWith(nm, ".partial")) continue;
        out.push_back(backupdetail::InfoFrom(it->path(), ReadBackupManifest(it->path()), true));
    }
    std::sort(out.begin() + static_cast<std::ptrdiff_t>(firstLegacy), out.end(), [](const BackupInfo& a, const BackupInfo& b) { return a.name < b.name; });
    return out;
}

/// The bytes a backup folder takes on disk (every file under it). Stops counting after 200000 entries.
inline std::uint64_t BackupDiskSize(const fs::path& dir) {
    std::uint64_t total = 0, n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && n < 200000; it.increment(ec), ++n) {
        std::error_code e2;
        if (it->is_regular_file(e2)) { const std::uintmax_t s = it->file_size(e2); if (!e2) total += s; }
    }
    return total;
}

// ---- restore -----------------------------------------------------------------------------------------------------------

struct RestoreResult {
    bool ok = false;
    std::string error;
    std::string note;
    int restored = 0, removed = 0;
    std::string sideCopyDir;          ///< where the files that were replaced went: <project>/.okay/backups/restore-N
};

/// Put the files the upgrade changed back from `backup`, and take away the ones it made. Every backed-up file is checked
/// against its size and hash first; everything about to be replaced is first copied to <project>/.okay/backups/restore-N,
/// and a failure puts those back, so a restore is all or nothing. Stage name for the hook: "restore".
inline RestoreResult RestoreBackup(const BackupInfo& backup, const std::string& projectDir, const FailHook& fail = {}) {
    RestoreResult r;
    auto hook = [&](const std::string& what) { return fail && fail("restore", what); };
    const BackupManifest m = ReadBackupManifest(backup.dir);
    if (!m.ok) { r.error = "\"" + backup.dir.string() + "\" isn't a backup an editor made, so it can't be restored automatically. Its files are all there to copy by hand."; return r; }
    const fs::path root = fs::path(projectDir);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) { r.error = "The project folder isn't there."; return r; }
    if (m.mode == "backup") { r.error = "This backup was made before opening a newer project as it is. Nothing was rewritten, so there is nothing to restore."; return r; }
    const fs::path filesDir = BackupFilesDir(backup.dir, m.version);

    // 1. the backup itself must be whole
    std::vector<std::string> texts;
    for (const BackupFile& f : m.changed) {
        std::string t;
        if (!okayproj::ReadText((filesDir / fs::path(f.rel)).string(), t) || t.size() != f.size || BackupHash(m.version, t) != f.hash) {
            r.error = "The backup is damaged: \"" + f.rel + "\" is missing or doesn't match its checksum. Nothing was changed.";
            return r;
        }
        texts.push_back(std::move(t));
    }
    // 2. everything about to be replaced is kept first
    fs::path side = BackupsDir(root) / "restore-1";
    for (int n = 2; fs::exists(side, ec) && n < 1000; ++n) side = BackupsDir(root) / ("restore-" + std::to_string(n));
    r.sideCopyDir = side.string();
    std::set<std::string> hadBefore;
    auto saveSide = [&](const std::string& rel) {
        const fs::path target = root / fs::path(rel);
        if (!fs::exists(target, ec)) return true;
        if (hook(rel)) return false;
        std::error_code e2;
        fs::create_directories((side / fs::path(rel)).parent_path(), e2);
        okay::CopyFileOver(target, side / fs::path(rel), e2);
        if (e2) return false;
        hadBefore.insert(rel);
        return true;
    };
    for (const BackupFile& f : m.changed) if (!saveSide(f.rel)) { fs::remove_all(side, ec); r.error = "Couldn't keep a copy of \"" + f.rel + "\" before replacing it. Nothing was changed."; return r; }
    for (const std::string& c : m.created) if (!saveSide(c)) { fs::remove_all(side, ec); r.error = "Couldn't keep a copy of \"" + c + "\" before removing it. Nothing was changed."; return r; }

    // 3. put the files back; on a failure put the kept copies back
    std::vector<std::string> done;
    auto undo = [&]() {
        for (std::size_t i = done.size(); i-- > 0;) {
            const fs::path target = root / fs::path(done[i]);
            std::error_code e2;
            if (hadBefore.count(done[i])) okay::CopyFileOver(side / fs::path(done[i]), target, e2);   // plain copy_file fails over a file on Windows (MinGW)
            else fs::remove(target, e2);
        }
    };
    for (std::size_t i = 0; i < m.changed.size(); ++i) {
        const std::string& rel = m.changed[i].rel;
        const fs::path target = root / fs::path(rel);
        std::string err;
        fs::create_directories(target.parent_path(), ec);
        if (hook(rel) || !okayproj::WriteTextAtomic(target.string(), texts[i], &err)) {
            undo();
            fs::remove_all(side, ec);
            r.error = "Couldn't restore \"" + rel + "\"" + (err.empty() ? std::string(".") : ": " + err) + " The files were put back as they were before the restore.";
            return r;
        }
        done.push_back(rel);
        ++r.restored;
    }
    for (const std::string& rel : m.created) {
        const fs::path target = root / fs::path(rel);
        if (!fs::exists(target, ec)) continue;
        if (hook(rel)) { undo(); fs::remove_all(side, ec); r.error = "Couldn't remove \"" + rel + "\". The files were put back as they were before the restore."; return r; }
        fs::remove(target, ec);
        if (ec) { const std::string why = ec.message(); undo(); fs::remove_all(side, ec); r.error = "Couldn't remove \"" + rel + "\": " + why + ". The files were put back as they were before the restore."; return r; }
        done.push_back(rel);
        ++r.removed;
    }
    r.ok = true;
    r.note = "Put back " + std::to_string(r.restored) + (r.restored == 1 ? " file" : " files") +
             (r.removed ? " and removed " + std::to_string(r.removed) : std::string()) + ". The files that were replaced are kept in \"" + side.string() + "\".";
    return r;
}

// ---- delete (only on the person's yes) --------------------------------------------------------------------------------------

struct DeleteResult {
    bool ok = false;
    std::string error;
    std::uint64_t freed = 0;          ///< bytes the folder held
};

/// Delete one backup folder. Call it only after the person has said yes to a question that named the folder and its size.
/// Refused for anything that is not a backup an editor made of THIS project: an upgrade backup inside its .okay/backups
/// with okay_backup.txt, or a sibling "<Name> (backup ...)" folder with the old manifest. A folder someone named
/// "(backup ...)" by hand is never deleted from here.
inline DeleteResult DeleteBackup(const BackupInfo& backup, const std::string& projectDir) {
    DeleteResult r;
    const fs::path root = backupdetail::CleanRoot(projectDir);
    const fs::path dir = okayproj::Absolute(backup.dir).lexically_normal();
    const BackupManifest m = ReadBackupManifest(dir);
    const std::string name = dir.filename().string();
    const bool inside = dir.parent_path() == BackupsDir(root).lexically_normal() && m.ok && m.version >= 2;
    const std::string prefix = root.filename().string() + " (backup";
    const bool sibling = dir.parent_path() == root.parent_path() && name.compare(0, prefix.size(), prefix) == 0 && m.ok && m.version == 1;
    if (name.empty() || (!inside && !sibling)) {
        r.error = "\"" + dir.string() + "\" is not a backup an editor made of this project, so it is not deleted from here.";
        return r;
    }
    r.freed = BackupDiskSize(dir);
    std::error_code ec;
    fs::remove_all(dir, ec);
    if (ec || fs::exists(dir)) {
        r.error = "Couldn't delete all of \"" + dir.string() + "\"" + (ec ? ": " + ec.message() : std::string()) + ". What is left is still there.";
        return r;
    }
    r.ok = true;
    return r;
}

}  // namespace okayup
