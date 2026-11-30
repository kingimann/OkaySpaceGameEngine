// Tests for OkayInstaller's installation core (installer/core, docs/engine/okayinstaller_plan.md stage 1). Temporary
// folders only; no network, no window. Written for this repository.
//
//   manifest and record round trips, schema 1 (install-manifest.json) read as it is, and every refusal
//   safe relative paths, links inside the install folder, and the install-folder rules (system folders, links, rights)
//   durable writes and leftovers
//   install / repair / modify / update / uninstall with user files that must never be touched
//   detection: the list of installs, several versions side by side, interrupted and missing installs, old installs
//   a FAILURE at every point of a change (install and update): everything is put back
//   a CRASH at every point of a change, then recovery: rolled back to before, or resumed to after; a crash during the
//   roll-back itself; a torn temporary file
//   custom platform steps undone on failure; the lock; the preflight checks; okay::hw facts; the log
//   the download queue with a fake transfer: pause and resume, retries, a SHA-256 mismatch refused, files already there
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Detect.hpp"
#include "okayinstall/Download.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/HardwareFacts.hpp"
#include "okayinstall/InstallLog.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/Preflight.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/Transaction.hpp"

using namespace okayinstall;

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_MSG(c, m) do { ++g_checks; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, std::string(m).c_str()); } } while (0)

// ---- helpers -------------------------------------------------------------------------------------------------------

static void Put(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary) << text;
}
static std::string Get(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static std::string ShaOf(const std::string& text) {
    const fs::path tmp = fs::temp_directory_path() / ("okayinstall-sha-" + RandomTag());
    Put(tmp, text);
    std::string h;
    HashFile(tmp, h);
    fs::remove(tmp);
    return h;
}

// Everything under `root` as path -> content hash ("dir" for folders), leaving out the installer's own working files
// (staging, journal, lock): what a person would see.
static std::map<std::string, std::string> Snapshot(const fs::path& root) {
    std::map<std::string, std::string> out;
    std::error_code ec;
    if (!fs::exists(root, ec)) return out;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string rel = it->path().lexically_relative(root).generic_u8string();
        if (rel.rfind(".okayinstall/staging", 0) == 0 || rel.rfind(".okayinstall/txn", 0) == 0 || rel == ".okayinstall/lock") continue;
        if (it->is_directory()) { out[rel] = "dir"; continue; }
        std::string h;
        HashFile(it->path(), h);
        out[rel] = h;
    }
    return out;
}
static std::string Diff(const std::map<std::string, std::string>& a, const std::map<std::string, std::string>& b) {
    std::string d;
    for (const auto& kv : a) {
        auto it = b.find(kv.first);
        if (it == b.end()) d += " -" + kv.first;
        else if (it->second != kv.second) d += " ~" + kv.first;
    }
    for (const auto& kv : b)
        if (!a.count(kv.first)) d += " +" + kv.first;
    return d;
}

class FakePlatform : public Platform {
public:
    explicit FakePlatform(const fs::path& base) : base_(base) {}
    Locations Paths() const override {
        Locations l;
        l.home = base_ / "home";
        l.userPrograms = base_ / "home" / "programs";
        l.systemPrograms = base_ / "opt";
        l.userData = base_ / "home" / "data";
        l.systemData = base_ / "varlib";
        l.forbiddenTrees = {base_ / "sys"};
        l.forbiddenExact = {l.home, l.systemPrograms, l.userPrograms};
        return l;
    }
    bool IsElevated() const override { return elevated; }
    bool CanWrite(const fs::path& dir) const override {
        for (const fs::path& p : locked) {
            auto a = dir.begin();
            bool inside = true;
            for (auto b = p.begin(); b != p.end(); ++b, ++a)
                if (a == dir.end() || *a != *b) { inside = false; break; }
            if (inside) return false;
        }
        return true;
    }
    bool elevated = false;
    std::vector<fs::path> locked;

private:
    fs::path base_;
};

struct World {
    fs::path base;
    FakePlatform platform;
    explicit World(const std::string& name)
        : base(fs::temp_directory_path() / ("okayinstall-test-" + name + "-" + RandomTag())), platform(base) {
        fs::create_directories(base / "home" / "programs");
        fs::create_directories(base / "opt");
        fs::create_directories(base / "sys");
    }
    ~World() { std::error_code ec; fs::remove_all(base, ec); }
    Context Ctx() {
        Context c;
        c.platform = &platform;
        c.userIndexFolder = base / "index-user";
        c.systemIndexFolder = base / "index-system";
        c.freeSpace = [](const fs::path&, std::uint64_t& f) { f = 1ull << 40; return true; };
        return c;
    }
};

// The product used throughout: version 1 and version 2 of "demo", with their payload folders.
struct Product {
    Manifest v1, v2;
    std::map<std::string, std::string> files1, files2;   // path -> content
};

static Manifest MakeManifest(const std::string& version, const std::map<std::string, std::pair<std::string, std::string>>& files) {
    Manifest m;
    m.product = "demo";
    m.displayName = "Demo";
    m.version = version;
    m.channel = Channel::Stable;
    m.components = {{"core", "Core", "The program", true, true},
                    {"extras", "Extras", "Sample files", false, true},
                    {"docs", "Docs", "Manuals", false, false}};
    for (const auto& kv : files) {
        FileEntry f;
        f.path = kv.first;
        f.size = kv.second.second.size();
        f.sha256 = ShaOf(kv.second.second);
        f.component = kv.second.first;
        m.files.push_back(f);
    }
    return m;
}

