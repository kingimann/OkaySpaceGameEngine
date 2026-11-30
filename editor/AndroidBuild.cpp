// The editor's Android build (AndroidBuild.hpp). Our own code over platform/android's plans and okaycli::Child.
#include "AndroidBuild.hpp"
#include "../platform/android/AndroidChildRunner.hpp"
#include "ConsolePanel.hpp"   // ConsoleLog
#include "AppRestart.hpp"     // okay::restart::CurrentExecutable
#include "okay/Core/BuildPipeline.hpp"   // FileSafeName
#include <cstdlib>
#include <filesystem>
#include <memory>

namespace oked::andr {
namespace {
namespace oa = okay::android;
namespace fs = std::filesystem;

#if defined(_WIN32)
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif

bool Exists(const std::string& p) { std::error_code ec; return !p.empty() && fs::exists(fs::u8path(p), ec); }
const char* Env(const char* n) { const char* v = std::getenv(n); return v && *v ? v : nullptr; }

State g_state;
std::unique_ptr<oa::ChildRunner> g_runner;
std::unique_ptr<oa::Job> g_job;
std::unique_ptr<okaycli::Child> g_logcat;
std::string g_pending;          // a partial log line
struct After { Then then = Then::Nothing; oa::SdkLayout sdk; std::string serial, pkg, apk; oa::Abi abi = oa::Abi::Arm64; int stage = 0; } g_after;

void AddLine(const std::string& line, bool toConsole = true) {
    g_state.log.push_back(line);
    if (g_state.log.size() > 2000) g_state.log.erase(g_state.log.begin(), g_state.log.begin() + 500);
    if (toConsole) {
        const bool bad = line.rfind("FAILED", 0) == 0 || line.find(" E ") != std::string::npos || line.find("error") != std::string::npos;
        ConsoleLog("[android] " + line, bad ? 2 : 0);
    }
}
void AddText(const std::string& text, bool toConsole = true) {
    g_pending += text;
    size_t nl;
    while ((nl = g_pending.find('\n')) != std::string::npos) {
        std::string l = g_pending.substr(0, nl);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        AddLine(l, toConsole);
        g_pending.erase(0, nl + 1);
    }
}

oa::SdkLayout LayoutFor(const BuildSettings& b) {
    oa::SdkLayout s;
    s.root = Tools(b, Home()).root;
    s.host.windows = kWindows;
    if (const char* jh = Env("JAVA_HOME")) s.java = oa::JoinPath(oa::JoinPath(jh, "bin"), kWindows ? "java.exe" : "java");
    return s;
}

std::string PidOf(const oa::SdkLayout& sdk, const std::string& serial, const std::string& pkg) {
    int code = 0;
    std::string out = oa::RunToEnd(oa::AdbPidof(sdk, serial, pkg), &code);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    if (code != 0 || out.empty() || out.find_first_not_of("0123456789 ") != std::string::npos) return std::string();
    return out.substr(0, out.find(' '));
}

void StartLogcat() {
    const std::string pid = PidOf(g_after.sdk, g_after.serial, g_after.pkg);
    g_logcat.reset(new okaycli::Child());
    std::string err;
    if (!g_logcat->Start(oa::AdbLogcat(g_after.sdk, g_after.serial, pid), "", err)) { AddLine("could not start logcat: " + err); g_logcat.reset(); return; }
    g_state.logcat = true;
    AddLine(pid.empty() ? "== The game's log (it is not running yet: the engine's log tag and crashes)" : "== The game's log (logcat, process " + pid + ")");
}

} // namespace

std::string Home() {
    if (kWindows) { if (const char* u = Env("USERPROFILE")) return u; }
    if (const char* h = Env("HOME")) return h;
    return std::string();
}

std::string EditorDir() {
    const std::string self = okay::restart::Utf8(okay::restart::CurrentExecutable());
    return fs::u8path(self).parent_path().u8string();
}

std::string EngineSource() {
    if (const char* e = Env("OKAY_ENGINE_SOURCE")) return e;
#if defined(OKAY_SOURCE_DIR)
    if (Exists(std::string(OKAY_SOURCE_DIR) + "/platform/android/CMakeLists.txt")) return OKAY_SOURCE_DIR;
#endif
    return std::string();
}

ToolsStatus Tools(const BuildSettings& b, const std::string& home) {
    ToolsInput in;
    in.projectSdk = b.androidSdk;
    if (const char* v = Env("ANDROID_SDK_ROOT")) in.envSdkRoot = v;
    if (const char* v = Env("ANDROID_HOME")) in.envAndroidHome = v;
    in.home = home;
    in.windows = kWindows;
    return FindTools(in, Exists);
}

bool StartGetTools(bool accepted, std::string& err) {
    if (g_state.running) { err = "an Android job is already running"; return false; }
    // The script ships beside the editor (tools/) and lives in the engine checkout (platform/android/tools/).
    std::string dir = oa::JoinPath(EditorDir(), "tools");
    if (!Exists(oa::JoinPath(dir, kWindows ? "get_android_sdk.ps1" : "get_android_sdk.sh")) && !EngineSource().empty())
        dir = oa::JoinPath(EngineSource(), "platform/android/tools");
    if (!Exists(oa::JoinPath(dir, kWindows ? "get_android_sdk.ps1" : "get_android_sdk.sh"))) {
        err = "the download script (get_android_sdk) was not found beside the editor";
        return false;
    }
    std::vector<oa::Step> steps;
    steps.push_back({"Downloading the Android SDK and NDK from Google (about 2.5 GB unpacked)", GetToolsCommand(dir, DefaultSdkCache(Home()), kWindows, accepted), "", nullptr, false});
    g_runner.reset(new oa::ChildRunner());
    g_job.reset(new oa::Job(std::move(steps), *g_runner));
    g_after = After();
    g_state.running = true; g_state.lastError.clear(); g_state.debugSteps.clear();
    AddLine("== Get the Android tools");
    return true;
}

bool StartBuild(const StartRequest& r, std::string& err) {
    if (g_state.running) { err = "an Android build is already running"; return false; }
    oa::BuildRequest br;
    br.app = AppSettingsFrom(r.settings, r.mobile, r.productName);
    br.signing = SigningFrom(r.mobile, r.home);
    br.sdk = LayoutFor(r.settings);
    br.exportDir = r.exportDir;
    br.workDir = oa::JoinPath(r.exportDir, "android-build");
    br.outApk = oa::JoinPath(r.exportDir, okay::buildpipe::FileSafeName(r.productName, "Game") + ".apk");
    br.abis = AbisFrom(r.settings);
    br.prebuiltLibs = PrebuiltLibs(r.editorDir, br.abis);
    br.engineSource = EngineSource();
    br.keytool = Env("JAVA_HOME") ? oa::JoinPath(oa::JoinPath(Env("JAVA_HOME"), "bin"), kWindows ? "keytool.exe" : "keytool") : "keytool";
    if (const std::string icon = IconFrom(r.settings, r.mobile); !icon.empty() && Exists(icon)) br.iconPng = icon;
    std::vector<std::string> problems;
    std::vector<oa::Step> steps = oa::PlanBuild(br, problems);
    if (!problems.empty()) { err = problems.front(); for (const std::string& p : problems) AddLine("cannot build: " + p); return false; }
    g_after = After();
    g_after.then = r.then; g_after.sdk = br.sdk; g_after.pkg = br.app.packageId; g_after.apk = br.outApk; g_after.abi = br.abis.front();
    if (r.then != Then::Nothing) {
        std::string why;
        g_after.serial = oa::PickDevice(oa::ParseDevices(oa::RunToEnd(oa::AdbDevices(br.sdk))), r.settings.androidDevice, why);
        if (g_after.serial.empty()) { err = why; AddLine("cannot run: " + why); return false; }
    }
    if (g_logcat) { g_logcat->Stop(); g_logcat.reset(); g_state.logcat = false; }
    g_runner.reset(new oa::ChildRunner());
    g_job.reset(new oa::Job(std::move(steps), *g_runner));
    g_state.running = true; g_state.lastError.clear(); g_state.apk.clear(); g_state.debugSteps.clear();
    AddLine("== Android build: " + br.outApk);
    return true;
}

std::vector<oa::Device> ListDevices(const BuildSettings& b) {
    const oa::SdkLayout s = LayoutFor(b);
    if (s.root.empty()) return {};
    return oa::ParseDevices(oa::RunToEnd(oa::AdbDevices(s)));
}

void Tick() {
    if (g_job) {
        for (int i = 0; i < 8 && g_job->Poll(); ++i) {}   // a few steps of progress per frame, never a wait
        AddText(g_job->TakeLog());
        g_state.step = g_job->StepLabel();
        g_state.progress = g_job->Progress();
        if (g_job->Done()) {
            const bool ok = g_job->Ok();
            const std::string error = g_job->Error();
            g_job.reset();
            if (!ok) {
                g_state.running = false; g_state.lastOk = false; g_state.lastError = error;
                if (!g_pending.empty()) AddText("\n");
            } else if (g_after.stage == 0 && g_after.then != Then::Nothing) {
                g_state.apk = g_after.apk;
                g_after.stage = 1;
                g_job.reset(new oa::Job(oa::PlanDeploy(g_after.sdk, g_after.serial, g_after.pkg, g_after.apk, g_after.then == Then::Debug), *g_runner));
            } else {
                if (g_after.stage == 0 && !g_after.apk.empty()) g_state.apk = g_after.apk;
                g_state.running = false; g_state.lastOk = true;
                if (g_after.then == Then::Debug) {
                    g_state.debugSteps = oa::DebugSteps(g_after.sdk, g_after.serial, g_after.pkg, g_after.abi);
                    for (const std::string& l : g_state.debugSteps) AddLine(l);
                }
                if (g_after.then != Then::Nothing) StartLogcat();
            }
        }
    }
    if (g_logcat) {
        std::string o, e;
        const bool more = g_logcat->Poll(o, e);
        AddText(o + e);
        if (!more) { g_logcat.reset(); g_state.logcat = false; AddLine("== logcat ended"); }
    }
}

void Stop() {
    if (g_job) { g_job->Cancel(); AddText(g_job->TakeLog()); g_job.reset(); }
    if (g_logcat) { g_logcat->Stop(); g_logcat.reset(); }
    g_state.running = false; g_state.logcat = false;
    if (g_state.lastError.empty()) g_state.lastError = "stopped";
}

const State& Current() { return g_state; }

} // namespace oked::andr
