// OkayInstaller core: checking and repairing files against a list, with or without an install record (Verify.hpp).
// Our own design; the repair steps run through the core's journal (Transaction.cpp).
#include "okayinstall/Verify.hpp"
#include "okayinstall/LongPath.hpp"
#include "LongPathForm.hpp"   // ListDir / WalkTree / RemoveAll / IsEmptyDir: folder walks safe past MAX_PATH (stage 8)

#include <algorithm>
#include <set>
#include <system_error>

#include "okayinstall/Durable.hpp"
#include "okayinstall/InstallLog.hpp"
#include "okayinstall/Platform.hpp"
#include "okayinstall/SafePath.hpp"

namespace okayinstall {

namespace {

bool EndsWith(const std::string& s, const std::string& suffix) {
    return !suffix.empty() && s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

fs::path LockFile(const fs::path& root) { return MetaFolder(root) / "lock"; }

bool Exists(const fs::path& p) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(SysPath(p), ec);
    return !ec && st.type() != fs::file_type::not_found;
}

// "it is 12 bytes, not the 14 it should be" / "its checksum does not match" / "" when the file is the expected one.
std::string Mismatch(const fs::path& p, const FileEntry& f) {
    std::error_code ec;
    if (fs::symlink_status(SysPath(p), ec).type() != fs::file_type::regular) return "the file is missing";
    const std::uintmax_t got = fs::file_size(SysPath(p), ec);
    if (ec) return "its size cannot be read";
    if (got != f.size) return "it is " + std::to_string(got) + " bytes, not the " + std::to_string(f.size) + " it should be";
    std::string sha;
    if (!HashFile(p, sha)) return "it cannot be read to check it";
    if (sha != f.sha256) return "its checksum does not match";
    return {};
}

// The parent folders of a relative path, shallowest first.
std::vector<std::string> Parents(const std::string& rel) {
    std::vector<std::string> out;
    for (std::size_t i = rel.find('/'); i != std::string::npos; i = rel.find('/', i + 1)) out.push_back(rel.substr(0, i));
    return out;
}

// "target\nkept": both relative to the root, both checked again when the step runs (the journal is untrusted).
bool KeepOldPaths(const fs::path& root, const Op& op, fs::path& target, fs::path& kept, std::string& err) {
    const std::size_t nl = op.args.find('\n');
    if (nl == std::string::npos) { err = "the keep-old step is damaged"; return false; }
    target = ResolveInside(root, op.args.substr(0, nl), &err);
    if (target.empty()) return false;
    kept = ResolveInside(root, op.args.substr(nl + 1), &err);
    return !kept.empty();
}

}  // namespace

const char* FileStateWord(FileState s) {
    switch (s) {
    case FileState::Ok: return "OK";
    case FileState::Missing: return "missing";
    case FileState::Changed: return "changed";
    case FileState::Unreadable: return "could not be read";
    }
    return "";
}

// ---- checking ---------------------------------------------------------------------------------------------------------

CheckReport CheckFiles(const fs::path& root, const std::vector<FileEntry>& files, const CheckOptions& opt) {
    CheckReport r;
    const auto cancelled = [&] { return opt.cancelled && opt.cancelled(); };
    CheckProgress pr;
    pr.count = files.size();
    for (const FileEntry& f : files) pr.totalBytes += f.size;
    std::set<std::string> listed;   // lower case: Windows compares names without case
    std::set<std::string> dirs;     // folders that hold listed files ("" = the root)
    for (const FileEntry& f : files) {
        listed.insert(FoldNameCase(f.path));
        const std::size_t s = f.path.rfind('/');
        dirs.insert(s == std::string::npos ? std::string() : f.path.substr(0, s));
    }
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (cancelled()) { r.cancelled = true; return r; }
        const FileEntry& f = files[i];
        pr.index = i;
        pr.path = f.path;
        if (opt.progress) opt.progress(pr);
        ++r.checked;
        FileCheck c;
        c.index = i;
        auto bad = [&](FileState s, std::string detail) {
            c.state = s;
            c.detail = std::move(detail);
            r.bad.push_back(c);
        };
        std::string why;
        const fs::path full = ResolveInside(root, f.path, &why);
        if (full.empty()) { bad(FileState::Unreadable, "its path leads outside the install folder"); continue; }
        std::error_code ec;
        const fs::file_status st = fs::symlink_status(SysPath(full), ec);
        if (st.type() == fs::file_type::not_found) { bad(FileState::Missing, ""); pr.doneBytes += f.size; continue; }
        if (st.type() != fs::file_type::regular) { bad(FileState::Changed, "a folder or something else is there instead of the file"); continue; }
        const std::uintmax_t size = fs::file_size(SysPath(full), ec);
        if (ec) { bad(FileState::Unreadable, ec.message()); continue; }
        if (size != f.size) {
            bad(FileState::Changed, SizeText(size) + ", expected " + SizeText(f.size));
            pr.doneBytes += f.size;
            continue;
        }
        std::string got;
        const std::uint64_t before = pr.doneBytes;
        auto onBytes = [&](std::uint64_t n) {
            pr.doneBytes = before + n;
            if (opt.progress) opt.progress(pr);
        };
        const bool read = opt.hash ? opt.hash(full, got, opt.cancelled, onBytes) : HashFile(full, got, opt.cancelled, onBytes);
        pr.doneBytes = before + f.size;
        if (cancelled()) { r.cancelled = true; --r.checked; return r; }
        r.bytes += f.size;
        if (!read) { bad(FileState::Unreadable, "it is locked or in use"); continue; }
        if (FoldNameCase(got) != f.sha256) { bad(FileState::Changed, "its contents differ from the release"); continue; }
        ++r.ok;
    }
    // Extra files: one level in each folder that holds listed files (never a whole tree). Our own leftovers go.
    for (const std::string& d : dirs) {
        std::error_code ec;
        const fs::path dir = d.empty() ? root : ResolveInside(root, d);
        if (dir.empty()) continue;
        std::vector<std::string> names;
        std::vector<okaylongpath::DirEntry> entries;
        okaylongpath::ListDir(dir, entries, ec);
        for (const okaylongpath::DirEntry& e : entries) {
            std::error_code e2;
            if (e.directory || e.link || !fs::is_regular_file(SysPath(e.path), e2)) continue;
            names.push_back(e.path.filename().u8string());
            if (names.size() > 20000) break;
        }
        std::sort(names.begin(), names.end());
        for (const std::string& n : names) {
            const std::string rel = d.empty() ? n : d + "/" + n;
            if (listed.count(FoldNameCase(rel)) || (opt.skipExtra && opt.skipExtra(rel))) continue;
            if (EndsWith(n, opt.leftoverSuffix) && listed.count(FoldNameCase(rel.substr(0, rel.size() - opt.leftoverSuffix.size())))) {
                std::error_code e3;
                fs::remove(SysPath(dir / RelPath(n)), e3);
                if (!e3) { r.leftovers.push_back(rel); continue; }
            }
            if (opt.listExtra) r.extra.push_back(rel);
        }
    }
    return r;
}

