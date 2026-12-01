// OkayInstaller core: plans, the journal and transactions (Transaction.hpp). Our own design from the general
// write-ahead idea (log the intent durably, act, log the result) and the POSIX rename(2) / fsync(2) pages; no
// installer's code was looked at. See the header for the on-disk rules.
#include "okayinstall/Transaction.hpp"
#include "okayinstall/LongPath.hpp"
#include "LongPathForm.hpp"   // ListDir / WalkTree / RemoveAll / IsEmptyDir: folder walks safe past MAX_PATH (stage 8)

#include <algorithm>
#include <system_error>

#include "okay/Core/Json.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/InstallLog.hpp"
#include "okayinstall/Platform.hpp"
#include "okayinstall/SafePath.hpp"

namespace okayinstall {

namespace json = okay::json;

const char* OpKindName(OpKind k) {
    switch (k) {
    case OpKind::MakeDir: return "mkdir";
    case OpKind::PutFile: return "put";
    case OpKind::RemoveFile: return "remove";
    case OpKind::RemoveDir: return "rmdir";
    case OpKind::Custom: return "custom";
    }
    return "?";
}

const char* TxnKindName(TxnKind k) {
    switch (k) {
    case TxnKind::Install: return "install";
    case TxnKind::Repair: return "repair";
    case TxnKind::Modify: return "modify";
    case TxnKind::Update: return "update";
    case TxnKind::Uninstall: return "uninstall";
    }
    return "?";
}

const char* OutcomeName(Outcome o) {
    switch (o) {
    case Outcome::Ok: return "ok";
    case Outcome::RolledBack: return "rolled back";
    case Outcome::RollbackFailed: return "rollback failed";
    case Outcome::Crashed: return "crashed (test)";
    case Outcome::Busy: return "busy";
    case Outcome::BadPlan: return "bad plan";
    }
    return "?";
}

fs::path MetaFolder(const fs::path& root) { return root / kMetaDir; }
fs::path StagingFolder(const fs::path& root) { return MetaFolder(root) / "staging"; }
fs::path TxnFolder(const fs::path& root) { return MetaFolder(root) / "txn"; }
fs::path JournalPath(const fs::path& root) { return TxnFolder(root) / "plan.json"; }

namespace {

enum class Phase { Applying, RollingBack, Committed };

constexpr std::size_t kMaxPlanBytes = 256u << 20;   // a plan of 100 000 steps is far below this
constexpr std::size_t kMaxStateBytes = 1u << 16;

const char* PhaseName(Phase p) { return p == Phase::Committed ? "committed" : p == Phase::RollingBack ? "rolling-back" : "applying"; }

fs::path StatePath(const fs::path& root) { return TxnFolder(root) / "state.json"; }
fs::path BackupFolder(const fs::path& root) { return TxnFolder(root) / "backup"; }
fs::path BackupOf(const fs::path& root, std::size_t i) { return BackupFolder(root) / std::to_string(i); }
fs::path MarkerOf(const fs::path& root, std::size_t i, const char* what) {
    return BackupFolder(root) / (std::to_string(i) + "." + what);
}

struct Txn {
    std::string id;
    TxnKind kind = TxnKind::Install;
    bool rootIsNew = false;
    std::vector<Op> ops;
    Phase phase = Phase::Applying;
    std::size_t cursor = 0;
};

bool KindFromName(const std::string& s, TxnKind& k) {
    for (TxnKind c : {TxnKind::Install, TxnKind::Repair, TxnKind::Modify, TxnKind::Update, TxnKind::Uninstall})
        if (s == TxnKindName(c)) { k = c; return true; }
    return false;
}

bool OpKindFromName(const std::string& s, OpKind& k) {
    for (OpKind c : {OpKind::MakeDir, OpKind::PutFile, OpKind::RemoveFile, OpKind::RemoveDir, OpKind::Custom})
        if (s == OpKindName(c)) { k = c; return true; }
    return false;
}

std::string PlanText(const Txn& t) {
    json::Value o = json::Value::Obj();
    o.Set("schema", json::Value::Num(1));
    o.Set("id", json::Value::Str(t.id));
    o.Set("kind", json::Value::Str(TxnKindName(t.kind)));
    o.Set("rootIsNew", json::Value::Boolean(t.rootIsNew));
    json::Value ops = json::Value::Arr();
    for (const Op& op : t.ops) {
        json::Value v = json::Value::Obj();
        v.Set("op", json::Value::Str(OpKindName(op.kind)));
        v.Set("path", json::Value::Str(op.path));
        if (op.kind == OpKind::PutFile) {
            v.Set("staged", json::Value::Str(op.staged));
            v.Set("size", json::Value::Num(double(op.size)));
            v.Set("sha256", json::Value::Str(op.sha256));
        }
        if (op.kind == OpKind::Custom) {
            v.Set("handler", json::Value::Str(op.handler));
            v.Set("args", json::Value::Str(op.args));
        }
        ops.Push(std::move(v));
    }
    o.Set("ops", std::move(ops));
    return json::Write(o) + "\n";
}

std::string StateText(const Txn& t) {
    json::Value o = json::Value::Obj();
    o.Set("id", json::Value::Str(t.id));
    o.Set("phase", json::Value::Str(PhaseName(t.phase)));
    o.Set("cursor", json::Value::Num(double(t.cursor)));
    return json::Write(o) + "\n";
}

bool Fail(std::string& err, std::string why) { err = std::move(why); return false; }

const std::string* Str(const json::Value& o, const char* key) {
    const json::Value* v = o.Get(key);
    return v && v->IsString() ? &v->string : nullptr;
}

bool ValidOpPath(const Op& op) {
    if (op.kind == OpKind::Custom) return !op.handler.empty();
    if (op.path == kRecordRel) return op.kind == OpKind::PutFile || op.kind == OpKind::RemoveFile;
    if (!IsSafeRelative(op.path)) return false;
    if (op.kind == OpKind::PutFile) return IsSafeRelative(op.staged) && IsHex64(op.sha256);
    return true;
}

bool ParsePlan(std::string_view text, Txn& t, std::string& err) {
    json::Value root;
    std::string why;
    if (!json::Parse(text, root, &why) || !root.IsObject()) return Fail(err, "the journal's plan is damaged: " + why);
    const std::string* id = Str(root, "id");
    const std::string* kind = Str(root, "kind");
    const json::Value* ops = root.Get("ops");
    if (!id || !kind || !KindFromName(*kind, t.kind) || !ops || !ops->IsArray()) return Fail(err, "the journal's plan is incomplete");
    t.id = *id;
    if (const json::Value* b = root.Get("rootIsNew"); b && b->IsBool()) t.rootIsNew = b->boolean;
    for (const json::Value& v : ops->array) {
        Op op;
        const std::string* k = Str(v, "op");
        const std::string* p = Str(v, "path");
        if (!k || !OpKindFromName(*k, op.kind) || !p) return Fail(err, "a step in the journal is damaged");
        op.path = *p;
        if (const std::string* s = Str(v, "staged")) op.staged = *s;
        if (const std::string* s = Str(v, "sha256")) op.sha256 = *s;
        if (const std::string* s = Str(v, "handler")) op.handler = *s;
        if (const std::string* s = Str(v, "args")) op.args = *s;
        if (const json::Value* n = v.Get("size")) n->AsIndex(op.size);
        if (!ValidOpPath(op)) return Fail(err, "a step in the journal names an unsafe path");
        t.ops.push_back(std::move(op));
    }
    return true;
}

bool ParseState(std::string_view text, Txn& t, std::string& err) {
    json::Value root;
    std::string why;
    if (!json::Parse(text, root, &why) || !root.IsObject()) return Fail(err, "the journal's state is damaged: " + why);
    const std::string* id = Str(root, "id");
    const std::string* phase = Str(root, "phase");
    std::uint64_t cursor = 0;
    const json::Value* c = root.Get("cursor");
    if (!id || !phase || !c || !c->AsIndex(cursor)) return Fail(err, "the journal's state is incomplete");
    if (!t.id.empty() && *id != t.id) return Fail(err, "the journal's state belongs to another change");
    t.id = *id;
    if (*phase == "applying") t.phase = Phase::Applying;
    else if (*phase == "rolling-back") t.phase = Phase::RollingBack;
    else if (*phase == "committed") t.phase = Phase::Committed;
    else return Fail(err, "the journal's state has an unknown phase");
    t.cursor = std::size_t(cursor);
    if (!t.ops.empty() && t.cursor > t.ops.size()) return Fail(err, "the journal's state points past its plan");
    return true;
}

// ---- running steps ----------------------------------------------------------------------------------------------------

struct Runner {
    fs::path root;
    Txn& t;
    TxnHooks& hooks;
    bool crashed = false;

