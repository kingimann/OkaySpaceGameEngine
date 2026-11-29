// Upgrading a project: the backup, the check, the rewrite, the stamp, the restore, and the gate that asks first.
// See ProjectUpgrade.hpp and docs/editor/project_upgrade.md. No ImGui here.
#include "ProjectUpgrade.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>

#include "ProjectState.hpp"
#include "okay/Core/AssetDatabase.hpp"   // the reference scanners a tidy rewrites with
#include "okay/Core/FileCopy.hpp"
#include "okay/Core/ImportSettings.hpp"   // AssetTypeFromPath: which Assets folder a file belongs in
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneMigration.hpp"
#include "okay/Scene/SceneSerializer.hpp"

namespace okayup {

// ---- small helpers -----------------------------------------------------------------------------------------------------

namespace {

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool HasExt(const std::string& name, const char* ext) {
    const std::size_t n = std::strlen(ext);
    return name.size() > n && Lower(name.substr(name.size() - n)) == ext;
}
std::string ErrnoText() { return errno ? std::error_code(errno, std::generic_category()).message() : std::string("unknown error"); }

// Same rule the atomic writer applies: a file with no write bit set is refused, whoever is asking.
bool ReadOnly(const fs::path& p) {
    std::error_code ec;
    const fs::perms perm = fs::status(p, ec).permissions();
    return !ec && (perm & (fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write)) == fs::perms::none;
}

std::string Megabytes(std::uint64_t bytes) {
    const std::uint64_t mb = (bytes + 1024 * 1024 - 1) / (1024 * 1024);
    return std::to_string(mb) + " MB";
}

int CountUnknownWarnings(const std::vector<std::string>& warnings) {
    int n = 0;
    for (const std::string& w : warnings)
        if (w.rfind("skipped unknown field '", 0) == 0 || w.rfind("skipped unknown record '", 0) == 0) ++n;
    return n;
}
int CountKeptUnknown(const okay::Scene& s) {
    int n = static_cast<int>(s.unknownRecords.size());
    for (const auto& o : s.Objects()) if (o) n += static_cast<int>(o->unknownRecords.size());
    return n;
}
std::string Count(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

bool SkipVcsDir(const std::string& name) { return name == ".git" || name == ".svn" || name == ".hg"; }

// A path as a comparison key without asking the disk anything: absolute, normalized, lower case on Windows.
std::string PathKey(const fs::path& p) {
    std::string s = okayproj::Absolute(p).lexically_normal().generic_string();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
#if defined(_WIN32)
    s = Lower(s);
#endif
    return s;
}

}  // namespace

// ---- which folder is the project ---------------------------------------------------------------------------------------

bool IsProjectRoot(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;
    return fs::is_directory(dir / "Assets", ec) || okayproj::HasSettingsFile(dir) || fs::is_directory(dir / ".okay", ec);
}

std::string ProjectRootForScene(const std::string& scene) {
    if (scene.empty()) return {};
    std::error_code ec;
    fs::path abs = fs::absolute(fs::path(scene), ec);
    if (ec) return {};
    abs = abs.lexically_normal();
    for (fs::path p = abs.parent_path(); !p.empty(); p = p.parent_path()) {
        if (p.filename() == "Assets") return fs::is_directory(p, ec) ? p.parent_path().string() : std::string();
        if (p == p.parent_path()) break;
    }
    const fs::path dir = abs.parent_path();
    return IsProjectRoot(dir) ? dir.string() : std::string();
}

std::string SceneKeyForProject(const std::string& projectDir) {
    if (projectDir.empty()) return {};
    const fs::path dir = okayproj::Absolute(fs::path(projectDir));
    if (!IsProjectRoot(dir)) return {};
    std::error_code ec;
    const fs::path key = fs::is_directory(dir / "Assets", ec) ? dir / "Assets" / "project.okayscene" : dir / "project.okayscene";
    return key.string();
}

std::string RootKey(const std::string& root) {
    std::error_code ec;
    fs::path p = fs::weakly_canonical(fs::path(root), ec);
    if (ec) p = okayproj::Absolute(fs::path(root));
    std::string s = p.lexically_normal().generic_string();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
#if defined(_WIN32)
    s = Lower(s);
#endif
    return s;
}

// ---- the stamp in project.okayproj ---------------------------------------------------------------------------------------

bool IsKnownProjectKey(const std::string& key) {
    if (key == "tag" || key == "strict_tags" || key.compare(0, 11, "layer_name_") == 0) return true;
    oked::ProjectSettings scratch;
    return oked::ApplyProjectSettingLine(scratch, key, "");
}

std::string ProjectFileText(const std::string& path, const std::string& generated, const std::string& running) {
    std::string existing;
    okayproj::ReadText(path, existing);
    return okayver::ComposeProjectFile(generated, existing, okayver::NormalizeVersion(running), IsKnownProjectKey);
}

bool StampProject(const std::string& projectDir, const std::string& running, std::string* error) {
    const std::string v = okayver::NormalizeVersion(running);
    if (v.empty() || projectDir.empty()) return true;
    std::error_code ec;
    if (!fs::exists(okayver::ProjectFile(projectDir), ec)) return true;
    return okayver::WriteProjectVersion(projectDir, v, error);
}

// ---- the job ----------------------------------------------------------------------------------------------------------------

const char* PhaseName(Phase p) {
    switch (p) {
        case Phase::Scanning: return "Looking through the project";
        case Phase::Checking: return "Checking scenes and prefabs";
        case Phase::Space: return "Checking free space";
        case Phase::Backup: return "Making the backup";
        case Phase::Verify: return "Checking the backup";
        case Phase::Applying: return "Upgrading files";
        case Phase::Done: return "Done";
        case Phase::Failed: return "Stopped";
    }
    return "";
}

FileCheck CheckSceneFile(const std::string& text) {
    FileCheck fc;
    fc.text = text;
    const okay::SceneMigration::Result r = okay::SceneMigration::MigrateThroughEngine(text);
    fc.fromVersion = r.fromVersion;
    fc.toVersion = r.toVersion;
    fc.log = r.log;
    if (!r.ok) { fc.error = r.error; return fc; }
    fc.changed = r.changed;
    if (r.changed) fc.text = r.text;
    std::string err;
    okay::Scene after("upgrade check");
    std::vector<std::string> warnsAfter;
    if (!okay::SceneSerializer::Deserialize(after, fc.text, &err, &warnsAfter)) { fc.error = err; fc.loadFailed = true; return fc; }
    fc.objectsAfter = static_cast<int>(after.Objects().size());
    fc.unknownKept = CountKeptUnknown(after);
    // The old text through the same loader (which applies its own upgrades for old versions too), to compare with.
    okay::Scene before("upgrade check (before)");
    std::vector<std::string> warnsBefore;
    if (okay::SceneSerializer::Deserialize(before, text, &err, &warnsBefore)) {
        fc.objectsBefore = static_cast<int>(before.Objects().size());
        fc.unknownBefore = CountUnknownWarnings(warnsBefore);
    } else {   // only the new text loads (a step repaired it): nothing to compare with
        fc.objectsBefore = fc.objectsAfter;
        fc.unknownBefore = fc.unknownKept;
    }
    if (fc.changed) {   // a file that is not rewritten loses nothing
        if (fc.objectsAfter < fc.objectsBefore)
            fc.losses.push_back(Count(fc.objectsBefore - fc.objectsAfter, "object is", "objects are") + " not in the upgraded file (" +
                                std::to_string(fc.objectsBefore) + " before, " + std::to_string(fc.objectsAfter) + " after)");
        if (fc.unknownKept < fc.unknownBefore)
            fc.losses.push_back(Count(fc.unknownBefore - fc.unknownKept, "record", "records") + " this version doesn't know could not be kept (" +
                                std::to_string(fc.unknownBefore) + " before, " + std::to_string(fc.unknownKept) + " kept)");
    }
    fc.ok = true;
    return fc;
}

// ---- the format steps table -------------------------------------------------------------------------------------------------
// One row per project format number (docs/editor/project_upgrade.md, "how to bump the format"). Format 1 is the first
// numbered format, so there is no row yet: a project is never upgraded until a real breaking change adds one.

namespace {

std::vector<FormatStep> BuiltinFormatSteps() {
    return {};
}

std::vector<FormatStep>& StepRegistry() {
    static std::vector<FormatStep> steps = BuiltinFormatSteps();
    return steps;
}

std::string StepLine(const FormatStep& s) { return "format " + std::to_string(s.from) + " to " + std::to_string(s.from + 1) + ": " + s.summary; }

}  // namespace

std::vector<FormatStep> FormatSteps() { return StepRegistry(); }

int CurrentFormat() { return 1 + static_cast<int>(StepRegistry().size()); }

bool RegisterFormatStep(const FormatStep& step) {
    if (step.from != CurrentFormat() || !step.apply) return false;
    StepRegistry().push_back(step);
    return true;
}

bool UnregisterFormatStep(int from) {
    auto& reg = StepRegistry();
    if (reg.empty() || reg.back().from != from) return false;
    reg.pop_back();
    return true;
}

FormatStep SceneFilesStep(int from, const std::string& name, const std::string& summary) {
    FormatStep s;
    s.from = from;
    s.name = name;
    s.summary = summary;
    s.touches = [](const std::string& rel) { return HasExt(rel, ".okayscene") || HasExt(rel, ".okayprefab"); };
    s.apply = [](const std::string&, const std::string& text) {
        StepFileResult r;
        FileCheck fc = CheckSceneFile(text);
        r.log = fc.log;
        if (!fc.ok) { r.ok = false; r.error = fc.loadFailed ? "it can't be loaded after upgrading it: " + fc.error : fc.error; return r; }
        const int kept = std::min(fc.unknownKept, fc.unknownBefore);
        if (kept > 0) r.log.push_back(std::to_string(kept) + (kept == 1 ? " record" : " records") + " this version doesn't know (kept as they are).");
        r.losses = fc.losses;
        r.text = std::move(fc.text);
        return r;
    };
    return s;
}

// ---- the report ----------------------------------------------------------------------------------------------------------

std::string UpgradeReportText(const Options& opt, const Result& res, const std::string& when) {
    std::string t = "OkaySpace project upgrade report\n";
    t += "================================\n\n";
    t += "Project:   " + opt.projectDir + "\n";
    t += "Format:    " + std::to_string(res.fromFormat) + " to " + std::to_string(res.toFormat) + "\n";
    const std::string run = okayver::NormalizeVersion(opt.runningVersion);
    if (!run.empty()) t += "Editor:    v" + run + "\n";
    if (!when.empty()) t += "Made:      " + when + "\n";
    if (!res.backupDir.empty()) t += "Backup:    " + res.backupDir + " (the original of every file the upgrade changes)\n";
    t += "\nWhat the upgrade changes\n------------------------\n";
    if (res.steps.empty()) t += "Nothing.\n";
    for (const std::string& s : res.steps) t += "- " + s + "\n";
    t += "\nChecked " + Count(res.checked, "file", "files") + " (" + Count(res.scenes, "scene", "scenes") + ", " + Count(res.prefabs, "prefab", "prefabs") + "); " +
         (res.rewritten == 0 ? std::string("no file needed rewriting") : Count(res.rewritten, "file", "files") + " rewritten") + ".\n";
    t += "\nLost in the upgrade\n-------------------\n";
    if (res.losses.empty()) t += "Nothing. Every object and every record of every file is in the upgraded files.\n";
    for (const std::string& l : res.losses) t += "- " + l + "\n";
    t += "\nFiles the upgrade writes\n------------------------\n";
    if (res.changed.empty()) t += "None.\n";
    for (const std::string& c : res.changed) t += "- " + c + "\n";
    t += "\nWhat each step did\n------------------\n";
    if (res.log.empty()) t += "Nothing needed doing.\n";
    for (const std::string& l : res.log) t += "- " + l + "\n";
    if (!res.warnings.empty()) {
        t += "\nWarnings\n--------\n";
        for (const std::string& w : res.warnings) t += "- " + w + "\n";
    }
    t += "\nTo undo the upgrade: File > Project Upgrade..., then Restore... next to this backup.\n";
    return t;
}

// ---- the job ----------------------------------------------------------------------------------------------------------------

namespace {

fs::path FreeBackupPath(const fs::path& parent, const std::string& base) {
    std::error_code ec;
    fs::path p = parent / base;
    for (int n = 2; (fs::exists(p, ec) || fs::exists(fs::path(p.string() + ".partial"), ec)) && n < 1000; ++n) p = parent / (base + " (" + std::to_string(n) + ")");
    return p;
}

struct Change {
    std::string rel;
    std::uint64_t size = 0;
    fs::file_time_type mtime{};
    std::string original;             // the bytes on disk when the upgrade checked the file ("" when it did not exist)
    std::string hash;                 // SHA-256 of `original`
    std::string text;                 // what to write
    bool isProject = false;
    bool existed = true;
};

const char* kReportName = "report.txt";

}  // namespace

struct UpgradeJob::Impl {
    Options opt;
    Result res;
    Phase phase = Phase::Scanning;
    bool cancelRequested = false;
    bool planOnly = false;            // PlanUpgrade: stop after the check

