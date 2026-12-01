// okayinstall_winprobe: runs OkayInstaller's Windows backend against the REAL Win32 APIs of whatever runs it (Windows,
// Wine, or okay-winrun), and prints one PASS / FAIL / SKIP line per check. Built with MinGW by build_probe.sh.
//
//   okayinstall_winprobe.exe [section ...]          sections: cmdline registry entry shortcut steps elevation trust
//                                                   locks adopt longpath (default: all of them), and
//   okayinstall_winprobe.exe winhttp <url> <sha256> <size>    a download paused half-way and resumed (local server)
//   okayinstall_winprobe.exe writelink <file.lnk> <target> / readlink <file.lnk>   one shortcut written or read, to
//                                                   compare two implementations of the Shell Link object
//   okayinstall_winprobe.exe relaunch               starts itself with "runas" and checks the exit code (shows the
//                                                   consent prompt on Windows; only run by hand)
//
// Everything it writes is under %TEMP%\okayinstall-probe-<random> and HKCU\Software\OkayInstallerProbe (and one
// HKCU Uninstall key named OkayInstaller.probe.*), all removed again at the end. It never writes HKLM and never changes a
// security setting. The exit code is the number of failed checks. Written for this repository.
#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Detect.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/LongPath.hpp"
#include "okayinstall/Download.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/Platform.hpp"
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

static int g_fail = 0, g_pass = 0;
static void Check(bool ok, const std::string& name, const std::string& detail = {}) {
    if (ok) ++g_pass; else ++g_fail;
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.empty() ? "" : ": ", detail.c_str());
    std::fflush(stdout);
}
static void Skip(const std::string& name, const std::string& why) { std::printf("SKIP %s: %s\n", name.c_str(), why.c_str()); }

static void Put(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary) << text;
}

static fs::path g_tmp;
static const char* kProbeKey = "Software\\OkayInstallerProbe";

static std::string Narrow(const std::wstring& w) {
    std::string s;
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    s.resize(std::size_t(n > 0 ? n : 0));
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}
static std::wstring WideOf(const std::string& s) {
    std::wstring w;
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    w.resize(std::size_t(n > 0 ? n : 0));
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}
static fs::path SelfPath() {
    wchar_t buf[32768];
    const DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    return fs::path(std::wstring(buf, n));
}

// ---- command lines: our splitting against the system's CommandLineToArgvW ----

static void ProbeCmdline() {
    const std::vector<std::string> tricky = {"plain", "with space", "", "a\"b", "trailing\\", "C:\\Program Files\\x\\",
                                             "tab\there", "back\\\\\"slash", "\xc3\x9cn\xc3\xaf folder", "\"", "\\"};
    const std::string line = JoinCommandLine("C:\\Program Files\\OkayInstaller\\OkayInstaller.exe", tricky);
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(WideOf(line).c_str(), &argc);
    if (!argv) { Check(false, "cmdline: CommandLineToArgvW", "returned null"); return; }
    bool same = argc == int(tricky.size()) + 1 && Narrow(argv[0]) == "C:\\Program Files\\OkayInstaller\\OkayInstaller.exe";
    std::string detail;
    for (int i = 1; same && i < argc; ++i)
        if (Narrow(argv[i]) != tricky[std::size_t(i - 1)]) { same = false; detail = "argument " + std::to_string(i) + " came back as [" + Narrow(argv[i]) + "]"; }
    LocalFree(argv);
    Check(same, "cmdline: QuoteArg round trip through CommandLineToArgvW", detail);
}

// ---- the registry ----

