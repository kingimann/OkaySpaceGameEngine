// OkayInstaller core: install, repair, modify, update and uninstall (Operations.hpp). Our own design on top of the
// transaction (Transaction.cpp); see the header for the rules.
#include "okayinstall/Operations.hpp"
#include "okayinstall/LongPath.hpp"
#include "LongPathForm.hpp"   // ListDir / WalkTree / RemoveAll / IsEmptyDir: folder walks safe past MAX_PATH (stage 8)
#include "ChangedFiles.hpp"   // shared/: okaychanged::Decide, which files an update really changes (the launcher and the editor share it)

#include <algorithm>
#include <map>
#include <system_error>

#include "ProjectDelete.hpp"
#include "okay/Core/FileCopy.hpp"   // okay::CopyFileOver: MinGW copy_file with overwrite_existing fails over an existing file
#include "okay/Core/StringUtil.hpp"
#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/Download.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/InstallLog.hpp"

namespace okayinstall {

Payload FolderPayload(const fs::path& folder) {
    Payload p;
    p.fetch = [folder](const FileEntry& f, const fs::path& dest, std::string& err) {
        const fs::path from = ResolveInside(folder, f.source.empty() ? f.path : f.source, &err);
        if (from.empty()) return false;
        std::error_code ec;
        okay::CopyFileOver(SysPath(from), SysPath(dest), ec);
        if (ec) { err = "cannot copy " + PathText(from) + ": " + ec.message(); return false; }
        return true;
    };
    return p;
}

Payload DownloadPayload(Downloader& downloader, std::function<std::string(const FileEntry&)> urlFor) {
    Payload p;
    p.fetch = [&downloader, urlFor](const FileEntry& f, const fs::path& dest, std::string& err) {
        DownloadItem it;
        it.url = urlFor(f);
        it.sha256 = f.sha256;
        it.size = f.size;
        it.dest = dest;
        const DownloadReport r = downloader.Run({it});
        if (r.AllDone()) return true;
        err = r.paused ? "the download was paused; run again to continue where it stopped" : r.errors.empty() ? "download failed" : r.errors[0];
        return false;
    };
    return p;
}

bool NothingInstalledIn(const fs::path& root) {
    std::error_code ec;
    if (!fs::exists(SysPath(root), ec)) return true;
    if (fs::exists(SysPath(MetaFolder(root) / "record.json"), ec)) return false;
    std::vector<okaylongpath::DirEntry> entries;
    okaylongpath::ListDir(root, entries, ec);
    for (const okaylongpath::DirEntry& e : entries)
        if (e.path.filename() != kMetaDir) return false;
    return true;
}

bool ReadRecordAt(const fs::path& root, Record& out, std::string& err) {
    std::string text;
    if (!ReadSmallFile(MetaFolder(root) / "record.json", text, kMaxManifestBytes, err)) {
        err = "no install was found in " + PathText(root);
        return false;
    }
    return ParseRecord(text, out, err);
}

namespace {

fs::path IndexFolderFor(const Context& ctx, Scope s) {
    const fs::path& over = s == Scope::AllUsers ? ctx.systemIndexFolder : ctx.userIndexFolder;
    return !over.empty() ? over : IndexFolder(*ctx.platform, s);
}

void LogLine(Context& ctx, LogLevel lv, const std::string& m) { if (ctx.hooks.log) ctx.hooks.log->Write(lv, m); }

fs::path LockPath(const fs::path& root) { return MetaFolder(root) / "lock"; }

void UpdateIndex(Context& ctx, Scope scope, const fs::path& root, const Manifest* m, bool pending, bool remove);
void RemoveLeftovers(const fs::path& root, bool wholeMeta);

// After a recovery: the list of installs says what is now true. `canClean`: the lock is released, so the installer's
// folder of an install that is gone may be removed.
void AfterRecover(Context& ctx, Scope scope, const fs::path& root, const RecoverResult& rr, bool canClean) {
    if (!rr.found) return;
    std::error_code ec;
    Record rec;
    std::string err;
    const bool haveRecord = ReadRecordAt(root, rec, err);
    if (rr.outcome == Outcome::Ok && haveRecord) {
        UpdateIndex(ctx, scope, root, &rec.manifest, false, false);
    } else if (!haveRecord && rr.outcome != Outcome::RollbackFailed && !fs::exists(SysPath(StagingFolder(root)), ec)) {
        UpdateIndex(ctx, scope, root, nullptr, false, true);   // a fresh install put back, or an uninstall finished
        if (canClean) RemoveLeftovers(root, true);
    }
    if (ctx.hooks.log)
        ctx.hooks.log->Write(rr.outcome == Outcome::RollbackFailed ? LogLevel::Error : LogLevel::Info,
                             std::string("recovered an interrupted ") + TxnKindName(rr.kind) + ": " + OutcomeName(rr.outcome) +
                                 (rr.error.empty() ? "" : " (" + rr.error + ")"));
}


// Checks shared by every operation: the folder, the lock, an interrupted earlier change. False with rep filled.
bool Begin(const fs::path& rootIn, Scope scope, Context& ctx, FileLock& lock, OpReport& rep, fs::path& root, bool create) {
    if (!ctx.platform) { rep.error = "no platform backend"; return false; }
    rep.target = CheckTarget(rootIn, scope, *ctx.platform);
    if (!rep.target.ok) { rep.error = "That folder cannot be used: " + rep.target.reason + "."; return false; }
    if (rep.target.needsElevation) {
        rep.error = "Installing in " + PathText(rep.target.folder) + " needs administrator rights. Run the installer as an "
                    "administrator, or install for yourself only.";
        return false;
    }
    root = rep.target.folder;
    std::error_code ec;
    if (!create && !fs::is_directory(SysPath(MetaFolder(root)), ec)) { rep.error = "no install was found in " + PathText(root); return false; }
    if (!lock.Acquire(LockPath(root), rep.error)) { rep.outcome = Outcome::Busy; return false; }
    if (HasPending(root)) {
        const RecoverResult rr = Recover(root, ctx.recoverMode, ctx.hooks);
        AfterRecover(ctx, scope, root, rr, false);
        if (rr.outcome == Outcome::RollbackFailed || rr.outcome == Outcome::Crashed) {
            rep.outcome = rr.outcome;
            rep.journalDamaged = rr.damaged;
            rep.journalFile = rr.journalFile;
            rep.error = rr.damaged ? "The journal of an earlier, interrupted change is damaged and cannot be read (" + PathText(rr.journalFile) +
                                         ": " + rr.error + "), so nothing can be undone from it. Set it aside and check all files "
                                         "(--repair --set-aside-damaged-journal)."
                                   : "An earlier change to this install was interrupted and could not be put back: " + rr.error;
            return false;
        }
    }
    return true;
}

bool SameSizeAndHash(const fs::path& p, const FileEntry& f, bool hash) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(SysPath(p), ec);
    if (ec || st.type() != fs::file_type::regular) return false;
    if (fs::file_size(SysPath(p), ec) != f.size || ec) return false;
    if (!hash) return true;
    std::string got;
    return HashFile(p, got) && got == f.sha256;
}

// The parent folders of a relative path, shallowest first ("a", "a/b" for "a/b/c.txt").
std::vector<std::string> ParentsOf(const std::string& rel) {
    std::vector<std::string> out;
    for (std::size_t i = rel.find('/'); i != std::string::npos; i = rel.find('/', i + 1)) out.push_back(rel.substr(0, i));
    return out;
}

struct Change {
    TxnKind kind = TxnKind::Install;
    Scope scope = Scope::PerUser;
    const Record* old = nullptr;        ///< null: Install
    const Manifest* next = nullptr;     ///< null: Uninstall
    std::set<std::string> selection;
    bool rootIsNew = false;
    std::string installedAt;
};

// Plan, stage and apply one change. `root` is checked, locked and recovered.
OpReport Execute(const fs::path& root, const Change& ch, Context& ctx) {
    OpReport rep;
    rep.outcome = Outcome::Ok;
    std::map<std::string, const FileEntry*> oldFiles, newFiles;   // by FoldNameCase(path): one key per file Windows stores (stage 6, bug 3)
    if (ch.old) for (const FileEntry& f : ch.old->manifest.files) oldFiles[FoldNameCase(f.path)] = &f;
    if (ch.next) for (const FileEntry* f : ch.next->FilesOf(ch.selection)) newFiles[FoldNameCase(f->path)] = f;

    std::vector<const FileEntry*> puts;
    std::vector<std::string> removes;
    const std::vector<const FileEntry*> wanted = ch.next ? ch.next->FilesOf(ch.selection) : std::vector<const FileEntry*>();
    std::map<std::string, fs::path> targets;   // by the manifest's path
    for (const FileEntry* f : wanted) {
        std::string why;
        const fs::path target = ResolveInside(root, f->path, &why);
        if (target.empty()) { rep.outcome = Outcome::BadPlan; rep.error = "\"" + f->path + "\": " + why; return rep; }
        targets[f->path] = target;
    }
    if (ch.kind == TxnKind::Repair) {
        for (const FileEntry* f : wanted)
            if (!SameSizeAndHash(targets[f->path], *f, true)) { rep.badFiles.push_back(f->path); puts.push_back(f); }
    } else if (!wanted.empty()) {
        // Only the files whose size or SHA-256 differ from the installed ones are put (okaychanged::Decide, the rule the launcher's and the
        // editor's update checks share). A file the record already has with the same SHA-256 is only size-checked (Repair hashes all).
        std::vector<okaychanged::Published> list;
        std::map<std::string, const FileEntry*> byPath;
        for (const FileEntry* f : wanted) { list.push_back({f->path, f->size, f->sha256}); byPath[f->path] = f; }
        const okaychanged::Decision d = okaychanged::Decide(list, true, [&](const okaychanged::Published& p) {
            const FileEntry& f = *byPath[p.name];
            auto o = oldFiles.find(FoldNameCase(f.path));
            const bool sameAsRecorded = o != oldFiles.end() && o->second->sha256 == f.sha256;
            return SameSizeAndHash(targets[f.path], f, !sameAsRecorded) ? okaychanged::InstalledFile::Same : okaychanged::InstalledFile::Changed;
        });
        for (const FileEntry* f : wanted)   // (Unknown cannot happen for a validated manifest; it would put every file, as before)
            if (d.verdict != okaychanged::Verdict::NothingChanged && (d.verdict == okaychanged::Verdict::Unknown || d.Changed(f->path))) puts.push_back(f);
        if (ch.kind == TxnKind::Update) LogLine(ctx, LogLevel::Info, okaychanged::DecisionLogLine(ch.next->version, d));
    }
    for (const auto& kv : oldFiles)
        if (!newFiles.count(kv.first)) removes.push_back(kv.second->path);

    const bool versionSame = ch.old && ch.next && ch.old->manifest.version == ch.next->version;
    if (puts.empty() && removes.empty() && ch.kind != TxnKind::Install && ch.kind != TxnKind::Uninstall &&
        (ch.kind == TxnKind::Repair || (versionSame && ch.old->selected == ch.selection))) {
        rep.nothingToDo = true;
        LogLine(ctx, LogLevel::Info, std::string(TxnKindName(ch.kind)) + ": nothing to change");
        return rep;
    }

    // Preflight (not for an uninstall: it only frees space).
    if (ch.kind != TxnKind::Uninstall) {
        std::uint64_t bytes = 0;
        for (const FileEntry* f : puts) bytes += f->size;
        rep.preflight = Preflight(ctx.requirements, ctx.facts, root, bytes, ctx.freeSpace);
        for (const Finding& fd : rep.preflight.findings)
            LogLine(ctx, fd.severity == Severity::Block ? LogLevel::Error : LogLevel::Warn, fd.what);
        if (!rep.preflight.ok) {
            rep.outcome = Outcome::BadPlan;
            rep.error = rep.preflight.findings.empty() ? "the checks before installing failed" : rep.preflight.findings.front().what;
            return rep;
        }
    }

    // Stage every new file and check it. Staged files survive a failure here, so the next run reuses them.
    const fs::path staging = StagingFolder(root);
    std::error_code ec;
    MakeDirs(staging, ec);
    Plan plan;
    plan.kind = ch.kind;
    plan.root = root;
    plan.rootIsNew = ch.rootIsNew;
    std::map<std::string, int> seenSha;
    std::vector<Op> putOps;
    for (const FileEntry* f : puts) {
        if (ctx.hooks.cancelled && ctx.hooks.cancelled()) { rep.outcome = Outcome::RolledBack; rep.error = "cancelled; nothing was changed"; return rep; }
        const int n = seenSha[f->sha256]++;
        const std::string name = f->sha256 + (n ? "." + std::to_string(n) : std::string());
        const fs::path dest = staging / name;
        if (!SameSizeAndHash(dest, *f, true)) {
            fs::remove(SysPath(dest), ec);
            std::string err;
            if (!ctx.payload.fetch) err = "no source for the files";
            // (the payload writes `dest` itself: it gets the long form on Windows, LongPath.hpp)
            else if (ctx.payload.fetch(*f, SysPath(dest), err) && !SameSizeAndHash(dest, *f, true)) {
                fs::remove(SysPath(dest), ec);
                err = "\"" + f->path + "\" does not match its SHA-256 (refused)";
            }
            if (!err.empty()) {
                LogLine(ctx, LogLevel::Error, "could not get \"" + f->path + "\": " + err);
                rep.outcome = Outcome::RolledBack;
                rep.error = "Nothing was changed: could not get \"" + f->path + "\": " + err;
                return rep;
            }
        }
        Op op;
        op.kind = OpKind::PutFile;
        op.path = f->path;
        op.staged = name;
        op.size = f->size;
        op.sha256 = f->sha256;
        putOps.push_back(std::move(op));
    }

    // Folders to make (shallowest first), the files, the removals, folders that may now be empty (deepest first).
    std::set<std::string> made;
    for (const FileEntry* f : puts)
        for (const std::string& d : ParentsOf(f->path)) {
            if (made.count(FoldNameCase(d))) continue;
            made.insert(FoldNameCase(d));
            if (!fs::exists(SysPath(root / RelPath(d)), ec)) {
                Op op;
                op.kind = OpKind::MakeDir;
                op.path = d;
                plan.ops.push_back(op);
            }
        }
    for (Op& op : putOps) plan.ops.push_back(std::move(op));
    std::set<std::string> emptied;
    for (const std::string& r : removes) {
        Op op;
        op.kind = OpKind::RemoveFile;
        op.path = r;
        plan.ops.push_back(op);
        for (const std::string& d : ParentsOf(r)) emptied.insert(d);
    }
    std::vector<std::string> dirs(emptied.begin(), emptied.end());
    std::sort(dirs.begin(), dirs.end(), [](const std::string& a, const std::string& b) {
        const auto da = std::count(a.begin(), a.end(), '/'), db = std::count(b.begin(), b.end(), '/');
        return da != db ? da > db : a > b;
    });
    for (const std::string& d : dirs) {
        Op op;
        op.kind = OpKind::RemoveDir;
        op.path = d;
        plan.ops.push_back(op);
    }

    // The platform's own steps (Apps & features, shortcuts): after the files, before the record.
    if (ctx.platformSteps) {
        StepRequest sr;
        sr.kind = ch.kind;
        sr.scope = ch.scope;
        sr.root = root;
        sr.old = ch.old;
        sr.next = ch.next;
        if (ch.next) sr.selection = ch.selection;
        std::vector<Op> extra;
        std::string err;
        if (!ctx.platformSteps(sr, extra, err)) {
            rep.outcome = Outcome::BadPlan;
            rep.error = "Nothing was changed: " + err;
            return rep;
        }
        for (Op& op : extra) {
            if (op.kind != OpKind::Custom || !ctx.hooks.custom.count(op.handler)) {
                rep.outcome = Outcome::BadPlan;
                rep.error = "a platform step names no known handler (\"" + op.handler + "\")";
                return rep;
            }
            plan.ops.push_back(std::move(op));
        }
    }

    // The record goes last: an install whose record is there is complete.
    Op rec;
    rec.path = kRecordRel;
    if (ch.next) {
        Record r;
        r.manifest = *ch.next;
        r.manifest.files.clear();
        for (const FileEntry* f : ch.next->FilesOf(ch.selection)) r.manifest.files.push_back(*f);
        r.scope = ch.scope;
        r.selected = ch.selection;
        r.installedAt = ch.installedAt.empty() ? UtcNow() : ch.installedAt;
        const std::string text = WriteRecord(r);
        std::string err;
        if (!WriteDurable(staging / "record.json", text, err)) { rep.outcome = Outcome::RolledBack; rep.error = err; return rep; }
        std::uint8_t d[32];
        okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
        rec.kind = OpKind::PutFile;
        rec.staged = "record.json";
        rec.size = text.size();
        rec.sha256 = HexOf(d, sizeof d);
    } else {
        rec.kind = OpKind::RemoveFile;
    }
    plan.ops.push_back(rec);

    const TxnResult tr = Apply(plan, ctx.hooks);
    rep.outcome = tr.outcome;
    rep.error = tr.error;
    rep.filesWritten = puts.size();
    rep.filesRemoved = removes.size();
    return rep;
}

void UpdateIndex(Context& ctx, Scope scope, const fs::path& root, const Manifest* m, bool pending, bool remove) {
    const fs::path folder = IndexFolderFor(ctx, scope);
    Index index;
    std::string err;
    if (!LoadIndex(folder, index, err)) LogLine(ctx, LogLevel::Warn, "the list of installs was damaged and is written again: " + err);
    if (remove) index.Remove(root);
    else {
        IndexEntry e;
        e.product = m->product;
        e.displayName = m->displayName;
        e.version = m->version;
        e.channel = m->channel;
        e.scope = scope;
        e.root = root;
        e.pending = pending;
        index.Upsert(e);
    }
    if (!SaveIndex(folder, index, err)) LogLine(ctx, LogLevel::Error, "could not save the list of installs: " + err);
}

// After the lock is released: the installer's own folder of a removed or never-finished install, and the root itself
// when nothing else is in it.
void RemoveLeftovers(const fs::path& root, bool wholeMeta) {
    std::error_code ec;
    if (wholeMeta) {
        // Everything of ours goes, except a journal that was set aside as damaged: that one is never deleted by us (the
        // person may want to look at it; stage 7, follow-up 13).
        std::vector<fs::path> ours;
        bool keep = false;
        std::vector<okaylongpath::DirEntry> entries;
        okaylongpath::ListDir(MetaFolder(root), entries, ec);
        for (const okaylongpath::DirEntry& e : entries) {
            const std::string name = e.path.filename().u8string();
            const std::string suffix = kDamagedSuffix;
            if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) keep = true;
            else ours.push_back(e.path);
        }
        ec.clear();
        if (!keep) okaylongpath::RemoveAll(MetaFolder(root), ec);
        else
            for (const fs::path& p : ours) okaylongpath::RemoveAll(p, ec);
    } else {
        fs::remove(SysPath(LockPath(root)), ec);
        if (okaylongpath::IsEmptyDir(MetaFolder(root), ec)) fs::remove(SysPath(MetaFolder(root)), ec);
    }
    if (okaylongpath::IsEmptyDir(root, ec)) fs::remove(SysPath(root), ec);
}