    void Log(LogLevel lv, const std::string& m) { if (hooks.log) hooks.log->Write(lv, m); }

    // A test fault at `point`. Crash sets `crashed` (the caller stops at once); Fail is returned as a failure.
    Fault Point(const std::string& point) {
        if (!hooks.fault) return Fault::None;
        const Fault f = hooks.fault(point);
        if (f == Fault::Crash) crashed = true;
        return f;
    }

    bool SaveState(std::string& err) { return WriteDurable(StatePath(root), StateText(t), err); }

    fs::path Target(const Op& op, std::string& err) {
        if (op.path == kRecordRel) return root / kMetaDir / "record.json";
        std::string why;
        fs::path p = ResolveInside(root, op.path, &why);
        if (p.empty()) err = "\"" + op.path + "\": " + why;
        return p;
    }

    static bool Exists(const fs::path& p) {
        std::error_code ec;
        const fs::file_status st = fs::symlink_status(SysPath(p), ec);
        return !ec && st.type() != fs::file_type::not_found;
    }

    static bool IsEmptyDir(const fs::path& p) {
        std::error_code ec;
        return fs::is_directory(fs::symlink_status(SysPath(p), ec)) && okaylongpath::IsEmptyDir(p, ec) && !ec;
    }

    // An empty marker file, on the disk before the step changes anything.
    static bool Mark(const fs::path& marker, std::string& err) { return WriteDurable(marker, "", err); }

