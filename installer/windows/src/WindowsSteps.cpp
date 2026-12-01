// The Windows steps of a change and their handlers (WindowsSteps.hpp explains the undo rules). Our own code.
#include "okayinstall/win/WindowsSteps.hpp"

#include <set>

#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/InstallLog.hpp"
#include "okayinstall/LongPath.hpp"

namespace okayinstall::win {

namespace json = okay::json;

namespace {

const std::string* Str(const json::Value& o, const char* key) {
    const json::Value* v = o.Get(key);
    return v && v->IsString() ? &v->string : nullptr;
}
bool Bool(const json::Value& o, const char* key, bool& out) {
    const json::Value* v = o.Get(key);
    if (!v || !v->IsBool()) return false;
    out = v->boolean;
    return true;
}

// ---- the Apps & features entry step ----

struct EntryArgs {
    Hive hive = Hive::CurrentUser;
    std::string key;
    KeySnapshot after, before;
};

std::string EntryArgsText(const EntryArgs& a) {
    json::Value o = json::Value::Obj();
    o.Set("hive", json::Value::Str(HiveName(a.hive)));
    o.Set("key", json::Value::Str(a.key));
    o.Set("after", json::Value::Str(SnapshotToJson(a.after)));
    o.Set("before", json::Value::Str(SnapshotToJson(a.before)));
    return json::Write(o);
}

bool ParseEntryArgs(const std::string& text, EntryArgs& a, std::string& err) {
    json::Value o;
    std::string why;
    if (!json::Parse(text, o, &why) || !o.IsObject()) { err = "the Apps & features step is damaged: " + why; return false; }
    const std::string* hive = Str(o, "hive");
    const std::string* key = Str(o, "key");
    const std::string* after = Str(o, "after");
    const std::string* before = Str(o, "before");
    if (!hive || !ParseHive(*hive, a.hive) || !key || key->empty() || !after || !before) {
        err = "the Apps & features step is incomplete";
        return false;
    }
    // Only keys under the Uninstall key are ever touched by this step.
    const std::string prefix = okay::str::LowerAscii(std::string(kUninstallRoot) + "\\");
    if (okay::str::LowerAscii(*key).compare(0, prefix.size(), prefix) != 0 || key->find("..") != std::string::npos) {
        err = "the Apps & features step names a key outside the Uninstall key";
        return false;
    }
    a.key = *key;
    return SnapshotFromJson(*after, a.after, err) && SnapshotFromJson(*before, a.before, err);
}

// ---- the shortcut step ----

struct LinkArgs {
    fs::path link, backup;
    bool remove = false, existed = false;
    LinkSpec spec;
};

std::string LinkArgsText(const LinkArgs& a) {
    json::Value o = json::Value::Obj();
    o.Set("link", json::Value::Str(a.link.u8string()));
    o.Set("backup", json::Value::Str(a.backup.u8string()));
    o.Set("remove", json::Value::Boolean(a.remove));
    o.Set("existed", json::Value::Boolean(a.existed));
    o.Set("target", json::Value::Str(a.spec.target.u8string()));
    o.Set("args", json::Value::Str(a.spec.args));
    o.Set("workDir", json::Value::Str(a.spec.workDir.u8string()));
    o.Set("icon", json::Value::Str(a.spec.icon.u8string()));
    o.Set("iconIndex", json::Value::Num(a.spec.iconIndex));
    o.Set("description", json::Value::Str(a.spec.description));
    return json::Write(o);
}

bool ParseLinkArgs(const std::string& text, LinkArgs& a, std::string& err) {
    json::Value o;
    std::string why;
    if (!json::Parse(text, o, &why) || !o.IsObject()) { err = "the shortcut step is damaged: " + why; return false; }
    const std::string *link = Str(o, "link"), *backup = Str(o, "backup"), *target = Str(o, "target"), *args = Str(o, "args"),
                      *wd = Str(o, "workDir"), *icon = Str(o, "icon"), *desc = Str(o, "description");
    const json::Value* idx = o.Get("iconIndex");
    if (!link || !backup || !target || !args || !wd || !icon || !desc || !idx || !idx->IsNumber() ||
        !Bool(o, "remove", a.remove) || !Bool(o, "existed", a.existed)) {
        err = "the shortcut step is incomplete";
        return false;
    }
    a.link = fs::u8path(*link);
    a.backup = fs::u8path(*backup);
    if (!a.link.has_root_directory() || !a.backup.has_root_directory() || a.link.extension() != ".lnk") {
        err = "the shortcut step names a bad path";
        return false;
    }
    a.spec.target = fs::u8path(*target);
    a.spec.args = *args;
    a.spec.workDir = fs::u8path(*wd);
    a.spec.icon = fs::u8path(*icon);
    a.spec.iconIndex = int(idx->number);
    a.spec.description = *desc;
    return true;
}

bool Exists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(SysPath(p), ec)) && !ec;
}

