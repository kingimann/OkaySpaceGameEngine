// Taking over an NSIS Setup install (Takeover.hpp says the order and the rules). Our own code.
#include "okayinstall/win/Takeover.hpp"

#include "okay/Core/StringUtil.hpp"
#include "okayinstall/Detect.hpp"
#include "okayinstall/LongPath.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/Transaction.hpp"
#include "okayinstall/win/CommandLine.hpp"
#include "okayinstall/win/Shortcuts.hpp"

namespace okayinstall::win {

static fs::path PathValue(const KeySnapshot& k, const char* name) {
    const RegValue* v = FindValue(k.values, name);
    if (!v || (v->type != RegType::String && v->type != RegType::ExpandString) || v->text.empty()) return {};
    std::string t = v->text;
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    return fs::u8path(t);
}

bool ReadNsisFacts(Registry& reg, NsisFacts& out, std::string& err) {
    out = NsisFacts();
    if (!reg.Read(Hive::CurrentUser, kNsisAppKey, out.appKey, err)) return false;
    if (!reg.Read(Hive::CurrentUser, kNsisUninstallKey, out.uninstallKey, err)) return false;
    out.found = out.appKey.exists || out.uninstallKey.exists;
    out.installDir = PathValue(out.appKey, "InstallDir");
    out.installLocation = PathValue(out.uninstallKey, "InstallLocation");
    if (const RegValue* v = FindValue(out.uninstallKey.values, "DisplayVersion"))
        if (v->type == RegType::String) out.version = v->text;
    if (const RegValue* v = FindValue(out.uninstallKey.values, "UninstallString"))
        if (v->type == RegType::String || v->type == RegType::ExpandString) out.uninstallString = v->text;
    return true;
}

FileComparer HashComparer() {
    return [](const fs::path& file, const FileEntry& e) {
        std::error_code ec;
        const fs::file_status st = fs::symlink_status(SysPath(file), ec);
        if (ec || !fs::exists(st)) return FileMatch::Missing;
        if (st.type() != fs::file_type::regular) return FileMatch::Changed;
        if (fs::file_size(SysPath(file), ec) != e.size || ec) return FileMatch::Changed;
        std::string got;
        return HashFile(file, got) && got == e.sha256 ? FileMatch::Same : FileMatch::Changed;
    };
}

static bool SameFolder(const fs::path& a, const fs::path& b) { return PointsInside(a, b) && PointsInside(b, a); }

AdoptPlan PlanAdopt(const NsisFacts& facts, const Manifest& m, const std::set<std::string>& selection,
                    const std::vector<std::string>& markers, const FileComparer& compare) {
    AdoptPlan p;
    p.nsisVersion = facts.version;
    if (!facts.found) { p.reason = "no install by the old Setup was found"; return p; }
    if (!facts.installDir.empty() && !facts.installLocation.empty() && !SameFolder(facts.installDir, facts.installLocation)) {
        p.reason = "the old Setup's two registry keys name different folders (" + PathText(facts.installDir) + " and " +
                   PathText(facts.installLocation) + "); nothing is taken over";
        return p;
    }
    p.root = !facts.installLocation.empty() ? facts.installLocation : facts.installDir;
    if (p.root.empty() || !p.root.has_root_directory()) { p.reason = "the old Setup's keys name no folder"; return p; }
    std::error_code ec;
    if (!fs::is_directory(SysPath(p.root), ec)) { p.reason = "the old Setup's folder " + PathText(p.root) + " is gone"; return p; }
    if (fs::exists(SysPath(MetaFolder(p.root) / "record.json"), ec)) { p.reason = "that folder is already managed by OkayInstaller"; return p; }
    if (DetectLegacy({p.root}, markers).empty()) {
        p.reason = "the folder " + PathText(p.root) + " does not hold OkaySpace's programs";
        return p;
    }
    for (const FileEntry* f : m.FilesOf(selection)) {
        const fs::path at = ResolveInside(p.root, f->path);
        switch (at.empty() ? FileMatch::Changed : compare(at, *f)) {
        case FileMatch::Same: ++p.same; break;
        case FileMatch::Changed: ++p.changed; break;
        case FileMatch::Missing: ++p.missing; break;
        }
    }
    // The NSIS uninstaller: the program of its UninstallString, when it is "Uninstall.exe" inside the folder and not a
    // file of ours.
    if (!facts.uninstallString.empty()) {
        const std::vector<std::string> cmd = ParseCommandLine(facts.uninstallString);
        const fs::path prog = cmd.empty() ? fs::path() : fs::u8path(cmd[0]);
        bool listed = false;
        for (const FileEntry& f : m.files) listed = listed || okay::str::LowerAscii(f.path) == "uninstall.exe";
        if (!prog.empty() && okay::str::LowerAscii(prog.filename().u8string()) == "uninstall.exe" &&
            SameFolder(prog.parent_path(), p.root) && !listed)
            p.nsisUninstaller = p.root / "Uninstall.exe";
    }
    p.ok = true;
    return p;
}

AdoptResult AdoptNsis(const NsisFacts& facts, const AdoptPlan& plan, const Manifest& m,
                      const std::vector<std::string>& components, Registry& reg, Context& ctx) {
    AdoptResult r;
    if (!plan.ok) { r.error = plan.reason.empty() ? "nothing to take over" : plan.reason; return r; }
    InstallRequest req;
    req.manifest = m;
    req.root = plan.root;
    req.scope = Scope::PerUser;
    req.components = components;
    req.useDefaults = components.empty();
    r.install = Install(req, ctx);
    if (!r.install.ok()) {
        r.error = "The old install was not taken over; it is unchanged. " + r.install.error;
        return r;
    }
    r.adopted = true;
    r.notes.push_back("OkayInstaller now manages " + PathText(plan.root) + " (" + std::to_string(r.install.filesWritten) +
                      " file(s) replaced or added).");
    // Only now: the old Setup's own traces.
    bool allGone = true;
    std::string err;
    for (const char* key : {kNsisUninstallKey, kNsisAppKey}) {
        KeySnapshot now;
        if (!reg.Read(Hive::CurrentUser, key, now, err)) { allGone = false; r.notes.push_back("Could not read HKCU\\" + std::string(key) + ": " + err); continue; }
        if (!now.exists) continue;
        if (!reg.Delete(Hive::CurrentUser, key, err)) {
            allGone = false;
            r.notes.push_back("Could not remove the old Setup's key HKCU\\" + std::string(key) + ": " + err);
        } else {
            r.notes.push_back("Removed the old Setup's key HKCU\\" + std::string(key) + ".");
        }
    }
    if (!plan.nsisUninstaller.empty()) {
        std::error_code ec;
        if (fs::exists(SysPath(plan.nsisUninstaller), ec)) {
            fs::remove(SysPath(plan.nsisUninstaller), ec);
            if (ec) { allGone = false; r.notes.push_back("Could not remove the old Setup's Uninstall.exe: " + ec.message()); }
            else r.notes.push_back("Removed the old Setup's Uninstall.exe.");
        }
    }
    (void)facts;
    r.nsisRemoved = allGone;
    return r;
}

}  // namespace okayinstall::win