static void ProbeRegistry(Registry& reg) {
    std::string err;
    const std::string key = std::string(kProbeKey) + "\\Values";
    RegValue bin;
    bin.name = "Blob";
    bin.type = RegType::Binary;
    bin.text = std::string("\x00\x01\xff", 3);
    RegValue q;
    q.name = "Big";
    q.type = RegType::Qword;
    q.number = 0x1122334455667788ull;
    RegValue ex;
    ex.name = "Expand";
    ex.type = RegType::ExpandString;
    ex.text = "%TEMP%\\x";
    RegValues vals = {Sz("", "default"), Sz("Name", "\xc3\x9cn\xc3\xaf c\xc3\xb6" "de"), Dword("N", 0xDEADBEEF), q, bin, ex};
    Check(reg.Write(Hive::CurrentUser, key, vals, err), "registry: write six values", err);
    KeySnapshot s;
    Check(reg.Read(Hive::CurrentUser, key, s, err) && s.exists && s.exact, "registry: read back", err);
    Check(SameValues(s.values, vals), "registry: values identical (sz, expand_sz, dword, qword, binary, default, non-ASCII)",
          SnapshotToJson(s));
    // (Each result is computed before Check: the order in which function arguments are evaluated is unspecified.)
    RegValues fewer = {Sz("Name", "changed"), Dword("N", 1)};
    bool ok = reg.Write(Hive::CurrentUser, key, fewer, err) && reg.Read(Hive::CurrentUser, key, s, err) && SameValues(s.values, fewer);
    Check(ok, "registry: rewrite removes values not in the list", SnapshotToJson(s));
    std::vector<std::string> subs;
    ok = reg.SubKeys(Hive::CurrentUser, kProbeKey, subs, err) && subs.size() == 1 && subs[0] == "Values";
    Check(ok, "registry: list subkeys", std::to_string(subs.size()));
    ok = !reg.Delete(Hive::CurrentUser, kProbeKey, err);
    Check(ok, "registry: a key with subkeys is not deleted", err);
    err.clear();
    ok = reg.Delete(Hive::CurrentUser, key, err) && reg.Read(Hive::CurrentUser, key, s, err) && !s.exists;
    Check(ok, "registry: delete", err);
    ok = reg.Delete(Hive::CurrentUser, key, err);
    Check(ok, "registry: deleting a missing key is fine", err);
    reg.Delete(Hive::CurrentUser, kProbeKey, err);
}

// ---- the Apps & features entry, written for real under HKCU ----

static void ProbeEntry(Registry& reg) {
    AppsEntryInfo info;
    info.product = "probe";
    info.displayName = "OkayInstaller probe (safe to delete)";
    info.version = "1.2.3";
    info.publisher = "OkaySpace";
    info.root = g_tmp / "Entry Root";
    info.installerExe = SelfPath();
    info.iconRel = "probe.exe";
    info.installedBytes = 5000;
    RegValues v;
    std::string err;
    Check(BuildAppsEntry(info, v, err), "entry: build", err);
    const std::string key = AppsEntryKeyPath(AppsEntryKeyName(info.product, info.root));
    Check(reg.Write(Hive::CurrentUser, key, v, err), "entry: write " + key, err);
    KeySnapshot s;
    Check(reg.Read(Hive::CurrentUser, key, s, err) && SameValues(s.values, v), "entry: read back", err);
    const RegValue* u = FindValue(s.values, "UninstallString");
    int argc = 0;
    LPWSTR* argv = u ? CommandLineToArgvW(WideOf(u->text).c_str(), &argc) : nullptr;
    const bool split = argv && argc == 4 && Narrow(argv[1]) == "--uninstall" && fs::path(argv[3]) == info.root;
    if (argv) LocalFree(argv);
    Check(split, "entry: UninstallString splits into the installer, --uninstall, --root and the folder (CommandLineToArgvW)",
          u ? u->text : "missing");
    Check(reg.Delete(Hive::CurrentUser, key, err), "entry: delete", err);
}

// ---- shortcuts through IShellLinkW / IPersistFile ----