    static bool RemovePath(const fs::path& p, std::string& err) {
        std::error_code ec;
        fs::remove(SysPath(p), ec);
        if (ec) return Fail(err, "cannot remove " + PathText(p));
        return true;
    }

    bool CheckStaged(const Op& op, const fs::path& staged, std::string& err) {
        std::error_code ec;
        const auto size = fs::file_size(SysPath(staged), ec);
        if (ec) return Fail(err, "the downloaded copy of \"" + op.path + "\" is missing");
        if (size != op.size) return Fail(err, "the downloaded copy of \"" + op.path + "\" has the wrong size");
        std::string got;
        if (!HashFile(staged, got)) return Fail(err, "cannot read the downloaded copy of \"" + op.path + "\"");
        if (got != op.sha256) return Fail(err, "the downloaded copy of \"" + op.path + "\" does not match its SHA-256");
        return true;
    }

    // Do step i from the start (nothing of it has happened yet). Fault points: op<i>:mid between the backup and the move.
    bool Do(std::size_t i, std::string& err) {
        const Op& op = t.ops[i];
        if (op.kind == OpKind::Custom) {
            auto it = hooks.custom.find(op.handler);
            if (it == hooks.custom.end() || !it->second.apply) return Fail(err, "no handler for the step \"" + op.handler + "\"");
            return it->second.apply(op, err);
        }
        const fs::path target = Target(op, err);
        if (target.empty()) return false;
        std::error_code ec;
        const std::string mid = "op" + std::to_string(i) + ":mid";
        switch (op.kind) {
        case OpKind::MakeDir: {
            if (Exists(target)) {
                if (!fs::is_directory(fs::symlink_status(SysPath(target), ec))) return Fail(err, "\"" + op.path + "\" exists and is not a folder");
                return true;
            }
            if (!Mark(MarkerOf(root, i, "made"), err)) return false;
            if (Point(mid) != Fault::None) return Fail(err, "test fault at " + mid);
            if (!fs::create_directory(SysPath(target), ec) || ec) return Fail(err, "cannot create the folder \"" + op.path + "\"");
            SyncFolder(target.parent_path());
            return true;
        }
        case OpKind::PutFile: {
            const fs::path staged = StagingFolder(root) / RelPath(op.staged);
            if (!CheckStaged(op, staged, err)) return false;
            if (!fs::is_directory(SysPath(target.parent_path()), ec)) return Fail(err, "the folder for \"" + op.path + "\" is missing");
            if (Exists(target)) {
                if (fs::is_directory(fs::symlink_status(SysPath(target), ec))) return Fail(err, "\"" + op.path + "\" is a folder");
                if (!MoveDurable(target, BackupOf(root, i), err)) return false;
            } else if (!Mark(MarkerOf(root, i, "none"), err)) {
                return false;
            }
            if (Point(mid) != Fault::None) return Fail(err, "test fault at " + mid);
            return MoveDurable(staged, target, err);
        }
        case OpKind::RemoveFile: {
            if (!Exists(target)) return true;
            if (fs::is_directory(fs::symlink_status(SysPath(target), ec))) return Fail(err, "\"" + op.path + "\" is a folder");
            return MoveDurable(target, BackupOf(root, i), err);
        }
        case OpKind::RemoveDir: {
            if (!IsEmptyDir(target)) return true;   // not there, or something is still in it: left alone
            if (!Mark(MarkerOf(root, i, "removed"), err)) return false;
            if (Point(mid) != Fault::None) return Fail(err, "test fault at " + mid);
            fs::remove(SysPath(target), ec);
            if (ec) return Fail(err, "cannot remove the folder \"" + op.path + "\"");
            SyncFolder(target.parent_path());
            return true;
        }
        case OpKind::Custom: break;
        }
        return true;
    }