    fs::path root, backupsDir, partial, finalDir;
    std::string name;
    std::set<std::string> skipKeys;
    std::vector<FormatStep> steps;    // from .. to - 1
    std::vector<std::string> candidates;   // project-relative files a step touches
    std::unique_ptr<fs::recursive_directory_iterator> scan;
    std::vector<Change> changes;
    std::size_t idx = 0;
    std::string current;
    std::vector<std::size_t> applied; // indexes into `changes`, in the order written
    bool renamed = false;

    explicit Impl(Options o) : opt(std::move(o)) {
        root = okayproj::Absolute(fs::path(opt.projectDir)).lexically_normal();
        if (root.filename().empty()) root = root.parent_path();
        name = root.filename().string();
        backupsDir = opt.backupsDir.empty() ? BackupsDir(root) : fs::path(opt.backupsDir);
        if (opt.fromFormat <= 0) opt.fromFormat = okayver::ReadProjectFormat(root.string());
        if (opt.toFormat <= 0) opt.toFormat = CurrentFormat();
        res.fromFormat = opt.fromFormat;
        res.toFormat = opt.toFormat;
        for (const FormatStep& s : StepRegistry())
            if (s.from >= opt.fromFormat && s.from < opt.toFormat) { steps.push_back(s); res.steps.push_back(StepLine(s)); }
        for (const std::string& d : opt.skipDirs) if (!d.empty()) skipKeys.insert(PathKey(fs::path(d)));
    }

    bool Hook(const char* stage, const std::string& what) { return opt.fail && opt.fail(stage, what); }
    fs::path Abs(const std::string& rel) const { return root / fs::path(rel); }
    bool Finished() const { return phase == Phase::Done || phase == Phase::Failed; }
    std::string ProjectRel() const { return fs::path(okayproj::SettingsPath(root.string())).lexically_relative(root).generic_string(); }

    // ---- failing and putting things back ----
    void Fail(const std::string& msg) {
        if (Finished()) return;
        res.ok = false;
        if (res.error.empty()) res.error = msg;
        if (!renamed) {   // the backup was never finished: it goes, and the project was never touched
            std::error_code ec;
            if (!partial.empty()) fs::remove_all(partial, ec);
            if (ec) res.warnings.push_back("Couldn't remove the unfinished backup \"" + partial.string() + "\": " + ec.message());
            res.rolledBack = true;
            res.restoreNote = "Nothing in the project was changed.";
        } else {
            Rollback();
        }
        phase = Phase::Failed;
    }

    // Put every file written so far back from the finished backup, newest first, and check each one against its hash.
    void Rollback() {
        std::vector<std::string> problems;
        const fs::path files = BackupFilesDir(finalDir, 2);
        for (std::size_t k = applied.size(); k-- > 0;) {
            const Change& c = changes[applied[k]];
            const fs::path target = Abs(c.rel);
            std::error_code ec;
            if (!c.existed) {   // the upgrade made this file: take it away again
                if (Hook("restore", c.rel)) { problems.push_back(c.rel + ": the disk refused"); continue; }
                fs::remove(target, ec);
                if (fs::exists(target, ec)) problems.push_back(c.rel + ": it could not be removed");
                continue;
            }
            std::string text, err, now;
            if (Hook("restore", c.rel) || !okayproj::ReadText((files / fs::path(c.rel)).string(), text)) { problems.push_back(c.rel + ": the backup copy could not be read"); continue; }
            if (Sha256Hex(text) != c.hash) { problems.push_back(c.rel + ": the backup copy is damaged"); continue; }
            if (!okayproj::WriteTextAtomic(target.string(), text, &err)) { problems.push_back(c.rel + ": " + err); continue; }
            if (!okayproj::ReadText(target.string(), now) || Sha256Hex(now) != c.hash) problems.push_back(c.rel + ": it was written back but does not match the original");
        }
        if (problems.empty()) {
            res.rolledBack = true;
            res.restoreNote = applied.empty() ? "Nothing in the project was changed."
                                              : "Every file the upgrade had changed was put back from the backup and checked: the project is exactly as it was.";
        } else {
            std::string m = "Couldn't put back everything. The original of each file is in the backup:";
            for (const std::string& p : problems) m += "\n  " + p;
            res.restoreNote = m;
        }
    }