static void ProbeShortcut(Shell& shell) {
    const ShellFolders f = HostShellFolders();
    Check(!f.userPrograms.empty() && !f.userDesktop.empty(), "shortcut: known folders (Programs, Desktop)",
          PathText(f.userPrograms) + " | " + PathText(f.userDesktop) + " | " + PathText(f.commonPrograms) + " | " + PathText(f.publicDesktop));
    LinkSpec spec;
    spec.target = g_tmp / "Some Folder" / "App.exe";
    spec.args = "--project \"My Game\"";
    spec.workDir = g_tmp / "Some Folder";
    spec.icon = spec.target;
    spec.iconIndex = 0;
    spec.description = "Start the app";
    Put(spec.target, "MZ not really a program");
    const fs::path link = g_tmp / "links" / "App.lnk";
    fs::create_directories(link.parent_path());
    std::string err;
    Check(shell.WriteLink(link, spec, err) && fs::exists(link), "shortcut: IShellLinkW + IPersistFile::Save", err);
    LinkSpec back;
    const bool read = shell.ReadLink(link, back, err);
    Check(read, "shortcut: IPersistFile::Load", err);
    if (read) {
        Check(fs::path(back.target) == spec.target, "shortcut: target", PathText(back.target));
        Check(back.args == spec.args, "shortcut: arguments", back.args);
        Check(back.workDir == spec.workDir, "shortcut: working folder", PathText(back.workDir));
        Check(back.description == spec.description, "shortcut: description", back.description);
        Check(back.icon == spec.icon, "shortcut: icon", PathText(back.icon));
    }
}

// ---- a whole install, update and uninstall through the core with the real registry and shell ----

static Manifest ProbeManifest(const std::string& version, const fs::path& payload, const std::vector<std::pair<std::string, std::string>>& files) {
    Manifest m;
    m.product = "probe";
    m.displayName = "OkayInstaller probe";
    m.version = version;
    m.components = {{"main", "Main", "", true, true}};
    for (const auto& kv : files) {
        Put(payload / RelPath(kv.first), kv.second);
        FileEntry e;
        e.path = kv.first;
        e.size = kv.second.size();
        HashFile(payload / RelPath(kv.first), e.sha256);
        e.component = "main";
        m.files.push_back(e);
    }
    return m;
}

static void ProbeSteps(Registry& reg, Shell& shell) {
    auto platform = MakeHostPlatform();
    WindowsSetup setup;
    setup.registry = &reg;
    setup.shell = &shell;
    setup.folders = {g_tmp / "menu", g_tmp / "menu-all", g_tmp / "desk", g_tmp / "desk-public"};
    for (const fs::path& p : {setup.folders.userPrograms, setup.folders.userDesktop}) fs::create_directories(p);
    setup.installerExe = SelfPath();
    setup.publisher = "OkaySpace";
    setup.iconRel = "Probe.exe";
    setup.shortcuts = {{"Okay Probe", "Probe.exe", "", "probe", true, true}, {"Okay Probe Old", "Old.exe", "", "", true, false}};
    const Manifest v1 = ProbeManifest("1.0.0", g_tmp / "payload1", {{"Probe.exe", "one"}, {"Old.exe", "old"}, {"Data/a.txt", "a"}});
    const Manifest v2 = ProbeManifest("2.0.0", g_tmp / "payload2", {{"Probe.exe", "two"}, {"Data/a.txt", "a"}});
    Context ctx;
    ctx.platform = platform.get();
    ctx.userIndexFolder = g_tmp / "index-user";
    ctx.systemIndexFolder = g_tmp / "index-system";
    ctx.payload = FolderPayload(g_tmp / "payload1");
    AttachWindowsSteps(ctx, setup);
    const fs::path root = g_tmp / fs::u8path("Install Root \xc3\x9c");   // u8path: a narrow string is not UTF-8 on Windows
    const std::string key = AppsEntryKeyPath(AppsEntryKeyName("probe", root));
    InstallRequest req;
    req.manifest = v1;
    req.root = root;
    OpReport r = Install(req, ctx);
    Check(r.ok(), "steps: install with the real registry and shell", r.error);
    KeySnapshot s;
    std::string err;
    reg.Read(Hive::CurrentUser, key, s, err);
    const RegValue* dv = FindValue(s.values, "DisplayVersion");
    Check(s.exists && dv && dv->text == "1.0.0", "steps: Apps & features entry written (HKCU)", err);
    LinkSpec back;
    Check(shell.ReadLink(setup.folders.userPrograms / "Okay Probe.lnk", back, err) && back.target == root / "Probe.exe",
          "steps: Start menu shortcut points at the install", PathText(back.target) + " " + err);
    Check(fs::exists(setup.folders.userDesktop / "Okay Probe.lnk") && fs::exists(setup.folders.userPrograms / "Okay Probe Old.lnk"),
          "steps: desktop shortcut and second Start menu shortcut");
    // An update that fails half-way (a missing payload file) leaves the entry at 1.0.0.
    ctx.payload = FolderPayload(g_tmp / "payload2");
    int calls = 0;
    ctx.hooks.fault = [&](const std::string& pt) { return pt.find(":after") != std::string::npos && ++calls == 6 ? Fault::Fail : Fault::None; };
    r = Update(root, v2, ctx);
    reg.Read(Hive::CurrentUser, key, s, err);
    dv = FindValue(s.values, "DisplayVersion");
    Check(r.outcome == Outcome::RolledBack && dv && dv->text == "1.0.0" && fs::exists(setup.folders.userPrograms / "Okay Probe Old.lnk"),
          "steps: a failed update is rolled back (entry and shortcuts as before)", std::string(OutcomeName(r.outcome)) + " " + r.error);
    ctx.hooks.fault = nullptr;
    r = Update(root, v2, ctx);
    reg.Read(Hive::CurrentUser, key, s, err);
    dv = FindValue(s.values, "DisplayVersion");
    Check(r.ok() && dv && dv->text == "2.0.0" && !fs::exists(setup.folders.userPrograms / "Okay Probe Old.lnk"),
          "steps: update writes 2.0.0 and removes the old program's shortcut", r.error);
    r = Uninstall(root, ctx);
    reg.Read(Hive::CurrentUser, key, s, err);
    Check(r.ok() && !s.exists && !fs::exists(setup.folders.userPrograms / "Okay Probe.lnk") &&
              !fs::exists(setup.folders.userDesktop / "Okay Probe.lnk") && !fs::exists(root),
          "steps: uninstall removes the entry, the shortcuts and the folder", r.error);
}