    // Undo step i, whether it ran fully, partly or not at all. Safe to run twice.
    bool Undo(std::size_t i, std::string& err) {
        const Op& op = t.ops[i];
        if (op.kind == OpKind::Custom) {
            auto it = hooks.custom.find(op.handler);
            if (it == hooks.custom.end() || !it->second.undo) return Fail(err, "no handler to undo the step \"" + op.handler + "\"");
            return it->second.undo(op, err);
        }
        const fs::path target = Target(op, err);
        if (target.empty()) return false;
        std::error_code ec;
        switch (op.kind) {
        case OpKind::MakeDir: {
            const fs::path marker = MarkerOf(root, i, "made");
            if (!Exists(marker)) return true;
            if (IsEmptyDir(target)) { fs::remove(SysPath(target), ec); SyncFolder(target.parent_path()); }
            return RemovePath(marker, err);
        }
        case OpKind::PutFile:
        case OpKind::RemoveFile: {
            const fs::path backup = BackupOf(root, i);
            if (Exists(backup)) {
                if (Exists(target) && !RemovePath(target, err)) return false;
                return MoveDurable(backup, target, err);
            }
            const fs::path none = MarkerOf(root, i, "none");
            if (op.kind == OpKind::PutFile && Exists(none)) {   // there was no file: the new one (if it got there) goes
                if (Exists(target) && !RemovePath(target, err)) return false;
                SyncFolder(target.parent_path());
                return RemovePath(none, err);
            }
            return true;   // the step had not started
        }
        case OpKind::RemoveDir: {
            const fs::path marker = MarkerOf(root, i, "removed");
            if (!Exists(marker)) return true;
            if (!Exists(target)) { fs::create_directory(SysPath(target), ec); SyncFolder(target.parent_path()); }
            return RemovePath(marker, err);
        }
        case OpKind::Custom: break;
        }
        return true;
    }

    // Finish step i after a crash in the middle of it (Resume). False when it cannot be finished.
    bool Finish(std::size_t i, std::string& err) {
        const Op& op = t.ops[i];
        if (op.kind != OpKind::PutFile) {
            if (!Undo(i, err)) return false;   // the other steps are cheap: put back what is half done, then do it again
            return Do(i, err);
        }
        const fs::path target = Target(op, err);
        if (target.empty()) return false;
        const fs::path staged = StagingFolder(root) / RelPath(op.staged);
        if (!Exists(staged)) {   // moved already: the new file must be in place
            std::string got;
            if (Exists(target) && HashFile(target, got) && got == op.sha256) return true;
            return Fail(err, "the new copy of \"" + op.path + "\" is gone");
        }
        if (!CheckStaged(op, staged, err)) return false;
        const bool backedUp = Exists(BackupOf(root, i)) || Exists(MarkerOf(root, i, "none"));
        if (!backedUp) return Do(i, err);
        if (Exists(target) && !RemovePath(target, err)) return false;   // only our own half-placed copy can be here
        return MoveDurable(staged, target, err);
    }