static Product MakeProduct(const fs::path& payloadBase) {
    Product p;
    const std::map<std::string, std::pair<std::string, std::string>> a = {
        {"App.exe", {"core", "app version 1"}},
        {"Tools/Engine.exe", {"core", "engine, the same in both versions"}},
        {"Data/a.dat", {"core", "data a"}},
        {"Extras/x.txt", {"extras", "extra x"}},
        {"Extras/deep/y.txt", {"extras", "extra y"}},
        {"Docs/readme.txt", {"docs", "read me"}}};
    const std::map<std::string, std::pair<std::string, std::string>> b = {
        {"App.exe", {"core", "app version 2, longer"}},
        {"Tools/Engine.exe", {"core", "engine, the same in both versions"}},
        {"Data/b.dat", {"core", "data b"}},
        {"New/z.txt", {"core", "new in two"}},
        {"Extras/x.txt", {"extras", "extra x"}},
        {"Docs/readme.txt", {"docs", "read me"}}};
    p.v1 = MakeManifest("1.0.0", a);
    p.v2 = MakeManifest("2.0.0", b);
    for (const auto& kv : a) { p.files1[kv.first] = kv.second.second; Put(payloadBase / "v1" / RelPath(kv.first), kv.second.second); }
    for (const auto& kv : b) { p.files2[kv.first] = kv.second.second; Put(payloadBase / "v2" / RelPath(kv.first), kv.second.second); }
    return p;
}

// ---- manifest ------------------------------------------------------------------------------------------------------

static void TestManifest() {
    World w("manifest");
    const Product p = MakeProduct(w.base / "payload");
    std::string err;
    CHECK(ValidateManifest(p.v1, err));
    const std::string text = WriteManifest(p.v1);
    Manifest back;
    CHECK_MSG(ParseManifest(text, back, err), err);
    CHECK(back.product == "demo" && back.version == "1.0.0" && back.channel == Channel::Stable);
    CHECK(back.files.size() == p.v1.files.size() && back.components.size() == 3);
    CHECK(WriteManifest(back) == text);   // stable output
    CHECK(back.FindComponent("docs") && !back.FindComponent("docs")->selectedByDefault);

    // Schema 1, as scripts/install_manifest.py writes it for the launcher's Verify files.
    const std::string s1 = R"({"schema": 1, "kind": "okayspace-install", "version": "2.905.0",
        "package": "OkaySpace-windows-v2.905.0.zip", "packageRoot": "OkaySpace-windows-v2.905.0/",
        "files": [{"path": "OkaySpace.exe", "size": 3, "sha256": ")" + std::string(64, 'a') + R"(", "part": "launcher", "source": "OkaySpace.exe"},
                  {"path": "Tools/OkayEngine.exe", "size": 4, "sha256": ")" + std::string(64, 'B') + R"(", "part": "editor"}]})";
    Manifest m1;
    CHECK_MSG(ParseManifest(s1, m1, err), err);
    CHECK(m1.product == "okayspace" && m1.version == "2.905.0" && m1.components.size() == 2);
    CHECK(m1.files.size() == 2 && m1.files[1].component == "editor" && m1.files[1].sha256 == std::string(64, 'b'));
    CHECK(m1.FindComponent("launcher") && m1.FindComponent("launcher")->required);

    // Channels: our three names, and the release server's names as aliases.
    Channel c;
    CHECK(ParseChannel("beta", c) && c == Channel::Beta);
    CHECK(ParseChannel("latest", c) && c == Channel::Stable);
    CHECK(ParseChannel("lts", c) && c == Channel::Stable);
    CHECK(ParseChannel("dev", c) && c == Channel::Experimental);
    CHECK(!ParseChannel("nightly-ish", c));

    auto refuses = [&](const std::function<void(Manifest&)>& change, const char* what) {
        Manifest m = p.v1;
        change(m);
        std::string e;
        CHECK_MSG(!ValidateManifest(m, e), what);
        Manifest r;
        CHECK_MSG(!ParseManifest(WriteManifest(m), r, e), what);
    };
    refuses([](Manifest& m) { m.files[0].path = "../escape.exe"; }, "dot-dot");
    refuses([](Manifest& m) { m.files[0].path = "/abs.exe"; }, "absolute");
    refuses([](Manifest& m) { m.files[0].path = "C:/x.exe"; }, "drive");
    refuses([](Manifest& m) { m.files[0].path = "a\\b.exe"; }, "backslash");
    refuses([](Manifest& m) { m.files[0].path = "nul.txt"; }, "device name");
    refuses([](Manifest& m) { m.files[0].path = "dir./x"; }, "trailing dot");
    refuses([](Manifest& m) { m.files[0].path = ".okayinstall/record.json"; }, "our folder");
    refuses([](Manifest& m) { m.files[1].path = "app.EXE"; }, "same name without case");
    refuses([](Manifest& m) { m.files[1].path = "App.exe/inner"; }, "file and folder");
    refuses([](Manifest& m) { m.files[0].sha256 = "abc"; }, "bad sha");
    refuses([](Manifest& m) { m.files[0].component = "nope"; }, "unknown component");
    refuses([](Manifest& m) { m.version = "1.0-beta"; }, "bad version");
    refuses([](Manifest& m) { m.product = "Bad Name"; }, "bad product");
    refuses([](Manifest& m) { m.components.push_back(m.components[0]); }, "component twice");
    Manifest bad;
    CHECK(!ParseManifest("{\"schema\": 3}", bad, err));
    CHECK(!ParseManifest("not json", bad, err));
    CHECK(!ParseManifest(R"({"schema":2,"kind":"okay-install","product":"demo","version":"1.0.0","channel":"weekly","components":[],"files":[]})", bad, err));

    // Selection: required always; defaults when nothing is asked; unknown refused.
    std::set<std::string> sel;
    CHECK(ResolveSelection(p.v1, {}, true, sel, err) && sel == std::set<std::string>({"core", "extras"}));
    CHECK(ResolveSelection(p.v1, {"docs"}, true, sel, err) && sel == std::set<std::string>({"core", "docs"}));
    CHECK(ResolveSelection(p.v1, {}, false, sel, err) && sel == std::set<std::string>({"core"}));
    CHECK(!ResolveSelection(p.v1, {"games"}, true, sel, err));
    CHECK(p.v1.BytesOf({"core"}) == std::string("app version 1").size() + std::string("engine, the same in both versions").size() + 6);

    // The record.
    Record r;
    r.manifest = p.v1;
    r.manifest.files.erase(std::remove_if(r.manifest.files.begin(), r.manifest.files.end(),
                                          [](const FileEntry& f) { return f.component == "docs"; }),
                           r.manifest.files.end());   // docs not installed
    r.scope = Scope::AllUsers;
    r.selected = {"core", "extras"};
    r.installedAt = "2026-11-30T12:00:00Z";
    Record r2;
    CHECK_MSG(ParseRecord(WriteRecord(r), r2, err), err);
    CHECK(r2.scope == Scope::AllUsers && r2.selected == r.selected && r2.installedAt == r.installedAt && r2.manifest.files.size() == 5);
    r.selected = {"core"};   // a file of a component that is not installed
    CHECK(!ParseRecord(WriteRecord(r), r2, err));
    CHECK(!ParseRecord(WriteManifest(p.v1), r2, err));   // a manifest is not a record

    CHECK(IsVersionText("2.905.0.17") && !IsVersionText("1.2.3.4.5") && !IsVersionText("v1") && !IsVersionText("1..2"));
}