std::vector<std::string> FilesLeft(const fs::path& root, std::size_t max) {
    std::vector<std::string> out;
    std::error_code ec;
    okaylongpath::WalkTree(root, [&](const okaylongpath::DirEntry& e) {   // entries are root's path plus their names
        if (out.size() >= max) return false;
        if (!e.directory) out.push_back(e.path.lexically_relative(root).generic_u8string());
        return true;
    }, ec);
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

OpReport Install(const InstallRequest& req, Context& ctx) {
    OpReport rep;
    std::string err;
    if (!ValidateManifest(req.manifest, err)) { rep.error = "The manifest is not valid: " + err; return rep; }
    Change ch;
    ch.kind = TxnKind::Install;
    ch.scope = req.scope;
    ch.next = &req.manifest;
    if (!ResolveSelection(req.manifest, req.components, req.useDefaults, ch.selection, err)) { rep.error = err; return rep; }
    std::error_code ec;
    fs::path root;
    {
        // Is the folder new? (Checked before Begin makes the installer's folder in it for the lock.)
        const TargetVerdict v = ctx.platform ? CheckTarget(req.root, req.scope, *ctx.platform) : TargetVerdict();
        ch.rootIsNew = v.ok && NothingInstalledIn(v.folder);
    }
    FileLock lock;
    if (!Begin(req.root, req.scope, ctx, lock, rep, root, true)) return rep;
    if (fs::exists(SysPath(MetaFolder(root) / "record.json"), ec)) {
        Record have;
        ReadRecordAt(root, have, err);
        rep.outcome = Outcome::BadPlan;
        rep.error = "Something is already installed here (" + have.manifest.displayName + " " + have.manifest.version +
                    "). Use Update, Repair or Modify instead.";
        return rep;
    }
    LogLine(ctx, LogLevel::Info, "install " + req.manifest.product + " " + req.manifest.version + " (" +
                                     ChannelName(req.manifest.channel) + ", " + ScopeName(req.scope) + ") into " + PathText(root));
    UpdateIndex(ctx, req.scope, root, &req.manifest, true, false);   // a crash from here on shows as "unfinished"
    OpReport r = Execute(root, ch, ctx);
    r.target = rep.target;
    lock.Release();
    if (r.ok()) {
        UpdateIndex(ctx, req.scope, root, &req.manifest, false, false);
        RemoveLeftovers(root, false);
    } else if (r.outcome == Outcome::RolledBack && HasPending(root) == false && !fs::exists(SysPath(StagingFolder(root)), ec)) {
        UpdateIndex(ctx, req.scope, root, nullptr, false, true);       // rolled back completely: no trace
        if (ch.rootIsNew) RemoveLeftovers(root, true);
    } else if (r.outcome == Outcome::BadPlan) {
        UpdateIndex(ctx, req.scope, root, nullptr, false, true);
        if (ch.rootIsNew) RemoveLeftovers(root, true);
    }
    return r;
}

OpReport Repair(const fs::path& rootIn, Context& ctx) {
    OpReport rep;
    Record rec;
    std::string err;
    if (!ReadRecordAt(rootIn, rec, err)) { rep.error = err; return rep; }
    FileLock lock;
    fs::path root;
    if (!Begin(rootIn, rec.scope, ctx, lock, rep, root, false)) return rep;
    if (!ReadRecordAt(root, rec, err)) { rep.error = err; return rep; }   // again: the recovery may have changed it
    Change ch;
    ch.kind = TxnKind::Repair;
    ch.scope = rec.scope;
    ch.old = &rec;
    ch.next = &rec.manifest;
    ch.selection = rec.selected;
    ch.installedAt = rec.installedAt;
    LogLine(ctx, LogLevel::Info, "repair " + rec.manifest.product + " " + rec.manifest.version + " in " + PathText(root));
    OpReport r = Execute(root, ch, ctx);
    r.target = rep.target;
    return r;
}

OpReport Modify(const fs::path& rootIn, const Manifest& full, const std::vector<std::string>& components, Context& ctx) {
    OpReport rep;
    Record rec;
    std::string err;
    if (!ValidateManifest(full, err)) { rep.error = "The manifest is not valid: " + err; return rep; }
    if (!ReadRecordAt(rootIn, rec, err)) { rep.error = err; return rep; }
    FileLock lock;
    fs::path root;
    if (!Begin(rootIn, rec.scope, ctx, lock, rep, root, false)) return rep;
    if (!ReadRecordAt(root, rec, err)) { rep.error = err; return rep; }
    if (full.product != rec.manifest.product || full.version != rec.manifest.version) {
        rep.error = "The manifest is for " + full.product + " " + full.version + ", but " + rec.manifest.product + " " +
                    rec.manifest.version + " is installed here.";
        return rep;
    }
    Change ch;
    ch.kind = TxnKind::Modify;
    ch.scope = rec.scope;
    ch.old = &rec;
    ch.next = &full;
    ch.installedAt = rec.installedAt;
    if (!ResolveSelection(full, components, false, ch.selection, err)) { rep.error = err; return rep; }
    LogLine(ctx, LogLevel::Info, "modify " + full.product + " " + full.version + " in " + PathText(root));
    OpReport r = Execute(root, ch, ctx);
    r.target = rep.target;
    return r;
}

OpReport Update(const fs::path& rootIn, const Manifest& next, Context& ctx) {
    OpReport rep;
    Record rec;
    std::string err;
    if (!ValidateManifest(next, err)) { rep.error = "The manifest is not valid: " + err; return rep; }
    if (!ReadRecordAt(rootIn, rec, err)) { rep.error = err; return rep; }
    FileLock lock;
    fs::path root;
    if (!Begin(rootIn, rec.scope, ctx, lock, rep, root, false)) return rep;
    if (!ReadRecordAt(root, rec, err)) { rep.error = err; return rep; }
    if (next.product != rec.manifest.product) { rep.error = "That manifest is for another product (" + next.product + ")."; return rep; }
    Change ch;
    ch.kind = TxnKind::Update;
    ch.scope = rec.scope;
    ch.old = &rec;
    ch.next = &next;
    // Keep what the person chose; add required components and default ones this version brings for the first time.
    for (const Component& c : next.components)
        if (c.required || rec.selected.count(c.id) || (c.selectedByDefault && !rec.manifest.FindComponent(c.id)))
            ch.selection.insert(c.id);
    LogLine(ctx, LogLevel::Info, "update " + next.product + " " + rec.manifest.version + " -> " + next.version + " (" +
                                     ChannelName(next.channel) + ") in " + PathText(root));
    OpReport r = Execute(root, ch, ctx);
    r.target = rep.target;
    if (r.ok()) UpdateIndex(ctx, rec.scope, root, &next, false, false);
    return r;
}

OpReport Uninstall(const fs::path& rootIn, Context& ctx) {
    OpReport rep;
    Record rec;
    std::string err;
    if (!ReadRecordAt(rootIn, rec, err)) { rep.error = err; return rep; }
    FileLock lock;
    fs::path root;
    if (!Begin(rootIn, rec.scope, ctx, lock, rep, root, false)) return rep;
    if (!ReadRecordAt(root, rec, err)) { rep.error = err; return rep; }
    Change ch;
    ch.kind = TxnKind::Uninstall;
    ch.scope = rec.scope;
    ch.old = &rec;
    LogLine(ctx, LogLevel::Info, "uninstall " + rec.manifest.product + " " + rec.manifest.version + " from " + PathText(root));
    OpReport r = Execute(root, ch, ctx);
    r.target = rep.target;
    lock.Release();
    if (r.ok()) {
        UpdateIndex(ctx, rec.scope, root, nullptr, false, true);
        RemoveLeftovers(root, true);
        std::error_code ec;
        if (fs::exists(SysPath(root), ec)) {
            r.kept = FilesLeft(root, 50);
            if (!r.kept.empty())
                LogLine(ctx, LogLevel::Info, std::to_string(r.kept.size()) + " file(s) the install did not make were kept in " + PathText(root));
        }
    }
    return r;
}

std::vector<RecoverResult> RecoverAll(Context& ctx) {
    std::vector<RecoverResult> out;
    if (!ctx.platform) return out;
    for (Scope s : {Scope::PerUser, Scope::AllUsers}) {
        Index index;
        std::string err;
        if (!LoadIndex(IndexFolderFor(ctx, s), index, err)) continue;
        for (const IndexEntry& e : index.entries) {
            if (!HasPending(e.root)) continue;
            FileLock lock;
            if (!lock.Acquire(LockPath(e.root), err)) continue;   // another installer is on it: leave it to that one
            out.push_back(Recover(e.root, ctx.recoverMode, ctx.hooks));
            lock.Release();
            AfterRecover(ctx, s, e.root, out.back(), true);
        }
    }
    return out;
}

}  // namespace okayinstall