    void Cleanup(bool removeStaging) {
        std::error_code ec;
        okaylongpath::RemoveAll(BackupFolder(root), ec);
        if (removeStaging) okaylongpath::RemoveAll(StagingFolder(root), ec);
        fs::remove(SysPath(JournalPath(root)), ec);   // the plan first: a state file alone only means "clean up"
        SyncFolder(TxnFolder(root));
        fs::remove(SysPath(StatePath(root)), ec);
        RemoveTempLeftovers(TxnFolder(root));
        fs::remove(SysPath(TxnFolder(root)), ec);
        SyncFolder(MetaFolder(root));
    }

    void RemoveNewRoot() {
        std::error_code ec;
        okaylongpath::RemoveAll(StagingFolder(root), ec);
        RemoveTempLeftovers(MetaFolder(root));
        if (okaylongpath::IsEmptyDir(MetaFolder(root), ec)) fs::remove(SysPath(MetaFolder(root)), ec);
        if (okaylongpath::IsEmptyDir(root, ec)) fs::remove(SysPath(root), ec);
    }

    // Undo steps t.cursor..0 (the cursor step may be partly done). Outcome RolledBack, RollbackFailed or Crashed.
    Outcome RollBack(std::string& err) {
        t.phase = Phase::RollingBack;
        std::string e;
        if (!SaveState(e)) { err += (err.empty() ? "" : "; ") + e; return Outcome::RollbackFailed; }
        std::size_t i = std::min(t.cursor + 1, t.ops.size());
        while (i > 0) {
            --i;
            const std::string point = "undo" + std::to_string(i);
            const Fault f = Point(point);
            if (f == Fault::Crash) return Outcome::Crashed;
            if (f == Fault::Fail || !Undo(i, e)) {
                if (f == Fault::Fail) e = "test fault at " + point;
                Log(LogLevel::Error, "could not undo step " + std::to_string(i) + " (" + t.ops[i].path + "): " + e);
                err += (err.empty() ? "" : "; ") + std::string("putting things back failed: ") + e;
                return Outcome::RollbackFailed;
            }
            t.cursor = i;
            if (!SaveState(e)) { err += "; " + e; return Outcome::RollbackFailed; }
        }
        Cleanup(t.rootIsNew);
        if (t.rootIsNew) RemoveNewRoot();
        Log(LogLevel::Info, std::string(TxnKindName(t.kind)) + " rolled back; nothing was changed");
        return Outcome::RolledBack;
    }

    Outcome Commit(std::string& err) {
        const Fault f = Point("commit");
        if (f == Fault::Crash) return Outcome::Crashed;
        if (f == Fault::Fail) { err = "test fault at commit"; return RollBack(err); }
        t.phase = Phase::Committed;
        t.cursor = t.ops.size();
        if (!SaveState(err)) return RollBack(err);
        if (Point("committed") == Fault::Crash) return Outcome::Crashed;
        Cleanup(true);
        Log(LogLevel::Info, std::string(TxnKindName(t.kind)) + " finished: " + std::to_string(t.ops.size()) + " steps");
        return Outcome::Ok;
    }