    // ---- the units of work ----
    void Unit() {
        if (Finished()) return;
        if (cancelRequested && phase != Phase::Applying) { res.cancelled = true; Fail("Cancelled."); return; }
        switch (phase) {
            case Phase::Scanning: DoScan(); break;
            case Phase::Checking: DoCheck(); break;
            case Phase::Space: DoSpace(); break;
            case Phase::Backup: DoBackup(); break;
            case Phase::Verify: DoVerify(); break;
            case Phase::Applying: DoApply(); break;
            default: break;
        }
    }

    bool SkipDir(const fs::path& p, const std::string& rel, std::size_t depth, const std::string& nm) const {
        if (SkipVcsDir(nm)) return true;
        if (rel == ".okay/backups") return true;
        if (depth == 0 && (Lower(nm) == "build" || nm == okayproj::layout::kBuilds)) return true;   // build output (Build Settings' default folder, old and new)
        if (depth == 0 && (nm == okayproj::layout::kLibrary || nm == okayproj::layout::kTemp || nm == okayproj::layout::kLogs)) return true;   // caches, scratch and logs: rebuilt, never project data
        return skipKeys.count(PathKey(p)) != 0;
    }

    void DoScan() {
        std::error_code ec;
        if (!scan) {
            if (Hook("scan", root.string())) return Fail("Couldn't read the project folder: the disk refused.");
            if (opt.projectDir.empty() || !fs::is_directory(root, ec)) return Fail("The project folder \"" + root.string() + "\" isn't there.");
            if (opt.fromFormat > opt.toFormat)
                return Fail("The project is in format " + std::to_string(opt.fromFormat) + ", newer than this editor's (" + std::to_string(opt.toFormat) + "). Nothing was changed.");
            if (steps.size() != static_cast<std::size_t>(opt.toFormat - opt.fromFormat))
                return Fail("This editor has no upgrade from format " + std::to_string(opt.fromFormat) + " to " + std::to_string(opt.toFormat) + ". Nothing was changed.");
            if (steps.empty()) { res.ok = true; phase = Phase::Done; return; }   // already in this format: nothing to do, no backup
            scan = std::make_unique<fs::recursive_directory_iterator>(root, ec);
            if (ec) return Fail("Couldn't read the project folder \"" + root.string() + "\": " + ec.message());
        }
        const std::string projectRel = ProjectRel();
        const fs::recursive_directory_iterator end;
        for (int n = 0; n < 256 && *scan != end; ++n) {
            const fs::directory_entry de = **scan;
            const std::string rel = de.path().lexically_relative(root).generic_string();   // not fs::relative: that would follow a link
            const std::string nm = de.path().filename().string();
            const fs::file_status ls = de.symlink_status(ec);
            if (fs::is_directory(ls)) {
                if (SkipDir(de.path(), rel, static_cast<std::size_t>(scan->depth()), nm)) scan->disable_recursion_pending();
            } else if (fs::is_regular_file(ls) && rel != projectRel) {   // project.okayproj is the job's own, written last
                for (const FormatStep& s : steps) if (!s.touches || s.touches(rel)) { candidates.push_back(rel); break; }
            }
            current = rel;
            scan->increment(ec);
            if (ec) return Fail("Couldn't read the folder \"" + de.path().parent_path().string() + "\": " + ec.message());
        }
        if (*scan != end) return;
        scan.reset();
        std::sort(candidates.begin(), candidates.end());
        idx = 0;
        phase = Phase::Checking;
    }

    bool CheckWritableDirs() {
        std::set<std::string> dirs;
        for (const Change& c : changes) dirs.insert(Abs(c.rel).parent_path().string());
        for (const std::string& d : dirs) {
            std::string why;
            if (!okayproj::CanWriteIn(fs::path(d), &why)) {
                Fail("Can't write to \"" + d + "\" (" + (why.empty() ? std::string("read-only or no permission") : why) + "), so the project can't be upgraded. Nothing was changed.");
                return false;
            }
        }
        return true;
    }

    void DoCheck() {
        if (idx < candidates.size()) {
            const std::string rel = candidates[idx++];
            current = rel;
            if (Hook("analyze", rel)) return Fail("Couldn't read \"" + rel + "\": the disk refused.");
            const fs::path abs = Abs(rel);
            std::string original;
            if (!okayproj::ReadText(abs.string(), original)) return Fail("Couldn't read \"" + rel + "\".");
            std::string text = original;
            ++res.checked;
            if (HasExt(rel, ".okayscene")) ++res.scenes;
            else if (HasExt(rel, ".okayprefab")) ++res.prefabs;
            for (const FormatStep& s : steps) {
                if (s.touches && !s.touches(rel)) continue;
                StepFileResult sr = s.apply(rel, text);
                if (!sr.ok) return Fail("\"" + rel + "\" can't be upgraded (" + StepLine(s) + "): " + sr.error + ". Nothing was changed.");
                for (const std::string& l : sr.log) res.log.push_back(rel + ": " + l);
                for (const std::string& l : sr.losses) {
                    res.losses.push_back(rel + ": " + l);
                    res.warnings.push_back(rel + ": " + l + " (the old file is in the backup)");
                }
                text = std::move(sr.text);
            }
            if (text != original) {
                if (ReadOnly(abs)) return Fail("\"" + rel + "\" is read-only, so it can't be upgraded. Make it writable and try again. Nothing was changed.");
                Change c;
                std::error_code ec;
                c.rel = rel; c.size = original.size(); c.mtime = fs::last_write_time(abs, ec);
                c.hash = Sha256Hex(original); c.original = std::move(original); c.text = std::move(text);
                changes.push_back(std::move(c));
            }
            return;
        }
        // project.okayproj last: the format line, "last saved with", and a chosen engine version that can't read the new format
        {
            const fs::path pf = okayproj::SettingsPath(root.string());   // ProjectSettings/project.okayproj, or the top of an older project
            std::error_code ec;
            std::string old;
            const bool exists = fs::exists(pf, ec) && !fs::is_directory(pf, ec);
            if (exists && !okayproj::ReadText(pf.string(), old)) return Fail("Couldn't read \"project.okayproj\".");
            std::string text = okayver::SetKeyInText(exists ? old : opt.legacySettings, okayver::FormatKey(), std::to_string(opt.toFormat));
            const std::string run = okayver::NormalizeVersion(opt.runningVersion);
            if (!run.empty()) text = okayver::SetStampInText(text, run);
            std::string sel;
            if (okayver::FindKeyInText(text, okayver::SelectedKey(), &sel) && okayver::FormatOfVersion(sel) < opt.toFormat)
                text = run.empty() ? okayver::SetKeyInText(text, okayver::SelectedKey(), "", true) : okayver::SetKeyInText(text, okayver::SelectedKey(), run);
            if (exists && ReadOnly(pf)) return Fail("\"project.okayproj\" is read-only, so the project's format can't be changed. Make it writable and try again. Nothing was changed.");
            Change c;
            c.rel = pf.lexically_relative(root).generic_string(); c.isProject = true; c.existed = exists; c.text = std::move(text);
            if (exists) { c.size = old.size(); c.mtime = fs::last_write_time(pf, ec); c.hash = Sha256Hex(old); c.original = std::move(old); }
            changes.push_back(std::move(c));
        }
        for (const Change& c : changes) {
            res.changed.push_back(c.rel);
            if (!c.isProject) ++res.rewritten;
            if (c.existed) { ++res.files; res.bytes += c.size; }
        }
        if (!CheckWritableDirs()) return;
        if (planOnly) { res.ok = true; phase = Phase::Done; return; }
        phase = Phase::Space;
    }