// ---- long paths (stage 8): an install, its shortcuts and its entry under a folder of more than 300 characters ----

static void ProbeLongPaths(Registry& reg, Shell& shell) {
    const fs::path root = g_tmp / ("Long " + std::string(150, 'L')) / ("Folder " + std::string(150, 'M'));
    const std::wstring sys = SysPath(root).native();
    Check(sys.rfind(L"\\\\?\\", 0) == 0 && PlainPath(SysPath(root)) == root, "longpath: SysPath gives the \\\\?\\ form, PlainPath takes it off",
          PathText(root).substr(0, 40) + "...");
    auto platform = MakeHostPlatform();
    WindowsSetup setup;
    setup.registry = &reg;
    setup.shell = &shell;
    setup.folders = {g_tmp / "lmenu", g_tmp / "lmenu-all", g_tmp / "ldesk", g_tmp / "ldesk-public"};
    for (const fs::path& p : {setup.folders.userPrograms, setup.folders.userDesktop}) fs::create_directories(p);
    setup.installerExe = SelfPath();
    setup.publisher = "OkaySpace";
    setup.iconRel = "Probe.exe";
    setup.shortcuts = {{"Okay Long Probe", "Probe.exe", "", "probe", true, false}};
    const Manifest v1 = ProbeManifest("1.0.0", g_tmp / "lpayload", {{"Probe.exe", "one"}, {"Data/deep/a.txt", "a"}});
    Context ctx;
    ctx.platform = platform.get();
    ctx.userIndexFolder = g_tmp / "index-user";
    ctx.systemIndexFolder = g_tmp / "index-system";
    ctx.payload = FolderPayload(g_tmp / "lpayload");
    AttachWindowsSteps(ctx, setup);
    InstallRequest req;
    req.manifest = v1;
    req.root = root;
    OpReport r = Install(req, ctx);
    std::error_code ec;
    Check(r.ok() && fs::is_regular_file(SysPath(root / "Data" / "deep" / "a.txt"), ec), "longpath: install under a 300+ character folder", r.error);
    const std::string key = AppsEntryKeyPath(AppsEntryKeyName("probe", root));
    KeySnapshot s;
    std::string err;
    reg.Read(Hive::CurrentUser, key, s, err);
    const RegValue* loc = FindValue(s.values, "InstallLocation");
    Check(loc && loc->text.size() > 300 && loc->text.find("\\\\?\\") == std::string::npos, "longpath: InstallLocation is the ordinary form",
          loc ? loc->text.substr(0, 40) : err);
    // A shortcut to a target past MAX_PATH is not made (a shortcut cannot hold it; plan section 10e): the log says so.
    Check(!fs::exists(setup.folders.userPrograms / "Okay Long Probe.lnk"), "longpath: no shortcut is made to a target past MAX_PATH");
    // What the shell itself does with such a target, for the record (Wine kept one stray character).
    {
        LinkSpec too;
        too.target = root / "Probe.exe";
        too.workDir = root;
        LinkSpec back;
        const fs::path l = setup.folders.userPrograms / "Too Long.lnk";
        const bool w = shell.WriteLink(l, too, err);
        const bool rd = w && shell.ReadLink(l, back, err);
        std::printf("INFO longpath: a shell link to a %zu-character target: written %d, read %d, target kept %d (%zu characters back)\n",
                    too.target.native().size(), int(w), int(rd), int(rd && back.target == too.target), back.target.native().size());
        fs::remove(l, ec);
    }
    LinkSpec back;
    // A shortcut FILE in a long folder: saved and loaded through SysPath.
    LinkSpec spec;
    spec.target = SelfPath();
    spec.workDir = SelfPath().parent_path();
    const fs::path link = root / "Data" / "deep" / "Inside.lnk";
    Check(shell.WriteLink(link, spec, err) && fs::exists(SysPath(link), ec), "longpath: IPersistFile::Save of a .lnk in the long folder", err);
    Check(shell.ReadLink(link, back, err) && back.target == spec.target, "longpath: IPersistFile::Load of it", err);
    fs::remove(SysPath(link), ec);
    const SignatureReport t = CheckSignature(root / "Probe.exe");
    Check(t.state != SignatureState::Signed, "longpath: WinVerifyTrust opens a file under the long folder (not signed)",
          std::string(SignatureStateName(t.state)) + ", " + t.reason);
    r = Repair(root, ctx);
    Check(r.ok(), "longpath: repair", r.error);
    r = Uninstall(root, ctx);
    reg.Read(Hive::CurrentUser, key, s, err);
    Check(r.ok() && !s.exists && !fs::exists(SysPath(root), ec), "longpath: uninstall removes the folder and the entry", r.error);
}

