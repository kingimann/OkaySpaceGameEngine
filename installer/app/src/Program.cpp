// The installer program around the pages and the jobs (Program.hpp). Our own code; the Windows parts are the stage 2
// backend (installer/windows), written from Microsoft's documentation named in its headers.
#include "okayinstall/app/Program.hpp"

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <system_error>

#include "okayinstall/HardwareFacts.hpp"
#include "okayinstall/LongPath.hpp"   // PlainPath: the program's own path in the ordinary form (stage 8)
#include "okayinstall/sdk/Host.hpp"   // --sdks (stage 5)
#include "okayinstall/win/Elevation.hpp"
#include "okayinstall/win/Registry.hpp"
#include "okayinstall/win/Shortcuts.hpp"
#include "okayinstall/win/WindowsSteps.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>   // CommandLineToArgvW

#include "okayinstall/win/WinText.hpp"   // Utf8
#endif

#ifndef OKAY_INSTALLER_VERSION
#define OKAY_INSTALLER_VERSION "0.0.0"
#endif

namespace okayinstall::app {

ProgramState::ProgramState() = default;
ProgramState::~ProgramState() = default;

fs::path SelfExecutable(const char* argv0) {
    std::error_code ec;
#ifdef _WIN32
    (void)argv0;
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, &buf[0], DWORD(buf.size()));
    if (n > 0 && n < buf.size()) { buf.resize(n); return PlainPath(fs::path(buf)); }   // ordinary form: it goes into Apps & features
    return fs::path();
#else
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    if (!ec && !self.empty()) return self;
    return argv0 ? fs::absolute(argv0, ec) : fs::path();
#endif
}

std::vector<std::string> ProgramArguments(int argc, char** argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int n = 0;
    if (LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        for (int i = 1; i < n; ++i) out.push_back(win::detail::Utf8(w[i], std::wcslen(w[i])));
        LocalFree(w);
    }
#else
    for (int i = 1; i < argc; ++i) out.push_back(argv[i] ? argv[i] : "");
#endif
    return out;
}

std::vector<std::string> ShortcutTargets(const Manifest& m) {
    std::vector<std::string> out;
    for (const FileEntry& f : m.files) {
        if (f.path.find('/') != std::string::npos) continue;
        std::string low = f.path.size() >= 4 ? f.path.substr(f.path.size() - 4) : std::string();
        for (char& ch : low) if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
        if (low != ".exe") continue;
        if (m.product == "okayspace" && f.path != "OkaySpace.exe") continue;
        out.push_back(f.path);
        break;
    }
    return out;
}

namespace {

#ifdef OKAY_INSTALLER_TEST_HOOKS
// Tests only (never in a release: CMake defines this for the Linux test build alone). OKAY_INSTALLER_FAULT="crash:<point>"
// or "fail:<point>" makes the core crash or fail at that point of the journal (Transaction.hpp FaultHook), so the
// end-to-end test can stop the program as a power cut would and start it again.
FaultHook TestFault() {
    const char* v = std::getenv("OKAY_INSTALLER_FAULT");
    if (!v || !*v) return {};
    const std::string s = v;
    const std::size_t c = s.find(':');
    if (c == std::string::npos) return {};
    const Fault kind = s.substr(0, c) == "crash" ? Fault::Crash : Fault::Fail;
    const std::string point = s.substr(c + 1);
    return [kind, point](const std::string& p) { return p == point ? kind : Fault::None; };
}
#endif

void Out(const std::string& line) { std::printf("%s\n", line.c_str()); std::fflush(stdout); }
void Err(const std::string& line) { std::fprintf(stderr, "%s\n", line.c_str()); std::fflush(stderr); }

}  // namespace