    // Run steps from t.cursor on. `finishFirst`: the cursor step may be half done (Resume).
    Outcome Run(bool finishFirst, std::string& err, std::size_t& done) {
        for (std::size_t i = t.cursor; i < t.ops.size(); ++i) {
            const std::string at = "op" + std::to_string(i);
            if (hooks.cancelled && hooks.cancelled()) { err = "cancelled"; return RollBack(err); }
            t.cursor = i;
            if (!SaveState(err)) return RollBack(err);   // "step i may be partly done" is on the disk before it starts
            Fault f = Point(at + ":before");
            if (f == Fault::Crash) return Outcome::Crashed;
            bool ok = f == Fault::None;
            if (!ok) err = "test fault at " + at + ":before";
            else ok = (finishFirst && done == 0) ? Finish(i, err) : Do(i, err);
            if (crashed) return Outcome::Crashed;
            if (ok) {
                f = Point(at + ":after");
                if (f == Fault::Crash) return Outcome::Crashed;
                if (f == Fault::Fail) { ok = false; err = "test fault at " + at + ":after"; }
            }
            if (!ok) {
                Log(LogLevel::Error, std::string("step ") + std::to_string(i) + " (" + OpKindName(t.ops[i].kind) + " " +
                                         t.ops[i].path + ") failed: " + err);
                return RollBack(err);
            }
            ++done;
            if (hooks.progress) hooks.progress(i + 1, t.ops.size());
        }
        return Commit(err);
    }
};

}  // namespace

bool HasPending(const fs::path& root) {
    std::error_code ec;
    return fs::exists(SysPath(JournalPath(root)), ec) || fs::exists(SysPath(StatePath(root)), ec);
}

TxnResult Apply(const Plan& plan, TxnHooks& hooks) {
    TxnResult r;
    if (plan.root.empty() || plan.ops.empty()) { r.error = "nothing to do"; return r; }
    for (const Op& op : plan.ops) {
        if (!ValidOpPath(op)) { r.error = "unsafe step \"" + op.path.substr(0, 80) + "\""; return r; }
        if (op.kind == OpKind::Custom) {
            auto it = hooks.custom.find(op.handler);
            if (it == hooks.custom.end() || !it->second.apply || !it->second.undo) { r.error = "no handler for the step \"" + op.handler + "\""; return r; }
        }
    }
    if (HasPending(plan.root)) {
        r.outcome = Outcome::Busy;
        r.error = "an earlier change to this install did not finish; it must be recovered first";
        return r;
    }
    Txn t;
    t.id = RandomTag() + RandomTag();
    t.kind = plan.kind;
    t.rootIsNew = plan.rootIsNew;
    t.ops = plan.ops;
    Runner run{plan.root, t, hooks};
    std::error_code ec;
    // Leftovers of an earlier change whose clean-up could not finish (on Windows a backup that was still open cannot be
    // deleted). A stale backup/<N> would be taken for this change's own backup of step N, and a roll-back would "put it
    // back" over a new file (stage 6, bug 1). The journal is gone, so they belong to nothing: removed, or this change waits.
    if (fs::exists(SysPath(TxnFolder(plan.root)), ec)) {
        run.Cleanup(false);
        if (fs::exists(SysPath(BackupFolder(plan.root)), ec) && !okaylongpath::IsEmptyDir(BackupFolder(plan.root), ec)) {
            r.outcome = Outcome::Busy;
            r.error = "files left by an earlier change in " + PathText(BackupFolder(plan.root)) +
                      " cannot be removed yet (is one of them open?); nothing was changed";
            return r;
        }
    }
    if (hooks.planned) hooks.planned(plan);
    MakeDirs(BackupFolder(plan.root), ec);
    if (ec) { r.outcome = Outcome::RolledBack; r.error = "cannot create " + PathText(TxnFolder(plan.root)); return r; }
    run.Log(LogLevel::Info, std::string(TxnKindName(plan.kind)) + " started in " + PathText(plan.root) + ": " +
                                std::to_string(plan.ops.size()) + " steps");
    if (!WriteDurable(JournalPath(plan.root), PlanText(t), r.error)) {
        run.Cleanup(false);
        r.outcome = Outcome::RolledBack;
        return r;
    }
    const Fault f = run.Point("begin");
    if (f == Fault::Crash) { r.outcome = Outcome::Crashed; return r; }
    if (f == Fault::Fail) {
        r.error = "test fault at begin";
        r.outcome = run.RollBack(r.error);
        return r;
    }
    r.outcome = run.Run(false, r.error, r.opsDone);
    return r;
}

RecoverResult Recover(const fs::path& root, RecoverMode mode, TxnHooks& hooks) {
    RecoverResult rr;
    std::error_code ec;
    const bool havePlan = fs::exists(SysPath(JournalPath(root)), ec);
    const bool haveState = fs::exists(SysPath(StatePath(root)), ec);
    Txn t;
    Runner run{root, t, hooks};
    if (!havePlan) {
        if (haveState || fs::exists(SysPath(TxnFolder(root)), ec)) {   // the plan was removed last thing before the clean-up ended
            rr.found = true;
            std::string err, text;
            if (haveState && ReadSmallFile(StatePath(root), text, kMaxStateBytes, err) && ParseState(text, t, err) &&
                t.phase != Phase::Committed && t.cursor != 0) {
                rr.outcome = Outcome::RollbackFailed;
                rr.error = "the change's plan is missing; nothing was touched";
                rr.damaged = true;
                rr.journalFile = StatePath(root);
                return rr;
            }
            run.Cleanup(false);
        }
        RemoveTempLeftovers(MetaFolder(root));
        return rr;
    }
    rr.found = true;
    std::string text;
    auto refuse = [&]() -> RecoverResult& {   // the journal cannot be used: nothing is touched; say whether it is damaged
        rr.outcome = Outcome::RollbackFailed;
        const JournalCheck jc = InspectJournal(root);
        rr.damaged = jc.damaged;
        rr.journalFile = jc.file;
        return rr;
    };
    if (!ReadSmallFile(JournalPath(root), text, kMaxPlanBytes, rr.error) || !ParsePlan(text, t, rr.error)) return refuse();
    rr.kind = t.kind;
    rr.rootIsNew = t.rootIsNew;
    if (haveState) {
        if (!ReadSmallFile(StatePath(root), text, kMaxStateBytes, rr.error) || !ParseState(text, t, rr.error)) return refuse();
    } else {
        t.phase = Phase::Applying;   // a crash after the plan was written and before the first step: nothing was touched
        t.cursor = 0;
    }
    RemoveTempLeftovers(TxnFolder(root));
    run.Log(LogLevel::Warn, std::string("recovering an interrupted ") + TxnKindName(t.kind) + " (" + PhaseName(t.phase) +
                                ", step " + std::to_string(t.cursor) + " of " + std::to_string(t.ops.size()) + ")");
    if (t.phase == Phase::Committed) {
        run.Cleanup(true);
        rr.outcome = Outcome::Ok;
        return rr;
    }
    if (t.phase == Phase::Applying && mode == RecoverMode::Resume && haveState) {
        std::size_t done = 0;
        rr.outcome = run.Run(true, rr.error, done);
        return rr;
    }
    if (t.phase == Phase::Applying && !haveState) {
        if (mode == RecoverMode::Resume) {
            std::size_t done = 0;
            rr.outcome = run.Run(false, rr.error, done);
            return rr;
        }
    }
    rr.outcome = run.RollBack(rr.error);
    if (rr.outcome == Outcome::RolledBack) rr.error.clear();
    return rr;
}

// ---- a journal damaged beyond reading (Transaction.hpp; stage 7, follow-up 13) ------------------------------------------

namespace {

enum class ReadKind { Ok, Damaged, Unreadable };

// Read one journal file. Damaged: larger than any journal we write. Unreadable: it cannot be read now (a lock, a
// permission): not called damaged, because that may pass, and setting a journal aside must never be offered for it.
ReadKind ReadJournalFile(const fs::path& p, std::size_t maxBytes, std::string& text, std::string& err) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(SysPath(p), ec);
    if (!ec && st.type() != fs::file_type::regular && st.type() != fs::file_type::not_found) {
        err = PathText(p) + " is not a file";
        return ReadKind::Damaged;
    }
    const auto size = fs::file_size(SysPath(p), ec);
    if (ec) { err = "cannot read " + PathText(p); return ReadKind::Unreadable; }
    if (size > maxBytes) { err = PathText(p) + " is too large to be a journal"; return ReadKind::Damaged; }
    return ReadSmallFile(p, text, maxBytes, err) ? ReadKind::Ok : ReadKind::Unreadable;
}

std::string FileStamp() {   // "20261130T123456Z": the UTC time without the characters Windows refuses in a name
    std::string out;
    for (char c : UtcNow())
        if (c != '-' && c != ':') out += c;
    return out;
}

}  // namespace