// ---- elevation: the decision with this process's real token ----

static void ProbeElevation() {
    auto platform = MakeHostPlatform();
    ElevationInput in;
    in.elevated = platform->IsElevated();
    in.scope = Scope::PerUser;
    const ElevationDecision user = DecideElevation(in);
    Check(user.action == ElevationAction::RunHere, "elevation: per-user never asks", user.reason);
    in.scope = Scope::AllUsers;
    const ElevationDecision all = DecideElevation(in);
    Check(all.action == (in.elevated ? ElevationAction::RunHere : ElevationAction::RelaunchElevated),
          std::string("elevation: for everyone (this process is ") + (in.elevated ? "elevated" : "not elevated") + ")", all.reason);
}

static int ProbeRelaunch(const std::vector<std::string>& args) {
    if (HasElevatedMarker(args)) {   // the elevated copy: say whether it really is, and exit with 7
        auto platform = MakeHostPlatform();
        std::printf("elevated copy: IsElevated=%d\n", platform->IsElevated() ? 1 : 0);
        return 7;
    }
    const RelaunchResult r = RelaunchElevated(PathText(SelfPath()), {"relaunch"});
    Check(r.started && r.exitCode == 7, "relaunch: runas copy ran and returned its exit code",
          r.error + (r.declined ? " (declined)" : "") + " exit " + std::to_string(r.exitCode));
    return g_fail;
}