// ---- paths ---------------------------------------------------------------------------------------------------------

static void TestPaths() {
    World w("paths");
    std::string why;
    CHECK(IsSafeRelative("Tools/OkayEngine.exe"));
    CHECK(IsSafeRelative("a/b/c d/e.txt"));
    for (const char* bad : {"", "/x", "a//b", "a/./b", "a/../b", "..", "a\\b", "c:x", "x?", "COM1", "lpt9.log", "end ", "a/x.",
                            ".okayinstall", ".OkayInstall/x", "a/<b>"})
        CHECK_MSG(!IsSafeRelative(bad, &why), bad);
    CHECK(IsSafeRelative("a/.okayinstall"));   // only the first part is ours
    CHECK(IsSafeRelative("com10.txt") && IsSafeRelative("console.txt"));

    // ResolveInside: a link planted inside the install folder is never followed.
    const fs::path root = w.base / "home" / "programs" / "Demo";
    fs::create_directories(root / "real");
    fs::create_directories(w.base / "outside");
    std::error_code ec;
    fs::create_directory_symlink(w.base / "outside", root / "link", ec);
    CHECK(!ResolveInside(root, "real/file.txt").empty());
    CHECK(ResolveInside(root, "link/file.txt", &why).empty());
    CHECK(ResolveInside(root, "link", &why).empty());
    Put(root / "afile", "x");
    CHECK(ResolveInside(root, "afile/below.txt", &why).empty());
    CHECK(ResolveInside(root, "../x", &why).empty());

    // The install folder.
    FakePlatform& p = w.platform;
    auto ok = [&](const fs::path& t, Scope s) { return CheckTarget(t, s, p); };
    CHECK(ok(w.base / "home" / "programs" / "Demo", Scope::PerUser).ok);
    CHECK(ok(w.base / "home" / "Games" / "Demo", Scope::PerUser).ok);
    CHECK(!ok("relative/Demo", Scope::PerUser).ok);
    CHECK(!ok(w.base / "home" / ".." / "sys" / "Demo", Scope::PerUser).ok);
    CHECK(!ok(w.base / "sys", Scope::PerUser).ok);
    CHECK(!ok(w.base / "sys" / "deep" / "Demo", Scope::AllUsers).ok);
    CHECK(!ok(w.base / "home", Scope::PerUser).ok);                 // the home folder itself
    CHECK(!ok(w.base / "home" / "programs", Scope::PerUser).ok);    // the programs folder itself
    CHECK(!ok(w.base / "home" / "programs" / "", Scope::PerUser).ok);
    CHECK(!ok("/", Scope::AllUsers).ok);
    CHECK(!ok(w.base / "opt" / "Demo", Scope::PerUser).ok);         // per-user into everyone's programs
    CHECK(ok(w.base / "opt" / "Demo", Scope::AllUsers).ok);
    CHECK(!ok(w.base / "home" / "Demo", Scope::AllUsers).ok);       // everyone's install in one person's home
    // Rights: a per-user install never asks for them; an all-users install says it needs them.
    p.locked = {w.base / "locked"};
    fs::create_directories(w.base / "locked");
    CHECK(!ok(w.base / "locked" / "Demo", Scope::PerUser).ok);
    TargetVerdict v = ok(w.base / "locked" / "Demo", Scope::AllUsers);
    CHECK(v.ok && v.needsElevation);
    p.elevated = true;
    v = ok(w.base / "locked" / "Demo", Scope::AllUsers);
    CHECK(v.ok && !v.needsElevation);
    p.elevated = false;
    p.locked.clear();
    // Links: the folder itself, and a link higher up that leads into a system folder.
    fs::create_directory_symlink(w.base / "sys", w.base / "home" / "sneaky", ec);
    CHECK(!ok(w.base / "home" / "sneaky" / "Demo", Scope::PerUser).ok);
    CHECK(!ok(w.base / "home" / "sneaky", Scope::PerUser).ok);
    Put(w.base / "home" / "afile", "x");
    CHECK(!ok(w.base / "home" / "afile", Scope::PerUser).ok);
    // Default places.
    CHECK(DefaultRoot(p, Scope::PerUser, MakeManifest("3.1.0", {{"a", {"core", "a"}}}), false) == w.base / "home" / "programs" / "Demo");
    CHECK(DefaultRoot(p, Scope::AllUsers, MakeManifest("3.1.0", {{"a", {"core", "a"}}}), true) == w.base / "opt" / "Demo" / "3.1.0");
    CHECK(IndexFolder(p, Scope::PerUser) == w.base / "home" / "data" / "OkayInstaller");
    // The host backend answers sensibly.
    auto host = MakeHostPlatform();
    CHECK(!host->Paths().userPrograms.empty() || std::getenv("HOME") == nullptr);
    CHECK(!CheckTarget("/usr/lib/Demo", Scope::AllUsers, *host).ok);
    CHECK(!CheckTarget("/etc", Scope::AllUsers, *host).ok);
}