    void DoSpace() {
        if (Hook("space", backupsDir.string())) return Fail("Couldn't check the free space: the disk refused.");
        std::error_code ec;
        fs::create_directories(backupsDir, ec);
        std::string why;
        if (!fs::is_directory(backupsDir, ec) || !okayproj::CanWriteIn(backupsDir, &why))
            return Fail("Can't make the backup in \"" + backupsDir.string() + "\" (" + (why.empty() ? std::string("read-only or no permission") : why) + "). Nothing was changed.");
        const std::uintmax_t need = static_cast<std::uintmax_t>(res.bytes) + opt.spaceMargin;
        std::uintmax_t have = static_cast<std::uintmax_t>(-1);
        std::error_code sec;
        if (opt.availableSpace) have = opt.availableSpace(backupsDir, sec);
        else { const fs::space_info sp = fs::space(backupsDir, sec); have = sp.available; }
        if (!sec && have != static_cast<std::uintmax_t>(-1) && have < need)
            return Fail("There isn't enough free space for the backup: it needs about " + Megabytes(need) + " and only " + Megabytes(have) +
                        " is free where the project is. Free some space and try again. Nothing was changed.");
        const std::time_t when = opt.now ? opt.now() : std::time(nullptr);
        finalDir = FreeBackupPath(backupsDir, UpgradeBackupName(when, opt.fromFormat, opt.toFormat));
        partial = finalDir;
        partial += ".partial";
        fs::remove_all(partial, ec);   // a leftover of an interrupted run (its name is ours)
        ec.clear();
        fs::create_directories(partial / BackupFilesDirName(), ec);
        if (ec) return Fail("Couldn't start the backup folder \"" + partial.string() + "\": " + ec.message() + ". Nothing was changed.");
        idx = 0;
        phase = Phase::Backup;
    }

    // Copy the original of each file that will change (only those) into the backup.
    void DoBackup() {
        if (idx >= changes.size()) { idx = 0; phase = Phase::Verify; return; }
        const Change& c = changes[idx++];
        current = c.rel;
        if (!c.existed) return;
        if (Hook("backup-copy", c.rel)) return Fail("Couldn't copy \"" + c.rel + "\" to the backup: the disk refused. Nothing in the project was changed.");
        const fs::path dst = partial / BackupFilesDirName() / fs::path(c.rel);
        std::error_code ec;
        fs::create_directories(dst.parent_path(), ec);
        std::string err;
        if (!okayproj::WriteTextAtomic(dst.string(), c.original, &err))
            return Fail("Couldn't write \"" + dst.string() + "\": " + err + " (is the disk full?). Nothing in the project was changed.");
    }

    BackupManifest MakeManifest() const {
        BackupManifest m;
        m.version = 2;
        m.project = name;
        m.toVersion = okayver::NormalizeVersion(opt.runningVersion);
        okayver::Stamp st = okayver::ReadProjectStamp(root.string());
        m.fromVersion = st.version;
        m.fromFormat = opt.fromFormat;
        m.toFormat = opt.toFormat;
        m.mode = "upgrade";
        m.made = UtcText(opt.now ? opt.now() : std::time(nullptr));
        m.files = res.files;
        m.bytes = res.bytes;
        m.steps = res.steps;
        for (const Change& c : changes) {
            if (c.existed) m.changed.push_back({c.rel, c.size, c.hash});
            else m.created.push_back(c.rel);
        }
        return m;
    }

    void DoVerify() {
        if (Hook("backup-verify", partial.string())) return Fail("Couldn't check the backup: the disk refused. Nothing in the project was changed.");
        for (const Change& c : changes) {   // each copy must read back exactly, and the file must not have changed since it was checked
            if (!c.existed) continue;
            std::string copy, now;
            if (!okayproj::ReadText((partial / BackupFilesDirName() / fs::path(c.rel)).string(), copy) || copy.size() != c.size || Sha256Hex(copy) != c.hash)
                return Fail("The backup copy of \"" + c.rel + "\" doesn't match the original. Nothing in the project was changed.");
            if (!okayproj::ReadText(Abs(c.rel).string(), now) || Sha256Hex(now) != c.hash)
                return Fail("\"" + c.rel + "\" changed while it was being backed up. Close any program that is using the project and try again. Nothing in the project was changed.");
        }
        std::string err;
        if (Hook("backup-manifest", partial.string()) || !okayproj::WriteTextAtomic((partial / BackupManifestName()).string(), ManifestText(MakeManifest()), &err))
            return Fail("Couldn't finish the backup" + (err.empty() ? std::string(": the disk refused.") : ": " + err) + " Nothing in the project was changed.");
        {   // the report of what the upgrade changes and loses, beside the manifest: part of a finished backup
            Result plan = res;
            plan.backupDir = finalDir.string();
            if (Hook("backup-report", partial.string()) || !okayproj::WriteTextAtomic((partial / kReportName).string(), UpgradeReportText(opt, plan, MakeManifest().made), &err))
                return Fail("Couldn't finish the backup" + (err.empty() ? std::string(": the disk refused.") : ": " + err) + " Nothing in the project was changed.");
        }
        if (Hook("backup-rename", partial.string())) return Fail("Couldn't finish the backup: the disk refused. Nothing in the project was changed.");
        std::error_code ec;
        fs::rename(partial, finalDir, ec);
        if (ec) return Fail("Couldn't finish the backup folder \"" + finalDir.string() + "\": " + ec.message() + ". Nothing in the project was changed.");
        renamed = true;
        res.backupDir = finalDir.string();
        res.reportPath = (finalDir / kReportName).string();
        idx = 0;
        phase = Phase::Applying;
    }

    void DoApply() {
        if (idx >= changes.size()) { res.ok = true; phase = Phase::Done; return; }
        const std::size_t k = idx;
        const Change& c = changes[k];
        const fs::path target = Abs(c.rel);
        current = c.rel;
        std::error_code ec;
        if (Hook(c.isProject ? "stamp" : "apply", c.rel)) return Fail("Couldn't write \"" + c.rel + "\": the disk refused.");
        if (c.existed) {
            const std::uintmax_t sz = fs::file_size(target, ec);
            const fs::file_time_type mt = fs::last_write_time(target, ec);
            if (ec || sz != c.size || mt != c.mtime) return Fail("\"" + c.rel + "\" changed while it was being upgraded. Close any program that is using the project and try again.");
        } else if (fs::exists(target, ec)) {
            return Fail("\"" + c.rel + "\" appeared while the project was being upgraded. Close any program that is using the project and try again.");
        }
        std::string err;
        if (!c.existed) fs::create_directories(target.parent_path(), ec);
        if (!okayproj::WriteTextAtomic(target.string(), c.text, &err)) return Fail(err);
        applied.push_back(k);
        ++idx;
    }