// Copy a small file durably (a shortcut is a few kilobytes; the backup may be on another drive than the link).
bool CopySmall(const fs::path& from, const fs::path& to, std::string& err) {
    std::string bytes;
    if (!ReadSmallFile(from, bytes, 4u << 20, err)) return false;
    return WriteDurable(to, bytes, err);
}

}  // namespace

CustomHandler AppsEntryHandler(Registry& registry) {
    CustomHandler h;
    h.apply = [&registry](const Op& op, std::string& err) {
        EntryArgs a;
        if (!ParseEntryArgs(op.args, a, err)) return false;
        return a.after.exists ? registry.Write(a.hive, a.key, a.after.values, err) : registry.Delete(a.hive, a.key, err);
    };
    h.undo = [&registry](const Op& op, std::string& err) {
        EntryArgs a;
        if (!ParseEntryArgs(op.args, a, err)) return false;
        return Restore(registry, a.hive, a.key, a.before, err);
    };
    return h;
}

CustomHandler ShortcutHandler(Shell& shell) {
    CustomHandler h;
    h.apply = [&shell](const Op& op, std::string& err) {
        LinkArgs a;
        if (!ParseLinkArgs(op.args, a, err)) return false;
        // Keep the file that is there now (once: a second run must not back up our own new file).
        if (Exists(a.link) && !Exists(a.backup) && (a.existed || a.remove)) {
            if (!CopySmall(a.link, a.backup, err)) return false;
        }
        if (a.remove) {
            std::error_code ec;
            fs::remove(SysPath(a.link), ec);
            if (ec) { err = "could not remove the shortcut " + PathText(a.link) + ": " + ec.message(); return false; }
            return true;
        }
        return shell.WriteLink(a.link, a.spec, err);
    };
    h.undo = [](const Op& op, std::string& err) {
        LinkArgs a;
        if (!ParseLinkArgs(op.args, a, err)) return false;
        if (Exists(a.backup)) return CopySmall(a.backup, a.link, err);   // the old file comes back
        if (a.remove) return true;                                        // nothing was removed yet
        if (!a.existed) {                                                 // ours: take it away
            std::error_code ec;
            fs::remove(SysPath(a.link), ec);
            if (ec) { err = "could not remove the shortcut " + PathText(a.link) + ": " + ec.message(); return false; }
        }
        return true;
    };
    return h;
}

