// Tests for OkayInstaller's Windows backend (installer/windows, docs/engine/okayinstaller_plan.md stage 2), on Linux.
// The Win32 calls are not run here (they are compiled with MinGW and run under Wine by installer/windows/probe); these
// tests check the pure decisions and run whole installs through the core with a fake registry and a fake shell:
//
//   command-line quoting and splitting; registry snapshots; the Apps & features value set and key name
//   the shortcut plan (per user / for everyone, components, side by side, unsafe names, links that are not ours)
//   when to ask for administrator rights; WinHTTP range answers, ETags and allowed addresses
//   Restart Manager answers; WinVerifyTrust answers, the signature policy and the download wrapper
//   install / update / uninstall with the Windows steps, a FAILURE and a CRASH at every step (registry and shortcuts
//   put back), a refused registry, a key that cannot be put back
//   taking over an NSIS Setup install: the plan, the refusals, a takeover that succeeds and one that fails
//   long paths (stage 8): what a shortcut and the Apps & features entry store, which values are past MAX_PATH, and a
//   whole install / update / uninstall with shortcuts and the entry under a folder of more than 300 characters
// Written for this repository.
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "TestSupport.hpp"
#include "okayinstall/Detect.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/Transaction.hpp"
#include "okayinstall/win/AppsEntry.hpp"
#include "okayinstall/win/CommandLine.hpp"
#include "okayinstall/win/Elevation.hpp"
#include "okayinstall/win/FileLocks.hpp"
#include "okayinstall/win/Registry.hpp"
#include "okayinstall/win/Shortcuts.hpp"
#include "okayinstall/win/Signature.hpp"
#include "okayinstall/win/Takeover.hpp"
#include "okayinstall/win/WinHttp.hpp"
#include "okayinstall/win/WindowsSteps.hpp"

using namespace okayinstall;
using namespace okayinstall::win;

using namespace okayinstall::test;

// ---- helpers -------------------------------------------------------------------------------------------------------

// Files under a folder as path -> content (the installer's working files left out).
static std::map<std::string, std::string> Snapshot(const fs::path& root) {
    return TreeSnapshot(root, [](const std::string& rel) { return rel.rfind(".okayinstall", 0) == 0; }, false);
}