    Progress Prog() const {
        Progress p;
        p.phase = phase;
        p.file = current;
        auto ratio = [](double a, double b) { return b > 0 ? std::min(1.0, a / b) : 1.0; };
        const double n = static_cast<double>(changes.size());
        switch (phase) {
            case Phase::Scanning: p.fraction = 0.0; break;
            case Phase::Checking: p.done = idx; p.total = candidates.size(); p.fraction = 0.05 + 0.55 * ratio((double)idx, (double)candidates.size()); break;
            case Phase::Space: p.fraction = 0.6; break;
            case Phase::Backup: p.done = idx; p.total = changes.size(); p.fraction = 0.6 + 0.2 * ratio((double)idx, n); break;
            case Phase::Verify: p.fraction = 0.8; break;
            case Phase::Applying: p.done = idx; p.total = changes.size(); p.fraction = 0.85 + 0.15 * ratio((double)idx, n); break;
            case Phase::Done: p.done = p.total = changes.size(); p.fraction = 1.0; break;
            case Phase::Failed: p.fraction = 0.0; break;
        }
        return p;
    }
};

UpgradeJob::UpgradeJob(Options opt) : m(std::make_unique<Impl>(std::move(opt))) {}
UpgradeJob::~UpgradeJob() = default;

bool UpgradeJob::Step(std::chrono::milliseconds budget) {
    if (m->Finished()) return false;
    const auto deadline = std::chrono::steady_clock::now() + budget;
    do { m->Unit(); } while (!m->Finished() && std::chrono::steady_clock::now() < deadline);
    return !m->Finished();
}
void UpgradeJob::Run() { while (!m->Finished()) m->Unit(); }
void UpgradeJob::Cancel() { m->cancelRequested = true; }
bool UpgradeJob::Finished() const { return m->Finished(); }
Progress UpgradeJob::progress() const { return m->Prog(); }
const Result& UpgradeJob::result() const { return m->res; }

Result PlanUpgrade(const Options& opt) {
    UpgradeJob::Impl impl(opt);
    impl.planOnly = true;
    while (!impl.Finished()) impl.Unit();
    return impl.res;
}

// ---- tidying the folders --------------------------------------------------------------------------------------------------
// Written for this engine from the layout in docs/engine/project_layout.md. The references are found with the asset
// database's own scanners (okay/Core/AssetDatabase.hpp), the same ones the Project panel rewrites with on a rename.

namespace {

// The standard Assets folder a file belongs in, or "" when the tidy leaves it where it is (data files the editor reads at
// the top of the project, notes, anything it does not know).
std::string AssetFolderFor(const std::string& name) {
    using okay::AssetType;
    if (HasExt(name, ".okay")) return "Scripts";   // OkayScript
    switch (okay::AssetTypeFromPath(name)) {
        case AssetType::Scene: return okayproj::layout::kScenes;
        case AssetType::Prefab: return "Prefabs";
        case AssetType::Material: return "Materials";
        case AssetType::Model: case AssetType::Mesh: return "Models";
        case AssetType::Texture: return "Textures";
        case AssetType::Audio: return "Audio";
        case AssetType::Animation: return "Animations";
        case AssetType::Dialogue: return "Dialogue";
        case AssetType::Quest: return "Quests";
        case AssetType::BehaviorTree: return "AI";
        case AssetType::VisualScript: case AssetType::Script: return "Scripts";
        case AssetType::Sequence: return "Cutscenes";
        case AssetType::Font: return "Fonts";
        default: return "";
    }
}

// Files a tidy reads for references, and the scanner for each (the extensions AssetDatabase registers in AssetDatabaseDeps.cpp).
enum class RefKind { None, Scene, Material, Text, Model, SceneList };
RefKind RefKindOf(const std::string& rel) {
    const std::string name = fs::path(rel).filename().string();
    if (name == "scene_build.txt") return RefKind::SceneList;
    const std::string ext = Lower(fs::path(rel).extension().string());
    if (ext == ".okayscene" || ext == ".okayprefab") return RefKind::Scene;
    if (ext == ".okaymat") return RefKind::Material;
    if (ext == ".obj" || ext == ".mtl" || ext == ".dae" || ext == ".fbx") return RefKind::Model;
    static const char* text[] = {".okayanim", ".okayclip", ".okaydialog", ".okayquest", ".okaybt", ".okayvs", ".okayseq", ".okayloot",
                                 ".okayitems", ".okayweapon", ".okayrecipes", ".okaydata", ".okaynav", ".gltf"};
    for (const char* e : text) if (ext == e) return RefKind::Text;
    return RefKind::None;
}

// Scenes In Build: "<on>|<path>" lines.
std::vector<okay::FoundRef> ExtractSceneListRefs(const std::string& text) {
    std::vector<okay::FoundRef> out;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::size_t le = end;
        if (le > at && text[le - 1] == '\r') --le;
        const std::size_t bar = text.find('|', at);
        if (bar != std::string::npos && bar < le && bar + 1 < le) {
            okay::FoundRef r;
            r.begin = bar + 1; r.end = le; r.path = text.substr(r.begin, r.end - r.begin);
            out.push_back(std::move(r));
        }
        at = end + 1;
    }
    return out;
}

std::vector<okay::FoundRef> RefsIn(RefKind k, const std::string& text) {
    switch (k) {
        case RefKind::Scene: return okay::ExtractSceneRefs(text);
        case RefKind::Material: return okay::ExtractMaterialRefs(text);
        case RefKind::Text: return okay::ExtractTextRefs(text);
        case RefKind::Model: return okay::ExtractModelRefs(text);
        case RefKind::SceneList: return ExtractSceneListRefs(text);
        default: return {};
    }
}

// A project-relative path as a lookup key: '/' separators, lexically normal, lower case on Windows.
std::string RelKey(const std::string& rel) {
    std::string s = fs::path(rel).lexically_normal().generic_string();
#if defined(_WIN32)
    s = Lower(s);
#endif
    return s;
}

// Top-level folders a tidy never looks into: version control, caches, logs, scratch, build output, and the editor's own.
bool TidySkipsDir(const std::string& rel) {
    const std::string top = rel.substr(0, rel.find('/'));
    if (SkipVcsDir(top) || Lower(top) == "build") return true;
    if (top == okayproj::layout::kLibrary || top == okayproj::layout::kLogs || top == okayproj::layout::kTemp || top == okayproj::layout::kBuilds) return true;
    return rel == ".okay/backups" || rel == ".okay/trash" || rel == ".okay/thumbs" || rel == ".okay/history";
}

struct ProjectFiles {
    std::vector<std::string> rels;   // every regular file, project-relative
    std::set<std::string> keys;      // RelKey of each
};
ProjectFiles ListProjectFiles(const fs::path& root) {
    ProjectFiles pf;
    std::error_code ec;
    std::size_t seen = 0;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (++seen > 200000) break;
        std::error_code e2;
        const std::string rel = it->path().lexically_relative(root).generic_string();
        if (it->is_symlink(e2)) { if (it->is_directory(e2)) it.disable_recursion_pending(); continue; }
        if (it->is_directory(e2)) { if (TidySkipsDir(rel)) it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(e2)) continue;
        pf.rels.push_back(rel);
        pf.keys.insert(RelKey(rel));
    }
    std::sort(pf.rels.begin(), pf.rels.end());
    return pf;
}

// One file whose references change.
struct RefEdit {
    std::string rel;        // where it is now
    std::string newRel;     // where it will be (== rel when it does not move)
    std::string oldText, newText;
    int count = 0;
    bool readOnly = false;
    std::set<std::string> targets;   // RelKey of the moved files it names
};

// Every reference to change when `moves` are made. A reference is read the way the loaders read it: relative to the folder of
// the file that holds it first, then relative to the project. It is written back in the same style; an absolute path inside the
// project stays absolute.
std::vector<RefEdit> ComputeRefEdits(const fs::path& root, const ProjectFiles& files, const std::vector<TidyMove>& moves) {
    std::map<std::string, std::string> to;   // RelKey(from) -> to
    for (const TidyMove& m : moves) to[RelKey(m.from)] = m.to;
    auto movedTo = [&](const std::string& rel) -> std::string {
        auto it = to.find(RelKey(rel));
        return it == to.end() ? rel : it->second;
    };
    const std::string rootText = root.lexically_normal().generic_string();
    std::vector<RefEdit> out;
    for (const std::string& rel : files.rels) {
        const RefKind kind = RefKindOf(rel);
        if (kind == RefKind::None) continue;
        std::error_code ec;
        const fs::path abs = root / fs::path(rel);
        if (fs::file_size(abs, ec) > (64u << 20)) continue;   // not a text asset anyone writes by hand
        RefEdit e;
        e.rel = rel;
        e.newRel = movedTo(rel);
        if (!okayproj::ReadText(abs.string(), e.oldText)) continue;
        const std::string dirOld = fs::path(rel).parent_path().generic_string();
        const std::string dirNew = fs::path(e.newRel).parent_path().generic_string();
        std::vector<okay::RefRewrite> reps;
        std::set<std::pair<std::size_t, std::size_t>> spans;
        for (const okay::FoundRef& r : RefsIn(kind, e.oldText)) {
            if (r.begin == std::string::npos || r.end > e.oldText.size() || r.begin >= r.end || !spans.insert({r.begin, r.end}).second) continue;
            std::string written = r.path;
            for (char& c : written) if (c == '\\') c = '/';
            if (written.empty()) continue;
            const fs::path wp(written);
            std::string target, style;   // style: "file" (relative to the holder), "project", "absolute"
            if (wp.is_absolute()) {
                const std::string a = wp.lexically_normal().generic_string();
                if (a.size() > rootText.size() + 1 && a.compare(0, rootText.size(), rootText) == 0 && a[rootText.size()] == '/') {
                    target = a.substr(rootText.size() + 1); style = "absolute";
                }
            } else {
                const std::string viaFile = (fs::path(dirOld) / wp).lexically_normal().generic_string();
                const std::string viaProject = wp.lexically_normal().generic_string();
                if (viaFile.rfind("..", 0) != 0 && files.keys.count(RelKey(viaFile))) { target = viaFile; style = "file"; }
                else if (viaProject.rfind("..", 0) != 0 && files.keys.count(RelKey(viaProject))) { target = viaProject; style = "project"; }
            }
            if (target.empty()) continue;
            // A file at the top of the project reads the same either way. Behaviour trees and clip files are looked up from the
            // project folder (BehaviorTreeRunner, Character: AssetBaseDir); everything else from the folder of the scene.
            if (style == "file" && dirOld.empty()) {
                const okay::AssetType ty = okay::AssetTypeFromPath(target);
                if (ty == okay::AssetType::BehaviorTree || ty == okay::AssetType::Animation) style = "project";
            }
            const std::string tNew = movedTo(target);
            const bool targetMoves = RelKey(tNew) != RelKey(target);
            if (!targetMoves && (style != "file" || dirOld == dirNew)) continue;   // nothing about this reference changes
            std::string nt;
            if (style == "file") nt = fs::path(tNew).lexically_relative(fs::path(dirNew.empty() ? "." : dirNew)).generic_string();
            else if (style == "project") nt = tNew;
            else nt = (root / fs::path(tNew)).lexically_normal().generic_string();
            if (nt.empty() || nt == written) continue;
            if (targetMoves) e.targets.insert(RelKey(target));
            reps.push_back(okay::RewriteRef(r, std::move(nt)));   // the asset database's own way: backslashes kept, quotes escaped
        }
        if (reps.empty()) continue;
        e.count = static_cast<int>(reps.size());
        e.newText = okay::ApplyRefRewrites(e.oldText, std::move(reps));
        e.readOnly = ReadOnly(abs);
        out.push_back(std::move(e));
    }
    return out;
}

void AddMove(TidyPlan& p, const fs::path& root, const ProjectFiles& files, const std::string& from, const std::string& to) {
    std::error_code ec;
    if (fs::exists(root / fs::path(to), ec) || files.keys.count(RelKey(to))) { p.kept.push_back(from + ": " + to + " is already there"); return; }
    for (const TidyMove& m : p.moves) if (RelKey(m.to) == RelKey(to)) { p.kept.push_back(from + ": " + to + " is taken by " + m.from); return; }
    if (ReadOnly(root / fs::path(from))) { p.kept.push_back(from + ": read-only"); return; }
    p.moves.push_back({from, to});
    for (const char* side : {".okaymeta", ".autosave"}) {   // a file's sidecars go with it
        const std::string s = from + side;
        if (!files.keys.count(RelKey(s))) continue;
        if (fs::exists(root / fs::path(to + side), ec) || ReadOnly(root / fs::path(s))) { p.kept.push_back(s + ": stays (its new place is taken, or it is read-only)"); continue; }
        p.moves.push_back({s, to + side});
    }
}

std::string ContentHash(const fs::path& p, std::uint64_t& size, bool& ok) {
    std::string t;
    ok = okayproj::ReadText(p.string(), t);
    size = t.size();
    return LegacyHash(t);   // the tidy's backup still writes a version-1 manifest (shared/ProjectBackups.hpp)
}

}  // namespace