bool PlanWindowsSteps(const WindowsSetup& setup, const StepRequest& req, std::vector<Op>& out, std::string& err,
                      std::vector<std::string>* notes) {
    out.clear();
    if (!setup.registry) { err = "no registry"; return false; }
    const Manifest* product = req.next ? req.next : (req.old ? &req.old->manifest : nullptr);
    if (!product) { err = "the change names no product"; return false; }

    // The Apps & features entry.
    if (setup.appsEntry) {
        EntryArgs a;
        std::vector<std::string> longEntry;
        a.hive = HiveFor(req.scope);
        a.key = AppsEntryKeyPath(AppsEntryKeyName(product->product, req.root));
        if (!setup.registry->Read(a.hive, a.key, a.before, err)) return false;
        if (a.before.exists && !a.before.exact) {
            err = "the Apps & features entry " + std::string(HiveName(a.hive)) + "\\" + a.key +
                  " holds things the installer cannot put back, so it is left alone";
            return false;
        }
        if (req.next) {
            AppsEntryInfo info;
            info.product = req.next->product;
            info.displayName = req.next->displayName;
            info.version = req.next->version;
            info.publisher = setup.publisher;
            info.scope = req.scope;
            info.root = req.root;
            info.installerExe = setup.installerExe;
            info.iconRel = setup.iconRel;
            info.installedBytes = req.next->BytesOf(req.selection);
            info.installDate = setup.installDate;
            info.helpLink = setup.helpLink;
            info.aboutUrl = setup.aboutUrl;
            info.sideBySide = setup.sideBySide;
            a.after.exists = true;
            if (!BuildAppsEntry(info, a.after.values, err)) return false;
            longEntry = EntryValuesPastMaxPath(info);
        }
        if (a.after.exists || a.before.exists) {
            Op op;
            op.kind = OpKind::Custom;
            op.handler = kAppsEntryHandler;
            op.path = std::string(a.after.exists ? "write" : "delete") + " the Apps & features entry " + HiveName(a.hive) + "\\" + a.key;
            if (!longEntry.empty()) {   // the entry is written all the same (stage 8): say plainly what may not open
                std::string names;
                for (const std::string& n : longEntry) names += (names.empty() ? "" : ", ") + n;
                op.path += " (" + names + " 260 characters or longer: Windows opens them only when long paths are turned on for this PC)";
            }
            op.args = EntryArgsText(a);
            out.push_back(std::move(op));
        }
    }

    // Shortcuts.
    if (setup.shortcuts.empty()) return true;
    if (!setup.shell) { err = "no shell for the shortcuts"; return false; }
    ShortcutOptions opt = setup.shortcutOptions;
    opt.sideBySide = setup.sideBySide;
    std::vector<PlannedLink> now, before;
    if (req.next && !PlanShortcuts(setup.shortcuts, *req.next, req.selection, req.root, req.scope, setup.folders, opt, now, err))
        return false;
    if (req.old) {
        // The old version's shortcuts, as they would have been planned (all kinds, whatever the options are now).
        ShortcutOptions all = opt;
        all.startMenu = all.desktop = true;
        if (!PlanShortcuts(setup.shortcuts, req.old->manifest, req.old->selected, req.root, req.scope, setup.folders, all, before, err))
            return false;
    }
    const fs::path backups = TxnFolder(req.root) / "backup";
    std::set<std::string> keep;
    std::size_t k = 0;
    for (const PlannedLink& l : now) {
        keep.insert(okay::str::LowerAscii(l.link.generic_u8string()));
        if (PastMaxPath(l.spec.target) || PastMaxPath(l.spec.workDir)) {
            // Not made: a shortcut cannot hold a path that long (plan section 10e). Said in the log instead.
            if (notes)
                notes->push_back("The shortcut " + PathText(l.link) + " was not made: " + LongLinkNote(l.spec) +
                                 ", and a Windows shortcut cannot hold a path that long. Start " + PathText(l.spec.target) + " from its folder.");
            continue;
        }
        LinkArgs a;
        a.link = l.link;
        a.spec = l.spec;
        a.existed = Exists(l.link);
        a.backup = backups / ("link-" + std::to_string(k++) + "-" + RandomTag() + ".lnk");
        Op op;
        op.kind = OpKind::Custom;
        op.handler = kShortcutHandler;
        op.path = "make the shortcut " + PathText(l.link);
        op.args = LinkArgsText(a);
        out.push_back(std::move(op));
    }
    for (const PlannedLink& l : before) {
        if (keep.count(okay::str::LowerAscii(l.link.generic_u8string())) || !Exists(l.link)) continue;
        LinkSpec there;
        std::string why;
        if (!setup.shell->ReadLink(l.link, there, why) || !PointsInside(there.target, req.root)) continue;   // not ours
        LinkArgs a;
        a.link = l.link;
        a.spec = there;
        a.remove = true;
        a.existed = true;
        a.backup = backups / ("link-" + std::to_string(k++) + "-" + RandomTag() + ".lnk");
        Op op;
        op.kind = OpKind::Custom;
        op.handler = kShortcutHandler;
        op.path = "remove the shortcut " + PathText(l.link);
        op.args = LinkArgsText(a);
        out.push_back(std::move(op));
    }
    return true;
}

void AttachWindowsSteps(Context& ctx, WindowsSetup& setup) {
    if (setup.registry) ctx.hooks.custom[kAppsEntryHandler] = AppsEntryHandler(*setup.registry);
    if (setup.shell) ctx.hooks.custom[kShortcutHandler] = ShortcutHandler(*setup.shell);
    WindowsSetup* s = &setup;
    InstallLog* log = ctx.hooks.log;   // the change's log (the installer program's), when there is one
    ctx.platformSteps = [s, log](const StepRequest& req, std::vector<Op>& out, std::string& err) {
        std::vector<std::string> notes;
        const bool ok = PlanWindowsSteps(*s, req, out, err, &notes);
        if (log)
            for (const std::string& n : notes) log->Warn(n);
        return ok;
    };
}

}  // namespace okayinstall::win