// ---- repairing --------------------------------------------------------------------------------------------------------

void AddRepairHandlers(const fs::path& root, TxnHooks& hooks) {
    CustomHandler h;
    // Move the installed file aside (the running program can be renamed, not deleted). Safe to run again: a target that is
    // already gone was moved by the earlier run.
    h.apply = [root](const Op& op, std::string& err) {
        fs::path target, kept;
        if (!KeepOldPaths(root, op, target, kept, err)) return false;
        if (!Exists(target)) return true;
        return MoveDurable(target, kept, err);
    };
    // Put it back when the new file is not there (PutFile's own undo removes the new one first). With both there the step
    // never ran (the kept name was cleared before the change started), so nothing is touched.
    h.undo = [root](const Op& op, std::string& err) {
        fs::path target, kept;
        if (!KeepOldPaths(root, op, target, kept, err)) return false;
        if (!Exists(kept) || Exists(target)) return true;
        return MoveDurable(kept, target, err);
    };
    hooks.custom[kKeepOldHandler] = h;
}

bool TidyMetaFolder(const fs::path& root) {
    const fs::path meta = MetaFolder(root);
    std::error_code ec;
    if (!fs::exists(SysPath(meta), ec)) return true;
    if (HasPending(root) || fs::exists(SysPath(meta / "record.json"), ec)) return false;
    fs::remove(SysPath(LockFile(root)), ec);
    RemoveTempLeftovers(meta);
    // Our own staged repair copies that a roll-back left (nothing else: an install that is paused keeps its downloads there).
    std::vector<fs::path> ours;
    std::vector<okaylongpath::DirEntry> staged;
    okaylongpath::ListDir(StagingFolder(root), staged, ec);
    for (const okaylongpath::DirEntry& e : staged)
        if (e.path.filename().u8string().rfind("repair-", 0) == 0) ours.push_back(e.path);
    for (const fs::path& p : ours) fs::remove(SysPath(p), ec);
    ec.clear();
    if (okaylongpath::IsEmptyDir(StagingFolder(root), ec)) fs::remove(SysPath(StagingFolder(root)), ec);
    if (fs::is_directory(SysPath(TxnFolder(root)), ec) && okaylongpath::IsEmptyDir(TxnFolder(root), ec)) fs::remove(SysPath(TxnFolder(root)), ec);
    if (okaylongpath::IsEmptyDir(meta, ec)) fs::remove(SysPath(meta), ec);
    return !fs::exists(SysPath(meta), ec);
}