TidyPlan PlanTidy(const std::string& projectDir) {
    TidyPlan p;
    p.projectDir = projectDir;
    std::error_code ec;
    const fs::path root = okayproj::Absolute(fs::path(projectDir));
    if (projectDir.empty() || !IsProjectRoot(root)) return p;
    // Only the top of the project and .okay/ can hold files to move, so only they are listed first: opening a project that
    // needs nothing (every project made by this editor) costs a look at two folders, not a walk of the whole project.
    ProjectFiles files;
    for (const fs::path& dir : {root, root / ".okay"}) {
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (!it->is_regular_file(e2) || it->is_symlink(e2)) continue;
            const std::string rel = it->path().lexically_relative(root).generic_string();
            files.rels.push_back(rel);
            files.keys.insert(RelKey(rel));
        }
        ec.clear();
    }
    std::sort(files.rels.begin(), files.rels.end());
    namespace L = okayproj::layout;
    // 1. the settings files, the old build report and the old thumbnails
    struct Fixed { const char* from; std::string to; };
    const Fixed fixed[] = {
        {"project.okayproj", std::string(L::kSettings) + "/project.okayproj"},
        {".okay/build_profiles.cfg", std::string(L::kSettings) + "/build_profiles.cfg"},
        {".okay/scene_build.txt", std::string(L::kSettings) + "/scene_build.txt"},
        {".okay/build_report.txt", std::string(L::kLogs) + "/build_report.txt"},
    };
    for (const Fixed& f : fixed) if (files.keys.count(RelKey(f.from))) AddMove(p, root, files, f.from, f.to);
    const fs::path thumbs = root / ".okay" / "thumbs";
    if (fs::is_directory(thumbs, ec)) {
        std::size_t n = 0;
        for (fs::recursive_directory_iterator it(thumbs, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && n < 50000; it.increment(ec), ++n) {
            std::error_code e2;
            if (!it->is_regular_file(e2) || it->is_symlink(e2)) continue;
            const std::string rel = it->path().lexically_relative(root).generic_string();
            const std::string sub = it->path().lexically_relative(thumbs).generic_string();
            const ProjectFiles none;
            AddMove(p, root, none, rel, std::string(L::kLibrary) + "/Thumbnails/" + sub);
        }
    }
    // 2. scenes and assets lying next to project.okayproj (an old flat project) go into Assets/<folder>
    for (const std::string& rel : files.rels) {
        if (rel.find('/') != std::string::npos) continue;
        const std::string folder = AssetFolderFor(rel);
        if (folder.empty()) continue;
        AddMove(p, root, files, rel, std::string(L::kAssets) + "/" + folder + "/" + rel);
    }
    if (p.moves.empty()) return p;
    // 3. a file that a read-only file names stays where it is (the read-only file could not be updated)
    const ProjectFiles all = ListProjectFiles(root);
    std::vector<RefEdit> edits = ComputeRefEdits(root, all, p.moves);
    std::set<std::string> blocked;
    for (const RefEdit& e : edits)
        if (e.readOnly) for (const std::string& k : e.targets) if (blocked.insert(k).second) p.kept.push_back(k + ": " + e.rel + " names it and is read-only");
    if (!blocked.empty()) {
        std::vector<TidyMove> keep;
        for (const TidyMove& m : p.moves) {
            const bool sidecarOfBlocked = (HasExt(m.from, ".okaymeta") || HasExt(m.from, ".autosave")) &&
                                          blocked.count(RelKey(m.from.substr(0, m.from.rfind('.'))));
            if (!blocked.count(RelKey(m.from)) && !sidecarOfBlocked) keep.push_back(m);
        }
        p.moves = std::move(keep);
        edits = ComputeRefEdits(root, all, p.moves);
    }
    p.referrers = static_cast<int>(edits.size());
    return p;
}