// ---- durable writes, the lock, the log -----------------------------------------------------------------------------

static void TestDurableLockLog() {
    World w("durable");
    std::string err, text;
    const fs::path f = w.base / "d" / "state.json";
    CHECK(WriteDurable(f, "one", err) && ReadSmallFile(f, text, 100, err) && text == "one");
    CHECK(WriteDurable(f, "two, longer", err) && ReadSmallFile(f, text, 100, err) && text == "two, longer");
    CHECK(!ReadSmallFile(f, text, 3, err));   // too large
    Put(w.base / "d" / ("state.json.1234abcd" + std::string(kTempSuffix)), "torn");
    CHECK(RemoveTempLeftovers(w.base / "d") == 1);
    CHECK(fs::exists(f));

    FileLock a, b;
    CHECK(a.Acquire(w.base / "locks" / "x.lock", err));
    CHECK(!b.Acquire(w.base / "locks" / "x.lock", err) && !err.empty());
    a.Release();
    CHECK(b.Acquire(w.base / "locks" / "x.lock", err));

    InstallLog log;
    CHECK(log.Open(w.base / "logs" / LogFileName("install")));
    log.Info("fetch " + RedactUrl("https://example.invalid/v1/App.exe?token=SECRET#frag"));
    log.Error("line one\nline two");
    log.Close();
    const std::string lines = Get(log.File());
    CHECK(lines.find("SECRET") == std::string::npos && lines.find("https://example.invalid/v1/App.exe") != std::string::npos);
    CHECK(lines.find("ERROR line one line two") != std::string::npos);
    CHECK(log.Errors() == 1 && log.Lines().size() == 2);
    CHECK(LogFileName("repair").find(':') == std::string::npos);
}

// ---- operations ----------------------------------------------------------------------------------------------------

static OpReport InstallV1(World& w, const Product& p, const fs::path& root, Context& ctx, std::vector<std::string> comps = {}) {
    ctx.payload = FolderPayload(w.base / "payload" / "v1");
    InstallRequest req;
    req.manifest = p.v1;
    req.root = root;
    req.components = comps;
    return Install(req, ctx);
}