// ---- WinVerifyTrust on this unsigned program and on a file that is not a program ----

static void ProbeTrust() {
    const SignatureReport self = CheckSignature(SelfPath());
    Check(self.state == SignatureState::Unsigned, "trust: this unsigned probe reports unsigned",
          std::string(SignatureStateName(self.state)) + ", " + self.reason);
    Put(g_tmp / "not-a-program.exe", "plain text");
    const SignatureReport text = CheckSignature(g_tmp / "not-a-program.exe");
    Check(text.state != SignatureState::Signed, "trust: a text file named .exe is not reported signed",
          std::string(SignatureStateName(text.state)) + ", " + text.reason);
}

// ---- Restart Manager: a child process holds a file open ----

static int HoldFile(const std::string& file, const std::string& ready) {
    HANDLE h = CreateFileW(WideOf(file).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 2;
    Put(fs::u8path(ready), "ready");
    Sleep(20000);
    CloseHandle(h);
    return 0;
}

static void ProbeLocks() {
    const fs::path file = g_tmp / "locked" / "InUse.exe";
    const fs::path ready = g_tmp / "locked" / "ready";
    Put(file, "held");
    const LockScan none = FindLockingApps({file});
    Check(none.ok && none.apps.empty(), "locks: a file nobody uses", none.error + " apps=" + std::to_string(none.apps.size()));
    std::wstring cmd = WideOf(JoinCommandLine(PathText(SelfPath()), {"hold", PathText(file), PathText(ready)}));
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof pi);
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        Skip("locks: a child holding the file", "CreateProcessW failed");
        return;
    }
    for (int i = 0; i < 200 && !fs::exists(ready); ++i) Sleep(50);
    // Is the file really held? Opening it must fail with a sharing violation.
    HANDLE again = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    const DWORD openErr = again == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    if (again != INVALID_HANDLE_VALUE) CloseHandle(again);
    Check(openErr == ERROR_SHARING_VIOLATION, "locks: the child really holds the file (sharing violation)", std::to_string(openErr));
    const LockScan held = FindLockingApps({file});
    bool found = false;
    for (const LockingApp& a : held.apps) found = found || a.pid == pi.dwProcessId;
    const LockVerdict v = InterpretLocks(held, GetCurrentProcessId());
    std::string detail = held.error;
    for (const LockingApp& a : held.apps) detail += " [" + std::to_string(a.pid) + " " + a.name + " " + AppKindName(a.kind) + "]";
    const std::string what = "locks: the child process holding the file is reported (pid " + std::to_string(pi.dwProcessId) + ")";
    // Wine's Restart Manager answers with an empty list; say so instead of counting it as our failure.
    const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    if (wine && held.ok && held.apps.empty()) Skip(what, "Wine's Restart Manager returned an empty list (unverified)");
    else Check(held.ok && found && v.mustClose, what, detail);
    TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

// ---- taking over an NSIS-style install with the real registry (keys under HKCU\Software\OkayInstallerProbe) ----