bool PrepareProgram(const std::vector<std::string>& args, const fs::path& selfExe, ProgramState& st, std::string& err) {
    st.args = args;
    st.platform = MakeHostPlatform();
    if (!st.platform) { err = "no platform backend"; return false; }
    if (!ParseArgs(args, st.options, err)) return false;   // (the platform is there: main tells a usage error by it)
    st.elevated = st.platform->IsElevated();
    Environment& env = st.env;
    env.platform = st.platform.get();
    env.facts = ProbeSystemFacts();
#ifdef _WIN32
    env.requirements.osFamily = "Windows";   // OkaySpace needs Windows 10 or later, 64-bit (an unknown fact never blocks)
    env.requirements.minMajor = 10;
    env.requirements.needs64 = true;
#endif
    env.selfExe = selfExe;
    env.logFolder = DefaultLogFolder(*st.platform);
#ifdef OKAY_INSTALLER_TEST_HOOKS
    env.fault = TestFault();
    if (const char* d = std::getenv("OKAY_INSTALLER_RETRY_MS")) env.downloadOptions.baseDelayMs = std::atoi(d);
#endif

    // The source: --payload, --source-url, a payload appended to this program, or one next to it.
    FindSourceInput in;
    in.options = st.options;
    in.selfExe = selfExe;
    in.fetchText = FetchTextHttp;
    if (!FindSource(in, st.source, st.sourceError)) {
        st.source = Source();
        if (st.sourceError.empty()) st.sourceError = "the installer's files could not be read";
    }
    if (st.source.kind == SourceKind::Embedded) env.selfBytes = st.source.container.Start();
    // An online installer (a container with only the branding) keeps its program part for the maintenance copy too.
    if (st.source.kind == SourceKind::Online && st.source.brand.has && !selfExe.empty()) {
        Container probe;
        std::string why;
        if (probe.Open(selfExe, why)) env.selfBytes = probe.Start();
    }
    if (st.source.brand.has) {   // the game's look stays with the maintenance copy (Modify / Uninstall from Apps & features)
        const LoadedBranding& b = st.source.brand;
        env.maintenanceFiles.emplace_back(kBrandingName, WriteBranding(b.branding));
        if (!b.logoPng.empty()) env.maintenanceFiles.emplace_back(kBrandLogoName, std::string(b.logoPng.begin(), b.logoPng.end()));
        if (!b.backgroundPng.empty()) env.maintenanceFiles.emplace_back(kBrandBackgroundName, std::string(b.backgroundPng.begin(), b.backgroundPng.end()));
    }
    // A game's branding may choose "for everyone" as the default; --scope still wins.
    if (st.source.brand.has && st.source.brand.branding.scopeSet && !st.options.scopeGiven) st.options.scope = st.source.brand.branding.scope;

#ifdef _WIN32
    st.registry = win::MakeHostRegistry();
    st.shell = win::MakeHostShell();
    st.windows.reset(new win::WindowsSetup());
    win::WindowsSetup& ws = *st.windows;
    ws.registry = st.registry.get();
    ws.shell = st.shell.get();
    ws.folders = win::HostShellFolders();
    ws.publisher = "OkaySpace";
    const Branding* brand = st.source.brand.has ? &st.source.brand.branding : nullptr;
    if (brand && !brand->publisher.empty()) ws.publisher = brand->publisher;
    if (brand && !brand->shortcuts.empty()) {
        for (const BrandShortcut& b : brand->shortcuts) {   // the game's own shortcuts (the developer's list)
            win::ShortcutWish w;
            w.name = b.name;
            w.target = b.target;
            w.description = brand->productName;
            w.startMenu = b.startMenu;
            w.desktop = b.desktop;
            ws.shortcuts.push_back(w);
            if (ws.iconRel.empty()) ws.iconRel = b.target;
        }
    } else if (st.source.Has()) {
        for (const std::string& t : ShortcutTargets(st.source.manifest)) {
            win::ShortcutWish w;
            w.name = st.source.manifest.displayName;
            w.target = t;
            w.description = st.source.manifest.displayName;
            w.startMenu = true;
            w.desktop = true;
            ws.shortcuts.push_back(w);
            ws.iconRel = t;
        }
    }
    win::WindowsSetup* wsp = st.windows.get();
    env.attachPlatformSteps = [wsp](Context& ctx, const fs::path& maint, bool startMenu, bool desktop, bool sideBySide) {
        wsp->installerExe = maint;
        wsp->shortcutOptions.startMenu = startMenu;
        wsp->shortcutOptions.desktop = desktop;
        wsp->shortcutOptions.sideBySide = sideBySide;
        wsp->sideBySide = sideBySide;
        win::AttachWindowsSteps(ctx, *wsp);
    };
#endif
    SweepMaintenancePrograms(env);
    return true;
}

int RelaunchElevatedIfNeeded(const ProgramState& st, const Options& o) {
#ifdef _WIN32
    win::ElevationInput ei;
    ei.scope = o.scope;
    ei.elevated = st.elevated;
    ei.isElevatedCopy = st.options.elevatedCopy;
    const win::ElevationDecision d = win::DecideElevation(ei);
    if (d.action == win::ElevationAction::RunHere) return -1;
    if (d.action == win::ElevationAction::Refuse) { Err(d.reason); return kExitElevation; }
    Options q = o;
    q.quiet = true;   // the elevated copy shows no window of its own; this one shows the progress and the result
    const win::RelaunchResult r = win::RelaunchElevated(PathText(st.env.selfExe), win::ElevatedArgs(ToArgs(q)));
    if (r.declined || !r.started) { Err(r.error.empty() ? "administrator rights were not given" : r.error); return kExitElevation; }
    return int(r.exitCode);
#else
    (void)st;
    (void)o;
    return -1;
#endif
}

sdk::Report CheckDevelopmentTools(const fs::path& userData, unsigned targets) {
    const std::unique_ptr<sdk::HostView> host = sdk::MakeHostView(userData);
    return sdk::MakeStandardRegistry(host->view).Check(targets);
}