static Manifest MakeManifest(const std::string& version, const std::map<std::string, std::pair<std::string, std::string>>& files) {
    Manifest m;
    m.product = "okayspace";
    m.displayName = "OkaySpace";
    m.version = version;
    m.components = {{"launcher", "Launcher", "", true, true}, {"script", "Script editor", "", false, true}};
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

struct World {
    fs::path base;
    FakePlatform platform;
    FakeRegistry reg;
    FakeShell shell;
    WindowsSetup setup;
    Manifest v1, v2;
    explicit World(const std::string& name)
        : base(fs::temp_directory_path() / ("okayinstall-wtest-" + name + "-" + RandomTag())), platform(base) {
        platform.elevated = true;   // installs for everyone are allowed in these tests
        for (const char* d : {"home/programs", "opt", "sys", "menu-user", "menu-all", "desk-user", "desk-public"})
            fs::create_directories(base / d);
        const std::map<std::string, std::pair<std::string, std::string>> a = {
            {"OkaySpace.exe", {"launcher", "launcher one"}},
            {"Tools/OkayEngine.exe", {"launcher", "engine one"}},
            {"Tools/OkaySpaceScriptEditor.exe", {"script", "script editor"}},
            {"Tools/Old.exe", {"launcher", "only in one"}}};
        const std::map<std::string, std::pair<std::string, std::string>> b = {
            {"OkaySpace.exe", {"launcher", "launcher two"}},
            {"Tools/OkayEngine.exe", {"launcher", "engine two"}},
            {"Tools/OkaySpaceScriptEditor.exe", {"script", "script editor"}}};
        v1 = MakeManifest("1.0.0", a);
        v2 = MakeManifest("2.0.0", b);
        for (const auto& kv : a) Put(base / "payload" / "v1" / RelPath(kv.first), kv.second.second);
        for (const auto& kv : b) Put(base / "payload" / "v2" / RelPath(kv.first), kv.second.second);
        setup.registry = &reg;
        setup.shell = &shell;
        setup.folders = {base / "menu-user", base / "menu-all", base / "desk-user", base / "desk-public"};
        setup.installerExe = base / "home" / "programs" / "OkayInstaller" / "OkayInstaller.exe";
        setup.publisher = "OkaySpace";
        setup.iconRel = "OkaySpace.exe";
        setup.installDate = "20261130";
        setup.shortcuts = {{"OkaySpace", "OkaySpace.exe", "", "Start OkaySpace", true, true},
                           {"OkaySpace Script Editor", "Tools/OkaySpaceScriptEditor.exe", "", "", true, false},
                           {"Old Tool", "Tools/Old.exe", "--x", "", true, false}};
    }
    ~World() { std::error_code ec; fs::remove_all(base, ec); }
    Context Ctx(const std::string& payload = "v1") {
        Context c;
        c.platform = &platform;
        c.userIndexFolder = base / "index-user";
        c.systemIndexFolder = base / "index-system";
        c.freeSpace = [](const fs::path&, std::uint64_t& f) { f = 1ull << 40; return true; };
        c.payload = FolderPayload(base / "payload" / payload);
        AttachWindowsSteps(c, setup);
        return c;
    }
    fs::path Root() const { return base / "home" / "programs" / "OkaySpace"; }
    std::string EntryKey() const { return AppsEntryKeyPath(AppsEntryKeyName("okayspace", Root())); }
    KeySnapshot Entry(Hive h = Hive::CurrentUser) {
        KeySnapshot s;
        std::string err;
        reg.Read(h, EntryKey(), s, err);
        return s;
    }
    // Everything outside the install folder this backend touches: the entry and the four shortcut folders.
    std::string Outside() {
        std::string out = SnapshotToJson(Entry()) + "|" + SnapshotToJson(Entry(Hive::LocalMachine));
        for (const char* d : {"menu-user", "menu-all", "desk-user", "desk-public"})
            for (const auto& kv : Snapshot(base / d)) out += "|" + std::string(d) + "/" + kv.first + "=" + kv.second;
        // The same for every World: the random folder name becomes <base> (also as JSON writes the Windows form).
        std::string slash = base.u8string(), back = slash, json;
        for (char& c : back) if (c == '/') c = '\\';
        for (char c : back) { json += c; if (c == '\\') json += '\\'; }
        for (const std::string& from : {slash, json, back})
            for (std::size_t at = out.find(from); at != std::string::npos; at = out.find(from, at)) out.replace(at, from.size(), "<base>");
        return out;
    }
};

static OpReport InstallV1(World& w, Context& ctx, Scope scope = Scope::PerUser) {
    InstallRequest req;
    req.manifest = w.v1;
    req.root = scope == Scope::AllUsers ? w.base / "opt" / "OkaySpace" : w.Root();
    req.scope = scope;
    return Install(req, ctx);
}

// ---- command lines -------------------------------------------------------------------------------------------------

static void TestCommandLine() {
    const std::vector<std::string> tricky = {"plain", "with space", "", "a\"b", "trailing\\", "C:\\Program Files\\x\\",
                                             "\\\\server\\share", "tab\there", "quote at end\"", "back\\\\\"slash",
                                             "Ünïcödé folder", "--root", "a\\b\\c", "\"", "\\"};
    const std::string line = JoinCommandLine("C:\\Program Files\\OkayInstaller\\OkayInstaller.exe", tricky);
    const std::vector<std::string> back = ParseCommandLine(line);
    CHECK(back.size() == tricky.size() + 1);
    CHECK(back[0] == "C:\\Program Files\\OkayInstaller\\OkayInstaller.exe");
    for (std::size_t i = 0; i < tricky.size() && i + 1 < back.size(); ++i) CHECK_MSG(back[i + 1] == tricky[i], tricky[i] + " -> " + back[i + 1]);
    CHECK(QuoteArg("plain") == "plain");
    CHECK(QuoteArg("with space") == "\"with space\"");
    CHECK(QuoteArg("") == "\"\"");
    CHECK(QuoteArg("C:\\dir\\") == "C:\\dir\\");                 // no space: as it is
    CHECK(QuoteArg("C:\\my dir\\") == "\"C:\\my dir\\\\\"");      // the trailing backslash doubled before the quote
    CHECK(QuoteArg("a\"b") == "\"a\\\"b\"");
    CHECK(QuoteProgram("bad\"name").empty() && QuoteProgram("").empty());
    CHECK(JoinCommandLine("x\"y", {}).empty());
    CHECK(JoinArgs({"--uninstall", "--root", "C:\\A B"}) == "--uninstall --root \"C:\\A B\"");
    // Microsoft's examples on "Parsing C++ command-line arguments".
    CHECK((ParseCommandLine("p \"a b c\" d e") == std::vector<std::string>{"p", "a b c", "d", "e"}));
    CHECK((ParseCommandLine("p \"ab\\\"c\" \"\\\\\" d") == std::vector<std::string>{"p", "ab\"c", "\\", "d"}));
    CHECK((ParseCommandLine("p a\\\\\\b d\"e f\"g h") == std::vector<std::string>{"p", "a\\\\\\b", "de fg", "h"}));
    CHECK((ParseCommandLine("p a\\\\\\\"b c d") == std::vector<std::string>{"p", "a\\\"b", "c", "d"}));
    CHECK((ParseCommandLine("p a\\\\\\\\\"b c\" d e") == std::vector<std::string>{"p", "a\\\\b c", "d", "e"}));
    CHECK((ParseCommandLine("\"C:\\a b\\p.exe\" x") == std::vector<std::string>{"C:\\a b\\p.exe", "x"}));
}

// ---- registry ------------------------------------------------------------------------------------------------------

static void TestRegistry() {
    FakeRegistry reg;
    std::string err;
    RegValue bin;
    bin.name = "Blob";
    bin.type = RegType::Binary;
    bin.text = std::string("\x00\x01\xff\"\\", 5);
    RegValue q;
    q.name = "Big";
    q.type = RegType::Qword;
    q.number = 0xFFFFFFFFFFFFFFF0ull;
    RegValue ex;
    ex.name = "Path";
    ex.type = RegType::ExpandString;
    ex.text = "%LOCALAPPDATA%\\Ünï";
    const RegValues vals = {Sz("", "default"), Dword("N", 7), bin, q, ex};
    CHECK(reg.Write(Hive::CurrentUser, "Software\\Test", vals, err));
    KeySnapshot s;
    CHECK(reg.Read(Hive::CurrentUser, "SOFTWARE\\test", s, err) && s.exists && s.exact && SameValues(s.values, vals));
    KeySnapshot back;
    CHECK_MSG(SnapshotFromJson(SnapshotToJson(s), back, err), err);
    CHECK(back.exists && back.exact && SameValues(back.values, vals));
    KeySnapshot missing;
    CHECK(reg.Read(Hive::LocalMachine, "Software\\Test", missing, err) && !missing.exists);   // hives are separate
    CHECK(!SnapshotFromJson("{\"exists\":true}", back, err));
    CHECK(!SnapshotFromJson("{\"exists\":true,\"exact\":true,\"values\":[{\"name\":\"a\",\"type\":\"dword\",\"number\":\"4294967296\"}]}", back, err));
    CHECK(!SnapshotFromJson("{\"exists\":true,\"exact\":true,\"values\":[{\"name\":\"a\",\"type\":\"weird\",\"text\":\"\"}]}", back, err));
    // Restore: to "not there", and to the earlier values.
    CHECK(reg.Write(Hive::CurrentUser, "Software\\Test", {Sz("x", "changed")}, err));
    CHECK(Restore(reg, Hive::CurrentUser, "Software\\Test", s, err));
    CHECK(reg.Read(Hive::CurrentUser, "Software\\Test", back, err) && SameValues(back.values, vals));
    CHECK(Restore(reg, Hive::CurrentUser, "Software\\Test", missing, err));
    CHECK(reg.Read(Hive::CurrentUser, "Software\\Test", back, err) && !back.exists);
    // A key with a subkey is not exact, cannot be deleted, and a snapshot that is not exact is never restored.
    CHECK(reg.Write(Hive::CurrentUser, "Software\\P", {Sz("a", "b")}, err));
    CHECK(reg.Write(Hive::CurrentUser, "Software\\P\\Child", {}, err));
    CHECK(reg.Read(Hive::CurrentUser, "Software\\P", back, err) && back.exists && !back.exact);
    CHECK(!reg.Delete(Hive::CurrentUser, "Software\\P", err));
    CHECK(!Restore(reg, Hive::CurrentUser, "Software\\P", back, err));
    std::vector<std::string> subs;
    CHECK(reg.SubKeys(Hive::CurrentUser, "Software", subs, err) && subs.size() == 1 && subs[0] == "P");
}

// ---- Apps & features entry -----------------------------------------------------------------------------------------

static void TestAppsEntry() {
    AppsEntryInfo info;
    info.product = "okayspace";
    info.displayName = "OkaySpace";
    info.version = "2.905.0";
    info.publisher = "OkaySpace";
    info.root = "/C:/Users/Ana María/AppData/Local/Programs/OkaySpace";
    info.installerExe = "/C:/Users/Ana María/AppData/Local/Programs/OkaySpace/.okayinstall/OkayInstaller.exe";
    info.iconRel = "OkaySpace.exe";
    info.installedBytes = 1025;
    info.installDate = "20261130";
    RegValues v;
    std::string err;
    CHECK_MSG(BuildAppsEntry(info, v, err), err);
    auto text = [&](const char* n) { const RegValue* x = FindValue(v, n); return x ? x->text : std::string("<none>"); };
    auto num = [&](const char* n) { const RegValue* x = FindValue(v, n); return x && x->type == RegType::Dword ? (long long)x->number : -1LL; };
    CHECK(text("DisplayName") == "OkaySpace");
    CHECK(text("DisplayVersion") == "2.905.0");
    CHECK(text("Publisher") == "OkaySpace");
    CHECK(num("VersionMajor") == 2 && num("VersionMinor") == 905);
    CHECK(text("InstallDate") == "20261130");
    CHECK(num("EstimatedSize") == 2);   // 1025 bytes -> 2 KB (rounded up)
    CHECK(num("NoModify") == 0 && num("NoRepair") == 1);
    CHECK(text("InstallLocation") == "\\C:\\Users\\Ana María\\AppData\\Local\\Programs\\OkaySpace");
    CHECK(text("DisplayIcon").find("OkaySpace\\OkaySpace.exe") != std::string::npos);
    // Every command line splits back into the program and the right arguments.
    const std::vector<std::string> u = ParseCommandLine(text("UninstallString"));
    CHECK(u.size() == 4 && u[1] == "--uninstall" && u[2] == "--root" && u[3] == text("InstallLocation"));
    CHECK(u[0].find("OkayInstaller.exe") != std::string::npos);
    const std::vector<std::string> qu = ParseCommandLine(text("QuietUninstallString"));
    CHECK(qu.size() == 5 && qu[2] == "--quiet");
    const std::vector<std::string> mo = ParseCommandLine(text("ModifyPath"));
    CHECK(mo.size() == 4 && mo[1] == "--modify" && mo[3] == text("InstallLocation"));
    CHECK(!FindValue(v, "HelpLink") && !FindValue(v, "URLInfoAbout"));
    // Side by side: the version is in the shown name.
    info.sideBySide = true;
    CHECK(BuildAppsEntry(info, v, err) && text("DisplayName") == "OkaySpace 2.905.0");
    // The key: stable for a folder whatever its case, different for another folder, never NSIS's "OkaySpace".
    const std::string k1 = AppsEntryKeyName("okayspace", "/C:/Programs/OkaySpace");
    CHECK(k1 == AppsEntryKeyName("okayspace", "/c:/programs/okayspace/"));
    CHECK(k1 != AppsEntryKeyName("okayspace", "/C:/Programs/OkaySpace/2.0.0"));
    CHECK(k1.rfind("OkayInstaller.okayspace.", 0) == 0 && k1.size() == std::string("OkayInstaller.okayspace.").size() + 12);
    CHECK(AppsEntryKeyPath(k1) == std::string("Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\") + k1);
    CHECK(HiveFor(Scope::PerUser) == Hive::CurrentUser && HiveFor(Scope::AllUsers) == Hive::LocalMachine);
    // Refusals.
    AppsEntryInfo bad = info;
    bad.root = "relative/folder";
    CHECK(!BuildAppsEntry(bad, v, err));
    bad = info;
    bad.installerExe = "/C:/a\"b/OkayInstaller.exe";
    CHECK(!BuildAppsEntry(bad, v, err));
    bad = info;
    bad.iconRel = "../outside.exe";
    CHECK(!BuildAppsEntry(bad, v, err));
    bad = info;
    bad.displayName.clear();
    CHECK(!BuildAppsEntry(bad, v, err));
    std::uint32_t ma = 9, mi = 9;
    CHECK(VersionParts("3", ma, mi) && ma == 3 && mi == 0);
    CHECK(!VersionParts("v3", ma, mi));
    CHECK(KilobytesOf(0) == 0 && KilobytesOf(1024) == 1 && KilobytesOf(1ull << 60) == 0xFFFFFFFFu);
}

// ---- shortcuts -----------------------------------------------------------------------------------------------------

static void TestShortcutPlan() {
    World w("plan");
    std::vector<PlannedLink> links;
    std::string err;
    const std::set<std::string> all = {"launcher", "script"}, base = {"launcher"};
    CHECK_MSG(PlanShortcuts(w.setup.shortcuts, w.v1, all, w.Root(), Scope::PerUser, w.setup.folders, {}, links, err), err);
    // OkaySpace: Start menu + desktop; Script Editor and Old Tool: Start menu.
    CHECK(links.size() == 4);
    CHECK(links[0].link == w.base / "menu-user" / "OkaySpace.lnk" && links[1].link == w.base / "desk-user" / "OkaySpace.lnk");
    CHECK(links[0].spec.target == w.Root() / "OkaySpace.exe" && links[0].spec.workDir == w.Root());
    CHECK(links[0].spec.description == "Start OkaySpace");
    CHECK(links[3].spec.args == "--x" && links[3].spec.workDir == w.Root() / "Tools");
    // Without the script component there is no Script Editor shortcut.
    CHECK(PlanShortcuts(w.setup.shortcuts, w.v1, base, w.Root(), Scope::PerUser, w.setup.folders, {}, links, err) && links.size() == 3);
    // For everyone: the shared folders.
    CHECK(PlanShortcuts(w.setup.shortcuts, w.v1, base, w.Root(), Scope::AllUsers, w.setup.folders, {}, links, err));
    CHECK(links[0].link.parent_path() == w.base / "menu-all" && links[1].link.parent_path() == w.base / "desk-public");
    // No desktop shortcut when the person turned it off; side by side adds the version.
    ShortcutOptions o;
    o.desktop = false;
    o.sideBySide = true;
    CHECK(PlanShortcuts(w.setup.shortcuts, w.v1, base, w.Root(), Scope::PerUser, w.setup.folders, o, links, err));
    CHECK(links.size() == 2 && links[0].link.filename() == "OkaySpace 1.0.0.lnk");
    // A folder that is not known, a bad target, two shortcuts with one name.
    ShellFolders none;
    CHECK(!PlanShortcuts(w.setup.shortcuts, w.v1, base, w.Root(), Scope::PerUser, none, {}, links, err));
    CHECK(!PlanShortcuts({{"x", "../evil.exe", "", "", true, false}}, w.v1, base, w.Root(), Scope::PerUser, w.setup.folders, {}, links, err));
    CHECK(!PlanShortcuts({{"Same", "OkaySpace.exe", "", "", true, false}, {"same", "Tools/OkayEngine.exe", "", "", true, false}},
                         w.v1, base, w.Root(), Scope::PerUser, w.setup.folders, {}, links, err));
    // Names.
    CHECK(SafeLinkName("Okay: Space / \"Editor\"?") == "Okay Space Editor");
    CHECK(SafeLinkName("trailing. . ") == "trailing");
    CHECK(SafeLinkName("CON") == "_CON" && SafeLinkName("nul.txt") == "_nul.txt" && SafeLinkName("Console") == "Console");
    CHECK(SafeLinkName("***").empty());
    CHECK(SafeLinkName(std::string(200, 'a')).size() == 120);
    CHECK(SafeLinkName(std::string(119, 'a') + "é") == std::string(119, 'a'));   // never half a UTF-8 letter
    CHECK(PointsInside("/C:/Programs/OkaySpace/Tools/x.exe", "/c:/programs/okayspace"));
    CHECK(!PointsInside("/C:/Programs/OkaySpace2/x.exe", "/C:/Programs/OkaySpace"));
    CHECK(PointsInside("C:\\A\\B\\c.exe", "C:/a/b"));
}

// ---- elevation -----------------------------------------------------------------------------------------------------

static void TestElevation() {
    ElevationInput in;
    in.scope = Scope::PerUser;
    CHECK(DecideElevation(in).action == ElevationAction::RunHere);
    in.elevated = true;
    CHECK(DecideElevation(in).action == ElevationAction::RunHere);        // per-user never asks, elevated or not
    in.elevated = false;
    in.targetWritable = false;
    CHECK(DecideElevation(in).action == ElevationAction::Refuse);         // and never asks for a folder it cannot write
    in = ElevationInput();
    in.scope = Scope::AllUsers;
    CHECK(DecideElevation(in).action == ElevationAction::RelaunchElevated);
    in.targetWritable = true;
    CHECK(DecideElevation(in).action == ElevationAction::RelaunchElevated);   // HKLM needs rights even if the folder is writable
    in.elevated = true;
    CHECK(DecideElevation(in).action == ElevationAction::RunHere);
    in.elevated = false;
    in.isElevatedCopy = true;
    CHECK(DecideElevation(in).action == ElevationAction::Refuse);         // no second prompt, no loop
    const std::vector<std::string> args = {"--scope", "system", "--root", "C:\\Program Files\\OkaySpace"};
    const std::vector<std::string> e = ElevatedArgs(args);
    CHECK(e.size() == args.size() + 1 && HasElevatedMarker(e) && !HasElevatedMarker(args));
    CHECK(ElevatedArgs(e).size() == e.size());
    CHECK(RelaunchFailureText(1223).find("said No") != std::string::npos);
    CHECK(RelaunchFailureText(9999).find("9999") != std::string::npos);
    CHECK(!RelaunchElevated("x", {}).started);   // not on Linux
}

// ---- WinHTTP decisions ---------------------------------------------------------------------------------------------

static void TestHttpRange() {
    ContentRange cr;
    CHECK(ParseContentRange("bytes 100-199/1000", cr) && cr.known && cr.first == 100 && cr.last == 199 && cr.totalKnown && cr.total == 1000);
    CHECK(ParseContentRange("bytes 0-0/*", cr) && cr.known && !cr.totalKnown);
    CHECK(ParseContentRange("bytes */1000", cr) && !cr.known && cr.total == 1000);
    CHECK(ParseContentRange("Bytes 5-9/10\r\n", cr) && cr.last == 9);
    for (const char* bad : {"", "bytes", "bytes 9-5/10", "bytes 5-10/10", "bytes */*", "items 0-1/2", "bytes 1-2/3 x",
                            "bytes -1-2/3", "bytes 1-/3", "bytes 99999999999999999999-1/2"})
        CHECK_MSG(!ParseContentRange(bad, cr), bad);
    auto dec = [](int status, std::uint64_t have, bool asked, const std::string& crText) {
        RangeAnswer a;
        a.status = status;
        a.have = have;
        a.rangeAsked = asked;
        a.contentRange = crText;
        return DecideRange(a);
    };
    CHECK(dec(200, 0, false, "") == RangeAction::WriteFromStart);
    CHECK(dec(200, 500, true, "") == RangeAction::WriteFromStart);                     // server ignored the range
    CHECK(dec(206, 500, true, "bytes 500-999/1000") == RangeAction::Append);
    CHECK(dec(206, 500, true, "bytes 400-999/1000") == RangeAction::StartOver);        // not where we stopped
    CHECK(dec(206, 500, true, "nonsense") == RangeAction::StartOver);
    CHECK(dec(206, 0, false, "bytes 0-9/10") == RangeAction::WriteFromStart);
    CHECK(dec(416, 1000, true, "bytes */1000") == RangeAction::AlreadyWhole);
    CHECK(dec(416, 1200, true, "bytes */1000") == RangeAction::StartOver);
    CHECK(dec(416, 0, false, "") == RangeAction::Fail);
    for (int s : {408, 429, 500, 502, 503, 599}) CHECK(dec(s, 10, true, "") == RangeAction::Retry);
    for (int s : {301, 304, 400, 401, 403, 404, 410}) CHECK(dec(s, 10, true, "") == RangeAction::Fail);
    CHECK(IfRangeValue("\"abc\"") == "\"abc\"");
    CHECK(IfRangeValue("W/\"abc\"").empty() && IfRangeValue("abc").empty() && IfRangeValue("\"a\"b\"").empty());
    std::string why;
    CHECK(AllowedUrl("https://example.com/a.zip", why));
    CHECK(AllowedUrl("http://127.0.0.1:8080/x", why) && AllowedUrl("http://localhost/x", why) && AllowedUrl("http://[::1]:9/x", why));
    CHECK(!AllowedUrl("http://example.com/x", why));
    CHECK(!AllowedUrl("http://127.0.0.1.evil.com/x", why));
    CHECK(!AllowedUrl("https://user:pw@example.com/x", why));
    CHECK(!AllowedUrl("ftp://example.com/x", why) && !AllowedUrl("file:///C:/x", why) && !AllowedUrl("https:///x", why));
    CHECK(UrlForLog("https://e.com/a?token=secret#f") == "https://e.com/a");
    CHECK(!WinHttpAvailable());
    CHECK(WinHttpTransfer()(TransferRequest()).status == TransferStatus::Fatal);
}

// ---- Restart Manager answers ---------------------------------------------------------------------------------------

static void TestLocks() {
    LockScan s;
    s.ok = true;
    LockVerdict v = InterpretLocks(s, 42);
    CHECK(v.clear && !v.mustClose && !v.needsRestart && v.lines.empty());
    s.apps = {{42, "OkayInstaller", "", AppKind::MainWindow, false}};
    s.rebootReasons = 0x10;   // RmRebootReasonDetectedSelf: only ourselves
    v = InterpretLocks(s, 42);
    CHECK(v.clear && v.apps.empty());
    s.apps.push_back({100, "OkaySpace", "", AppKind::MainWindow, true});
    s.apps.push_back({200, "", "OkaySvc", AppKind::Service, false});
    v = InterpretLocks(s, 42);
    CHECK(!v.clear && v.mustClose && !v.needsRestart && v.apps.size() == 2 && v.lines.size() == 2);
    CHECK(v.lines[0].find("OkaySpace") != std::string::npos && v.lines[0].find("Close it") != std::string::npos);
    CHECK(v.lines[1].find("OkaySvc") != std::string::npos && v.lines[1].find("service") != std::string::npos);
    s.apps = {{300, "csrss", "", AppKind::Critical, false}};
    v = InterpretLocks(s, 42);
    CHECK(!v.clear && v.needsRestart);
    s.apps.clear();
    s.rebootReasons = 0x4;   // RmRebootReasonCriticalProcess
    v = InterpretLocks(s, 42);
    CHECK(!v.clear && v.needsRestart && !v.mustClose);
    LockScan failed;
    failed.error = "RmStartSession failed";
    v = InterpretLocks(failed, 42);
    CHECK(v.unknown && !v.clear && v.lines.size() == 1);
    CHECK(!FindLockingApps({}).ok);
    // FilesToCheck and CheckInstallInUse on a real folder with a fake finder.
    World w("locks");
    Context ctx = w.Ctx();
    CHECK(InstallV1(w, ctx).ok());
    Record rec;
    std::string err;
    CHECK(ReadRecordAt(w.Root(), rec, err));
    fs::remove(w.Root() / "Tools" / "Old.exe");
    const std::vector<fs::path> files = FilesToCheck(w.Root(), rec);
    CHECK(files.size() == rec.manifest.files.size() - 1);
    std::size_t asked = 0;
    LockFinder fake = [&](const std::vector<fs::path>& f) {
        asked = f.size();
        LockScan r;
        r.ok = true;
        r.apps = {{7, "OkaySpace", "", AppKind::MainWindow, true}};
        return r;
    };
    v = CheckInstallInUse(w.Root(), rec, fake, 1);
    CHECK(asked == files.size() && v.mustClose && v.apps.size() == 1);
}

// ---- signatures ----------------------------------------------------------------------------------------------------

static void TestSignature() {
    CHECK(ClassifyTrust(0).state == SignatureState::Signed);
    for (std::uint32_t c : {0x800B0100u, 0x800B0003u, 0x800B0001u}) CHECK(ClassifyTrust(std::int32_t(c)).state == SignatureState::Unsigned);
    for (std::uint32_t c : {0x80096010u, 0x800B0111u, 0x800B0004u, 0x80092026u, 0x800B0101u, 0x800B010Cu, 0x800B0109u,
                            0x800B010Au, 0x80096004u, 0x800B010Eu, 0x80070005u})
        CHECK(ClassifyTrust(std::int32_t(c)).state == SignatureState::Invalid);
    CHECK(ClassifyTrust(std::int32_t(0x80070005u)).reason.find("0x80070005") != std::string::npos);
    std::string why;
    SignaturePolicy loose, strict;
    strict.requireSigned = true;
    CHECK(SignatureAllowed(ClassifyTrust(0), strict, why));
    CHECK(SignatureAllowed(ClassifyTrust(std::int32_t(0x800B0100u)), loose, why));
    CHECK(!SignatureAllowed(ClassifyTrust(std::int32_t(0x800B0100u)), strict, why));
    CHECK(!SignatureAllowed(ClassifyTrust(std::int32_t(0x80096010u)), loose, why) && why.find("changed") != std::string::npos);
    CHECK(NeedsSignatureCheck("a/B.EXE") && NeedsSignatureCheck("x.dll") && !NeedsSignatureCheck("x.txt") && !NeedsSignatureCheck("exe"));
    // The download wrapper.
    const fs::path dir = fs::temp_directory_path() / ("okayinstall-sig-" + RandomTag());
    fs::create_directories(dir);
    TransferFn ok = [](const TransferRequest& q) { Put(q.dest, "bytes"); return TransferResult{TransferStatus::Ok, "", 0}; };
    std::int32_t answer = std::int32_t(0x80096010u);
    std::vector<std::string> heard;
    SignatureChecker checker = [&](const fs::path&) { return ClassifyTrust(answer); };
    TransferFn t = WithSignatureCheck(ok, checker, loose, [&](const fs::path& p, const SignatureReport& r) {
        heard.push_back(p.filename().u8string() + ":" + SignatureStateName(r.state));
    });
    TransferRequest q;
    q.url = "https://example.com/dl/OkaySpace.exe?sig=1";
    q.dest = dir / "0123abcd";   // a staging name: the URL says it is a program
    TransferResult r = t(q);
    CHECK(r.status == TransferStatus::Fatal && !fs::exists(q.dest) && heard.size() == 1 && heard[0] == "0123abcd:invalid");
    answer = std::int32_t(0x800B0100u);
    r = t(q);
    CHECK(r.status == TransferStatus::Ok && fs::exists(q.dest));
    TransferFn ts = WithSignatureCheck(ok, checker, strict);
    r = ts(q);
    CHECK(r.status == TransferStatus::Fatal && !fs::exists(q.dest));
    q.url = "https://example.com/readme.txt";
    q.dest = dir / "readme.txt";
    heard.clear();
    r = t(q);
    CHECK(r.status == TransferStatus::Ok && heard.empty());   // not a program: not checked
    TransferFn failing = [](const TransferRequest&) { return TransferResult{TransferStatus::Retryable, "drop", 0}; };
    CHECK(WithSignatureCheck(failing, checker, loose)(q).status == TransferStatus::Retryable);
    CHECK(CheckSignature(dir / "x.exe").state == SignatureState::Invalid);   // not on Linux
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// ---- whole changes with the Windows steps --------------------------------------------------------------------------

static void TestInstallUpdateUninstall() {
    World w("flow");
    // The person already has a shortcut called "OkaySpace" on the desktop (the old Setup's, say), and one of their own.
    Put(w.base / "desk-user" / "OkaySpace.lnk", "someone else's link");
    LinkSpec own;
    own.target = w.base / "elsewhere" / "Old Tool.exe";
    std::string err;
    CHECK(w.shell.WriteLink(w.base / "menu-user" / "Mine.lnk", own, err));
    Context ctx = w.Ctx();
    OpReport r = InstallV1(w, ctx);
    CHECK_MSG(r.ok(), r.error);
    KeySnapshot e = w.Entry();
    CHECK(e.exists && FindValue(e.values, "DisplayVersion") && FindValue(e.values, "DisplayVersion")->text == "1.0.0");
    CHECK(FindValue(e.values, "EstimatedSize")->number == 1);
    CHECK(!w.Entry(Hive::LocalMachine).exists);
    LinkSpec got;
    CHECK(w.shell.ReadLink(w.base / "menu-user" / "OkaySpace.lnk", got, err) && got.target == w.Root() / "OkaySpace.exe");
    CHECK(w.shell.ReadLink(w.base / "desk-user" / "OkaySpace.lnk", got, err) && got.target == w.Root() / "OkaySpace.exe");
    CHECK(fs::exists(w.base / "menu-user" / "OkaySpace Script Editor.lnk") && fs::exists(w.base / "menu-user" / "Old Tool.lnk"));
    CHECK(!fs::exists(TxnFolder(w.Root())));   // backups gone with the journal

    // Update: Old.exe is gone in 2.0.0, so is its shortcut; the entry says 2.0.0.
    ctx.payload = FolderPayload(w.base / "payload" / "v2");
    r = Update(w.Root(), w.v2, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(FindValue(w.Entry().values, "DisplayVersion")->text == "2.0.0");
    CHECK(!fs::exists(w.base / "menu-user" / "Old Tool.lnk"));
    CHECK(fs::exists(w.base / "menu-user" / "OkaySpace.lnk") && fs::exists(w.base / "menu-user" / "Mine.lnk"));

    // Modify: take the script editor away; its shortcut goes, the rest stays.
    r = Modify(w.Root(), w.v2, {}, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(!fs::exists(w.base / "menu-user" / "OkaySpace Script Editor.lnk") && fs::exists(w.base / "menu-user" / "OkaySpace.lnk"));
    // A link with the removed name that points elsewhere is not ours: Modify back and forth leaves it alone.
    r = Modify(w.Root(), w.v2, {"script"}, ctx);
    CHECK(r.ok() && fs::exists(w.base / "menu-user" / "OkaySpace Script Editor.lnk"));

    // Uninstall: the entry and our shortcuts go; the person's own shortcut stays.
    r = Uninstall(w.Root(), ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(!w.Entry().exists);
    CHECK(!fs::exists(w.base / "menu-user" / "OkaySpace.lnk") && !fs::exists(w.base / "desk-user" / "OkaySpace.lnk"));
    CHECK(!fs::exists(w.base / "menu-user" / "OkaySpace Script Editor.lnk"));
    CHECK(fs::exists(w.base / "menu-user" / "Mine.lnk"));
    CHECK(w.reg.KeyCount() == 0);
}

// ---- long paths (stage 8, follow-up 15) ----------------------------------------------------------------------------

static void TestLongPaths() {
    // What a shortcut stores: the ordinary form of each path (on Linux the same path); the other fields as they are.
    LinkSpec s;
    s.target = fs::u8path("C:/Games/OkaySpace/OkaySpace.exe");
    s.args = "--x";
    s.workDir = fs::u8path("C:/Games/OkaySpace");
    s.icon = s.target;
    s.iconIndex = 2;
    s.description = "Start";
    const LinkSpec st = StoredLinkSpec(s);
    CHECK(st.target == s.target && st.workDir == s.workDir && st.icon == s.icon && st.args == "--x" && st.iconIndex == 2 &&
          st.description == "Start");
    CHECK(LinkFieldsPastMaxPath(s).empty() && LongLinkNote(s).empty());
    // A folder of 300 characters: target, working folder and icon are all past MAX_PATH; a folder of 250 only the target.
    const std::string longDir = "C:/Games/" + std::string(291, 'L');
    LinkSpec l = s;
    l.target = fs::u8path(longDir + "/OkaySpace.exe");
    l.workDir = fs::u8path(longDir);
    l.icon = l.target;
    CHECK(LinkFieldsPastMaxPath(l) == std::vector<std::string>({"target", "working folder", "icon"}));
    CHECK(LongLinkNote(l).find("target, working folder and icon are 260 characters or longer") != std::string::npos);
    LinkSpec m = l;
    m.workDir = fs::u8path("C:/Games/" + std::string(241, 'W'));   // 250 characters
    m.target = m.workDir / "OkaySpace.exe";                        // 264
    m.icon.clear();
    CHECK(LinkFieldsPastMaxPath(m) == std::vector<std::string>({"target"}));
    CHECK(LongLinkNote(m).find("its target is 260 characters") == 0);
    // The Apps & features entry: which values are past MAX_PATH.
    AppsEntryInfo info;
    info.product = "okayspace";
    info.displayName = "OkaySpace";
    info.version = "1.0.0";
    info.root = fs::u8path("C:/Games/OkaySpace");
    info.installerExe = fs::u8path("C:/Users/p/AppData/Local/OkayInstaller/OkayInstaller.exe");
    info.iconRel = "OkaySpace.exe";
    CHECK(EntryValuesPastMaxPath(info).empty());
    info.root = fs::u8path(longDir);
    CHECK(EntryValuesPastMaxPath(info) == std::vector<std::string>({"InstallLocation", "DisplayIcon"}));
    info.root = fs::u8path("C:/Games/" + std::string(245, 'R'));   // 254: the folder fits, its icon (268) does not
    CHECK(EntryValuesPastMaxPath(info) == std::vector<std::string>({"DisplayIcon"}));
    info.installerExe = fs::u8path(longDir + "/OkayInstaller.exe");
    CHECK(EntryValuesPastMaxPath(info) == std::vector<std::string>({"DisplayIcon", "UninstallString"}));
    RegValues vals;
    std::string err;
    info.root = fs::u8path("/Games/" + std::string(300, 'R'));          // a full path on this OS (the tests run on Linux)
    info.installerExe = fs::u8path("/Games/" + std::string(300, 'R') + "/OkayInstaller.exe");
    CHECK_MSG(BuildAppsEntry(info, vals, err), err);   // still written: the limit is Windows', and the note says so
    const RegValue* loc = FindValue(vals, "InstallLocation");
    CHECK(loc && loc->text.size() > 300);

    // A whole install, update and uninstall under a folder of more than 300 characters, with shortcuts and the entry.
    World w("long");
    const fs::path root = w.base / "home" / "programs" / ("Okay " + std::string(150, 'L')) / ("Space " + std::string(150, 'M'));
    CHECK(PathText(root).size() > 300);
    // The plan: the entry is written and says what may not open without the PC's setting; the four shortcuts are not made
    // (a shortcut cannot hold a target that long) and each gets a note for the log instead.
    StepRequest sr;
    sr.root = root;
    sr.next = &w.v1;
    sr.selection = {"launcher", "script"};
    std::vector<Op> ops;
    std::vector<std::string> notes;
    CHECK_MSG(PlanWindowsSteps(w.setup, sr, ops, err, &notes), err);
    CHECK(ops.size() == 1 && ops[0].path.find("260 characters or longer") != std::string::npos);
    CHECK(notes.size() == 4);
    for (const std::string& n : notes) CHECK_MSG(n.find("was not made") != std::string::npos && n.find("Start ") != std::string::npos, n);
    // A folder of 200 characters: the shortcuts are made as before.
    const fs::path mid = w.base / "home" / "programs" / std::string(200 - std::min<std::size_t>(199, PathText(w.base / "home" / "programs").size() + 1), 'm');
    sr.root = mid;
    notes.clear();
    CHECK_MSG(PlanWindowsSteps(w.setup, sr, ops, err, &notes), err);
    CHECK(ops.size() == 5 && notes.empty());
    Context ctx = w.Ctx();
    InstallRequest req;
    req.manifest = w.v1;
    req.root = root;
    OpReport r = Install(req, ctx);
    CHECK_MSG(r.ok(), r.error);
    KeySnapshot e;
    CHECK(w.reg.Read(Hive::CurrentUser, AppsEntryKeyPath(AppsEntryKeyName("okayspace", root)), e, err) && e.exists);
    loc = FindValue(e.values, "InstallLocation");
    CHECK(loc && loc->text.size() > 300 && loc->text.find("\\\\?\\") == std::string::npos);
    CHECK(!fs::exists(w.base / "menu-user" / "OkaySpace.lnk") && !fs::exists(w.base / "desk-user" / "OkaySpace.lnk"));
    ctx.payload = FolderPayload(w.base / "payload" / "v2");
    r = Update(root, w.v2, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(!fs::exists(w.base / "menu-user" / "Old Tool.lnk"));
    r = Repair(root, ctx);
    CHECK_MSG(r.ok(), r.error);
    r = Uninstall(root, ctx);
    CHECK_MSG(r.ok(), r.error);
    CHECK(!fs::exists(root) && w.reg.KeyCount() == 0 && !fs::exists(w.base / "menu-user" / "OkaySpace.lnk"));
}

static void TestAllUsersAndSideBySide() {
    World w("system");
    Context ctx = w.Ctx();
    OpReport r = InstallV1(w, ctx, Scope::AllUsers);
    CHECK_MSG(r.ok(), r.error);
    KeySnapshot s;
    std::string err;
    CHECK(w.reg.Read(Hive::LocalMachine, AppsEntryKeyPath(AppsEntryKeyName("okayspace", w.base / "opt" / "OkaySpace")), s, err) && s.exists);
    CHECK(fs::exists(w.base / "menu-all" / "OkaySpace.lnk") && fs::exists(w.base / "desk-public" / "OkaySpace.lnk"));
    CHECK(!fs::exists(w.base / "menu-user" / "OkaySpace.lnk"));

    // Two versions side by side: two entries, two sets of shortcuts.
    World v("sbs");
    v.setup.sideBySide = true;
    Context c2 = v.Ctx();
    InstallRequest a;
    a.manifest = v.v1;
    a.root = v.base / "home" / "programs" / "OkaySpace" / "1.0.0";
    CHECK(Install(a, c2).ok());
    c2.payload = FolderPayload(v.base / "payload" / "v2");
    InstallRequest b = a;
    b.manifest = v.v2;
    b.root = v.base / "home" / "programs" / "OkaySpace" / "2.0.0";
    CHECK(Install(b, c2).ok());
    std::vector<std::string> subs;
    CHECK(v.reg.SubKeys(Hive::CurrentUser, kUninstallRoot, subs, err) && subs.size() == 2);
    CHECK(fs::exists(v.base / "menu-user" / "OkaySpace 1.0.0.lnk") && fs::exists(v.base / "menu-user" / "OkaySpace 2.0.0.lnk"));
    CHECK(Uninstall(a.root, c2).ok());
    CHECK(v.reg.SubKeys(Hive::CurrentUser, kUninstallRoot, subs, err) && subs.size() == 1);
    CHECK(!fs::exists(v.base / "menu-user" / "OkaySpace 1.0.0.lnk") && fs::exists(v.base / "menu-user" / "OkaySpace 2.0.0.lnk"));
}

static void TestRefusals() {
    // The registry refuses: the install rolls back, nothing is left anywhere.
    {
        World w("refuse");
        Put(w.base / "desk-user" / "OkaySpace.lnk", "theirs");
        const std::string outside = w.Outside();
        w.reg.failWrites = true;
        Context ctx = w.Ctx();
        const OpReport r = InstallV1(w, ctx);
        CHECK(r.outcome == Outcome::RolledBack);
        CHECK_MSG(w.Outside() == outside, w.Outside());
        CHECK(!fs::exists(w.Root()));
    }
    // The shell refuses: the same.
    {
        World w("refuse-shell");
        const std::string outside = w.Outside();
        w.shell.failWrites = true;
        Context ctx = w.Ctx();
        const OpReport r = InstallV1(w, ctx);
        CHECK(r.outcome == Outcome::RolledBack);
        CHECK(w.Outside() == outside && w.reg.KeyCount() == 0);
    }
    // An entry key that cannot be put back exactly is never touched: the plan is refused before anything happens.
    {
        World w("inexact");
        w.reg.MarkInexact(Hive::CurrentUser, w.EntryKey());
        Context ctx = w.Ctx();
        const OpReport r = InstallV1(w, ctx);
        CHECK(r.outcome == Outcome::BadPlan && r.error.find("cannot put back") != std::string::npos);
        CHECK(!fs::exists(w.Root()));
        CHECK(!fs::exists(w.base / "menu-user" / "OkaySpace.lnk"));
    }
    // A journal step naming a key outside the Uninstall key is refused by the handler.
    {
        FakeRegistry reg;
        CustomHandler h = AppsEntryHandler(reg);
        Op op;
        op.kind = OpKind::Custom;
        op.args = "{\"hive\":\"HKCU\",\"key\":\"Software\\\\Classes\\\\exefile\",\"after\":\"{}\",\"before\":\"{}\"}";
        std::string err;
        CHECK(!h.apply(op, err) && reg.KeyCount() == 0);
        op.args = "not json";
        CHECK(!h.apply(op, err) && !h.undo(op, err));
    }
}

// A failure and a crash at every point of an install and of an update: the registry and the shortcut folders end up
// exactly as before (failure, crash + roll back) or as after (crash + resume), and running the change again works.
static void TestEveryPoint() {
    struct Sc { const char* name; bool fresh; };
    for (const Sc sc : {Sc{"install", true}, Sc{"update", false}, Sc{"uninstall", false}}) {
        auto prepare = [&](World& w, Context& ctx) {
            Put(w.base / "desk-user" / "OkaySpace.lnk", "someone else's link");
            if (!sc.fresh) CHECK(InstallV1(w, ctx).ok());
        };
        auto run = [&](World& w, Context& ctx) {
            if (sc.fresh) return InstallV1(w, ctx);
            if (std::string(sc.name) == "uninstall") return Uninstall(w.Root(), ctx);
            ctx.payload = FolderPayload(w.base / "payload" / "v2");
            return Update(w.Root(), w.v2, ctx);
        };
        std::vector<std::string> points;
        std::string after;
        {
            World w(std::string("pts-") + sc.name);
            Context ctx = w.Ctx();
            prepare(w, ctx);
            ctx.hooks.fault = [&](const std::string& pt) { points.push_back(pt); return Fault::None; };
            const OpReport r = run(w, ctx);
            CHECK_MSG(r.ok(), r.error);
            after = w.Outside();
        }
        std::printf("%s: %zu fault points\n", sc.name, points.size());
        CHECK(points.size() > 8);
        for (std::size_t k = 0; k < points.size(); ++k)
            for (Fault kind : {Fault::Fail, Fault::Crash})
                for (RecoverMode mode : {RecoverMode::RollBack, RecoverMode::Resume}) {
                    if (kind == Fault::Fail && mode == RecoverMode::Resume) continue;
                    World w(std::string("every-") + sc.name);
                    Context ctx = w.Ctx();
                    prepare(w, ctx);
                    const std::string before = w.Outside();
                    ctx.hooks.fault = [&](const std::string& pt) { return pt == points[k] ? kind : Fault::None; };
                    const OpReport r = run(w, ctx);
                    const std::string where = std::string(sc.name) + " at " + points[k] + (kind == Fault::Crash ? " (crash)" : " (fail)");
                    if (kind == Fault::Fail) {
                        if (points[k] == "committed") { CHECK_MSG(r.ok(), where); continue; }
                        CHECK_MSG(r.outcome == Outcome::RolledBack, where + ": " + OutcomeName(r.outcome));
                        CHECK_MSG(w.Outside() == before, where + "\n  before " + before + "\n  now    " + w.Outside());
                        continue;
                    }
                    CHECK_MSG(r.outcome == Outcome::Crashed, where);
                    ctx.hooks.fault = nullptr;
                    ctx.recoverMode = mode;
                    RecoverAll(ctx);
                    CHECK_MSG(!HasPending(w.Root()), where);
                    const std::string now = w.Outside();
                    if (mode == RecoverMode::RollBack) CHECK_MSG(now == before || now == after, where + " (rolled back)\n  " + now);
                    else CHECK_MSG(now == after || now == before, where + " (resumed)\n  " + now);
                    // Running the change again gives the state after a clean run.
                    const OpReport again = run(w, ctx);
                    CHECK_MSG(again.ok() || again.error.find("already installed") != std::string::npos ||
                                  again.error.find("no install") != std::string::npos,
                              where + " again: " + again.error);
                    CHECK_MSG(w.Outside() == after, where + " (again)\n  " + w.Outside() + "\n  " + after);
                }
    }
}

// ---- taking over an NSIS install -----------------------------------------------------------------------------------

static void MakeNsisInstall(World& w, const fs::path& root) {
    // As scripts/okayspace-installer.nsi leaves it: the programs, its uninstaller, the two keys, shortcuts.
    Put(root / "OkaySpace.exe", "launcher one");          // the same as 1.0.0
    Put(root / "Tools" / "OkayEngine.exe", "engine zero");   // older
    Put(root / "Uninstall.exe", "nsis uninstaller");
    Put(root / "Projects" / "mine.okay", "the person's project");
    std::string err;
    w.reg.Write(Hive::CurrentUser, kNsisAppKey, {Sz("InstallDir", root.u8string())}, err);
    w.reg.Write(Hive::CurrentUser, kNsisUninstallKey,
                {Sz("DisplayName", "OkaySpace"), Sz("DisplayVersion", "0.9.0"), Sz("Publisher", "OkaySpace"),
                 Sz("DisplayIcon", (root / "OkaySpace.exe").u8string()), Sz("InstallLocation", root.u8string()),
                 Sz("UninstallString", (root / "Uninstall.exe").u8string()), Dword("NoModify", 1), Dword("NoRepair", 1)},
                err);
    Put(w.base / "menu-user" / "OkaySpace.lnk", "nsis link");
    Put(w.base / "desk-user" / "OkaySpace.lnk", "nsis link");
}

static void TestTakeover() {
    const std::vector<std::string> markers = {"OkaySpace.exe", "Tools/OkayEngine.exe"};
    const std::set<std::string> sel = {"launcher", "script"};
    // The plan.
    {
        World w("adopt-plan");
        const fs::path root = w.base / "home" / "data" / "OkaySpace";
        NsisFacts f;
        std::string err;
        CHECK(ReadNsisFacts(w.reg, f, err) && !f.found);
        CHECK(!PlanAdopt(f, w.v1, sel, markers, HashComparer()).ok);
        MakeNsisInstall(w, root);
        CHECK(ReadNsisFacts(w.reg, f, err) && f.found && f.version == "0.9.0" && f.installDir == root && f.installLocation == root);
        AdoptPlan p = PlanAdopt(f, w.v1, sel, markers, HashComparer());
        CHECK_MSG(p.ok, p.reason);
        CHECK(p.root == root && p.same == 1 && p.changed == 1 && p.missing == 2 && p.nsisUninstaller == root / "Uninstall.exe");
        // Two keys that disagree, a folder that is gone, a folder without OkaySpace, one already ours.
        NsisFacts g = f;
        g.installDir = w.base / "elsewhere";
        CHECK(!PlanAdopt(g, w.v1, sel, markers, HashComparer()).ok);
        g = f;
        g.installLocation = g.installDir = w.base / "gone";
        CHECK(!PlanAdopt(g, w.v1, sel, markers, HashComparer()).ok);
        g = f;
        g.installLocation.clear();
        CHECK(PlanAdopt(g, w.v1, sel, markers, HashComparer()).ok);   // InstallDir alone is enough
        CHECK(!PlanAdopt(f, w.v1, sel, {"OkaySpace.exe", "Tools/Missing.exe"}, HashComparer()).ok);
        Put(MetaFolder(root) / "record.json", "{}");
        CHECK(!PlanAdopt(f, w.v1, sel, markers, HashComparer()).ok);
        // An uninstaller outside the folder is never touched.
        fs::remove_all(MetaFolder(root));
        g = f;
        g.uninstallString = "\"C:\\Windows\\system32\\Uninstall.exe\"";
        CHECK(PlanAdopt(g, w.v1, sel, markers, HashComparer()).nsisUninstaller.empty());
    }
    // A takeover that works.
    {
        World w("adopt");
        const fs::path root = w.base / "home" / "data" / "OkaySpace";
        MakeNsisInstall(w, root);
        Context ctx = w.Ctx();
        NsisFacts f;
        std::string err;
        CHECK(ReadNsisFacts(w.reg, f, err));
        const AdoptPlan p = PlanAdopt(f, w.v1, sel, markers, HashComparer());
        CHECK(p.ok);
        const AdoptResult r = AdoptNsis(f, p, w.v1, {}, w.reg, ctx);
        CHECK_MSG(r.adopted && r.nsisRemoved, r.error);
        CHECK(r.install.filesWritten == 3);   // one changed, two missing
        Record rec;
        CHECK(ReadRecordAt(root, rec, err) && rec.manifest.version == "1.0.0");
        KeySnapshot k;
        CHECK(w.reg.Read(Hive::CurrentUser, kNsisUninstallKey, k, err) && !k.exists);
        CHECK(w.reg.Read(Hive::CurrentUser, kNsisAppKey, k, err) && !k.exists);
        CHECK(w.reg.Read(Hive::CurrentUser, AppsEntryKeyPath(AppsEntryKeyName("okayspace", root)), k, err) && k.exists);
        CHECK(!fs::exists(root / "Uninstall.exe"));
        CHECK(Get(root / "Projects" / "mine.okay") == "the person's project");
        CHECK(Get(root / "Tools" / "OkayEngine.exe") == "engine one");
        LinkSpec got;
        CHECK(w.shell.ReadLink(w.base / "menu-user" / "OkaySpace.lnk", got, err) && got.target == root / "OkaySpace.exe");
        CHECK(Detect({w.base / "index-user"}, "okayspace").size() == 1);
        // From now on it is an ordinary install: uninstall keeps the project.
        const OpReport u = Uninstall(root, ctx);
        CHECK(u.ok() && Get(root / "Projects" / "mine.okay") == "the person's project" && w.reg.KeyCount() == 0);
    }
    // A takeover that fails (a file cannot be fetched): the NSIS install, its keys and its shortcuts are untouched.
    {
        World w("adopt-fail");
        const fs::path root = w.base / "home" / "data" / "OkaySpace";
        MakeNsisInstall(w, root);
        fs::remove(w.base / "payload" / "v1" / "Tools" / "OkaySpaceScriptEditor.exe");
        const auto files = Snapshot(root);
        const std::string outside = w.Outside();
        Context ctx = w.Ctx();
        NsisFacts f;
        std::string err;
        CHECK(ReadNsisFacts(w.reg, f, err));
        const AdoptResult r = AdoptNsis(f, PlanAdopt(f, w.v1, sel, markers, HashComparer()), w.v1, {}, w.reg, ctx);
        CHECK(!r.adopted && !r.nsisRemoved && !r.error.empty());
        CHECK(Snapshot(root) == files && w.Outside() == outside);
        KeySnapshot k;
        CHECK(w.reg.Read(Hive::CurrentUser, kNsisUninstallKey, k, err) && k.exists && SameValues(k.values, f.uninstallKey.values));
        CHECK(w.reg.Read(Hive::CurrentUser, kNsisAppKey, k, err) && k.exists);
        CHECK(!fs::exists(MetaFolder(root) / "record.json"));
    }
}

int main() {
    TestCommandLine();
    TestRegistry();
    TestAppsEntry();
    TestShortcutPlan();
    TestElevation();
    TestHttpRange();
    TestLocks();
    TestSignature();
    TestInstallUpdateUninstall();
    TestAllUsersAndSideBySide();
    TestRefusals();
    TestEveryPoint();
    TestTakeover();
    TestLongPaths();
    std::printf("installer_windows: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
