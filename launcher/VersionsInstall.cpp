// The installed-versions store (VersionsManager.hpp "the store" and "keeping the current editor"): installing an editor version under
// Versions/<v>, keeping the current one when the launcher updates, listing, removing and pruning them. Moved out of VersionsManager.cpp when
// installing went onto OkayInstaller's core (docs/engine/okayinstaller_plan.md, follow-up 3), so the version-list reader that the editor
// and several tests compile stays free of the core. No SDL, ImGui or network code (downloads are injected). Written for this repository.
#include "VersionsManager.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <set>

#include "OfficialGame.hpp"   // the bundled SHA-256 (the launcher's own SDL2.dll and the kept copy are checked by it)
#include "LongPathForm.hpp"   // SysPath / MakeDirs: install folders over 260 characters on Windows (stage 8)
#include "TestBuild.hpp"      // a test build (four numbers) is an "experimental" install
#include "okay/Core/FileCopy.hpp"   // CopyFileOver: copy_file with overwrite_existing fails over an existing file on Windows (MinGW)
#include "okayinstall/Operations.hpp"   // OkayInstaller's core: an editor version is installed by one journaled transaction
#include "okayinstall/Verify.hpp"       // RecoverFolder: a version folder whose install was cut off is put back
#include "OkayThreads.hpp"               // the start-up recovery's worker thread (no std::thread in the launcher)