static void TestOperations() {
    World w("ops");
    const Product p = MakeProduct(w.base / "payload");
    Context ctx = w.Ctx();
    InstallLog log;
    log.Open(w.base / "logs" / "ops.log");
    ctx.hooks.log = &log;
    const fs::path root = w.base / "home" / "programs" / "Demo";

    // Install: required + default components.
    OpReport r = InstallV1(w, p, root, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(Get(root / "App.exe") == "app version 1" && Get(root / "Extras" / "deep" / "y.txt") == "extra y");
    CHECK(!fs::exists(root / "Docs"));
    CHECK(!fs::exists(StagingFolder(root)) && !HasPending(root) && !fs::exists(root / ".okayinstall" / "lock"));
    Record rec;
    std::string err;
    CHECK(ReadRecordAt(root, rec, err) && rec.selected == std::set<std::string>({"core", "extras"}) && rec.manifest.files.size() == 5);
    std::vector<Installation> found = Detect({ctx.userIndexFolder, ctx.systemIndexFolder}, "demo");
    CHECK(found.size() == 1 && found[0].state == InstallState::Installed && found[0].entry.version == "1.0.0");

    // Installing again into the same folder is refused (Update / Repair / Modify are the ways).
    r = InstallV1(w, p, root, ctx);
    CHECK(!r.ok() && r.error.find("already installed") != std::string::npos);

    // The person's own files: a project inside the install folder and a settings file.
    Put(root / "Projects" / "MyGame" / "scene.okayscene", "my work");
    Put(root / "Data" / "settings.cfg", "mine");

    // Repair: one file changed, one deleted.
    Put(root / "App.exe", "broken");
    fs::remove(root / "Extras" / "x.txt");
    int fetches = 0;
    const Payload v1 = FolderPayload(w.base / "payload" / "v1");
    ctx.payload.fetch = [&](const FileEntry& f, const fs::path& d, std::string& e) { ++fetches; return v1.fetch(f, d, e); };
    r = Repair(root, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(r.badFiles.size() == 2 && fetches == 2);
    CHECK(Get(root / "App.exe") == "app version 1" && Get(root / "Extras" / "x.txt") == "extra x");
    CHECK(Get(root / "Projects" / "MyGame" / "scene.okayscene") == "my work" && Get(root / "Data" / "settings.cfg") == "mine");
    r = Repair(root, ctx);
    CHECK(r.ok() && r.nothingToDo);

    // Modify: add the docs, then take the extras away (their now-empty folders go too).
    r = Modify(root, p.v1, {"docs", "extras"}, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(Get(root / "Docs" / "readme.txt") == "read me");
    r = Modify(root, p.v1, {"docs"}, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(!fs::exists(root / "Extras"));
    CHECK(ReadRecordAt(root, rec, err) && rec.selected == std::set<std::string>({"core", "docs"}));
    r = Modify(root, p.v2, {"docs"}, ctx);   // a manifest of another version is refused
    CHECK(!r.ok());
    r = Modify(root, p.v1, {"docs"}, ctx);
    CHECK(r.ok() && r.nothingToDo);

    // Update in place to version 2: only the changed and new files are fetched; the person's files stay.
    fetches = 0;
    const Payload v2 = FolderPayload(w.base / "payload" / "v2");
    ctx.payload.fetch = [&](const FileEntry& f, const fs::path& d, std::string& e) { ++fetches; return v2.fetch(f, d, e); };
    r = Update(root, p.v2, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(fetches == 3);   // App.exe, Data/b.dat, New/z.txt (Engine.exe and the docs are the same)
    CHECK(Get(root / "App.exe") == "app version 2, longer" && Get(root / "New" / "z.txt") == "new in two");
    CHECK(!fs::exists(root / "Data" / "a.dat") && Get(root / "Data" / "settings.cfg") == "mine");
    CHECK(Get(root / "Projects" / "MyGame" / "scene.okayscene") == "my work");
    found = Detect({ctx.userIndexFolder}, "demo");
    CHECK(found.size() == 1 && found[0].entry.version == "2.0.0");
    // Going back to an older version is allowed (nobody is forced to upgrade).
    ctx.payload = v1;
    r = Update(root, p.v1, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(Get(root / "App.exe") == "app version 1" && fs::exists(root / "Data" / "a.dat") && !fs::exists(root / "New"));

    // Side by side: version 2 in its own folder, both listed, newest first.
    const fs::path root2 = w.base / "home" / "programs" / "Demo2";
    ctx.payload = v2;
    InstallRequest req;
    req.manifest = p.v2;
    req.root = root2;
    r = Install(req, ctx);
    CHECK_MSG(r.ok(), r.error);
    found = Detect({ctx.userIndexFolder}, "demo");
    CHECK(found.size() == 2 && found[0].entry.version == "2.0.0" && found[1].entry.version == "1.0.0");

    // Uninstall: exactly the recorded files; the person's files are kept and listed.
    r = Uninstall(root, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(!fs::exists(root / "App.exe") && !fs::exists(root / "Tools") && !fs::exists(root / ".okayinstall"));
    CHECK(Get(root / "Projects" / "MyGame" / "scene.okayscene") == "my work" && Get(root / "Data" / "settings.cfg") == "mine");
    CHECK(r.kept.size() == 2);
    r = Uninstall(root2, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(!fs::exists(root2));   // nothing of the person's there: the folder is gone
    found = Detect({ctx.userIndexFolder}, "demo");
    CHECK(found.empty());
    CHECK(log.Errors() == 0);

    // All users: needs administrator rights when the folder is not writable; a per-user install there is refused.
    w.platform.locked = {w.base / "opt"};
    ctx.payload = v1;
    req.manifest = p.v1;
    req.root = w.base / "opt" / "Demo";
    req.scope = Scope::AllUsers;
    r = Install(req, ctx);
    CHECK(!r.ok() && r.target.needsElevation && !fs::exists(req.root));
    w.platform.elevated = true;   // (the fake says it is elevated; the folder is really writable here)
    r = Install(req, ctx);
    CHECK_MSG(r.ok(), r.error);
    found = Detect({ctx.userIndexFolder, ctx.systemIndexFolder}, "demo");
    CHECK(found.size() == 1 && found[0].entry.scope == Scope::AllUsers);
    w.platform.elevated = false;
    w.platform.locked.clear();

    // Detection of trouble: a folder deleted by hand, a damaged record, an old install with no record.
    fs::remove_all(req.root);
    found = Detect({ctx.systemIndexFolder}, "demo");
    CHECK(found.size() == 1 && found[0].state == InstallState::Missing);
    const fs::path legacy = w.base / "home" / "OldSetup";
    Put(legacy / "OkaySpace.exe", "x");
    Put(legacy / "Tools" / "OkayEngine.exe", "y");
    Put(legacy / "VERSION.txt", "2.850.0\n");
    const auto old = DetectLegacy({legacy, legacy, w.base / "home"}, {"OkaySpace.exe", "Tools/OkayEngine.exe"}, "VERSION.txt");
    CHECK(old.size() == 1 && old[0].version == "2.850.0");

    // Preflight blocks an install with no room; nothing is left behind.
    ctx.freeSpace = [](const fs::path&, std::uint64_t& f) { f = 1000; return true; };
    const fs::path root3 = w.base / "home" / "programs" / "Demo3";
    r = InstallV1(w, p, root3, ctx);
    CHECK(!r.ok() && r.error.find("Not enough free space") != std::string::npos && !fs::exists(root3));
    CHECK(Detect({ctx.userIndexFolder}, "demo").empty());
    ctx.freeSpace = w.Ctx().freeSpace;

    // A payload that hands over the wrong bytes is refused before anything is touched.
    ctx.payload.fetch = [](const FileEntry&, const fs::path& d, std::string&) { Put(d, "tampered"); return true; };
    InstallRequest tampered;
    tampered.manifest = p.v1;
    tampered.root = root3;
    r = Install(tampered, ctx);
    CHECK_MSG(!r.ok() && r.error.find("SHA-256") != std::string::npos && !fs::exists(root3 / "App.exe"), r.error);
    CHECK(r.outcome == Outcome::RolledBack);
}

// ---- failures and crashes at every point ---------------------------------------------------------------------------

struct Scenario {
    const char* name;
    bool fresh;   // a fresh install (else an update of an installed version 1)
};

// Make the starting state for a scenario in a new world; returns the root.
static fs::path Prepare(World& w, const Product& p, Context& ctx, bool fresh) {
    const fs::path root = w.base / "home" / "programs" / "Demo";
    if (!fresh) {
        const OpReport r = InstallV1(w, p, root, ctx);
        CHECK_MSG(r.ok(), r.error);
        Put(root / "Data" / "settings.cfg", "the person's");
    }
    return root;
}

static OpReport RunScenario(World& w, const Product& p, Context& ctx, const fs::path& root, bool fresh) {
    if (fresh) return InstallV1(w, p, root, ctx);
    ctx.payload = FolderPayload(w.base / "payload" / "v2");
    return Update(root, p.v2, ctx);
}

static void TestEveryPoint() {
    for (const Scenario sc : {Scenario{"install", true}, Scenario{"update", false}}) {
        // The points, and the state after a clean run.
        std::vector<std::string> points;
        std::map<std::string, std::string> after;
        {
            World w(std::string("points-") + sc.name);
            const Product p = MakeProduct(w.base / "payload");
            Context ctx = w.Ctx();
            const fs::path root = Prepare(w, p, ctx, sc.fresh);
            ctx.hooks.fault = [&](const std::string& pt) { points.push_back(pt); return Fault::None; };
            const OpReport r = RunScenario(w, p, ctx, root, sc.fresh);
            CHECK_MSG(r.ok(), r.error);
            after = Snapshot(root);
            after.erase(".okayinstall/record.json");   // holds the install time
        }
        CHECK(points.size() > 10);
        std::printf("%s: %zu fault points\n", sc.name, points.size());

        for (std::size_t k = 0; k < points.size(); ++k) {
            for (Fault kind : {Fault::Fail, Fault::Crash}) {
                for (RecoverMode mode : {RecoverMode::RollBack, RecoverMode::Resume}) {
                    if (kind == Fault::Fail && mode == RecoverMode::Resume) continue;
                    World w(std::string("every-") + sc.name);
                    const Product p = MakeProduct(w.base / "payload");
                    Context ctx = w.Ctx();
                    const fs::path root = Prepare(w, p, ctx, sc.fresh);
                    const auto before = Snapshot(root);
                    const std::vector<Installation> listedBefore = Detect({ctx.userIndexFolder}, "demo");
                    ctx.hooks.fault = [&](const std::string& pt) { return pt == points[k] ? kind : Fault::None; };
                    const OpReport r = RunScenario(w, p, ctx, root, sc.fresh);
                    const std::string where = std::string(sc.name) + " at " + points[k];
                    if (kind == Fault::Fail && points[k] == "committed") {   // after the commit a failure cannot undo it
                        CHECK_MSG(r.ok(), where);
                        continue;
                    }
                    if (kind == Fault::Fail) {
                        CHECK_MSG(r.outcome == Outcome::RolledBack, where + ": " + OutcomeName(r.outcome) + " " + r.error);
                        CHECK_MSG(Diff(before, Snapshot(root)).empty(), where + ":" + Diff(before, Snapshot(root)));
                        CHECK_MSG(!HasPending(root), where);
                        if (sc.fresh) CHECK_MSG(!fs::exists(root), where);
                        CHECK_MSG(Detect({ctx.userIndexFolder}, "demo").size() == listedBefore.size(), where);
                        continue;
                    }
                    CHECK_MSG(r.outcome == Outcome::Crashed, where + ": " + OutcomeName(r.outcome));
                    // The installer starts again after the "power cut".
                    ctx.hooks.fault = nullptr;
                    ctx.recoverMode = mode;
                    if (sc.fresh) {
                        const std::vector<Installation> l = Detect({ctx.userIndexFolder}, "demo");
                        CHECK_MSG(l.size() == 1 && l[0].state == InstallState::Pending, where);
                    }
                    const std::vector<RecoverResult> rr = RecoverAll(ctx);
                    for (const RecoverResult& x : rr) CHECK_MSG(x.outcome == Outcome::Ok || x.outcome == Outcome::RolledBack, where + ": " + x.error);
                    CHECK_MSG(!HasPending(root), where);
                    auto now = Snapshot(root);
                    const bool committed = now.count(".okayinstall/record.json") && (sc.fresh || Get(root / ".okayinstall" / "record.json").find("2.0.0") != std::string::npos);
                    if (mode == RecoverMode::RollBack && !committed) {
                        CHECK_MSG(Diff(before, now).empty(), where + " (rolled back):" + Diff(before, now));
                    } else if (mode == RecoverMode::Resume || committed) {
                        // Resumed (or already committed): the state is the one after a clean run, unless the crash came
                        // before the journal existed, in which case nothing had changed.
                        now.erase(".okayinstall/record.json");
                        auto b = before;
                        b.erase(".okayinstall/record.json");
                        const bool isAfter = Diff(after, now).empty(), isBefore = Diff(b, now).empty();
                        CHECK_MSG(isAfter || isBefore, where + " (resumed):" + Diff(after, now));
                    }
                    // Whatever happened, running the change again now gives the state after a clean run.
                    const OpReport again = RunScenario(w, p, ctx, root, sc.fresh);
                    CHECK_MSG(again.ok() || again.error.find("already installed") != std::string::npos, where + " again: " + again.error);
                    auto end = Snapshot(root);
                    end.erase(".okayinstall/record.json");
                    CHECK_MSG(Diff(after, end).empty(), where + " (run again):" + Diff(after, end));
                }
            }
        }
    }

    // A crash in the middle of a roll-back, then recovery finishes the roll-back.
    {
        World w("rollback-crash");
        const Product p = MakeProduct(w.base / "payload");
        Context ctx = w.Ctx();
        const fs::path root = Prepare(w, p, ctx, false);
        const auto before = Snapshot(root);
        ctx.hooks.fault = [](const std::string& pt) {
            if (pt == "op6:after") return Fault::Fail;    // fail late in the update...
            if (pt == "undo3") return Fault::Crash;       // ...and lose power while putting things back
            return Fault::None;
        };
        const OpReport r = RunScenario(w, p, ctx, root, false);
        CHECK(r.outcome == Outcome::Crashed && HasPending(root));
        // A torn temporary file from the moment of the crash.
        Put(TxnFolder(root) / ("state.json.deadbeef" + std::string(kTempSuffix)), "{\"half");
        ctx.hooks.fault = nullptr;
        const RecoverResult rr = Recover(root, RecoverMode::Resume, ctx.hooks);   // rolling back is never resumed forward
        CHECK_MSG(rr.found && rr.outcome == Outcome::RolledBack, rr.error);
        CHECK_MSG(Diff(before, Snapshot(root)).empty(), Diff(before, Snapshot(root)));
        CHECK(!fs::exists(TxnFolder(root)));
    }
    // A failure while putting things back keeps the journal for the next run, which finishes it.
    {
        World w("rollback-fail");
        const Product p = MakeProduct(w.base / "payload");
        Context ctx = w.Ctx();
        const fs::path root = Prepare(w, p, ctx, false);
        const auto before = Snapshot(root);
        ctx.hooks.fault = [](const std::string& pt) {
            if (pt == "op5:after") return Fault::Fail;
            if (pt == "undo2") return Fault::Fail;
            return Fault::None;
        };
        const OpReport r = RunScenario(w, p, ctx, root, false);
        CHECK(r.outcome == Outcome::RollbackFailed && HasPending(root));
        ctx.hooks.fault = nullptr;
        const OpReport rep = Repair(root, ctx);   // the next operation recovers first
        CHECK_MSG(rep.ok(), rep.error);
        auto now = Snapshot(root);
        CHECK_MSG(Diff(before, now).empty(), Diff(before, now));
    }
}

// ---- custom platform steps ---------------------------------------------------------------------------------------

static void TestCustomSteps() {
    World w("custom");
    const fs::path root = w.base / "home" / "programs" / "C";
    fs::create_directories(root);
    std::set<std::string> registry;   // a stand-in for the Windows registry
    TxnHooks hooks;
    hooks.custom["reg"].apply = [&](const Op& op, std::string&) { registry.insert(op.args); return true; };
    hooks.custom["reg"].undo = [&](const Op& op, std::string&) { registry.erase(op.args); return true; };
    hooks.custom["boom"].apply = [&](const Op&, std::string& e) { e = "boom"; return false; };
    hooks.custom["boom"].undo = [&](const Op&, std::string&) { return true; };
    Plan plan;
    plan.kind = TxnKind::Install;
    plan.root = root;
    Op a;
    a.kind = OpKind::Custom;
    a.handler = "reg";
    a.args = "Uninstall\\Demo";
    a.path = "registry entry";
    Op m;
    m.kind = OpKind::MakeDir;
    m.path = "made";
    Op b;
    b.kind = OpKind::Custom;
    b.handler = "boom";
    plan.ops = {a, m, b};
    TxnResult r = Apply(plan, hooks);
    CHECK(r.outcome == Outcome::RolledBack && r.error == "boom");
    CHECK(registry.empty() && !fs::exists(root / "made"));
    plan.ops = {a, m};
    r = Apply(plan, hooks);
    CHECK(r.outcome == Outcome::Ok && registry.count("Uninstall\\Demo") && fs::is_directory(root / "made"));
    // An unknown handler and an unsafe path are refused up front.
    Op u;
    u.kind = OpKind::Custom;
    u.handler = "missing";
    plan.ops = {u};
    CHECK(Apply(plan, hooks).outcome == Outcome::BadPlan);
    Op bad;
    bad.kind = OpKind::RemoveFile;
    bad.path = "../../etc/passwd";
    plan.ops = {bad};
    CHECK(Apply(plan, hooks).outcome == Outcome::BadPlan);
    // A second transaction while one is pending is refused.
    Put(JournalPath(root), "{}");
    plan.ops = {m};
    CHECK(Apply(plan, hooks).outcome == Outcome::Busy);
    CHECK(Recover(root, RecoverMode::RollBack, hooks).outcome == Outcome::RollbackFailed);   // a damaged journal is never guessed at
}

// ---- preflight -----------------------------------------------------------------------------------------------------

static void TestPreflight() {
    Requirements q;
    q.osFamily = "Windows";
    q.minMajor = 10;
    q.minBuild = 19041;
    q.needs64 = true;
    q.minRamBytes = 4ull << 30;
    q.minLogicalCpus = 2;
    q.reserveBytes = 100;
    SystemFacts f;
    f.osFamily = "Windows";
    f.osName = "Windows 10";
    f.osMajor = 10;
    f.osBuild = 19045;
    f.os64Known = f.os64 = true;
    f.ramBytes = 8ull << 30;
    f.logicalCpus = 8;
    auto space = [](std::uint64_t n) { return [n](const fs::path&, std::uint64_t& free) { free = n; return true; }; };
    PreflightReport r = Preflight(q, f, "/x", 1000, space(5000));
    CHECK(r.ok && r.findings.empty() && r.needBytes == 1100);
    r = Preflight(q, f, "/x", 1000, space(1050));
    CHECK(!r.ok && r.findings[0].what.find("Not enough free space") == 0);
    SystemFacts old = f;
    old.osBuild = 18363;
    CHECK(!Preflight(q, old, "/x", 1, space(5000)).ok);
    SystemFacts linux = f;
    linux.osFamily = "Linux";
    CHECK(!Preflight(q, linux, "/x", 1, space(5000)).ok);
    SystemFacts small = f;
    small.ramBytes = 2ull << 30;
    small.logicalCpus = 1;
    r = Preflight(q, small, "/x", 1, space(5000));
    CHECK(!r.ok && r.findings.size() == 2);
    SystemFacts unknown;   // nothing known: warnings only, never a block
    unknown.osFamily = "Windows";
    r = Preflight(q, unknown, "/x", 1, [](const fs::path&, std::uint64_t&) { return false; });
    CHECK(r.ok && r.findings.size() == 5);
    // The real free space and the real machine through okay::hw (linked without the engine).
    std::uint64_t free = 0;
    CHECK(FreeSpace(fs::temp_directory_path() / "not" / "made" / "yet", free) && free > 0);
    const SystemFacts real = ProbeSystemFacts();
    CHECK(!real.osFamily.empty() && real.ramBytes > 0 && real.logicalCpus > 0);
}

// ---- downloads (fake transfer; the real one against a local server is test_installer_download) ---------------------

static void TestDownloadQueue() {
    World w("dlq");
    const std::string body(100000, 'q');
    const std::string sha = ShaOf(body);
    std::vector<int> waits;
    DownloadOptions opt;
    opt.sleep = [&](int ms) { waits.push_back(ms); };
    int calls = 0;
    std::vector<std::uint64_t> startedAt;
    Downloader* self = nullptr;
    int failFirst = 0;
    bool corrupt = false, pauseHalf = false;
    // A fake server: appends to the part file from its size, can pause half-way, fail, or send wrong bytes.
    TransferFn fake = [&](const TransferRequest& q) -> TransferResult {
        ++calls;
        std::error_code ec;
        const std::uint64_t have = fs::exists(q.part) ? fs::file_size(q.part) : 0;
        startedAt.push_back(have);
        if (failFirst > 0) { --failFirst; return {TransferStatus::Retryable, "connection reset", have}; }
        std::ofstream out(q.part, std::ios::binary | std::ios::app);
        std::uint64_t at = have;
        while (at < body.size()) {
            const std::uint64_t n = std::min<std::uint64_t>(10000, body.size() - at);
            out.write(corrupt ? std::string(n, 'X').data() : body.data() + at, std::streamsize(n));
            at += n;
            if (q.progress) q.progress(at);
            if (pauseHalf && at >= body.size() / 2) { pauseHalf = false; self->Pause(); }
            if (q.cancel && q.cancel()) return {TransferStatus::Cancelled, "", have};
        }
        out.close();
        fs::rename(q.part, q.dest, ec);
        return {TransferStatus::Ok, "", have};
    };
    Downloader d(fake, opt);
    self = &d;
    DownloadItem it;
    it.url = "https://example.invalid/f.bin?sig=SECRET";
    it.sha256 = sha;
    it.size = body.size();
    it.dest = w.base / "stage" / "f.bin";

    // Pause half-way, then resume from the part.
    pauseHalf = true;
    DownloadReport r = d.Run({it});
    CHECK(r.paused && r.states[0] == ItemState::Partial && fs::file_size(PartPathFor(it.dest)) == 50000);
    d.Unpause();
    r = d.Run({it});
    CHECK(r.AllDone() && startedAt.back() == 50000 && Get(it.dest) == body);
    // Resume across "restarts": a new queue (a new process) continues from the part a crash left.
    fs::remove(it.dest);
    Put(PartPathFor(it.dest), body.substr(0, 30000));
    Downloader d2(fake, opt);
    self = &d2;
    r = d2.Run({it});
    CHECK(r.AllDone() && startedAt.back() == 30000 && Get(it.dest) == body);
    // Already here with the right SHA-256: nothing is fetched.
    calls = 0;
    r = d2.Run({it});
    CHECK(r.AllDone() && calls == 0);
    // Two dropped connections, then success; the waits double.
    fs::remove(it.dest);
    failFirst = 2;
    waits.clear();
    opt.baseDelayMs = 100;
    Downloader d3(fake, opt);
    self = &d3;
    r = d3.Run({it});
    CHECK(r.AllDone() && r.attempts[0] == 3 && waits == std::vector<int>({100, 200}));
    // Gives up after maxAttempts (the part is kept for later).
    fs::remove(it.dest);
    Put(PartPathFor(it.dest), body.substr(0, 10));
    failFirst = 10;
    r = d3.Run({it});
    CHECK(!r.AllDone() && r.states[0] == ItemState::Partial && r.attempts[0] == 4);
    failFirst = 0;
    fs::remove(PartPathFor(it.dest));
    // Wrong bytes: our own SHA-256 check refuses them, tries once from zero, then fails; nothing is kept.
    corrupt = true;
    calls = 0;
    r = d3.Run({it});
    CHECK(r.states[0] == ItemState::Failed && calls == 2 && !fs::exists(it.dest) && r.errors[0].find("SHA-256") != std::string::npos);
    corrupt = false;
    // No checksum: refused without a download.
    DownloadItem nosha = it;
    nosha.sha256.clear();
    calls = 0;
    r = d3.Run({nosha});
    CHECK(r.states[0] == ItemState::Failed && calls == 0);
    // The real transfer exists on this build.
    CHECK(HttpTransferAvailable());

    // Through the operations: an online install that is paused, then resumed, ends with the same install.
    const Product p = MakeProduct(w.base / "payload");
    Context ctx = w.Ctx();
    const fs::path root = w.base / "home" / "programs" / "Online";
    Downloader dl([&](const TransferRequest& q) -> TransferResult {
        std::error_code ec;
        const std::string rel = q.url.substr(q.url.find("/v1/") + 4);
        fs::copy_file(w.base / "payload" / "v1" / RelPath(rel), q.dest, fs::copy_options::overwrite_existing, ec);
        return {ec ? TransferStatus::Fatal : TransferStatus::Ok, ec.message(), 0};
    }, opt);
    ctx.payload = DownloadPayload(dl, [](const FileEntry& f) { return "https://example.invalid/v1/" + f.path; });
    dl.Pause();
    InstallRequest req;
    req.manifest = p.v1;
    req.root = root;
    OpReport op = Install(req, ctx);
    CHECK(!op.ok() && op.error.find("paused") != std::string::npos && !fs::exists(root / "App.exe"));
    CHECK(Detect({ctx.userIndexFolder}, "demo").size() == 1);   // shows as unfinished
    dl.Unpause();
    op = Install(req, ctx);
    CHECK_MSG(op.ok(), op.error);
    CHECK(Get(root / "App.exe") == "app version 1");
}

int main() {
    TestManifest();
    TestPaths();
    TestDurableLockLog();
    TestOperations();
    TestCustomSteps();
    TestPreflight();
    TestDownloadQueue();
    TestEveryPoint();
    std::printf("installer_core: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