static void ProbeAdopt(Registry& reg) {
    // The real NSIS keys must not be touched by a probe, so the takeover runs against a registry that maps the two NSIS
    // key names to probe keys.
    struct Mapped final : Registry {
        Registry& real;
        explicit Mapped(Registry& r) : real(r) {}
        std::string Map(const std::string& p) {
            if (p == kNsisAppKey) return std::string(kProbeKey) + "\\NsisApp";
            if (p == kNsisUninstallKey) return std::string(kProbeKey) + "\\NsisUninstall";
            return p;
        }
        bool Read(Hive h, const std::string& p, KeySnapshot& o, std::string& e) override { return real.Read(h, Map(p), o, e); }
        bool Write(Hive h, const std::string& p, const RegValues& v, std::string& e) override { return real.Write(h, Map(p), v, e); }
        bool Delete(Hive h, const std::string& p, std::string& e) override { return real.Delete(h, Map(p), e); }
        bool SubKeys(Hive h, const std::string& p, std::vector<std::string>& o, std::string& e) override { return real.SubKeys(h, Map(p), o, e); }
    } mapped(reg);
    const fs::path root = g_tmp / "NsisInstall";
    Put(root / "OkaySpace.exe", "launcher");
    Put(root / "Tools" / "OkayEngine.exe", "old engine");
    Put(root / "Uninstall.exe", "nsis");
    Put(root / "Projects" / "mine.okay", "mine");
    std::string err;
    mapped.Write(Hive::CurrentUser, kNsisAppKey, {Sz("InstallDir", PathText(root))}, err);
    mapped.Write(Hive::CurrentUser, kNsisUninstallKey,
                 {Sz("DisplayName", "OkaySpace"), Sz("DisplayVersion", "0.9.0"), Sz("InstallLocation", PathText(root)),
                  Sz("UninstallString", PathText(root / "Uninstall.exe"))}, err);
    Manifest m = ProbeManifest("1.0.0", g_tmp / "payload-nsis", {{"OkaySpace.exe", "launcher"}, {"Tools/OkayEngine.exe", "new engine"}});
    m.product = "probensis";
    NsisFacts facts;
    Check(ReadNsisFacts(mapped, facts, err) && facts.found && facts.installDir == root, "adopt: NSIS keys read", err);
    const AdoptPlan plan = PlanAdopt(facts, m, {"main"}, {"OkaySpace.exe", "Tools/OkayEngine.exe"}, HashComparer());
    Check(plan.ok && plan.same == 1 && plan.changed == 1, "adopt: plan (1 same, 1 changed)", plan.reason);
    auto platform = MakeHostPlatform();
    Context ctx;
    ctx.platform = platform.get();
    ctx.userIndexFolder = g_tmp / "index-user";
    ctx.systemIndexFolder = g_tmp / "index-system";
    ctx.payload = FolderPayload(g_tmp / "payload-nsis");
    const AdoptResult r = AdoptNsis(facts, plan, m, {}, mapped, ctx);
    KeySnapshot k1, k2;
    mapped.Read(Hive::CurrentUser, kNsisAppKey, k1, err);
    mapped.Read(Hive::CurrentUser, kNsisUninstallKey, k2, err);
    Check(r.adopted && r.nsisRemoved && !k1.exists && !k2.exists && !fs::exists(root / "Uninstall.exe") &&
              fs::exists(root / "Projects" / "mine.okay") && fs::exists(root / ".okayinstall" / "record.json"),
          "adopt: taken over, NSIS keys and uninstaller removed, the project kept", r.error);
    Uninstall(root, ctx);
    reg.Delete(Hive::CurrentUser, kProbeKey, err);
}

// ---- WinHTTP: pause half-way, then resume with a Range request ----