RecoverResult RecoverFolder(const fs::path& root, RecoverMode mode, InstallLog* log) {
    RecoverResult rr;
    if (!HasPending(root)) return rr;
    FileLock lock;
    std::string err;
    if (!lock.Acquire(LockFile(root), err)) {
        rr.found = true;
        rr.outcome = Outcome::Busy;
        rr.error = err;
        return rr;
    }
    TxnHooks hooks;
    hooks.log = log;
    AddRepairHandlers(root, hooks);
    rr = Recover(root, mode, hooks);
    lock.Release();
    TidyMetaFolder(root);
    return rr;
}

FileRepairResult RepairFiles(const fs::path& root, const std::vector<FileEntry>& files, const std::vector<std::size_t>& which,
                             const FileRepairOptions& opt) {
    FileRepairResult rr;
    const auto cancelled = [&] { return opt.cancelled && opt.cancelled(); };
    auto failAll = [&](std::size_t from, const std::string& why) {
        for (std::size_t k = from; k < which.size(); ++k)
            if (which[k] < files.size()) rr.failed.push_back({files[which[k]].path, why});
    };
    if (which.empty()) return rr;
    std::error_code ec;
    if (!fs::is_directory(SysPath(root), ec)) { failAll(0, "the install folder is not there"); return rr; }

    FileLock lock;
    std::string err;
    if (!lock.Acquire(LockFile(root), err)) { failAll(0, "another installer is changing this folder (" + err + ")"); return rr; }
    TxnHooks hooks;
    hooks.log = opt.log;
    hooks.fault = opt.fault;
    AddRepairHandlers(root, hooks);
    if (HasPending(root)) {   // an earlier repair stopped half-way: put it back first
        const RecoverResult rec = Recover(root, RecoverMode::RollBack, hooks);
        if (rec.outcome == Outcome::Crashed) { rr.crashed = true; return rr; }
        if (rec.outcome == Outcome::RollbackFailed) {
            failAll(0, "an earlier repair was interrupted and could not be put back (" + rec.error + ")");
            return rr;
        }
    }

    for (std::size_t k = 0; k < which.size(); ++k) {
        if (cancelled()) { rr.cancelled = true; rr.notTried = which.size() - k; break; }
        if (which[k] >= files.size()) continue;
        const FileEntry& f = files[which[k]];
        if (opt.progress) opt.progress(k, which.size(), f);
        auto failed = [&](const std::string& why) { rr.failed.push_back({f.path, why}); };
        if (opt.refused && opt.refused(f.path)) { failed("it is user data, which a repair never touches"); continue; }
        std::string why;
        const fs::path dest = ResolveInside(root, f.path, &why);
        if (dest.empty() || !IsHex64(f.sha256)) { failed("its path leads outside the install folder"); continue; }
        if (opt.inUse && opt.inUse(f)) { failed("the program is running: close it, then repair again"); continue; }
        if (!opt.payload.fetch) { failed("there is nowhere to download it from"); continue; }

        // Fetch to the staging name, then check it before anything else is touched.
        fs::path fetched;
        if (opt.stageSuffix.empty()) {
            MakeDirs(StagingFolder(root), ec);
            fetched = StagingFolder(root) / ("repair-" + f.sha256);
        } else {
            fetched = dest;
            fetched += fs::u8path(opt.stageSuffix);
            MakeDirs(dest.parent_path(), ec);   // (a missing folder: made here, kept if the repair fails)
        }
        fs::remove(SysPath(fetched), ec);
        std::string ferr;
        if (!opt.payload.fetch(f, SysPath(fetched), ferr)) {   // (the caller writes it: the long form on Windows, LongPath.hpp)
            fs::remove(SysPath(fetched), ec);
            if (cancelled()) { rr.cancelled = true; rr.notTried = which.size() - k; break; }
            failed("could not download it" + (ferr.empty() ? std::string() : " (" + ferr + ")"));
            continue;
        }
        if (const std::string bad = Mismatch(fetched, f); !bad.empty()) {
            fs::remove(SysPath(fetched), ec);
            failed("the download is not the published file (" + bad + "); the installed file was left as it was");
            continue;
        }
        // Into the journal's staging folder (same file system), where PutFile checks it once more and moves it.
        const std::string stagedName = "repair-" + f.sha256;
        const fs::path staged = StagingFolder(root) / stagedName;
        if (fetched != staged) {
            MakeDirs(StagingFolder(root), ec);
            if (!MoveDurable(fetched, staged, err)) {
                fs::remove(SysPath(fetched), ec);
                failed("could not stage it (" + err + ")");
                continue;
            }
        }

        Plan plan;
        plan.kind = TxnKind::Repair;
        plan.root = root;
        for (const std::string& d : Parents(f.path)) {
            if (fs::exists(SysPath(root / RelPath(d)), ec)) continue;
            Op op;
            op.kind = OpKind::MakeDir;
            op.path = d;
            plan.ops.push_back(op);
        }
        // A read-only file (an unzip tool or a backup program set it) is made writable, so it can be moved and replaced.
        if (Exists(dest)) fs::permissions(SysPath(dest), fs::perms::owner_write, fs::perm_options::add, ec);
        const fs::path keep = opt.keepOldAt ? opt.keepOldAt(dest) : fs::path();
        if (!keep.empty() && Exists(dest)) {
            const std::string keepRel = keep.lexically_relative(root).generic_u8string();
            if (keepRel.empty() || !IsSafeRelative(keepRel) || ResolveInside(root, keepRel).empty()) {
                fs::remove(SysPath(staged), ec);
                failed("the place for its old copy is outside the install folder");
                continue;
            }
            fs::remove(SysPath(keep), ec);   // an old copy left by an earlier update: the kept name must be free
            if (Exists(keep)) {
                fs::remove(SysPath(staged), ec);
                failed("could not replace it (" + PathText(keep) + " is in the way); is it open in another program?");
                continue;
            }
            Op op;
            op.kind = OpKind::Custom;
            op.handler = kKeepOldHandler;
            op.path = "keep the old " + f.path;
            op.args = f.path + "\n" + keepRel;
            plan.ops.push_back(op);
        }
        Op put;
        put.kind = OpKind::PutFile;
        put.path = f.path;
        put.staged = stagedName;
        put.size = f.size;
        put.sha256 = f.sha256;
        plan.ops.push_back(put);

        const TxnResult tr = Apply(plan, hooks);
        if (tr.outcome == Outcome::Crashed) { rr.crashed = true; return rr; }
        if (tr.outcome != Outcome::Ok) {
            fs::remove(SysPath(staged), ec);
            failed("could not replace it (" + tr.error + "); is it open in another program?");
            if (tr.outcome == Outcome::RollbackFailed || tr.outcome == Outcome::Busy) { failAll(k + 1, tr.error); return rr; }
            continue;
        }
        rr.repaired.push_back(f.path);
    }
    lock.Release();
    TidyMetaFolder(root);
    return rr;
}

}  // namespace okayinstall