JournalCheck InspectJournal(const fs::path& root) {
    JournalCheck jc;
    std::error_code ec;
    const bool havePlan = fs::exists(SysPath(JournalPath(root)), ec);
    const bool haveState = fs::exists(SysPath(StatePath(root)), ec);
    if (!havePlan && !haveState) return jc;
    jc.pending = true;
    auto damaged = [&](const fs::path& file, std::string why) {
        jc.damaged = true;
        jc.file = file;
        jc.why = std::move(why);
        return jc;
    };
    Txn t;
    std::string text, err;
    if (havePlan) {
        const ReadKind k = ReadJournalFile(JournalPath(root), kMaxPlanBytes, text, err);
        if (k == ReadKind::Damaged) return damaged(JournalPath(root), err);
        if (k == ReadKind::Unreadable) { jc.why = err; return jc; }
        if (!ParsePlan(text, t, err)) return damaged(JournalPath(root), err);
    }
    if (haveState) {
        const ReadKind k = ReadJournalFile(StatePath(root), kMaxStateBytes, text, err);
        if (k == ReadKind::Unreadable) { jc.why = err; return jc; }
        const bool parsed = k == ReadKind::Ok && ParseState(text, t, err);
        if (havePlan && !parsed) return damaged(StatePath(root), err);
        // A state without its plan: the plan is removed first when a finished change cleans up, so this is only damage
        // when the state says the change was in the middle (the same rule as Recover).
        if (!havePlan && parsed && t.phase != Phase::Committed && t.cursor != 0)
            return damaged(StatePath(root), "the change's plan (plan.json) is missing");
    }
    return jc;
}