TidyResult ApplyTidy(const TidyPlan& plan, const TidyOptions& opt) {
    TidyResult r;
    r.kept = plan.kept;
    auto hook = [&](const char* stage, const std::string& what) { return opt.fail && opt.fail(stage, what); };
    auto fail = [&](const std::string& why, const std::string& note) { r.ok = false; r.error = why; r.note = note; return r; };
    const fs::path root = okayproj::Absolute(fs::path(plan.projectDir));
    std::error_code ec;
    if (plan.projectDir.empty() || !fs::is_directory(root, ec)) return fail("The project folder isn't there.", "Nothing was changed.");
    if (plan.moves.empty()) { r.ok = true; return r; }

    // 1. the plan must still hold, and every file that changes must be writable
    for (const TidyMove& m : plan.moves) {
        if (!fs::is_regular_file(root / fs::path(m.from), ec)) return fail("\"" + m.from + "\" is gone since the list was made.", "Nothing was changed.");
        if (fs::exists(root / fs::path(m.to), ec)) return fail("\"" + m.to + "\" appeared since the list was made.", "Nothing was changed.");
    }
    const ProjectFiles files = ListProjectFiles(root);
    const std::vector<RefEdit> edits = ComputeRefEdits(root, files, plan.moves);
    for (const RefEdit& e : edits)
        if (e.readOnly) return fail("\"" + e.rel + "\" is read-only, so its references can't be updated.", "Nothing was changed.");

    // 2. the backup: every file that moves or is rewritten, checked, with a manifest RestoreBackup reads
    std::vector<std::string> backupRels;
    std::set<std::string> inBackup;
    for (const TidyMove& m : plan.moves) if (inBackup.insert(RelKey(m.from)).second) backupRels.push_back(m.from);
    for (const RefEdit& e : edits) if (inBackup.insert(RelKey(e.rel)).second) backupRels.push_back(e.rel);
    std::string parentText = opt.backupParent;
    const fs::path parent = parentText.empty() ? root.parent_path() : fs::path(parentText);
    std::string name = root.filename().string();
    if (name.empty()) name = root.parent_path().filename().string();
    const fs::path bdir = FreeBackupPath(parent, name + " (backup before tidy)");
    std::string manifest = std::string(kLegacyBackupMagic) + "\nproject=" + name + "\nfrom=\nto=\nmode=tidy\nmade=" + UtcText(std::time(nullptr)) + "\n";
    std::uint64_t bytes = 0;
    auto dropBackup = [&]() { std::error_code e2; fs::remove_all(bdir, e2); };
    for (const std::string& rel : backupRels) {
        if (hook("tidy-backup", rel)) { dropBackup(); return fail("Couldn't make the backup of \"" + rel + "\": the disk refused.", "Nothing was changed."); }
        const fs::path src = root / fs::path(rel), dst = bdir / fs::path(rel);
        std::error_code e2;
        fs::create_directories(dst.parent_path(), e2);
        okay::CopyFileOver(src, dst, e2);
        std::uint64_t s1 = 0, s2 = 0; bool ok1 = false, ok2 = false;
        const std::string h1 = ContentHash(src, s1, ok1), h2 = ContentHash(dst, s2, ok2);
        if (e2 || !ok1 || !ok2 || s1 != s2 || h1 != h2) { dropBackup(); return fail("Couldn't make the backup of \"" + rel + "\"" + (e2 ? ": " + e2.message() : std::string(".")), "Nothing was changed."); }
        bytes += s1;
        manifest += "changed=" + std::to_string(s1) + " " + h1 + " " + EscapeManifestPath(rel) + "\n";
    }
    for (const TidyMove& m : plan.moves) manifest += "created=" + EscapeManifestPath(m.to) + "\n";
    manifest += "files=" + std::to_string(backupRels.size()) + "\nbytes=" + std::to_string(bytes) + "\n";
    {
        std::string err;
        std::error_code e2;
        fs::create_directories((bdir / LegacyManifestRel()).parent_path(), e2);
        if (hook("tidy-backup", "manifest") || !okayproj::WriteTextAtomic((bdir / LegacyManifestRel()).string(), manifest, &err)) {
            dropBackup();
            return fail("Couldn't finish the backup" + (err.empty() ? std::string(".") : ": " + err), "Nothing was changed.");
        }
    }
    r.backupDir = bdir.string();
    r.log.push_back("Backup of " + Count(static_cast<int>(backupRels.size()), "file", "files") + " in \"" + bdir.string() + "\".");

    // 3. copy each file to its new place and check the copy; 4. write the updated references. A failure takes back all of it.
    std::vector<fs::path> made;                       // copies and folders made, newest last
    std::vector<std::pair<fs::path, std::string>> rewrittenInPlace;   // files that did not move, with their old text
    auto undo = [&]() {
        std::error_code e2;
        for (auto it = rewrittenInPlace.rbegin(); it != rewrittenInPlace.rend(); ++it) okayproj::WriteTextAtomic(it->first.string(), it->second);
        for (auto it = made.rbegin(); it != made.rend(); ++it) {
            if (fs::is_directory(*it, e2)) { if (fs::is_empty(*it, e2)) fs::remove(*it, e2); }
            else fs::remove(*it, e2);
        }
    };
    const std::string kept = "Nothing was changed: the files are where they were.";
    for (const TidyMove& m : plan.moves) {
        const fs::path src = root / fs::path(m.from), dst = root / fs::path(m.to);
        std::vector<fs::path> dirs;
        for (fs::path d = dst.parent_path(); !d.empty() && d != root && !fs::exists(d, ec); d = d.parent_path()) dirs.push_back(d);
        for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) { std::error_code e2; if (fs::create_directory(*it, e2)) made.push_back(*it); }
        std::error_code e2;
        if (hook("tidy-copy", m.from) || !fs::copy_file(src, dst, fs::copy_options::none, e2) || e2) {
            undo(); dropBackup(); r.backupDir.clear();
            return fail("Couldn't copy \"" + m.from + "\" to \"" + m.to + "\"" + (e2 ? ": " + e2.message() : std::string(".")), kept);
        }
        made.push_back(dst);
        std::uint64_t s1 = 0, s2 = 0; bool ok1 = false, ok2 = false;
        const std::string h1 = ContentHash(src, s1, ok1), h2 = ContentHash(dst, s2, ok2);
        if (hook("tidy-verify", m.to) || !ok1 || !ok2 || s1 != s2 || h1 != h2) { undo(); dropBackup(); r.backupDir.clear(); return fail("The copy of \"" + m.from + "\" didn't match it.", kept); }
    }
    for (const RefEdit& e : edits) {
        const bool moves = RelKey(e.newRel) != RelKey(e.rel);
        const fs::path where = root / fs::path(moves ? e.newRel : e.rel);
        std::string err;
        if (hook("tidy-refs", e.rel) || !okayproj::WriteTextAtomic(where.string(), e.newText, &err)) {
            undo(); dropBackup(); r.backupDir.clear();
            return fail("Couldn't update the references in \"" + e.rel + "\"" + (err.empty() ? std::string(".") : ": " + err), kept);
        }
        if (!moves) rewrittenInPlace.push_back({where, e.oldText});
        r.refsUpdated += e.count;
        r.rewritten.push_back(moves ? e.newRel : e.rel);
        r.log.push_back("Updated " + Count(e.count, "reference", "references") + " in " + (moves ? e.newRel : e.rel) + ".");
    }

    // 5. only now the old files go (each one's copy was checked above). One that can't be removed stays: nothing is lost.
    for (const TidyMove& m : plan.moves) {
        std::error_code e2;
        if (hook("tidy-remove", m.from) || !fs::remove(root / fs::path(m.from), e2) || e2) {
            r.kept.push_back(m.from + ": copied to " + m.to + ", but the old file could not be removed" + (e2 ? " (" + e2.message() + ")" : std::string()));
        }
        r.done.push_back(m);
        ++r.moved;
        r.log.push_back("Moved " + m.from + " to " + m.to + ".");
    }
    // an empty .okay/thumbs left behind by the move is taken away (only empty folders)
    for (const char* d : {".okay/thumbs"}) {
        const fs::path dir = root / d;
        std::vector<fs::path> dirs;
        for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) { std::error_code e2; if (it->is_directory(e2)) dirs.push_back(it->path()); }
        std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) { return a.native().size() > b.native().size(); });
        for (const fs::path& p : dirs) { std::error_code e2; if (fs::is_empty(p, e2)) fs::remove(p, e2); }
        std::error_code e2;
        if (fs::is_directory(dir, e2) && fs::is_empty(dir, e2)) fs::remove(dir, e2);
    }
    r.ok = true;
    return r;
}

std::string MovedPath(const TidyResult& r, const std::string& projectDir, const std::string& path) {
    if (path.empty()) return path;
    const fs::path root = okayproj::Absolute(fs::path(projectDir));
    const fs::path p(path);
    const bool abs = p.is_absolute();
    const std::string rel = abs ? okayproj::Absolute(p).lexically_relative(root).generic_string() : p.lexically_normal().generic_string();
    if (rel.empty() || rel.rfind("..", 0) == 0) return path;
    for (const TidyMove& m : r.done)
        if (RelKey(m.from) == RelKey(rel)) return abs ? (root / fs::path(m.to)).string() : m.to;
    return path;
}

// ---- the gate ---------------------------------------------------------------------------------------------------------------

ProjectGate::ProjectGate(GateEnv env) : env_(std::move(env)) {}

void ProjectGate::MarkCleared(const std::string& root) { if (!root.empty()) { cleared_.insert(RootKey(root)); ++revision_; } }
bool ProjectGate::IsCleared(const std::string& root) const { return !root.empty() && cleared_.count(RootKey(root)) != 0; }
bool ProjectGate::IsKept(const std::string& root) const { return !root.empty() && kept_.count(RootKey(root)) != 0; }

void ProjectGate::NoteKeepRequest(const std::string& scene, const std::string& forVersion) {
    const std::string root = ProjectRootForScene(scene);
    if (root.empty()) return;
    if (!forVersion.empty() && okayver::CompareVersions(forVersion, env_.running) != 0) return;   // meant for another version's editor
    kept_.insert(RootKey(root));
    ++revision_;
}

bool ProjectGate::MayLoad(const std::string& scene, std::string* why) {
    const std::string root = ProjectRootForScene(scene);
    if (root.empty() || IsCleared(root)) return true;
    const okayver::Stamp st = okayver::ReadProjectStamp(root);
    const okayver::Decision d = okayver::Decide(st.version, env_.running);
    if (d == okayver::Decision::Same || d == okayver::Decision::SamePatchLine || d == okayver::Decision::DevBuild ||
        (IsKept(root) && (d == okayver::Decision::Older || d == okayver::Decision::Unknown))) {
        MarkCleared(root);
        return true;
    }
    if (why) {
        *why = d == okayver::Decision::Newer ? "This project was last saved by " + okayver::DisplayVersion(st.version) + ", which is newer than this editor, and you haven't chosen how to open it yet."
             : d == okayver::Decision::Older ? "This project was made with " + okayver::DisplayVersion(st.version) + " and you haven't chosen whether to upgrade it yet."
                                             : "This project has no version recorded and you haven't chosen whether to upgrade it yet.";
        *why += " Open it from File > Open Project Folder.";
    }
    return false;
}

