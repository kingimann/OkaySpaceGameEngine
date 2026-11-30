// "Verify files": see InstallVerify.hpp for the rules. Written for this repository from our own updater's rules (UpdaterCore.hpp,
// VersionsManager.cpp) and the ZIP file format's published description (through the engine's own reader); no other project's code.
#include "InstallVerify.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <vector>

#include "AppRestart.hpp"      // okay::restart::SwapFile: move aside, swap in, put back on failure
#include "OfficialGame.hpp"    // the strict JSON reader, safe relative paths, the bundled SHA-256
#include "TestBuild.hpp"       // a test build (four numbers) lives under dev/
#include "../engine/src/Render/ZipLite.hpp"   // the engine's own ZIP reader (stored and deflate, capped); internal, so by its path

namespace okayverify {

namespace {

std::string Lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool IsHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!std::isxdigit((unsigned char)c)) return false;
    return true;
}

bool EndsWith(const std::string& s, const char* suffix) {
    const std::size_t n = std::char_traits<char>::length(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

std::string Plural(std::size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

fs::path Stage(const fs::path& p) { fs::path s = p; s += kStageSuffix; return s; }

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

bool ParseManifest(std::string_view textView, Expected& out, std::string& err) {
    namespace json = okayofficial::json;
    const std::string text(textView);
    auto fail = [&](const std::string& w) { err = w; return false; };
    if (text.size() > okayofficial::kMaxManifestBytes) return fail("the file list is too large");
    json::Value root;
    if (!json::Reader(text).Parse(root) || root.kind != json::Value::Object) return fail("the file list is not valid JSON");
    auto str = [&](const char* k) -> std::string {
        const json::Value* v = root.get(k);
        return v && v->kind == json::Value::String ? v->str : std::string();
    };
    const json::Value* schema = root.get("schema");
    if (!schema || schema->kind != json::Value::Number || schema->str != std::to_string(kManifestSchema))
        return fail("the file list has an unknown schema (this launcher reads schema " + std::to_string(kManifestSchema) + ")");
    Expected e;
    e.version = okayver::NormalizeVersion(str("version"));
    if (e.version.empty()) return fail("the file list names no valid version");
    e.package = str("package");
    if (!e.package.empty() && !okayversions::IsSafeFileName(e.package)) return fail("the file list names an unsafe package");
    e.packageRoot = str("packageRoot");
    if (!e.packageRoot.empty()) {
        std::string why;
        std::string trimmed = e.packageRoot;
        if (trimmed.back() == '/') trimmed.pop_back();
        if (!okayofficial::SafeRelPath(trimmed, &why)) return fail("the file list's package folder is unsafe (" + why + ")");
        e.packageRoot = trimmed + "/";
    }
    const json::Value* files = root.get("files");
    if (!files || files->kind != json::Value::Array || files->arr.empty()) return fail("the file list lists no files");
    if (files->arr.size() > okayofficial::kMaxFiles) return fail("the file list lists too many files");
    std::set<std::string> seen;   // lower-cased: Windows paths are case-insensitive
    for (const json::Value& fv : files->arr) {
        if (fv.kind != json::Value::Object) return fail("the file list has a bad entry");
        ExpectedFile f;
        const json::Value* p = fv.get("path");
        const json::Value* h = fv.get("sha256");
        if (!p || p->kind != json::Value::String) return fail("the file list has an entry without a path");
        f.path = p->str;
        std::string why;
        if (!okayofficial::SafeRelPath(f.path, &why)) return fail("the file list has an unsafe path (" + why + ")");
        if (!okayofficial::ParseSize(fv.get("size"), f.size) || f.size > okayofficial::kMaxFileBytes) return fail("bad size for " + f.path);
        if (!h || h->kind != json::Value::String || !IsHex64(h->str)) return fail("bad SHA-256 for " + f.path);
        f.sha256 = Lower(h->str);
        if (const json::Value* s = fv.get("source"); s && s->kind == json::Value::String && !s->str.empty()) {
            if (!okayversions::IsSafeFileName(s->str)) return fail("bad source name for " + f.path);
            f.source = s->str;
        }
        f.part = Lower(f.path).rfind("tools/", 0) == 0 ? "editor" : "launcher";
        if (const json::Value* pt = fv.get("part"); pt && pt->kind == json::Value::String && (pt->str == "editor" || pt->str == "launcher"))
            f.part = pt->str;
        if (!seen.insert(Lower(f.path)).second) return fail("the file list names " + f.path + " twice");
        if (IsUserData(f.path)) { ++e.ignored; continue; }   // never written, whatever the list says
        e.files.push_back(std::move(f));
    }
    for (const ExpectedFile& f : e.files)   // a file can't also be a folder another file lives in
        for (std::size_t s = f.path.find('/'); s != std::string::npos; s = f.path.find('/', s + 1))
            if (seen.count(Lower(f.path.substr(0, s)))) return fail("the file list has " + f.path + " inside a file");
    if (e.files.empty()) return fail("the file list names no install files");
    e.full = true;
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
    if (fs::is_regular_file(root / okayver::ToolsDirName() / name, ec)) return tools;
    if (fs::is_regular_file(root / name, ec)) return name;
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
    e.note = why.empty() ? "This version was published without a list of every file; reinstall it to check the rest."
                         : "The list of every file could not be used: " + why + ". Reinstall it to check the rest.";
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
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    okay::account::detail::Sha256 h;
    std::vector<char> buf(1 << 18);
    std::uint64_t done = 0;
    while (in) {
        if (cancelled && cancelled()) return false;
        in.read(buf.data(), (std::streamsize)buf.size());
        const std::streamsize n = in.gcount();
        if (n > 0) {
            h.Update(reinterpret_cast<const std::uint8_t*>(buf.data()), (std::size_t)n);
            done += (std::uint64_t)n;
            if (onBytes) onBytes(done);
        }
    }
    if (in.bad()) return false;
    const auto d = h.Digest();
    sha256 = okay::account::detail::ToHex(d.data(), d.size());
    return true;
}

Report Scan(const fs::path& root, const Expected& expected, const ScanIO& io) {
    Report r;
    r.version = expected.version;
    r.full = expected.full;
    r.note = expected.note;
    const HashFn hash = io.hash ? io.hash : HashFn(&HashFile);
    std::uint64_t total = 0;
    for (const ExpectedFile& f : expected.files) total += f.size;
    ScanProgress pr;
    pr.count = expected.files.size();
    pr.totalBytes = total;
    std::set<std::string> listed;
    std::set<std::string> dirs;   // folders that hold listed files (relative, lower-cased; "" = the install folder itself)
    for (const ExpectedFile& f : expected.files) {
        listed.insert(Lower(f.path));
        const std::size_t s = f.path.rfind('/');
        dirs.insert(s == std::string::npos ? std::string() : f.path.substr(0, s));
    }
    for (std::size_t i = 0; i < expected.files.size(); ++i) {
        if (io.cancelled && io.cancelled()) { r.cancelled = true; return r; }
        const ExpectedFile& f = expected.files[i];
        pr.index = i;
        pr.path = f.path;
        if (io.progress) io.progress(pr);
        ++r.checked;
        const fs::path full = okayofficial::ResolveInside(root, f.path);
        std::error_code ec;
        FileCheck c;
        c.index = i;
        if (full.empty()) { c.state = State::Unreadable; c.detail = "its path leads outside the install folder"; r.bad.push_back(c); continue; }
        if (!fs::exists(full, ec)) { c.state = State::Missing; r.bad.push_back(c); pr.doneBytes += f.size; continue; }
        if (!fs::is_regular_file(full, ec)) { c.state = State::Changed; c.detail = "a folder or something else is there instead of the file"; r.bad.push_back(c); continue; }
        const std::uint64_t size = (std::uint64_t)fs::file_size(full, ec);
        if (ec) { c.state = State::Unreadable; c.detail = ec.message(); r.bad.push_back(c); continue; }
        if (size != f.size) {
            c.state = State::Changed;
            c.detail = okayversions::HumanSize(size) + ", expected " + okayversions::HumanSize(f.size);
            r.bad.push_back(c);
            pr.doneBytes += f.size;
            continue;
        }
        std::string got;
        const std::uint64_t before = pr.doneBytes;
        const bool read = hash(full, got, io.cancelled, [&](std::uint64_t n) {
            pr.doneBytes = before + n;
            if (io.progress) io.progress(pr);
        });
        pr.doneBytes = before + f.size;
        if (io.cancelled && io.cancelled()) { r.cancelled = true; --r.checked; return r; }
        r.bytes += f.size;
        if (!read) { c.state = State::Unreadable; c.detail = "it is locked or in use"; r.bad.push_back(c); continue; }
        if (Lower(got) != f.sha256) { c.state = State::Changed; c.detail = "its contents differ from the release"; r.bad.push_back(c); continue; }
        ++r.ok;
    }
    // Extra files: only in folders that hold listed files, one level (never a whole tree, never user data), and only against a full list.
    // Our own repair leftovers go.
    for (const std::string& d : dirs) {
        std::error_code ec;
        const fs::path dir = d.empty() ? root : okayofficial::ResolveInside(root, d);
        if (dir.empty()) continue;
        std::vector<std::string> names;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (!it->is_regular_file(e2)) continue;
            names.push_back(it->path().filename().u8string());
            if (names.size() > 20000) break;
        }
        std::sort(names.begin(), names.end());
        for (const std::string& n : names) {
            const std::string rel = d.empty() ? n : d + "/" + n;
            if (listed.count(Lower(rel)) || IsUserData(rel)) continue;
            if (EndsWith(n, kStageSuffix) && listed.count(Lower(rel.substr(0, rel.size() - std::char_traits<char>::length(kStageSuffix))))) {
                std::error_code e3;
                fs::remove(dir / fs::u8path(n), e3);
                if (!e3) { r.leftovers.push_back(rel); continue; }
            }
            if (expected.full) r.extra.push_back(rel);   // (a list of the programs only says nothing about the other files)
        }
    }
    return r;
}

// ---- repairing ----------------------------------------------------------------------------------------------------------------------

RepairResult Repair(const fs::path& root, const Expected& expected, const Report& report, const RepairIO& io) {
    RepairResult rr;
    for (std::size_t k = 0; k < report.bad.size(); ++k) {
        if (io.cancelled && io.cancelled()) { rr.cancelled = true; rr.notTried = report.bad.size() - k; return rr; }
        const FileCheck& c = report.bad[k];
        if (c.index >= expected.files.size()) continue;
        const ExpectedFile& f = expected.files[c.index];
        RepairProgress pr;
        pr.index = k;
        pr.count = report.bad.size();
        pr.path = f.path;
        pr.fileTotal = f.size;
        if (io.progress) io.progress(pr);
        auto failed = [&](const std::string& why) { rr.failed.push_back({f.path, why}); };
        if (IsUserData(f.path)) { failed("it is user data, which a repair never touches"); continue; }
        const fs::path dest = okayofficial::ResolveInside(root, f.path);
        if (dest.empty()) { failed("its path leads outside the install folder"); continue; }
        if (io.inUse && io.inUse(f)) { failed("the program is running: close it, then repair again"); continue; }
        if (!io.fetch) { failed("there is nowhere to download it from"); continue; }
        std::error_code ec;
        fs::create_directories(dest.parent_path(), ec);
        const fs::path staged = Stage(dest);
        fs::remove(staged, ec);
        std::string err;
        if (!io.fetch(f, staged, err)) {
            fs::remove(staged, ec);
            if (io.cancelled && io.cancelled()) { rr.cancelled = true; rr.notTried = report.bad.size() - k; return rr; }
            failed("could not download it" + (err.empty() ? std::string() : " (" + err + ")"));
            continue;
        }
        // The download must be exactly the published file before anything is replaced.
        const std::string why = okayversions::VerifyFile(staged, f.size, f.sha256);
        if (!why.empty()) {
            fs::remove(staged, ec);
            failed("the download is not the published file (" + why + "); the installed file was left as it was");
            continue;
        }
        // A read-only file (an unzip tool or a backup program set it) is made writable first, so it can be moved aside and replaced.
        if (fs::exists(dest, ec)) fs::permissions(dest, fs::perms::owner_write, fs::perm_options::add, ec);
        fs::path backup = io.backupFor ? io.backupFor(dest) : fs::path();
        if (backup.empty()) { backup = dest; backup += kBackupSuffix; }
        const bool keep = io.keepBackup && io.keepBackup(dest);
        const okay::restart::SwapResult sw = okay::restart::SwapFile(dest, staged, backup, 0, keep);
        if (!sw.ok) {
            fs::remove(staged, ec);
            failed("could not replace it (" + sw.error + "); is it open in another program?");
            continue;
        }
        if (!keep) fs::remove(backup, ec);
        rr.repaired.push_back(f.path);
    }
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

std::string ScanSummary(const Report& r) {
    std::string s;
    if (r.cancelled) s = "Stopped after " + Plural(r.checked, "file", "files") + "; nothing was changed.";
    else if (r.bad.empty()) s = r.ok == 1 ? "The 1 file is OK." : "All " + std::to_string(r.ok) + " files OK.";
    else s = std::to_string(r.bad.size()) + " of " + std::to_string(r.checked) + (r.checked == 1 ? " file is" : " files are") + " missing or damaged.";
    if (!r.extra.empty()) s += " " + Plural(r.extra.size(), "extra file is", "extra files are") + " there that the release does not have (left alone).";
    if (!r.full) s += " Full check not available for this version: only its programs were checked." +
                      std::string(r.note.empty() ? "" : " " + r.note);
    return s;
}

std::string RepairSummary(const Report& r, const RepairResult& rr) {
    const std::size_t n = rr.repaired.size();
    std::string s;
    if (rr.failed.empty() && !rr.cancelled && rr.notTried == 0)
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