fs::path FullCheckMarker(const fs::path& root) { return MetaFolder(root) / "full-check-owed"; }

bool FullCheckOwed(const fs::path& root) {
    std::error_code ec;
    return fs::exists(SysPath(FullCheckMarker(root)), ec);
}

bool ClearFullCheckOwed(const fs::path& root) {
    std::error_code ec;
    fs::remove(SysPath(FullCheckMarker(root)), ec);
    SyncFolder(MetaFolder(root));
    return !FullCheckOwed(root);
}

SetAsideResult SetAsideDamagedJournal(const fs::path& root, const FaultHook& fault, InstallLog* log) {
    SetAsideResult r;
    FileLock lock;
    if (!lock.Acquire(MetaFolder(root) / "lock", r.error)) {
        r.busy = true;
        r.error = "another installer is working on " + PathText(root) + " (" + r.error + ")";
        return r;
    }
    const JournalCheck jc = InspectJournal(root);
    if (!jc.pending) { r.error = "there is no journal to set aside in " + PathText(root); return r; }
    if (!jc.damaged) {
        r.error = "the journal in " + PathText(root) + " can be read, so it is put back (or finished) as usual, never set aside" +
                  (jc.why.empty() ? std::string() : " (" + jc.why + ")");
        return r;
    }
    auto point = [&](const char* name) {
        const Fault f = fault ? fault(name) : Fault::None;
        if (f == Fault::Crash) r.crashed = true;
        if (f == Fault::Fail) r.error = std::string("test fault at ") + name;
        return f != Fault::None;
    };
    if (point("set-aside:begin")) return r;
    // The marker first: from here on the folder says it needs its full check, whatever happens to the rename.
    std::string marker = "{\"since\":\"" + UtcNow() + "\",\"reason\":\"a damaged journal was set aside\"}\n";
    if (!WriteDurable(FullCheckMarker(root), marker, r.error)) return r;
    if (point("set-aside:marked")) return r;
    const std::string stamp = FileStamp();
    fs::path dest = MetaFolder(root) / ("txn-" + stamp + kDamagedSuffix);
    std::error_code ec;
    for (int n = 2; fs::exists(SysPath(dest), ec) && n < 1000; ++n)
        dest = MetaFolder(root) / ("txn-" + stamp + "-" + std::to_string(n) + kDamagedSuffix);
    if (!RenameFolderDurable(TxnFolder(root), dest, r.error)) return r;
    if (point("set-aside:moved")) return r;
    r.ok = true;
    r.movedTo = dest;
    if (log)
        log->Write(LogLevel::Warn, "a damaged journal (" + PathText(jc.file) + ": " + jc.why + ") was set aside as " + PathText(dest) +
                                       "; nothing was undone from it, and every file is to be checked");
    return r;
}

}  // namespace okayinstall