std::string SdksText(const ProgramState& st, const Options& o) {
    const fs::path userData = st.platform->Paths().userData;
    const unsigned targets = o.sdkTargets ? o.sdkTargets : sdk::LoadTargets(userData);
    const sdk::Report r = CheckDevelopmentTools(userData, targets);
    if (o.json) {
        std::string j = sdk::ReportJson(r);
        while (!j.empty() && j.back() == '\n') j.pop_back();
        return j;
    }
    std::string t = sdk::ReportText(r, o.details);
    if (!o.sdkTargets)
        t += "(The targets are the ones chosen on the Development tools page, Windows when none were chosen; --targets changes them for one run.)\n";
    while (!t.empty() && t.back() == '\n') t.pop_back();
    return t;
}

JobRequest JobFromOptions(const Options& o) {
    JobRequest j;
    j.action = o.action;
    j.recover = o.recover;
    j.root = o.dir.empty() ? fs::path() : fs::u8path(o.dir);
    j.scope = o.scope;
    j.componentsGiven = o.componentsGiven;
    j.components = o.components;
    j.startMenu = o.startMenu;
    j.desktop = o.desktop;
    j.sideBySide = o.sideBySide;
    j.logFile = o.log.empty() ? fs::path() : fs::u8path(o.log);
    j.setAsideJournal = o.setAsideJournal && o.action == Action::Repair;
    return j;
}

int RunUnattended(ProgramState& st) {
#ifdef _WIN32
    // A GUI program (WIN32_EXECUTABLE) started from a console has no standard handles: print to that console (Microsoft:
    // AttachConsole, GetStdHandle). Output that was redirected (a file, a pipe) has a handle and is left as it is.
    const HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if ((h == nullptr || h == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        std::freopen("CONOUT$", "w", stdout);
        std::freopen("CONOUT$", "w", stderr);
    }
#endif
    const Options& o = st.options;
    if (o.help) { Out(UsageText()); return kExitOk; }
    if (o.version) { Out(std::string("OkayInstaller ") + OKAY_INSTALLER_VERSION); return kExitOk; }
    if (o.action == Action::List) {
        const std::vector<Installation> all = DetectInstalls(st.env);
        if (all.empty()) Out("No installs found.");
        for (const Installation& in : all)
            Out(in.entry.product + " " + in.entry.version + " " + ScopeName(in.entry.scope) + " " + InstallStateName(in.state) + " " +
                PathText(in.entry.root));
        return kExitOk;
    }
    if (o.action == Action::Sdks) { Out(SdksText(st, o)); return kExitOk; }
    const bool needsSource = o.action == Action::Install || o.action == Action::Modify || o.action == Action::Update;
    if (!st.sourceError.empty()) {
        Err("The installer's files: " + st.sourceError);
        if (needsSource) return kExitSource;
    }
    if (needsSource && !st.source.Has()) {
        Err("This installer has no files to install from (use --payload or --source-url).");
        return kExitSource;
    }
    if (o.action == Action::Install && !o.acceptLicence) {
        Err("Installing needs the licence accepted: add --accept-licence (read it with the window, or in LICENCE.txt).");
        return kExitLicence;
    }
    if (st.source.Has()) {
        Out("Source: " + std::string(SourceKindName(st.source.kind)) + " " + st.source.where + " (" + st.source.manifest.displayName +
            " " + st.source.manifest.version + ")");
        if (st.source.brand.has) {
            const Branding& b = st.source.brand.branding;
            Out("Branding: " + b.productName + (b.publisher.empty() ? "" : " by " + b.publisher) + (b.logo.empty() ? "" : ", logo") +
                (b.background.empty() ? "" : ", background"));
        }
        if (!st.source.brand.problem.empty()) Out("Branding refused (the plain look is used): " + st.source.brand.problem);
        if (!st.source.note.empty()) Out(st.source.note);
    }
    if (o.scope == Scope::AllUsers) {
        const int code = RelaunchElevatedIfNeeded(st, o);
        if (code >= 0) {
            Out(std::string("The installer with administrator rights ended: ") + ExitCodeText(code));
            return code;
        }
    }
    Session session(st.env, st.source.Has() ? &st.source : nullptr);
    const JobResult r = session.Run(JobFromOptions(o));
    if (r.outcome == Outcome::Crashed) {
#ifdef OKAY_INSTALLER_TEST_HOOKS
        std::fflush(nullptr);
        std::_Exit(99);   // as a power cut: no clean-up of any kind
#endif
    }
    (r.ok() ? Out : Err)(r.message);
    for (const std::string& b : r.bad) Out("  missing or changed: " + b);
    for (std::size_t i = 0; i < r.kept.size() && i < 20; ++i) Out("  kept: " + r.kept[i]);
    if (!r.logFile.empty()) Out("Log: " + PathText(r.logFile));
    return r.exitCode;
}

}  // namespace okayinstall::app
