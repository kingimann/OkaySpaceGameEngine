// "Verify files": see InstallVerify.hpp for the rules. Written for this repository from our own updater's rules (UpdaterCore.hpp,
// VersionsManager.cpp) and the ZIP file format's published description (through the engine's own reader); no other project's code.
// The per-file list is read, the files checked and the bad ones repaired by OkayInstaller's core (installer/core, Manifest.hpp and
// Verify.hpp, docs/engine/okayinstaller_plan.md follow-ups 2 and 3): this file keeps the launcher's own rules (what is user data,
// where a program lives, what to check against, the words) and converts between the two.
#include "InstallVerify.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <vector>

#include "OfficialGame.hpp"    // safe relative paths (programs from versions.json), lower-casing
#include "TestBuild.hpp"       // a test build (four numbers) lives under dev/
#include "LongPathForm.hpp"   // SysPath / MakeDirs: install folders over 260 characters on Windows (stage 8)
#include "../engine/src/Render/ZipLite.hpp"   // the engine's own ZIP reader (stored and deflate, capped); internal, so by its path
#include "okayinstall/Manifest.hpp"   // the core's reader of install-manifest.json (schema 1 as it is)
#include "okayinstall/Verify.hpp"     // the core's check and its journaled repair

namespace okayverify {

namespace {

using okayofficial::Lower;   // (one lower-casing for the list's paths, the same the official game's manifest uses)

bool IsHex64(const std::string& s) { return s.size() == 64 && s.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos; }

bool EndsWith(const std::string& s, const char* suffix) {
    const std::size_t n = std::char_traits<char>::length(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

std::string Plural(std::size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// The programs a versions.json entry can list, in the order they are checked (the launcher first).
std::vector<std::string> ProgramNames() {
    std::vector<std::string> v{"OkaySpace.exe"};
    for (okayversions::Asset a : okayversions::kReleaseAssets) v.push_back(okayversions::IndexName(a));
    return v;
}

}  // namespace

// ---- user data ----------------------------------------------------------------------------------------------------------------------

bool IsUserData(std::string_view relView) {
    const std::string rel = Lower(std::string(relView));
    if (rel.empty()) return true;
    const std::size_t slash = rel.find('/');
    const std::string first = rel.substr(0, slash);
    // Folders the launcher and the editor keep people's things in, and editor versions (checked on their own, never by the main install).
    static const char* kFolders[] = {"versions", "games", "projects", "saves", "savegames", "logs", "crashes", "crashdumps",
                                     "screenshots", "cache", "downloads", "backups", "mods"};
    if (slash != std::string::npos)
        for (const char* f : kFolders) if (first == f) return true;
    if (first.empty() || first[0] == '.') return true;          // .okayofficial and every other dot-folder or dot-file at the top
    for (std::size_t s = rel.find('/'); s != std::string::npos; s = rel.find('/', s + 1))
        if (s + 1 < rel.size() && rel[s + 1] == '.') return true;   // a dot-folder or dot-file anywhere
    // Settings, logs and local databases, wherever they are (launcher.cfg, news.cfg, the editor's ini files, okay_update.log).
    for (const char* ext : {".cfg", ".ini", ".log", ".db", ".sqlite", ".sav"})
        if (EndsWith(rel, ext)) return true;
    return false;
}

// ---- the per-file list --------------------------------------------------------------------------------------------------------------

bool ParseManifest(std::string_view text, Expected& out, std::string& err) {
    // The core reads and checks it (JSON, safe paths, sizes, SHA-256, no name twice without case, no file inside a file).
    okayinstall::Manifest m;
    std::string why;
    if (!okayinstall::ParseManifest(text, m, why)) {
        err = text.empty() || text.find('{') == std::string_view::npos ? "the file list is not valid JSON" : "the file list was refused: " + why;
        return false;
    }
    if (m.schema != kManifestSchema)
        { err = "the file list has an unknown schema (this launcher reads schema " + std::to_string(kManifestSchema) + ")"; return false; }
    Expected e;
    e.version = okayver::NormalizeVersion(m.version);
    if (e.version.empty()) { err = "the file list names no valid version"; return false; }
    if (!m.package.empty() && !okayversions::IsSafeFileName(m.package)) { err = "the file list names an unsafe package"; return false; }
    e.package = m.package;
    if (!m.packageRoot.empty()) {
        std::string trimmed = m.packageRoot;
        if (trimmed.back() == '/') trimmed.pop_back();
        if (!okayinstall::IsSafeRelative(trimmed, &why)) { err = "the file list's package folder is unsafe (" + why + ")"; return false; }
        e.packageRoot = trimmed + "/";
    }
    if (m.files.empty()) { err = "the file list lists no files"; return false; }
    for (const okayinstall::FileEntry& f : m.files) {
        if (!f.source.empty() && !okayversions::IsSafeFileName(f.source)) { err = "bad source name for " + f.path; return false; }
        if (IsUserData(f.path)) { ++e.ignored; continue; }   // never written, whatever the list says
        ExpectedFile x;
        x.path = f.path;
        x.size = f.size;
        x.sha256 = f.sha256;
        x.source = f.source;
        x.part = f.component;   // "editor" (Tools/) or "launcher": the core applies the script's rule
        e.files.push_back(std::move(x));
    }
    if (e.files.empty()) { err = "the file list names no install files"; return false; }
    e.full = true;
    out = std::move(e);
    return true;
}

bool FromRecord(const fs::path& root, Expected& out, std::string& err) {
    okayinstall::Record rec;
    if (!okayinstall::ReadRecordAt(root, rec, err)) return false;
    Expected e;
    e.version = okayver::NormalizeVersion(rec.manifest.version);
    e.full = true;
    for (const okayinstall::FileEntry& f : rec.manifest.files) {
        if (IsUserData(f.path)) { ++e.ignored; continue; }
        ExpectedFile x;
        x.path = f.path;
        x.size = f.size;
        x.sha256 = f.sha256;
        x.source = okayversions::IsSafeFileName(f.source) ? f.source : std::string();
        x.part = Lower(f.path).rfind("tools/", 0) == 0 ? "editor" : "launcher";
        e.files.push_back(std::move(x));
    }
    if (e.version.empty() || e.files.empty()) { err = "the install record lists no files"; return false; }
    out = std::move(e);
    return true;
}

Expected FromIndexEntry(const okayversions::Entry& entry, const std::function<std::string(const std::string& name)>& place) {
    Expected e;
    e.version = entry.version;
    e.full = false;
    for (const std::string& name : ProgramNames()) {
        const auto it = entry.files.find(name);
        if (it == entry.files.end() || !IsHex64(it->second.sha256) || it->second.size == 0) continue;
        const std::string rel = place ? place(name) : std::string();
        if (rel.empty() || !okayofficial::SafeRelPath(rel) || IsUserData(rel)) continue;
        ExpectedFile f;
        f.path = rel;
        f.size = it->second.size;
        f.sha256 = it->second.sha256;
        f.source = name;
        f.part = Lower(rel).rfind("tools/", 0) == 0 ? "editor" : "launcher";
        e.files.push_back(std::move(f));
    }
    return e;
}

std::string MainInstallPlace(const fs::path& root, const std::string& name) {
    if (name == "OkaySpace.exe") return name;
    std::error_code ec;
    const std::string tools = std::string(okayver::ToolsDirName()) + "/" + name;
    if (fs::is_regular_file(okaylongpath::SysPath(root / okayver::ToolsDirName() / name), ec)) return tools;
    if (fs::is_regular_file(okaylongpath::SysPath(root / name), ec)) return name;
    return tools;
}

std::string SideBySidePlace(const std::string& name) {
    for (okayversions::Asset a : okayversions::kReleaseAssets)
        if (name == okayversions::IndexName(a)) return std::string(okayver::ToolsDirName()) + "/" + okayversions::DiskName(a);
    return {};
}

std::string CheckAgainstIndex(const Expected& manifest, const okayversions::Entry& entry) {
    if (!manifest.version.empty() && okayver::NormalizeVersion(entry.version) != manifest.version)
        return "the file list is for v" + manifest.version + ", not v" + entry.version;
    for (const ExpectedFile& f : manifest.files) {
        if (f.source.empty()) continue;
        const auto it = entry.files.find(f.source);
        if (it == entry.files.end()) continue;   // (a program versions.json does not list is checked by the list alone)
        if (it->second.sha256 != f.sha256 || it->second.size != f.size)
            return "the file list and versions.json disagree about " + f.source;
    }
    return {};
}

Expected ChooseExpected(const okayversions::Entry& entry, bool sideBySide, const fs::path& root, const std::string* manifestText,
                        const std::string& manifestProblem) {
    if (sideBySide) {
        // Installed by the Versions page through the core: its record lists every file it put there. Used when it is the same version
        // with the same programs versions.json lists (a record that disagrees with the signed index is not trusted).
        Expected rec;
        std::string why;
        if (FromRecord(root, rec, why) && CheckAgainstIndex(rec, entry).empty()) return rec;
        Expected e = FromIndexEntry(entry, &SideBySidePlace);
        e.full = !e.files.empty();   // (the folder holds only these programs: this is its whole check)
        return e;
    }
    std::string why = manifestProblem;
    if (manifestText) {
        Expected m;
        std::string err;
        if (!ParseManifest(*manifestText, m, err)) why = "its file list could not be read (" + err + ")";
        else if (const std::string bad = CheckAgainstIndex(m, entry); !bad.empty()) why = "its file list was refused (" + bad + ")";
        else return m;
    }
    Expected e = FromIndexEntry(entry, [&](const std::string& name) { return MainInstallPlace(root, name); });
    e.note = why.empty() ? "This version was published without a list of every file."
                         : "The list of every file could not be used: " + why + ".";
    return e;
}

std::string FileUrl(const std::string& bucketBase, const std::string& bucketPath, const std::string& version, const std::string& file) {
    if (bucketBase.empty() || !okayversions::IsSafeFileName(file) || okayver::NormalizeVersion(version).empty()) return {};
    std::string base = bucketBase;
    if (base.back() != '/') base += '/';
    if (okay::testbuild::IsTestVersion(version)) base += std::string(okay::testbuild::kArea) + "/";
    const std::string url = base + okayversions::ExpandTemplate(bucketPath.empty() ? std::string("v{version}/{file}") : bucketPath,
                                                                okayver::NormalizeVersion(version), file);
    return okayversions::IsAcceptableUrl(url) ? url : std::string();
}

std::string InstallerUrl(const okayversions::Entry& entry, bool sideBySide, const std::string& bucketBase, const std::string& bucketPath) {
    if (sideBySide || !entry.inBucket) return {};
    const auto it = entry.files.find(kInstallerName);
    if (it == entry.files.end() || it->second.size == 0 || it->second.sha256.size() != 64) return {};
    return FileUrl(bucketBase, bucketPath, entry.version, kInstallerName);
}

// ---- scanning -----------------------------------------------------------------------------------------------------------------------

const char* StateWord(State s) {
    switch (s) {
        case State::Ok: return "OK";
        case State::Missing: return "missing";
        case State::Changed: return "changed";
        case State::Unreadable: return "could not be read";
    }
    return "";
}

bool HashFile(const fs::path& file, std::string& sha256, const std::function<bool()>& cancelled,
              const std::function<void(std::uint64_t)>& onBytes) {
    return okayinstall::HashFile(file, sha256, cancelled, onBytes);
}

namespace {

// The list in the core's terms (the part is the component).
std::vector<okayinstall::FileEntry> CoreFiles(const Expected& e) {
    std::vector<okayinstall::FileEntry> out;
    out.reserve(e.files.size());
    for (const ExpectedFile& f : e.files) {
        okayinstall::FileEntry c;
        c.path = f.path;
        c.size = f.size;
        c.sha256 = f.sha256;
        c.component = f.part;
        c.source = f.source;
        out.push_back(std::move(c));
    }
    return out;
}

State FromCore(okayinstall::FileState s) {
    switch (s) {
        case okayinstall::FileState::Ok: return State::Ok;
        case okayinstall::FileState::Missing: return State::Missing;
        case okayinstall::FileState::Changed: return State::Changed;
        case okayinstall::FileState::Unreadable: return State::Unreadable;
    }
    return State::Unreadable;
}

bool IsUserDataView(std::string_view rel) { return IsUserData(rel); }

}  // namespace

Report Scan(const fs::path& root, const Expected& expected, const ScanIO& io) {
    okayinstall::CheckOptions opt;
    opt.cancelled = io.cancelled;
    if (io.progress)
        opt.progress = [&io](const okayinstall::CheckProgress& p) {
            ScanProgress sp;
            sp.index = p.index;
            sp.count = p.count;
            sp.doneBytes = p.doneBytes;
            sp.totalBytes = p.totalBytes;
            sp.path = p.path;
            io.progress(sp);
        };
    if (io.hash) opt.hash = io.hash;
    opt.listExtra = expected.full;   // (a list of the programs only says nothing about the other files)
    opt.skipExtra = &IsUserDataView;
    opt.leftoverSuffix = kStageSuffix;
    const okayinstall::CheckReport c = okayinstall::CheckFiles(root, CoreFiles(expected), opt);
    Report r;
    r.version = expected.version;
    r.full = expected.full;
    r.note = expected.note;
    r.cancelled = c.cancelled;
    r.checked = c.checked;
    r.ok = c.ok;
    for (const okayinstall::FileCheck& b : c.bad) r.bad.push_back({b.index, FromCore(b.state), b.detail});
    r.extra = c.extra;
    r.leftovers = c.leftovers;
    r.bytes = c.bytes;
    return r;
}

// ---- repairing ----------------------------------------------------------------------------------------------------------------------

RepairResult Repair(const fs::path& root, const Expected& expected, const Report& report, const RepairIO& io) {
    const std::vector<okayinstall::FileEntry> files = CoreFiles(expected);
    std::vector<std::size_t> which;
    for (const FileCheck& c : report.bad)
        if (c.index < expected.files.size()) which.push_back(c.index);
    auto byPath = [&expected](const std::string& path) -> const ExpectedFile& {
        for (const ExpectedFile& f : expected.files) if (f.path == path) return f;
        return expected.files.front();   // (never: every path the core asks about came from this list)
    };
    okayinstall::FileRepairOptions opt;
    if (io.fetch)
        opt.payload.fetch = [&](const okayinstall::FileEntry& f, const fs::path& dest, std::string& err) { return io.fetch(byPath(f.path), dest, err); };
    opt.stageSuffix = kStageSuffix;
    opt.cancelled = io.cancelled;
    if (io.progress)
        opt.progress = [&io](std::size_t k, std::size_t count, const okayinstall::FileEntry& f) {
            RepairProgress pr;
            pr.index = k;
            pr.count = count;
            pr.path = f.path;
            pr.fileTotal = f.size;
            io.progress(pr);
        };
    if (io.inUse) opt.inUse = [&](const okayinstall::FileEntry& f) { return io.inUse(byPath(f.path)); };
    opt.refused = &IsUserDataView;
    // The running launcher: its old file is kept (Windows cannot delete it until it exits; the restart cleans it up).
    opt.keepOldAt = [&io](const fs::path& target) {
        if (!io.keepBackup || !io.keepBackup(target)) return fs::path();
        fs::path backup = io.backupFor ? io.backupFor(target) : fs::path();
        if (backup.empty()) { backup = target; backup += kBackupSuffix; }
        return backup;
    };
    const okayinstall::FileRepairResult fr = okayinstall::RepairFiles(root, files, which, opt);
    RepairResult rr;
    rr.repaired = fr.repaired;
    rr.failed = fr.failed;
    rr.cancelled = fr.cancelled;
    rr.notTried = fr.notTried;
    return rr;
}

// ---- the release zip ----------------------------------------------------------------------------------------------------------------

bool ExtractFromZip(const std::string& zipBytes, const std::string& entry, std::string& out, std::string& error) {
    okay::detail::zip::Archive a;
    a.lim.maxArchiveBytes = 1024u * 1024u * 1024u;   // a whole release (the programs are most of it)
    a.lim.maxEntryBytes = 512u * 1024u * 1024u;
    a.lim.maxTotalBytes = 1024u * 1024u * 1024u;
    if (!a.Open(zipBytes)) { error = a.err; return false; }
    int i = -1;
    for (std::size_t k = 0; k < a.entries.size(); ++k) if (a.entries[k].name == entry) { i = (int)k; break; }   // exact: names are paths
    if (i < 0) { error = "the release zip has no " + entry; return false; }
    if (!a.Extract(i, out)) { error = a.err; return false; }
    return true;
}

// ---- words --------------------------------------------------------------------------------------------------------------------------

// ---- what the page says about a finished check ---------------------------------------------------------------------------------------

namespace {
bool Repairable(const Expected& e, const ExpectedFile& f) { return !f.source.empty() || !e.package.empty(); }
std::string CountParts(std::size_t missing, std::size_t changed, std::size_t unreadable) {
    std::string s;
    auto add = [&](std::size_t n, const char* what) { if (n) s += (s.empty() ? "" : ", ") + std::to_string(n) + " " + what; };
    add(missing, "missing");
    add(changed, "changed");
    add(unreadable, "could not be read");
    return s;
}
std::string UncheckedSentence(const Report& r) {
    return "The other files of this install (examples, starter assets, fonts) could not be checked." + (r.note.empty() ? std::string() : " " + r.note);
}
}  // namespace

ResultView DescribeScan(const Expected& e, const Report& r, std::size_t maxLines) {
    ResultView v;
    for (const FileCheck& c : r.bad) {
        if (c.state == State::Missing) ++v.missing;
        else if (c.state == State::Unreadable) ++v.unreadable;
        else ++v.changed;
    }
    if (r.cancelled) {
        v.tone = Tone::Stopped;
        v.headline = "Stopped after " + Plural(r.checked, "file", "files") + "; nothing was changed.";
        return v;
    }
    if (!r.full) v.unchecked = UncheckedSentence(r);
    if (r.bad.empty()) {
        if (r.full) {
            v.tone = Tone::Good;
            v.headline = r.ok == 1 ? "The 1 file is OK." : "All " + std::to_string(r.ok) + " files are OK.";
        } else {
            v.tone = Tone::Partial;
            v.headline = r.ok == 1 ? "The 1 program is OK." : "The " + std::to_string(r.ok) + " programs are OK.";
            bool all = r.ok > 0;
            for (const ExpectedFile& f : e.files) if (f.source.empty()) all = false;
            v.offerRedownload = all;
            if (all) v.redownloadLabel = r.ok == 1 ? "Download the program again" : "Download the " + std::to_string(r.ok) + " programs again";
        }
        return v;
    }
    v.tone = Tone::Bad;
    v.headline = std::to_string(r.bad.size()) + " of " + std::to_string(r.checked) + (r.checked == 1 ? " file needs" : " files need") + " repair: " +
                 CountParts(v.missing, v.changed, v.unreadable) + ".";
    std::size_t fixable = 0;
    for (const FileCheck& c : r.bad) {
        if (c.index >= e.files.size()) continue;
        const ExpectedFile& f = e.files[c.index];
        const bool can = Repairable(e, f);
        if (can) ++fixable;
        if (v.lines.size() >= maxLines) continue;
        std::string l = f.path + ": " + StateWord(c.state) + (c.detail.empty() ? std::string() : " (" + c.detail + ")") + ". ";
        if (c.state == State::Unreadable) l += "Another program may be using it. ";
        l += can ? "Repair downloads it again." : "It can't be repaired on its own: this version has no separate download for it.";
        v.lines.push_back(std::move(l));
    }
    if (r.bad.size() > maxLines) v.lines.push_back("... and " + std::to_string(r.bad.size() - maxLines) + " more (see okay_update.log)");
    v.canRepair = fixable > 0;
    if (v.canRepair) v.repairLabel = "Repair " + Plural(fixable, "file", "files");
    return v;
}

Report AllAsBad(const Expected& e, const Report& r) {
    Report out = r;
    out.bad.clear();
    out.ok = 0;
    for (std::size_t i = 0; i < e.files.size(); ++i) out.bad.push_back({i, State::Changed, "downloaded again on request"});
    return out;
}

bool NeedsReinstall(const Expected& expected, const Report& report) {
    if (report.cancelled) return false;
    for (const FileCheck& c : report.bad)
        if (c.index < expected.files.size() && expected.files[c.index].source.empty() && expected.package.empty()) return true;
    return false;
}

std::string ScanSummary(const Report& r) {
    std::size_t missing = 0, changed = 0, unreadable = 0;
    for (const FileCheck& c : r.bad) (c.state == State::Missing ? missing : c.state == State::Unreadable ? unreadable : changed) += 1;
    std::string s;
    if (r.cancelled) s = "Stopped after " + Plural(r.checked, "file", "files") + "; nothing was changed.";
    else if (r.bad.empty() && !r.full) s = (r.ok == 1 ? std::string("The 1 program is OK.") : "The " + std::to_string(r.ok) + " programs are OK.") +
                                          " The other files of this install could not be checked." + (r.note.empty() ? std::string() : " " + r.note);
    else if (r.bad.empty()) s = r.ok == 1 ? "The 1 file is OK." : "All " + std::to_string(r.ok) + " files OK.";
    else s = std::to_string(r.bad.size()) + " of " + std::to_string(r.checked) + (r.checked == 1 ? " file needs" : " files need") + " repair: " +
             CountParts(missing, changed, unreadable) + ".";
    if (!r.extra.empty()) s += " " + Plural(r.extra.size(), "extra file is", "extra files are") + " there that the release does not have (left alone).";
    if (!r.full && !r.bad.empty() && !r.cancelled) s += " Only the programs were checked." + std::string(r.note.empty() ? "" : " " + r.note);
    return s;
}

std::string RepairSummary(const Report& r, const RepairResult& rr, const Report* recheck) {
    const std::size_t n = rr.repaired.size();
    std::string s;
    if (rr.failed.empty() && !rr.cancelled && rr.notTried == 0 && recheck)
        s = n == 1 ? "1 file was repaired." : std::to_string(n) + " files were repaired.";
    else if (rr.failed.empty() && !rr.cancelled && rr.notTried == 0)
        s = n == 1 ? "1 file was damaged and has been repaired." : std::to_string(n) + " files were damaged and have been repaired.";
    else {
        s = std::to_string(n) + " of " + std::to_string(r.bad.size()) + " damaged " + (r.bad.size() == 1 ? "file was" : "files were") + " repaired";
        if (!rr.failed.empty()) {
            s += "; " + std::to_string(rr.failed.size()) + " could not be: " + rr.failed.front().first + " " + rr.failed.front().second;
            if (rr.failed.size() > 1) s += " (and " + Plural(rr.failed.size() - 1, "more", "more") + ", see okay_update.log)";
        }
        if (rr.cancelled) s += "; stopped before " + Plural(rr.notTried, "file", "files");
        s += ".";
    }
    if (recheck && !recheck->cancelled) {
        if (recheck->bad.empty())
            s += recheck->full ? (recheck->ok == 1 ? " Checked again: the 1 file is OK." : " Checked again: all " + std::to_string(recheck->ok) + " files are OK.")
                               : " Checked again: the " + Plural(recheck->ok, "program is", "programs are") + " OK.";
        else
            s += " Checked again: " + Plural(recheck->bad.size(), "file still needs", "files still need") + " repair.";
    }
    return s;
}

std::vector<std::string> DetailLines(const Expected& e, const Report& r, std::size_t max) {
    std::vector<std::string> out;
    for (const FileCheck& c : r.bad) {
        if (out.size() >= max) { out.push_back("... and " + std::to_string(r.bad.size() - max) + " more"); break; }
        if (c.index >= e.files.size()) continue;
        out.push_back(e.files[c.index].path + ": " + StateWord(c.state) + (c.detail.empty() ? std::string() : " (" + c.detail + ")"));
    }
    return out;
}

}  // namespace okayverify