namespace okayversions {
namespace {

/// The scratch folder names are unique per process run, so two jobs never share one.
std::string ScratchName(const char* prefix, const std::string& version) {
    static std::atomic<unsigned> counter{0};
    return std::string(prefix) + version + "-" + std::to_string(++counter);
}

bool NoSpace(const std::error_code& ec) {
    return ec == std::errc::no_space_on_device || ec == std::errc::file_too_large;
}

bool Hook(const IO& io, const std::string& step) { return io.fail && io.fail(step); }

std::uintmax_t Available(const IO& io, const fs::path& where) {
    std::error_code ec;
    if (io.availableSpace) {
        const std::uintmax_t a = io.availableSpace(where, ec);
        return ec ? 0 : a;
    }
    const fs::space_info si = fs::space(okaylongpath::SysPath(where), ec);
    return ec ? 0 : si.available;
}

fs::path VersionsRoot(const fs::path& launcherDir) { return okayver::VersionsDir(launcherDir); }

std::string TodayText() {
    const std::time_t t = std::time(nullptr);
    std::tm tmv{};
#if defined(_WIN32)
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char buf[16];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tmv);
    return buf;
}

bool WriteMarker(const fs::path& versionDir, const std::string& version, const std::string& source) {
    std::ofstream f(okaylongpath::SysPath(versionDir / "install.txt"), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << "okayspace install 1\nversion=" << version << "\nsource=" << source << "\ndate=" << TodayText() << "\n";
    f.flush();
    return (bool)f;
}
void ReadMarker(const fs::path& versionDir, std::string* source, std::string* date) {
    std::ifstream f(okaylongpath::SysPath(versionDir / "install.txt"), std::ios::binary);
    std::string line;
    int n = 0;
    while (n++ < 16 && std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.rfind("source=", 0) == 0 && source) { *source = line.substr(7); if (*source != "kept" && *source != "installed") source->clear(); }
        else if (line.rfind("date=", 0) == 0 && date) *date = line.substr(5, 32);
    }
}

void SetExecutable(const fs::path& p) {
    std::error_code ec;
    fs::permissions(okaylongpath::SysPath(p), fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
}

}  // namespace

namespace {

/// One file of an editor version, for InstallVersion.
struct VersionFile {
    std::string diskName;              ///< in Versions/<v>/Tools
    std::string indexName;             ///< its name in versions.json (the record's "source": where a repair downloads it from)
    std::uint64_t size = 0;
    std::string sha256;
    bool exec = true;
    bool isEditor = false;
    /// Writes the file to `dest` (in the core's staging folder). False with `fail` filled in plain words for the person.
    std::function<bool(const fs::path& dest, Result& fail)> fetch;
};

/// The step names a kind of install reports to IO::fail (tests), and what the person reads when that step fails.
struct VersionSteps {
    std::string create, marker, commit;
    bool moves = false;                ///< "move:<file>" before each file is put in place
    std::string createFailed, markerFailed, commitFailed, done;
    std::string failedPrefix;          ///< before the core's own reason ("Couldn't install v2.850.1: ")
};

Result Make(Outcome o, const std::string& m) {
    Result r;
    r.outcome = o;
    r.message = m;
    return r;
}

const okayinstall::Platform& HostPlatform() {
    static const std::unique_ptr<okayinstall::Platform> p = okayinstall::MakeHostPlatform();
    return *p;
}

/// Put an editor version into <launcherDir>/Versions/<v> with OkayInstaller's core: the files are staged and checked, then put in place by one
/// journaled transaction with the install record last (<v>/.okayinstall/record.json). A failure or a cancel rolls it back and the folder is
/// removed; a crash is rolled back when the Versions page next opens (CleanStale) or by the next install of the same version. The editor is put in place last, so
/// okayver::IsInstalled (an editor in Tools/) only becomes true when every other file is there, and ListInstalled skips a folder whose change
/// is still open. The caller has checked the plan, the space and that the version is not installed.
Result InstallVersion(const fs::path& launcherDir, const std::string& v, std::vector<VersionFile> files, const std::string& source,
                      const VersionSteps& steps, const IO& io) {
    const fs::path root = VersionsRoot(launcherDir) / v;
    std::error_code ec;
    if (okayinstall::HasPending(root)) {   // an install of this version was cut off (a crash, a power cut): put it back first
        const okayinstall::RecoverResult rr = okayinstall::RecoverFolder(root);
        if (rr.outcome == okayinstall::Outcome::Busy) return Make(Outcome::Failed, "Another install of v" + v + " is running. Wait for it to finish.");
        if (rr.outcome == okayinstall::Outcome::RollbackFailed)
            return Make(Outcome::Failed, "An earlier install of v" + v + " was cut off and could not be undone (" + rr.error + ").");
        if (okayver::IsInstalled(launcherDir, v) && !okayinstall::HasPending(root)) {   // it had committed: the recovery finished it
            Result r = Make(Outcome::AlreadyInstalled, "v" + v + " is already installed.");
            r.path = root;
            return r;
        }
    }
    if (Hook(io, steps.create)) return Make(Outcome::Failed, steps.createFailed + ".");
    okaylongpath::RemoveAll(root, ec);   // a folder of that name without an editor in it (the caller checked) is in the way: replaced whole
    ec.clear();
    okaylongpath::MakeDirs(root / okayver::ToolsDirName(), ec);
    if (ec) return Make(NoSpace(ec) ? Outcome::NotEnoughSpace : Outcome::Failed, steps.createFailed + " (" + ec.message() + ").");
    // Whatever goes wrong from here, the folder goes (unless a journal must stay for the recovery).
    struct Cleanup {
        const fs::path& root;
        bool keep = false;
        ~Cleanup() {
            std::error_code e;
            if (!keep && !okayinstall::HasPending(root)) okaylongpath::RemoveAll(root, e);
        }
    } cleanup{root};
    if (Hook(io, steps.marker) || !WriteMarker(root, v, source)) return Make(Outcome::Failed, steps.markerFailed + ".");

    okayinstall::Manifest m;
    m.product = "okayspace-editor";
    m.displayName = "OkaySpace editor";
    m.version = v;
    m.channel = okay::testbuild::IsTestVersion(v) ? okayinstall::Channel::Experimental : okayinstall::Channel::Stable;
    m.components = {{"editor", "Editor", "One editor version under Versions/", true, true}};
    std::stable_partition(files.begin(), files.end(), [](const VersionFile& f) { return !f.isEditor; });   // the editor last
    std::map<std::string, const VersionFile*> byPath;
    for (const VersionFile& f : files) {
        okayinstall::FileEntry e;
        e.path = std::string(okayver::ToolsDirName()) + "/" + f.diskName;
        e.size = f.size;
        e.sha256 = f.sha256;
        for (char& c : e.sha256) c = (char)std::tolower((unsigned char)c);
        e.component = "editor";
        e.source = f.indexName;
        byPath[e.path] = &f;
        m.files.push_back(std::move(e));
    }
    std::string err;
    if (!okayinstall::ValidateManifest(m, err)) return Make(Outcome::Failed, "The version list names a file that is not allowed (" + err + ").");

    okayinstall::Context ctx;
    ctx.platform = &HostPlatform();
    // The version's own list of installs (the Versions page lists versions by their folders; nothing goes in the machine's list).
    ctx.userIndexFolder = ctx.systemIndexFolder = okayinstall::MetaFolder(root) / "index";
    ctx.requirements.reserveBytes = 16 * kMiB;   // (the caller already checked the space with the launcher's own margin)
    ctx.freeSpace = [&io](const fs::path& p, std::uint64_t& out) { out = Available(io, p); return true; };
    ctx.hooks.cancelled = io.cancelled;
    Result failure;
    bool failed = false;
    ctx.payload.fetch = [&](const okayinstall::FileEntry& f, const fs::path& dest, std::string& e) {
        const auto it = byPath.find(f.path);
        if (it == byPath.end()) { e = "not planned"; return false; }
        Result fr;
        if (!it->second->fetch(dest, fr)) { failure = fr; failed = true; e = fr.message; return false; }
        if (it->second->exec) SetExecutable(dest);   // (a move keeps it)
        return true;
    };
    // The core's fault points, in the launcher's step names (tests make each one fail in turn).
    std::map<std::size_t, std::string> moveAt;   // step -> the file it puts in place
    ctx.hooks.planned = [&](const okayinstall::Plan& p) {
        for (std::size_t i = 0; i < p.ops.size(); ++i)
            if (p.ops[i].kind == okayinstall::OpKind::PutFile) {
                const auto it = byPath.find(p.ops[i].path);
                if (it != byPath.end()) moveAt[i] = it->second->indexName;
            }
    };
    ctx.hooks.fault = [&](const std::string& point) {
        if (io.crash && io.crash(point)) return okayinstall::Fault::Crash;
        if (point == "commit") {
            if (!Hook(io, steps.commit)) return okayinstall::Fault::None;
            failure = Make(Outcome::Failed, steps.commitFailed + ".");
            failed = true;
            return okayinstall::Fault::Fail;
        }
        static const std::string before = ":before";
        if (!steps.moves || point.size() <= 2 + before.size() || point.compare(0, 2, "op") != 0 ||
            point.compare(point.size() - before.size(), before.size(), before) != 0)
            return okayinstall::Fault::None;
        const auto it = moveAt.find((std::size_t)std::strtoul(point.substr(2, point.size() - 2 - before.size()).c_str(), nullptr, 10));
        if (it == moveAt.end() || !Hook(io, "move:" + it->second)) return okayinstall::Fault::None;
        failure = Make(Outcome::Failed, "Couldn't put " + it->second + " in place.");
        failed = true;
        return okayinstall::Fault::Fail;
    };

    okayinstall::InstallRequest req;
    req.manifest = m;
    req.root = root;
    req.scope = okayinstall::Scope::PerUser;
    const okayinstall::OpReport rep = okayinstall::Install(req, ctx);
    if (rep.ok()) {
        cleanup.keep = true;
        Result r = Make(Outcome::Installed, steps.done);
        r.path = root;
        return r;
    }
    if (rep.outcome == okayinstall::Outcome::Crashed) return Make(Outcome::Failed, "The install of v" + v + " stopped (test crash).");
    if (failed) return failure;
    if (io.cancelled && io.cancelled()) return Make(Outcome::Cancelled, "Cancelled. Nothing was installed.");
    if (rep.outcome == okayinstall::Outcome::RollbackFailed)
        return Make(Outcome::Failed, "v" + v + " could not be installed, and undoing it did not finish (" + rep.error +
                                         "). The launcher finishes undoing it the next time it starts.");
    return Make(Outcome::Failed, steps.failedPrefix + rep.error);
}

}  // namespace

Result Install(const fs::path& launcherDir, const InstallPlan& plan, const InstallOptions& opt, const IO& io) {
    Result r;
    auto done = [&](Outcome o, const std::string& m) { r.outcome = o; r.message = m; return r; };
    try {
        if (!plan.ok || plan.files.empty()) return done(Outcome::Failed, plan.error.empty() ? "There is nothing to install." : plan.error);
        const std::string v = okayver::NormalizeVersion(plan.version);
        if (v.empty() || v != plan.version) return done(Outcome::Failed, "\"" + plan.version + "\" is not a version number.");
        for (const PlanFile& f : plan.files)
            if (!IsSafeFileName(f.indexName) || !IsSafeFileName(f.diskName)) return done(Outcome::Failed, "The version list names a file that is not allowed.");
        if (okayver::IsInstalled(launcherDir, v) && !okayinstall::HasPending(VersionsRoot(launcherDir) / v)) {
            r.path = VersionsRoot(launcherDir) / v;
            return done(Outcome::AlreadyInstalled, "v" + v + " is already installed.");
        }
        for (const PlanFile& f : plan.files) {
            // Defence in depth: PlanInstall never plans a downloaded file without a checksum, but a plan is a plain struct.
            if (f.localCopy.empty() && (!f.verified || f.sha256.size() != 64 || f.size == 0))
                return done(Outcome::Refused, f.indexName + " has no checksum in the version list, so it can't be checked and nothing was downloaded. Updates are never installed unchecked.");
            if (f.localCopy.empty() && !io.download) return done(Outcome::Failed, "Downloading is not available.");
        }
        const std::uint64_t need = plan.totalBytes();
        const fs::path versions = VersionsRoot(launcherDir);
        std::error_code ec;
        if (Hook(io, "create-versions")) return done(Outcome::Failed, "Couldn't create the Versions folder.");
        okaylongpath::MakeDirs(versions, ec);
        if (ec) return done(NoSpace(ec) ? Outcome::NotEnoughSpace : Outcome::Failed, "Couldn't create the Versions folder (" + ec.message() + ").");
        if (Hook(io, "space")) return done(Outcome::NotEnoughSpace, "Not enough free disk space.");
        const std::uint64_t avail = Available(io, versions);
        if (need > 0 && avail < need + kInstallMargin)
            return done(Outcome::NotEnoughSpace, "Not enough free disk space for v" + v + ": it needs " + HumanSize(need) + " and " + HumanSize(avail) + " is free.");

        Progress prog;
        prog.fileCount = (int)plan.files.size();
        prog.totalBytes = need;
        std::uint64_t doneBytes = 0;
        int index = 0;
        auto cancelled = [&]() { return io.cancelled && io.cancelled(); };
        auto report = [&]() { if (io.progress) io.progress(prog); };
        auto startFile = [&](const PlanFile& f) {
            prog.fileIndex = ++index;
            prog.file = f.indexName;
            prog.fileBytes = 0;
            prog.fileTotal = f.size;
            prog.doneBytes = doneBytes;
            report();
        };
        std::vector<VersionFile> files;
        for (const PlanFile& f : plan.files) {
            VersionFile vf;
            vf.diskName = f.diskName;
            vf.indexName = f.indexName;
            vf.exec = f.asset != Asset::Sdl;
            vf.isEditor = f.asset == Asset::Editor;
            if (!f.localCopy.empty()) {   // the launcher's own SDL2.dll: its size and SHA-256 now; the core checks the copy against them
                std::error_code e2;
                vf.size = (std::uint64_t)fs::file_size(okaylongpath::SysPath(f.localCopy), e2);
                vf.sha256 = e2 ? std::string() : okayofficial::FileSha256(okaylongpath::SysPath(f.localCopy));
                if (vf.sha256.empty()) return done(Outcome::Failed, "Couldn't copy " + f.indexName + " (it cannot be read).");
                vf.fetch = [&, f](const fs::path& dest, Result& fail) {
                    startFile(f);
                    if (Hook(io, "copy:" + f.indexName)) { fail = Make(Outcome::Failed, "Couldn't copy " + f.indexName + "."); return false; }
                    std::error_code e3;
                    okay::CopyFileOver(okaylongpath::SysPath(f.localCopy), okaylongpath::SysPath(dest), e3);
                    if (e3) { fail = Make(NoSpace(e3) ? Outcome::NotEnoughSpace : Outcome::Failed, "Couldn't copy " + f.indexName + " (" + e3.message() + ")."); return false; }
                    const std::uintmax_t sz = fs::file_size(okaylongpath::SysPath(dest), e3);
                    doneBytes += e3 ? f.size : (std::uint64_t)sz;
                    return true;
                };
            } else {
                vf.size = f.size;
                vf.sha256 = f.sha256;
                vf.fetch = [&, f](const fs::path& dest, Result& fail) {
                    startFile(f);
                    if (cancelled()) { fail = Make(Outcome::Cancelled, "Cancelled. Nothing was installed."); return false; }
                    std::string lastError = "no download address", verifyError;   // a file that did not check out is what to report, not a later "no connection"
                    for (const std::string& url : f.urls) {
                        std::error_code e3;
                        fs::remove(okaylongpath::SysPath(dest), e3);
                        if (Hook(io, "download:" + f.indexName)) { lastError = "the download failed"; continue; }
                        const DownloadResult dr = io.download(url, dest, f.size ? f.size + 64 * 1024 : kMaxFileBytes,
                            [&](std::uint64_t b) { prog.fileBytes = b; prog.doneBytes = doneBytes + b; report(); }, cancelled);
                        if (dr.status == DownloadStatus::Cancelled) { fail = Make(Outcome::Cancelled, "Cancelled. Nothing was installed."); return false; }
                        if (dr.status == DownloadStatus::DiskFull) { fail = Make(Outcome::NotEnoughSpace, "The disk filled up while downloading " + f.indexName + "."); return false; }
                        if (dr.status != DownloadStatus::Ok) { lastError = "Couldn't download " + f.indexName + ": " + (dr.error.empty() ? std::string("the download failed") : dr.error); continue; }
                        if (cancelled()) { fail = Make(Outcome::Cancelled, "Cancelled. Nothing was installed."); return false; }
                        if (Hook(io, "verify:" + f.indexName)) { lastError = "it could not be checked"; continue; }
                        const std::string why = VerifyFile(dest, f.size, f.sha256);
                        if (!why.empty()) {
                            lastError = verifyError = why == "its checksum does not match"
                                            ? f.indexName + " did not match its checksum, so it was not installed. The download may be damaged: try again."
                                            : f.indexName + ": " + why + ".";
                            continue;
                        }
                        const std::uintmax_t sz = fs::file_size(okaylongpath::SysPath(dest), e3);
                        doneBytes += e3 ? f.size : (std::uint64_t)sz;
                        return true;
                    }
                    fail = Make(Outcome::Failed, verifyError.empty() ? lastError : verifyError);
                    return false;
                };
            }
            files.push_back(std::move(vf));
        }
        VersionSteps steps;
        steps.create = "create-scratch";
        steps.marker = "marker";
        steps.commit = "commit";
        steps.moves = true;
        steps.createFailed = "Couldn't create a folder to download into";
        steps.markerFailed = "Couldn't finish writing the new version's folder";
        steps.commitFailed = "Couldn't move the new version into place";
        steps.done = "Installed v" + v + ".";
        steps.failedPrefix = "Couldn't install v" + v + ": ";
        r = InstallVersion(launcherDir, v, std::move(files), opt.markKept ? "kept" : "installed", steps, io);
        if (r.ok()) {
            prog.file.clear();
            prog.doneBytes = doneBytes;
            report();
        }
        return r;
    } catch (const std::exception& ex) {
        return done(Outcome::Failed, std::string("The install stopped: ") + ex.what());
    }
}

// ---- the store -------------------------------------------------------------------------------------------------------------

std::uint64_t DirectorySize(const fs::path& dir) {
    std::uint64_t total = 0;
    std::error_code ec;
    okaylongpath::WalkTree(dir, [&](const okaylongpath::DirEntry& e) {   // safe past MAX_PATH (LongPathForm.hpp)
        std::error_code e2;
        if (!e.directory && !e.link) {
            const std::uintmax_t s = fs::file_size(okaylongpath::SysPath(e.path), e2);
            if (!e2) total += s;
        }
        return true;
    }, ec, 200000);
    return total;
}

std::uint64_t DiskUsage(const fs::path& launcherDir) { return DirectorySize(VersionsRoot(launcherDir)); }

std::vector<Installed> ListInstalled(const fs::path& launcherDir) {
    std::vector<Installed> out;
    for (const std::string& v : okayver::InstalledVersions(launcherDir)) {
        if (okayinstall::HasPending(VersionsRoot(launcherDir) / v)) continue;   // an install that was cut off: not there until recovered
        // (InstalledVersions already skips a folder whose full check is owed: okayver::HasOpenChange.)
        Installed i;
        i.version = v;
        i.dir = VersionsRoot(launcherDir) / v;
        i.bytes = DirectorySize(i.dir);
        ReadMarker(i.dir, &i.source, &i.date);
        i.lastUsed = ReadLastUsed(i.dir);
        out.push_back(std::move(i));
    }
    return out;
}

int CleanStale(const fs::path& launcherDir, std::chrono::seconds busyFor, fs::file_time_type now) {
    int removed = 0;
    std::error_code ec;
    std::vector<fs::path> stale;
    auto busy = [&](const fs::path& dir) {                         // anything in it (the folder itself included) written within `busyFor`
        if (busyFor.count() <= 0) return false;
        std::error_code e;
        auto recent = [&](const fs::path& p) { const auto t = fs::last_write_time(okaylongpath::SysPath(p), e); return !e && now - t < busyFor; };
        if (recent(dir)) return true;
        bool found = false;
        std::error_code walkEc;
        okaylongpath::WalkTree(dir, [&](const okaylongpath::DirEntry& x) { found = recent(x.path); return !found; }, walkEc, 1000);
        return found;
    };
    std::vector<okaylongpath::DirEntry> entries;
    okaylongpath::ListDir(VersionsRoot(launcherDir), entries, ec);
    for (const okaylongpath::DirEntry& d : entries) {
        const std::string name = d.path.filename().string();
        if (name.rfind(".partial-", 0) == 0 && busy(d.path)) continue;
        if (name.rfind(".partial-", 0) == 0 || name.rfind(".removing-", 0) == 0) stale.push_back(d.path);
    }
    for (const fs::path& p : stale) {
        std::error_code e2;
        okaylongpath::RemoveAll(p, e2);
        if (!e2) ++removed;
    }
    return removed + RecoverCutOffInstalls(launcherDir);
}

std::vector<fs::path> CutOffInstalls(const fs::path& launcherDir) {
    std::vector<fs::path> out;
    std::error_code ec;
    std::vector<okaylongpath::DirEntry> entries;
    okaylongpath::ListDir(VersionsRoot(launcherDir), entries, ec);
    for (const okaylongpath::DirEntry& d : entries)
        if (okayinstall::HasPending(d.path)) out.push_back(d.path);
    return out;
}

int RecoverCutOffInstalls(const fs::path& launcherDir) {
    // A version folder whose install (through OkayInstaller's core) was cut off by a crash or a power cut: its journal puts it back. One
    // that another install is still working on is locked and left alone, and one whose journal is damaged is left as it is (the Versions
    // page offers "Set the damaged journal aside and check all files"). What is left without an editor never finished: removed.
    int removed = 0;
    for (const fs::path& p : CutOffInstalls(launcherDir)) {
        const okayinstall::RecoverResult rr = okayinstall::RecoverFolder(p);
        if (rr.outcome != okayinstall::Outcome::Ok && rr.outcome != okayinstall::Outcome::RolledBack) continue;
        const std::string v = p.filename().u8string();
        std::error_code e2;
        if (!okayver::IsInstalled(launcherDir, v) && !okayinstall::HasPending(p)) {
            okaylongpath::RemoveAll(p, e2);
            if (!e2) ++removed;
        }
    }
    return removed;
}

std::vector<NeedsCheck> VersionsNeedingCheck(const fs::path& launcherDir) {
    std::vector<NeedsCheck> out;
    std::error_code ec;
    std::vector<okaylongpath::DirEntry> entries;
    okaylongpath::ListDir(VersionsRoot(launcherDir), entries, ec);
    for (const okaylongpath::DirEntry& d : entries) {
        const std::string name = d.path.filename().u8string();
        if (okayver::NormalizeVersion(name) != name) continue;
        const okayinstall::JournalCheck jc = okayinstall::InspectJournal(d.path);
        const bool owed = okayinstall::FullCheckOwed(d.path);
        if (!jc.damaged && !(owed && !jc.pending)) continue;
        NeedsCheck n;
        n.version = name;
        n.dir = d.path;
        n.damagedJournal = jc.damaged;
        n.journalFile = jc.file;
        n.why = jc.damaged ? jc.why : "a damaged journal was set aside; the full check has not finished";
        out.push_back(std::move(n));
    }
    std::sort(out.begin(), out.end(), [](const NeedsCheck& a, const NeedsCheck& b) { return okayver::CompareVersions(a.version, b.version) > 0; });
    return out;
}

// ---- recovery at launcher start (stage 7, follow-up 14) -------------------------------------------------------------------------

struct StartupRecovery {
    fs::path launcherDir;
    okay::thr::Thread* th = nullptr;
    std::atomic<bool> done{false};
    int removed = 0;
};

namespace {
int StartupRecoveryWorker(void* p) {
    StartupRecovery& r = *static_cast<StartupRecovery*>(p);
    r.removed = RecoverCutOffInstalls(r.launcherDir);
    r.done = true;
    return 0;
}
}  // namespace

StartupRecovery* StartStartupRecovery(const fs::path& launcherDir) {
    if (CutOffInstalls(launcherDir).empty()) return nullptr;   // the usual case: one stat per version folder, no thread
    auto* r = new StartupRecovery;
    r->launcherDir = launcherDir;
    r->th = okay::thr::CreateThread(StartupRecoveryWorker, "okay-recover", r);
    if (!r->th) StartupRecoveryWorker(r);   // no thread: do it here (the lists already skip those folders meanwhile)
    return r;
}

bool StartupRecoveryDone(StartupRecovery* r) { return !r || r->done.load(); }

int FinishStartupRecovery(StartupRecovery* r) {
    if (!r) return 0;
    if (r->th) okay::thr::WaitThread(r->th, nullptr);
    const int n = r->removed;
    delete r;
    return n;
}

Result Remove(const fs::path& launcherDir, const std::string& versionIn, const RemoveGuards& g, const IO& io) {
    Result r;
    auto done = [&](Outcome o, const std::string& m) { r.outcome = o; r.message = m; return r; };
    try {
        const std::string v = okayver::NormalizeVersion(versionIn);
        if (v.empty()) return done(Outcome::Refused, "\"" + versionIn + "\" is not a version number.");
        if (!okayver::IsInstalled(launcherDir, v)) return done(Outcome::Refused, "v" + v + " is not installed.");
        if (!g.running.empty() && okayver::NormalizeVersion(g.running) == v)
            return done(Outcome::Refused, "v" + v + " is the version you are running, so it can't be removed.");
        if (!g.launcher.empty() && okayver::NormalizeVersion(g.launcher) == v)
            return done(Outcome::Refused, "v" + v + " is the version of this launcher, so it can't be removed.");
        for (const auto& k : g.keep)
            if (okayver::NormalizeVersion(k.first) == v) return done(Outcome::Refused, "v" + v + " can't be removed: " + k.second);
        if (g.inUse && g.inUse(v)) return done(Outcome::Refused, "An editor of v" + v + " is open. Close it first.");
        const fs::path dir = VersionsRoot(launcherDir) / v;
        const fs::path trash = VersionsRoot(launcherDir) / ScratchName(".removing-", v);
        std::error_code ec;
        if (Hook(io, "remove-rename")) return done(Outcome::Failed, "Couldn't remove v" + v + ". Is one of its files in use?");
        fs::rename(okaylongpath::SysPath(dir), okaylongpath::SysPath(trash), ec);
        if (ec) return done(Outcome::Failed, "Couldn't remove v" + v + " (" + ec.message() + "). Is one of its files in use?");
        std::error_code e2;
        if (Hook(io, "remove-delete")) e2 = std::make_error_code(std::errc::io_error);
        else okaylongpath::RemoveAll(trash, e2);
        if (e2) return done(Outcome::Removed, "Removed v" + v + ". Some of its files could not be deleted yet; they are deleted the next time the launcher starts.");
        return done(Outcome::Removed, "Removed v" + v + ".");
    } catch (const std::exception& ex) {
        return done(Outcome::Failed, std::string("The removal stopped: ") + ex.what());
    }
}

void DiscardKept(const fs::path& launcherDir, const std::string& versionIn) {
    const std::string v = okayver::NormalizeVersion(versionIn);
    if (v.empty()) return;
    std::string source;
    ReadMarker(VersionsRoot(launcherDir) / v, &source, nullptr);
    if (source != "kept") return;                                   // only ever a copy the update itself made
    std::error_code ec;
    const fs::path trash = VersionsRoot(launcherDir) / ScratchName(".removing-", v);
    fs::rename(okaylongpath::SysPath(VersionsRoot(launcherDir) / v), okaylongpath::SysPath(trash), ec);
    if (!ec) okaylongpath::RemoveAll(trash, ec);
}

// ---- keeping the current editor --------------------------------------------------------------------------------------------

CurrentInstall FindCurrentInstall(const fs::path& launcherDir) {
    CurrentInstall c;
    std::error_code ec;
    auto find = [&](const std::string& name) -> fs::path {
        for (const fs::path& d : {launcherDir / okayver::ToolsDirName(), launcherDir}) {
            const fs::path p = d / name;
            if (fs::is_regular_file(okaylongpath::SysPath(p), ec)) return p;
        }
        return {};
    };
    c.editor = find(DiskName(Asset::Editor));
    if (c.editor.empty() && DiskName(Asset::Editor) != IndexName(Asset::Editor)) c.editor = find(IndexName(Asset::Editor));
    c.player = find(DiskName(Asset::Player));
    c.sdl = find(DiskName(Asset::Sdl));
    for (Asset a : kToolAssets) {
        const fs::path p = find(DiskName(a));
        if (!p.empty()) c.tools.push_back({a, p});
    }
    return c;
}

Result KeepCurrent(const fs::path& launcherDir, const std::string& currentVersion, const CurrentInstall& cur, int keepPrevious,
                   bool requireSdl, const IO& io) {
    Result r;
    auto done = [&](Outcome o, const std::string& m) { r.outcome = o; r.message = m; return r; };
    try {
        if (keepPrevious <= 0) return done(Outcome::Skipped, "Keeping previous versions is turned off.");
        const std::string v = okayver::NormalizeVersion(currentVersion);
        if (v.empty()) return done(Outcome::Skipped, "This is a development build; it has no version to keep.");
        if (okayver::IsInstalled(launcherDir, v) && !okayinstall::HasPending(VersionsRoot(launcherDir) / v)) {
            r.path = VersionsRoot(launcherDir) / v;
            return done(Outcome::AlreadyInstalled, "v" + v + " is already kept.");
        }
        std::error_code ec;
        if (cur.editor.empty() || !fs::is_regular_file(okaylongpath::SysPath(cur.editor), ec)) return done(Outcome::Skipped, "The current editor was not found, so there is nothing to keep.");
        const bool havePlayer = !cur.player.empty() && fs::is_regular_file(okaylongpath::SysPath(cur.player), ec);
        const bool haveSdl = !cur.sdl.empty() && fs::is_regular_file(okaylongpath::SysPath(cur.sdl), ec);
        if (requireSdl && !haveSdl) return done(Outcome::Skipped, "SDL2.dll was not found next to the current editor, so v" + v + " was not kept.");

        struct Item { fs::path from; Asset asset; bool exec; };
        std::vector<Item> items{{cur.editor, Asset::Editor, true}};
        if (havePlayer) items.push_back({cur.player, Asset::Player, true});
        if (haveSdl) items.push_back({cur.sdl, Asset::Sdl, false});
        for (const auto& t : cur.tools)                                 // the tool programs that are there (optional: an older install has none)
            if (!t.second.empty() && fs::is_regular_file(okaylongpath::SysPath(t.second), ec)) items.push_back({t.second, t.first, true});
        std::uint64_t need = 0;
        for (const Item& it : items) { const std::uintmax_t s = fs::file_size(okaylongpath::SysPath(it.from), ec); if (!ec) need += s; }

        const fs::path versions = VersionsRoot(launcherDir);
        okaylongpath::MakeDirs(versions, ec);
        if (ec) return done(Outcome::Failed, "Couldn't keep v" + v + ": the Versions folder could not be made (" + ec.message() + ").");
        const std::uint64_t avail = Hook(io, "keep-space") ? 0 : Available(io, versions);
        if (avail < need + kSpaceReserve)
            return done(Outcome::Skipped, "Not enough free disk space to keep v" + v + " (it needs " + HumanSize(need) + " and " + HumanSize(avail) +
                                              " is free; the launcher leaves " + HumanSize(kSpaceReserve) + " free). The update goes on without keeping it.");

        // Each file's size and SHA-256 now: the core checks every copy against them before it is put in place (a copy cut short by a full
        // disk is refused, not kept).
        std::vector<VersionFile> files;
        for (const Item& it : items) {
            VersionFile vf;
            vf.diskName = DiskName(it.asset);
            vf.indexName = IndexName(it.asset);
            vf.exec = it.exec;
            vf.isEditor = it.asset == Asset::Editor;
            std::error_code e2;
            vf.size = (std::uint64_t)fs::file_size(okaylongpath::SysPath(it.from), e2);
            vf.sha256 = e2 ? std::string() : okayofficial::FileSha256(okaylongpath::SysPath(it.from));
            if (vf.sha256.empty()) return done(Outcome::Failed, "Couldn't keep v" + v + ": " + vf.diskName + " could not be read.");
            const fs::path from = it.from;
            const std::string name = vf.diskName;
            vf.fetch = [&io, from, name, v](const fs::path& dest, Result& fail) {
                if (Hook(io, "keep-copy:" + name)) { fail = Make(Outcome::Failed, "Couldn't keep v" + v + ": copying " + name + " failed."); return false; }
                std::error_code e3;
                okay::CopyFileOver(okaylongpath::SysPath(from), okaylongpath::SysPath(dest), e3);
                if (e3) { fail = Make(Outcome::Failed, "Couldn't keep v" + v + ": copying " + name + " failed (" + e3.message() + ")."); return false; }
                return true;
            };
            files.push_back(std::move(vf));
        }
        VersionSteps steps;
        steps.create = "keep-create";
        steps.marker = "keep-marker";
        steps.commit = "keep-commit";
        steps.createFailed = "Couldn't keep v" + v + ": no folder to copy into";
        steps.markerFailed = "Couldn't keep v" + v + ": its folder could not be finished";
        steps.commitFailed = "Couldn't keep v" + v + ": it could not be moved into place";
        steps.done = "Kept v" + v + " so projects made with it can still be opened.";
        steps.failedPrefix = "Couldn't keep v" + v + ": ";
        r = InstallVersion(launcherDir, v, std::move(files), "kept", steps, io);
        if (r.outcome == Outcome::Cancelled || r.outcome == Outcome::NotEnoughSpace) r.outcome = Outcome::Failed;   // (never blocks the update)
        return r;
    } catch (const std::exception& ex) {
        return done(Outcome::Failed, std::string("Couldn't keep the current version: ") + ex.what());
    }
}

std::vector<std::string> PlanPrune(const std::vector<Installed>& installed, int keepPrevious, const std::string& ltsVersion,
                                   const std::vector<std::string>& keep) {
    std::vector<Installed> sorted = installed;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Installed& a, const Installed& b) { return okayver::CompareVersions(a.version, b.version) > 0; });
    std::set<std::string> protect;
    for (const std::string& k : keep) { const std::string n = okayver::NormalizeVersion(k); if (!n.empty()) protect.insert(n); }
    if (!okayver::LineOf(ltsVersion).empty())                       // the newest installed patch of the LTS line stays
        for (const Installed& i : sorted)
            if (okayver::SameLine(i.version, ltsVersion)) { protect.insert(i.version); break; }
    std::vector<std::string> out;
    int keptSoFar = 0;
    for (const Installed& i : sorted) {
        if (i.source != "kept") continue;                           // what the person installed (or put there) is theirs to remove
        if (keptSoFar < (std::max)(0, keepPrevious)) { ++keptSoFar; continue; }
        if (protect.count(i.version)) continue;
        out.push_back(i.version);
    }
    return out;
}

PruneResult Prune(const fs::path& launcherDir, int keepPrevious, const std::string& ltsVersion, const RemoveGuards& guards, const IO& io) {
    PruneResult pr;
    std::vector<std::string> keep;
    for (const auto& k : guards.keep) keep.push_back(k.first);
    for (const std::string& v : PlanPrune(ListInstalled(launcherDir), keepPrevious, ltsVersion, keep)) {
        const Result r = Remove(launcherDir, v, guards, io);
        (r.ok() ? pr.removed : pr.failed).push_back(v);
    }
    return pr;
}


}  // namespace okayversions