void ProjectGate::Open(const std::string& scene, std::function<void()> proceed, std::function<void()> cancel) {
    if (Busy()) { if (cancel) cancel(); return; }
    const std::string root = ProjectRootForScene(scene);
    if (root.empty() || IsCleared(root)) { if (proceed) proceed(); return; }
    const okayver::Stamp st = okayver::ReadProjectStamp(root);
    const okayver::Decision d = okayver::Decide(st.version, env_.running);
    switch (d) {
        case okayver::Decision::Same:
        case okayver::Decision::SamePatchLine:   // another patch of this line: formats never change in a patch, so nothing to ask
        case okayver::Decision::DevBuild:
            MarkCleared(root);
            proceed_ = std::move(proceed); cancel_ = std::move(cancel);
            ProceedOrTidy(root, scene);
            return;
        case okayver::Decision::Older:
        case okayver::Decision::Unknown:
            if (IsKept(root)) { MarkCleared(root); proceed_ = std::move(proceed); cancel_ = std::move(cancel); ProceedOrTidy(root, scene); return; }
            proceed_ = std::move(proceed); cancel_ = std::move(cancel);
            Ask(d == okayver::Decision::Older ? PromptKind::Older : PromptKind::Unknown, root, scene, st.version);
            return;
        case okayver::Decision::Newer:
            proceed_ = std::move(proceed); cancel_ = std::move(cancel);
            Ask(PromptKind::Newer, root, scene, st.version);
            return;
    }
}

void ProjectGate::Upgrade(const std::string& scene, std::function<void()> done) {
    if (Busy()) return;
    const std::string root = ProjectRootForScene(scene);
    if (root.empty()) return;
    const okayver::Stamp st = okayver::ReadProjectStamp(root);
    proceed_ = std::move(done);
    cancel_ = nullptr;
    Ask(st.version.empty() ? PromptKind::Unknown : PromptKind::Older, root, scene, st.version);
    StartJob(true);
}

void ProjectGate::Ask(PromptKind k, const std::string& root, const std::string& scene, const std::string& version) {
    prompt_ = Prompt{};
    prompt_.kind = k;
    prompt_.root = root;
    prompt_.scene = scene;
    prompt_.projectName = fs::path(root).filename().string();
    prompt_.projectVersion = version;
    prompt_.runningVersion = okayver::NormalizeVersion(env_.running);
    if (k == PromptKind::Older && env_.launcherDir && !env_.launcherDir().empty())
        prompt_.keepTarget = okayver::ResolveKeepTarget(version, okayver::InstalledVersions(env_.launcherDir()));
}

void ProjectGate::StartJob(bool migrate) {
    Options o;
    o.projectDir = prompt_.root;
    o.fromVersion = prompt_.projectVersion;
    o.toVersion = prompt_.runningVersion;
    o.migrate = migrate;
    if (env_.legacySettings) o.legacySettings = env_.legacySettings();
    if (env_.outputDirs) o.skipDirs = env_.outputDirs(prompt_.root);
    o.fail = env_.fail;
    o.availableSpace = env_.availableSpace;
    job_ = std::make_unique<UpgradeJob>(std::move(o));
    const std::string root = prompt_.root, scene = prompt_.scene, name = prompt_.projectName, from = prompt_.projectVersion, run = prompt_.runningVersion;
    prompt_ = Prompt{};
    prompt_.kind = PromptKind::Working;
    prompt_.root = root; prompt_.scene = scene; prompt_.projectName = name; prompt_.projectVersion = from; prompt_.runningVersion = run;
    prompt_.backupOnly = !migrate;
}

void ProjectGate::Finish(bool proceed) {
    auto go = std::move(proceed_), no = std::move(cancel_);
    proceed_ = nullptr; cancel_ = nullptr;
    job_.reset();
    prompt_ = Prompt{};
    if (proceed) { if (go) go(); }
    else if (no) no();
}

void ProjectGate::KeepVersion() {
    const std::string ver = prompt_.projectVersion;
    const fs::path launcher = env_.launcherDir ? env_.launcherDir() : fs::path();
    // "Keep v2.850.x": the newest installed editor of the project's line (a 2.850.0 project keeps 2.850.1 if that is installed)
    const std::string target = ver.empty() || launcher.empty() ? std::string() : okayver::ResolveKeepTarget(ver, okayver::InstalledVersions(launcher));
    if (!target.empty()) {
        Launch l;
        const fs::path exe = okayver::InstalledEditorPath(launcher, target);
        l.exe = exe.string();
        l.args = okayver::KeepVersionArgs(prompt_.scene);
        for (const std::string& a : env_.forwardArgs) l.args.push_back(a);
        l.workDir = exe.parent_path().string();
        launch_ = std::move(l);
        quit_ = true;
        Finish(false);
        return;
    }
    prompt_.kind = PromptKind::NotInstalled;
    prompt_.message = okayver::LineLabel(ver) + " is not installed. Open the OkaySpace launcher > Versions to install it.";
}

void ProjectGate::Answer(Choice c) {
    switch (prompt_.kind) {
        case PromptKind::Older:
            if (c == Choice::Upgrade) StartJob(true);
            else if (c == Choice::Keep) KeepVersion();
            else if (c == Choice::Cancel) Finish(false);
            return;
        case PromptKind::Unknown:
            if (c == Choice::Upgrade) StartJob(true);
            else if (c == Choice::Cancel) Finish(false);
            return;
        case PromptKind::Newer:
            if (c == Choice::OpenAnyway) StartJob(false);
            else if (c == Choice::UpdateEditor) { update_ = true; Finish(false); }
            else if (c == Choice::Cancel) Finish(false);
            return;
        case PromptKind::NotInstalled:
            if (c == Choice::Back) { prompt_.kind = PromptKind::Older; prompt_.message.clear(); }
            else if (c == Choice::Cancel || c == Choice::Close) Finish(false);
            return;
        case PromptKind::Working:
            if (c == Choice::Cancel && job_) job_->Cancel();
            return;
        case PromptKind::Done:
            if (c == Choice::Continue) {
                MarkCleared(prompt_.root);
                if (prompt_.backupOnly) Finish(true);   // a newer project opened as it is: its folders are left alone too
                else { const std::string root = prompt_.root, scene = prompt_.scene; ProceedOrTidy(root, scene); }
            }
            return;
        case PromptKind::Tidy:
            if (c == Choice::Upgrade) RunTidy();
            else if (c == Choice::Keep) Finish(true);   // "Not now": nothing moves, and it is not asked again this session
            else if (c == Choice::Cancel) Finish(false);
            return;
        case PromptKind::TidyDone:
            if (c == Choice::Continue || c == Choice::Close) Finish(true);   // moved or not, the project opens (a failed tidy changed nothing)
            return;
        case PromptKind::Failed:
            if (c == Choice::Close || c == Choice::Cancel) Finish(false);
            return;
        case PromptKind::None:
            return;
    }
}

void ProjectGate::ProceedOrTidy(const std::string& root, const std::string& scene) {
    if (env_.askTidy && !root.empty() && tidyAsked_.insert(RootKey(root)).second) {
        TidyPlan plan = PlanTidy(root);
        if (!plan.Empty()) {
            prompt_ = Prompt{};
            prompt_.kind = PromptKind::Tidy;
            prompt_.root = root;
            prompt_.scene = scene;
            prompt_.projectName = fs::path(root).filename().string();
            prompt_.runningVersion = okayver::NormalizeVersion(env_.running);
            prompt_.tidy = std::move(plan);
            return;
        }
    }
    Finish(true);
}

void ProjectGate::RunTidy() {
    TidyOptions o;
    o.fail = env_.fail;
    TidyResult r = ApplyTidy(prompt_.tidy, o);
    if (r.ok) {
        const std::string sceneNow = MovedPath(r, prompt_.root, prompt_.scene);
        if (sceneNow != prompt_.scene) movedScenes_.push_back({RootKey(prompt_.scene), sceneNow});
        if (env_.moved) {
            const fs::path root = okayproj::Absolute(fs::path(prompt_.root));
            for (const TidyMove& m : r.done) env_.moved((root / fs::path(m.from)).string(), (root / fs::path(m.to)).string());
        }
    }
    prompt_.tidyResult = std::move(r);
    prompt_.kind = PromptKind::TidyDone;
}

std::string ProjectGate::ScenePathNow(const std::string& scene) const {
    const std::string k = RootKey(scene);
    for (const auto& m : movedScenes_) if (m.first == k) return m.second;
    return scene;
}

void ProjectGate::Tick(std::chrono::milliseconds budget) {
    if (prompt_.kind != PromptKind::Working || !job_) return;
    job_->Step(budget);
    prompt_.progress = job_->progress();
    if (!job_->Finished()) return;
    prompt_.result = job_->result();
    if (prompt_.result.cancelled) { Finish(false); return; }
    prompt_.kind = prompt_.result.ok ? PromptKind::Done : PromptKind::Failed;
}

}  // namespace okayup