static int ProbeWinHttp(const std::string& url, const std::string& sha, std::uint64_t size) {
    const fs::path dest = g_tmp / "download" / "file.bin";
    fs::create_directories(dest.parent_path());
    TransferFn t = WinHttpTransfer();
    TransferRequest q;
    q.url = url;
    q.part = PartPathFor(dest);
    q.dest = dest;
    q.sha256 = sha;
    q.size = size;
    std::uint64_t seen = 0;
    q.progress = [&](std::uint64_t b) { seen = b; };
    q.cancel = [&] { return seen >= size / 2; };
    TransferResult a = t(q);
    std::error_code ec;
    const std::uint64_t part = fs::exists(q.part) ? fs::file_size(q.part, ec) : 0;
    Check(a.status == TransferStatus::Cancelled && part > 0 && part < size, "winhttp: paused half-way, part kept",
          a.message + " part=" + std::to_string(part));
    q.cancel = nullptr;
    TransferResult b = t(q);
    std::string got;
    HashFile(dest, got);
    Check(b.status == TransferStatus::Ok && b.resumedFrom == part && got == sha && !fs::exists(q.part),
          "winhttp: resumed from byte " + std::to_string(b.resumedFrom) + " with Range, SHA-256 matches", b.message);
    // A wrong checksum: the file is refused and nothing is kept.
    fs::remove(dest, ec);
    q.sha256 = std::string(64, '0');
    TransferResult c = t(q);
    Check(c.status == TransferStatus::Mismatch && !fs::exists(dest) && !fs::exists(q.part), "winhttp: a wrong SHA-256 is refused", c.message);
    // The queue on top: a fresh download through Downloader.
    q.sha256 = sha;
    Downloader d(t);
    const DownloadReport rep = d.Run({{url, sha, size, g_tmp / "download" / "queued.bin"}});
    Check(rep.AllDone(), "winhttp: the core's download queue with the WinHTTP transfer", rep.errors.empty() ? "" : rep.errors[0]);
    std::string why;
    Check(!AllowedUrl("http://example.com/x", why), "winhttp: plain http to another computer is refused");
    return 0;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // each line as it happens, also when a check hangs
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.size() == 3 && args[0] == "hold") return HoldFile(args[1], args[2]);
    // For comparing two implementations of the Shell Link object: write a shortcut here, read it under the other.
    if (args.size() == 3 && args[0] == "writelink") {
        auto shell = MakeHostShell();
        LinkSpec spec;
        spec.target = fs::u8path(args[2]);
        spec.args = "--flag \"two words\"";
        spec.workDir = spec.target.parent_path();
        spec.icon = spec.target;
        spec.description = "written by the probe";
        std::string err;
        const bool ok = shell->WriteLink(fs::u8path(args[1]), spec, err);
        std::printf("%s %s\n", ok ? "written" : "FAILED", err.c_str());
        return ok ? 0 : 1;
    }
    if (args.size() == 2 && args[0] == "readlink") {
        auto shell = MakeHostShell();
        LinkSpec back;
        std::string err;
        if (!shell->ReadLink(fs::u8path(args[1]), back, err)) { std::printf("FAILED %s\n", err.c_str()); return 1; }
        std::printf("target=%s\nargs=%s\nworkdir=%s\nicon=%s,%d\ndescription=%s\n", PathText(back.target).c_str(), back.args.c_str(),
                    PathText(back.workDir).c_str(), PathText(back.icon).c_str(), back.iconIndex, back.description.c_str());
        return 0;
    }
    wchar_t tmp[MAX_PATH + 1];
    GetTempPathW(MAX_PATH + 1, tmp);
    g_tmp = fs::path(tmp) / ("okayinstall-probe-" + RandomTag());
    fs::create_directories(g_tmp);
    int rc = 0;
    if (!args.empty() && args[0] == "relaunch") {
        rc = ProbeRelaunch(args);
    } else if (!args.empty() && args[0] == "winhttp") {
        if (args.size() != 4) { std::printf("usage: winhttp <url> <sha256> <size>\n"); return 2; }
        ProbeWinHttp(args[1], args[2], std::strtoull(args[3].c_str(), nullptr, 10));
    } else {
        auto want = [&](const char* s) {
            if (args.empty()) return true;
            for (const std::string& a : args) if (a == s) return true;
            return false;
        };
        auto reg = MakeHostRegistry();
        auto shell = MakeHostShell();
        if (want("cmdline")) ProbeCmdline();
        if (want("registry")) ProbeRegistry(*reg);
        if (want("entry")) ProbeEntry(*reg);
        if (want("shortcut")) ProbeShortcut(*shell);
        if (want("steps")) ProbeSteps(*reg, *shell);
        if (want("elevation")) ProbeElevation();
        if (want("trust")) ProbeTrust();
        if (want("locks")) ProbeLocks();
        if (want("adopt")) ProbeAdopt(*reg);
        if (want("longpath")) ProbeLongPaths(*reg, *shell);
    }
    std::error_code ec;
    fs::remove_all(g_tmp, ec);
    std::printf("okayinstall_winprobe: %d passed, %d failed\n", g_pass, g_fail);
    return rc ? rc : g_fail;
}
