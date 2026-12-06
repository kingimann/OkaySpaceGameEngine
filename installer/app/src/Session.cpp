// One job of the installer program (Session.hpp). Our own design on the core (installer/core).
#include "okayinstall/app/Session.hpp"

#include <algorithm>
#include <system_error>

#include "OkayThreads.hpp"   // okay::thr: the current file's name is shared with the window's thread (rule 21a: no <mutex>)
#include "okayinstall/Durable.hpp"
#include "okayinstall/LongPath.hpp"   // SysPath / MakeDirs: paths over 260 characters on Windows (stage 8)
#include "LongPathForm.hpp"   // ListDir / WalkTree / RemoveAll / IsEmptyDir: folder walks safe past MAX_PATH
#include "okayinstall/SafePath.hpp"
#include "okayinstall/Transaction.hpp"
#include "okayinstall/Verify.hpp"      // CheckFiles: the one check (the launcher's Verify files runs it too)
#include "okayinstall/win/AppsEntry.hpp"   // AppsEntryKeyName: the maintenance copy's folder is named like the Apps & features key

namespace okayinstall::app {

namespace {

okay::thr::Mutex* M(void* p) { return static_cast<okay::thr::Mutex*>(p); }

bool Contains(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }

bool SameRelease(const Manifest& a, const Manifest& b) { return a.product == b.product && a.version == b.version; }


}  // namespace

const char* PhaseText(Phase p) {
    switch (p) {
        case Phase::Idle: return "Waiting";
        case Phase::Preparing: return "Getting ready";
        case Phase::Getting: return "Getting the files";
        case Phase::Applying: return "Putting the files in place";
        case Phase::Finishing: return "Finishing";
        case Phase::Done: return "Done";
    }
    return "";
}

float ProgressSnapshot::Fraction() const {
    float f = 0.0f;
    if (phase == Phase::Done) return 1.0f;
    if (bytesTotal > 0) f = 0.8f * float(double(std::min(bytesDone, bytesTotal)) / double(bytesTotal));
    else if (phase == Phase::Applying || phase == Phase::Finishing) f = 0.8f;
    if (stepsTotal > 0) f = std::max(f, 0.8f) + 0.2f * float(double(std::min(stepsDone, stepsTotal)) / double(stepsTotal));
    if (phase == Phase::Finishing) f = std::max(f, 0.99f);
    return std::min(1.0f, std::max(0.0f, f));
}

fs::path DefaultLogFolder(const Platform& p) { return p.Paths().userData / "OkayInstaller" / "logs"; }

fs::path MaintenanceProgramPath(const Environment& env, Scope scope, const std::string& product, const fs::path& root) {
    const fs::path idx = IndexFolderOf(env, scope);
    if (idx.empty() || root.empty()) return fs::path();
#ifdef _WIN32
    const char* name = "OkayInstaller.exe";
#else
    const char* name = "okay-installer";
#endif
    return idx / "programs" / win::AppsEntryKeyName(product, root) / name;
}

int SweepMaintenancePrograms(const Environment& env) {
    int n = 0;
    for (Scope s : {Scope::PerUser, Scope::AllUsers}) {
        const fs::path idx = IndexFolderOf(env, s);
        if (idx.empty()) continue;
        Index index;
        std::string err;
        if (!LoadIndex(idx, index, err)) continue;
        std::set<std::string> keep;
        for (const IndexEntry& e : index.entries) keep.insert(win::AppsEntryKeyName(e.product, e.root));
        std::error_code ec;
        std::vector<okaylongpath::DirEntry> entries;
        okaylongpath::ListDir(idx / "programs", entries, ec);
        for (const okaylongpath::DirEntry& e : entries) {
            if (keep.count(e.path.filename().u8string())) continue;
            std::error_code e2;
            if (okaylongpath::RemoveAll(e.path, e2) > 0 && !e2) ++n;
        }
    }
    return n;
}

fs::path IndexFolderOf(const Environment& env, Scope s) {
    const fs::path& over = s == Scope::AllUsers ? env.systemIndexFolder : env.userIndexFolder;
    if (!over.empty()) return over;
    return env.platform ? IndexFolder(*env.platform, s) : fs::path();
}

std::vector<Installation> DetectInstalls(const Environment& env, const std::string& product) {
    std::vector<fs::path> folders;
    for (Scope s : {Scope::PerUser, Scope::AllUsers}) {
        const fs::path f = IndexFolderOf(env, s);
        if (!f.empty()) folders.push_back(f);
    }
    return Detect(folders, product);
}

int ExitCodeFor(const OpReport& rep, bool cancelled) {
    if (rep.journalDamaged) return kExitJournalDamaged;
    switch (rep.outcome) {
        case Outcome::Ok: return kExitOk;
        case Outcome::Busy: return kExitBusy;
        case Outcome::RollbackFailed:
        case Outcome::Crashed: return kExitRollbackFailed;
        case Outcome::RolledBack: return cancelled ? kExitCancelled : kExitRolledBack;
        case Outcome::BadPlan: break;
    }
    if (rep.target.needsElevation) return kExitElevation;
    if (!rep.preflight.ok) return kExitPreflight;
    if (Contains(rep.error, "manifest") || Contains(rep.error, "does not match its SHA-256")) return kExitSource;
    return kExitFolder;
}

bool VerifyInstall(const fs::path& root, std::vector<std::string>& bad, std::string& err, const std::function<bool()>& cancelled) {
    bad.clear();
    Record rec;
    if (!ReadRecordAt(root, rec, err)) return false;
    // The core's one check (Verify.hpp), the same the launcher's Verify files runs: size, then SHA-256, never through a link.
    CheckOptions opt;
    opt.cancelled = cancelled;
    opt.listExtra = false;
    const CheckReport r = CheckFiles(root, rec.manifest.files, opt);
    if (r.cancelled) { err = "cancelled"; return false; }
    for (const FileCheck& c : r.bad) bad.push_back(rec.manifest.files[c.index].path);
    return true;
}

Session::Session(const Environment& env, const Source* source) : env_(env), source_(source) {
    currentLock_ = okay::thr::CreateMutex();
    downloader_.reset(new Downloader(env.transfer ? env.transfer : PlatformTransfer(), env.downloadOptions));
}

Session::~Session() { okay::thr::DestroyMutex(M(currentLock_)); }

void Session::Pause() {
    paused_.store(true);
    if (downloader_) downloader_->Pause();
}
void Session::Resume() { paused_.store(false); }
void Session::Cancel() {
    cancel_.store(true);
    if (downloader_) downloader_->Pause();   // stop a running download at once; its part is kept until the clean-up
}

bool Session::WaitWhilePaused() {
    while (paused_.load() && !cancel_.load()) okay::thr::SleepMs(40);
    return cancel_.load();
}

ProgressSnapshot Session::Progress() const {
    ProgressSnapshot s;
    s.phase = Phase(phase_.load());
    s.bytesDone = bytesDone_.load();
    s.bytesTotal = bytesTotal_.load();
    s.stepsDone = stepsDone_.load();
    s.stepsTotal = stepsTotal_.load();
    s.paused = paused_.load();
    s.cancelling = cancel_.load();
    okay::thr::LockMutex(M(currentLock_));
    s.current = current_;
    okay::thr::UnlockMutex(M(currentLock_));
    return s;
}

Context Session::MakeContext(const JobRequest& req, const fs::path& maintenanceExe) {
    Context ctx;
    ctx.platform = env_.platform;
    ctx.userIndexFolder = env_.userIndexFolder;
    ctx.systemIndexFolder = env_.systemIndexFolder;
    ctx.facts = env_.facts;
    ctx.requirements = env_.requirements;
    ctx.freeSpace = env_.freeSpace;
    ctx.recoverMode = req.recover == RecoverChoice::Finish ? RecoverMode::Resume : RecoverMode::RollBack;
    ctx.hooks.log = &log_;
    ctx.hooks.fault = env_.fault;
    ctx.hooks.cancelled = [this] { return WaitWhilePaused(); };
    ctx.hooks.progress = [this](std::size_t done, std::size_t total) {
        phase_.store(int(Phase::Applying));
        stepsDone_.store(done);
        stepsTotal_.store(total);
    };
    if (source_ && source_->Has()) {
        Payload inner = PayloadFor(*source_, downloader_.get());
        ctx.payload.fetch = [this, inner](const FileEntry& f, const fs::path& dest, std::string& err) {
            phase_.store(int(Phase::Getting));
            okay::thr::LockMutex(M(currentLock_));
            current_ = f.path;
            okay::thr::UnlockMutex(M(currentLock_));
            for (;;) {
                if (WaitWhilePaused()) { err = "cancelled"; return false; }
                if (inner.fetch(f, dest, err)) { err.clear(); break; }   // (the core reads a non-empty err as a failure)
                if (err != "paused") return false;
                // A download stopped by Pause (or Cancel): wait, then continue it from its part file.
                if (WaitWhilePaused()) { err = "cancelled"; return false; }
                downloader_->Unpause();
            }
            bytesDone_.fetch_add(f.size);
            return true;
        };
    }
    if (env_.attachPlatformSteps) env_.attachPlatformSteps(ctx, maintenanceExe, req.startMenu, req.desktop, req.sideBySide);
    return ctx;
}

void Session::DiscardFreshInstall(const fs::path& root, Scope scope) {
    std::error_code ec;
    if (HasPending(root)) return;   // a journal is the core's to finish
    okaylongpath::RemoveAll(StagingFolder(root), ec);
    Index index;
    std::string err;
    const fs::path folder = IndexFolderOf(env_, scope);
    if (LoadIndex(folder, index, err) && index.Remove(root)) SaveIndex(folder, index, err);
    if (!fs::exists(SysPath(MetaFolder(root) / "record.json"), ec)) okaylongpath::RemoveAll(MetaFolder(root), ec);
    if (okaylongpath::IsEmptyDir(root, ec)) fs::remove(SysPath(root), ec);
    log_.Info("nothing is left of the cancelled install in " + PathText(root));
}

JobResult Session::Finish(JobResult r, const OpReport& rep) {
    r.report = rep;
    r.outcome = rep.outcome;
    r.nothingToDo = rep.nothingToDo;
    r.exitCode = ExitCodeFor(rep, cancel_.load());
    if (r.exitCode == kExitOk) {
        if (r.message.empty()) r.message = rep.nothingToDo ? "Nothing needed to change." : "Done.";
    } else {
        r.message = rep.error.empty() ? ExitCodeText(r.exitCode) : rep.error;
        if (r.exitCode == kExitCancelled) r.message = "Cancelled. Everything was put back as it was.";
    }
    phase_.store(int(Phase::Done));
    log_.Write(r.ok() ? LogLevel::Info : LogLevel::Error, std::string("result: ") + std::to_string(r.exitCode) + " " + r.message);
    return r;
}

JobResult Session::Run(const JobRequest& req) {
    cancel_.store(false);
    paused_.store(false);
    if (downloader_) downloader_->Unpause();
    phase_.store(int(Phase::Preparing));
    bytesDone_.store(0);
    bytesTotal_.store(0);
    stepsDone_.store(0);
    stepsTotal_.store(0);

    JobResult r;
    std::error_code ec;
    const fs::path logFolder = !env_.logFolder.empty() ? env_.logFolder : env_.platform ? DefaultLogFolder(*env_.platform) : fs::path();
    r.logFile = !req.logFile.empty() ? req.logFile : logFolder.empty() ? fs::path() : logFolder / LogFileName(ActionName(req.action));
    log_.Close();
    if (!r.logFile.empty() && !log_.Open(r.logFile)) log_.Warn("could not open the log file " + PathText(r.logFile));
    if (!env_.platform) { r.message = "no platform backend"; return r; }

    const bool haveSource = source_ && source_->Has();
    const Manifest* m = haveSource ? &source_->manifest : nullptr;
    fs::path root = req.root;
    if (root.empty() && req.action == Action::Install && m) root = DefaultRoot(*env_.platform, req.scope, *m, req.sideBySide);
    if (haveSource) log_.Info(std::string("source: ") + SourceKindName(source_->kind) + " " + source_->where + " (" + m->product + " " +
                              m->version + ", " + ChannelName(m->channel) + ", manifest " + source_->manifestSha256.substr(0, 12) + ")");

    Scope jobScope = req.scope;
    std::string jobProduct = m ? m->product : std::string();
    if (req.action != Action::Install && !root.empty()) {
        Record have;
        std::string ignored;
        if (ReadRecordAt(root, have, ignored)) { jobScope = have.scope; jobProduct = have.manifest.product; }
    }
    if (!root.empty()) {
        const TargetVerdict tv0 = CheckTarget(root, jobScope, *env_.platform);
        if (tv0.ok) root = tv0.folder;
    }
    r.root = root;
    const fs::path maint = jobProduct.empty() ? fs::path() : MaintenanceProgramPath(env_, jobScope, jobProduct, root);
    auto copyMaintenance = [&] {
        if (env_.selfExe.empty() || maint.empty()) return;
        std::error_code e2;
        if (fs::exists(SysPath(maint), e2) && fs::equivalent(SysPath(maint), SysPath(env_.selfExe), e2)) return;   // running from it
        const std::uint64_t n = env_.selfBytes ? env_.selfBytes : fs::file_size(SysPath(env_.selfExe), e2);
        std::string err;
        if (CopyPrefix(env_.selfExe, n, maint, err)) {
#ifndef _WIN32
            fs::permissions(SysPath(maint), fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, e2);
#endif
            log_.Info("the maintenance program is " + PathText(maint));
            for (const auto& f : env_.maintenanceFiles) {
                std::string w;
                const fs::path to = maint.parent_path() / RelPath(f.first);
                MakeDirs(to.parent_path(), e2);
                if (!WriteDurable(to, f.second, w)) log_.Warn("could not write " + PathText(to) + " next to it: " + w);
            }
        } else {
            log_.Warn("could not copy the maintenance program: " + err);
        }
    };

    Context ctx = MakeContext(req, maint);
    OpReport rep;
    switch (req.action) {
        case Action::Install: {
            if (!m) { r.exitCode = kExitSource; r.message = "This installer has no files to install from."; phase_.store(int(Phase::Done)); return r; }
            std::set<std::string> sel;
            std::string err;
            if (!ResolveSelection(*m, req.components, !req.componentsGiven, sel, err)) {
                r.exitCode = kExitUsage;
                r.message = err;
                phase_.store(int(Phase::Done));
                return r;
            }
            bytesTotal_.store(m->BytesOf(sel));
            const TargetVerdict tv = CheckTarget(root, req.scope, *env_.platform);
            const bool fresh = tv.ok && NothingInstalledIn(tv.folder);
            if (tv.ok && !tv.needsElevation && fresh) copyMaintenance();
            InstallRequest ir;
            ir.manifest = *m;
            ir.root = root;
            ir.scope = req.scope;
            ir.components = req.components;
            ir.useDefaults = !req.componentsGiven;
            rep = Install(ir, ctx);
            if (rep.outcome == Outcome::Crashed) break;
            if (!rep.ok() && cancel_.load() && fresh) DiscardFreshInstall(tv.folder, req.scope);
            if (!rep.ok() && fresh && !HasPending(tv.folder)) {   // nothing was installed: no maintenance copy either
                Index index;
                std::string e2;
                if (LoadIndex(IndexFolderOf(env_, req.scope), index, e2) && !index.Find(tv.folder)) {
                    std::error_code ec2;
                    okaylongpath::RemoveAll(maint.parent_path(), ec2);
                }
            }
            if (rep.ok()) r.message = "Installed " + m->displayName + " " + m->version + " in " + PathText(tv.folder) + ".";
            break;
        }
        case Action::Modify: {
            Record rec;
            std::string err;
            if (!ReadRecordAt(root, rec, err)) { rep.error = err; break; }
            if (!m || !SameRelease(*m, rec.manifest)) {
                r.exitCode = kExitSource;
                r.message = "To change the components of " + rec.manifest.displayName + " " + rec.manifest.version +
                            ", use the installer of that version (this one " + (m ? "carries " + m->version : std::string("has no files")) + ").";
                phase_.store(int(Phase::Done));
                return r;
            }
            std::vector<std::string> comps = req.components;
            if (!req.componentsGiven) comps.assign(rec.selected.begin(), rec.selected.end());
            std::set<std::string> sel;
            if (ResolveSelection(*m, comps, false, sel, err)) bytesTotal_.store(m->BytesOf(sel));
            rep = Modify(root, *m, comps, ctx);
            if (rep.ok()) r.message = rep.nothingToDo ? "Those components were already installed." : "The components were changed.";
            break;
        }
        case Action::Repair:
        case Action::Verify: {
            Record rec;
            std::string err;
            // A journal damaged beyond reading (stage 7, follow-up 13): never guessed at. Only --repair with
            // --set-aside-damaged-journal (the window's "Set the damaged journal aside and check all files") moves it aside;
            // then every file is checked against the record below and the wrong ones repaired.
            if (const JournalCheck jc = InspectJournal(root); jc.damaged) {
                if (req.action == Action::Repair && req.setAsideJournal) {
                    const SetAsideResult sa = SetAsideDamagedJournal(root, env_.fault, &log_);
                    if (sa.crashed) { rep.outcome = Outcome::Crashed; break; }
                    if (!sa.ok) {
                        r.exitCode = sa.busy ? kExitBusy : kExitJournalDamaged;
                        r.message = "The damaged journal could not be set aside: " + sa.error;
                        r.journalDamaged = !sa.busy;
                        r.journalFile = jc.file;
                        phase_.store(int(Phase::Done));
                        log_.Error(r.message);
                        return r;
                    }
                    r.setAsideTo = sa.movedTo;
                    log_.Warn("the damaged journal was set aside as " + PathText(sa.movedTo) + "; every file is checked now");
                } else {
                    r.exitCode = kExitJournalDamaged;
                    r.journalDamaged = true;
                    r.journalFile = jc.file;
                    r.message = "The journal of an earlier, interrupted change is damaged and cannot be read (" + PathText(jc.file) + ": " +
                                jc.why + "). Nothing was changed, and nothing can be undone from it. Set it aside and check all files: "
                                "OkayInstaller --repair --set-aside-damaged-journal --dir \"" + PathText(root) + "\" (it is kept, renamed).";
                    phase_.store(int(Phase::Done));
                    log_.Error(r.message);
                    return r;
                }
            }
            if (!ReadRecordAt(root, rec, err)) { rep.error = err; break; }
            if (!VerifyInstall(root, r.bad, err, [this] { return WaitWhilePaused(); })) {
                rep.error = err;
                rep.outcome = cancel_.load() ? Outcome::RolledBack : Outcome::BadPlan;
                break;
            }
            for (const std::string& b : r.bad) log_.Warn("missing or changed: " + b);
            if (r.bad.empty() && FullCheckOwed(root)) {   // the full check after a set-aside is done: every file is right
                ClearFullCheckOwed(root);
                log_.Info("every file was checked after the damaged journal was set aside: all are right");
            }
            if (req.action == Action::Verify || r.bad.empty()) {
                rep.outcome = Outcome::Ok;
                rep.nothingToDo = r.bad.empty();
                if (r.bad.empty()) r.message = "All " + std::to_string(rec.manifest.files.size()) + " files are right.";
                else {
                    phase_.store(int(Phase::Done));
                    r.outcome = Outcome::Ok;
                    r.exitCode = kExitDamaged;
                    r.message = std::to_string(r.bad.size()) + " of " + std::to_string(rec.manifest.files.size()) +
                                " files are missing or changed. Nothing was changed; Repair puts them back.";
                    log_.Warn(r.message);
                    return r;
                }
                break;
            }
            if (!m || !SameRelease(*m, rec.manifest)) {
                r.exitCode = kExitSource;
                r.message = std::to_string(r.bad.size()) + " files are missing or changed, but this installer " +
                            (m ? "carries version " + m->version : std::string("has no files")) + ", not " + rec.manifest.version +
                            ". Use the installer of " + rec.manifest.version + " to repair.";
                phase_.store(int(Phase::Done));
                log_.Error(r.message);
                return r;
            }
            for (const FileEntry& f : rec.manifest.files)
                if (std::find(r.bad.begin(), r.bad.end(), f.path) != r.bad.end()) bytesTotal_.fetch_add(f.size);
            rep = Repair(root, ctx);
            if (rep.ok()) {
                r.message = "Repaired " + std::to_string(rep.badFiles.size()) + " files.";
                if (FullCheckOwed(root)) {   // checked in full and repaired: the set-aside's check is done
                    ClearFullCheckOwed(root);
                    log_.Info("every file was checked and repaired after the damaged journal was set aside");
                }
            }
            break;
        }
        case Action::Update: {
            if (!m) { r.exitCode = kExitSource; r.message = "This installer has no files to update with."; phase_.store(int(Phase::Done)); return r; }
            copyMaintenance();
            bytesTotal_.store(m->BytesOf(std::set<std::string>()));
            rep = Update(root, *m, ctx);
            if (rep.ok())   // only the files whose SHA-256 differ were put (okaychanged::Decide); none: the version label moved forward
                r.message = rep.filesWritten == 0 ? "Updated to " + m->version + ": no program files changed, so nothing was downloaded."
                                                  : "Updated to " + m->version + " (" + std::to_string(rep.filesWritten) + " changed files).";
            break;
        }
        case Action::Uninstall: {
            rep = Uninstall(root, ctx);
            r.kept = rep.kept;
            if (rep.ok() && !maint.empty()) {   // the maintenance copy (it stays when it is the program running now: the next run sweeps it)
                std::error_code e2;
                if (!(fs::exists(SysPath(maint), e2) && !env_.selfExe.empty() && fs::equivalent(SysPath(maint), SysPath(env_.selfExe), e2))) okaylongpath::RemoveAll(maint.parent_path(), e2);
            }
            if (rep.ok()) {
                r.message = "Removed. Your projects, settings and other files were kept";
                r.message += rep.kept.empty() ? "." : " (" + std::to_string(rep.kept.size()) + " in " + PathText(root) + ").";
            }
            break;
        }
        case Action::Recover: {
            r.recovered = RecoverAll(ctx);
            rep.outcome = Outcome::Ok;
            for (const RecoverResult& rr : r.recovered)
                if (rr.outcome == Outcome::RollbackFailed || rr.outcome == Outcome::Crashed) {
                    rep.outcome = rr.outcome;
                    rep.error = rr.error;
                    if (rr.damaged) {   // Finish and Undo cannot help: say what can
                        rep.journalDamaged = true;
                        rep.journalFile = rr.journalFile;
                        rep.error = "The journal at " + PathText(rr.journalFile) + " is damaged and cannot be read (" + rr.error +
                                    "), so the change can be neither finished nor undone. Set it aside and check all files (--repair "
                                    "--set-aside-damaged-journal).";
                    }
                }
            // Fresh installs that stopped before their journal was written (while the files were being fetched).
            for (const Installation& in : DetectInstalls(env_)) {
                if (in.state != InstallState::Pending || HasPending(in.entry.root)) continue;
                if (req.recover == RecoverChoice::Finish && m && m->product == in.entry.product && m->version == in.entry.version) {
                    InstallRequest ir;
                    ir.manifest = *m;
                    ir.root = in.entry.root;
                    ir.scope = in.entry.scope;
                    const OpReport ins = Install(ir, ctx);
                    if (!ins.ok()) { rep.outcome = ins.outcome; rep.error = ins.error; }
                } else {
                    DiscardFreshInstall(in.entry.root, in.entry.scope);
                }
            }
            if (rep.outcome == Outcome::Ok)
                r.message = req.recover == RecoverChoice::Finish ? "The interrupted change was finished." : "The interrupted change was undone.";
            break;
        }
        case Action::List:
        case Action::Sdks:
        case Action::None: rep.outcome = Outcome::Ok; break;
    }
    if (rep.outcome == Outcome::Crashed) {   // tests only: the process "loses power" here (Unattended ends at once)
        r.outcome = Outcome::Crashed;
        r.exitCode = kExitRollbackFailed;
        r.message = "crashed (test)";
        return r;
    }
    if (rep.journalDamaged) { r.journalDamaged = true; r.journalFile = rep.journalFile; }
    JobResult out = Finish(std::move(r), rep);
    if (!out.setAsideTo.empty()) out.message = "The damaged journal was set aside as " + PathText(out.setAsideTo) + ". " + out.message;
    return out;
}

}  // namespace okayinstall::app
