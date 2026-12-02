// okay-apk: builds, signs, installs, starts and debugs an OkaySpace Android game from the command line, with the official
// Android SDK and NDK tools (aapt2, aapt, zipalign, apksigner, keytool, adb, CMake + the NDK toolchain file). The editor's
// Build window runs the same plans (AndroidPackage.hpp). Our own code; the tools are the developer's own install
// (platform/android/tools/get_android_sdk.sh). Runs on Linux and Windows.
#include "AndroidChildRunner.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

using namespace okay::android;

namespace {

void Nap(unsigned ms) {   // no <thread> in a program built for Windows (CLAUDE.md rule 21a)
#if defined(_WIN32)
    Sleep(ms);
#else
    usleep(ms * 1000u);
#endif
}

int Usage() {
    std::printf(
        "okay-apk: build and run an OkaySpace game on Android\n\n"
        "  okay-apk check    --sdk DIR\n"
        "  okay-apk manifest [build options]           print AndroidManifest.xml\n"
        "  okay-apk build    --sdk DIR --export DIR --out GAME.apk [--work DIR] [build options]\n"
        "  okay-apk devices  --sdk DIR\n"
        "  okay-apk run      --sdk DIR --apk GAME.apk --package ID [--serial S] [--debug] [--abi ABI]   install, start, logcat\n"
        "  okay-apk stop     --sdk DIR --package ID [--serial S]\n"
        "  okay-apk logcat   --sdk DIR --package ID [--serial S]\n\n"
        "Build options: --package ID --label NAME --version 1.2.3 --version-code N --min-sdk 26 --target-sdk 34\n"
        "  --orientation landscape|portrait|sensorLandscape|sensorPortrait|any --permission NAME (repeat)\n"
        "  --abi arm64-v8a|x86_64 (repeat) --lib ABI=PATH (a prebuilt libokayplayer.so) --engine DIR (compile it from an engine checkout)\n"
        "  --icon PNG --debuggable --cmake PATH --java PATH --keytool PATH\n"
        "  --no-game (an app that ships no game, the OkaySpace app: the export's assets/ may be empty; with no --icon its icon is\n"
        "    the OkaySpace planet at every density, and <out>-store-icon-512.png is written for the store listing)\n"
        "  --release --keystore FILE --alias NAME [--store-pass-env VAR] [--key-pass-env VAR]\n"
        "    (release passwords are read from those environment variables, OKAY_ANDROID_KEYSTORE_PASSWORD and OKAY_ANDROID_KEY_PASSWORD by default)\n");
    return 2;
}

struct Args {
    std::vector<std::string> v;
    size_t i = 2;
    bool Next(std::string& k) { if (i >= v.size()) return false; k = v[i++]; return true; }
    bool Value(std::string& out) { if (i >= v.size()) return false; out = v[i++]; return true; }
};

int RunJob(std::vector<Step> steps) {
    ChildRunner runner;
    Job job(std::move(steps), runner);
    std::string last;
    while (job.Poll()) {
        const std::string log = job.TakeLog();
        if (!log.empty()) { std::fputs(log.c_str(), stdout); std::fflush(stdout); }
        if (!log.empty() || job.StepLabel() == last) continue;
        last = job.StepLabel();
    }
    std::fputs(job.TakeLog().c_str(), stdout);
    if (!job.Ok()) { std::fprintf(stderr, "okay-apk: %s\n", job.Error().c_str()); return 1; }
    return 0;
}

std::string PidOf(const SdkLayout& sdk, const std::string& serial, const std::string& pkg) {
    int code = 0;
    std::string out = RunToEnd(AdbPidof(sdk, serial, pkg), &code);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    const size_t sp = out.find(' ');
    if (sp != std::string::npos) out.resize(sp);
    for (char c : out) if (c < '0' || c > '9') return std::string();
    return code == 0 ? out : std::string();
}

int Logcat(const SdkLayout& sdk, const std::string& serial, const std::string& pkg) {
    std::string pid;
    for (int i = 0; i < 50 && pid.empty(); ++i) { pid = PidOf(sdk, serial, pkg); if (pid.empty()) Nap(100); }
    if (pid.empty()) std::printf("(the app is not running: showing the engine's log tag and crashes)\n");
    okaycli::Child c;
    std::string err;
    if (!c.Start(AdbLogcat(sdk, serial, pid), "", err)) { std::fprintf(stderr, "okay-apk: %s\n", err.c_str()); return 1; }
    std::string o, e;
    while (c.Poll(o, e)) {
        if (!o.empty() || !e.empty()) { std::fputs(o.c_str(), stdout); std::fputs(e.c_str(), stderr); std::fflush(stdout); o.clear(); e.clear(); }
        else Nap(50);
    }
    return c.ExitCode() == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return Usage();
    const std::string cmd = argv[1];
    Args a;
    a.v.assign(argv, argv + argc);
    BuildRequest r;
#if defined(_WIN32)
    r.sdk.host.windows = true;
#endif
    if (const char* s = std::getenv("ANDROID_SDK_ROOT")) r.sdk.root = s;
    r.abis.clear();
    std::string apk, serial, k, v;
    bool debug = false;
    while (a.Next(k)) {
        auto val = [&]() { if (!a.Value(v)) { std::fprintf(stderr, "okay-apk: %s needs a value\n", k.c_str()); std::exit(2); } return v; };
        if (k == "--sdk") r.sdk.root = val();
        else if (k == "--export") r.exportDir = val();
        else if (k == "--work") r.workDir = val();
        else if (k == "--out") r.outApk = val();
        else if (k == "--apk") apk = val();
        else if (k == "--serial") serial = val();
        else if (k == "--package") r.app.packageId = val();
        else if (k == "--label") r.app.label = val();
        else if (k == "--version") r.app.versionName = val();
        else if (k == "--version-code") r.app.versionCode = std::atoi(val().c_str());
        else if (k == "--min-sdk") r.app.minSdk = std::atoi(val().c_str());
        else if (k == "--target-sdk") r.app.targetSdk = std::atoi(val().c_str());
        else if (k == "--orientation") { if (!ParseOrientation(val(), r.app.orientation)) { std::fprintf(stderr, "okay-apk: unknown orientation %s\n", v.c_str()); return 2; } }
        else if (k == "--permission") r.app.permissions.push_back(val());
        else if (k == "--abi") { Abi abi; if (!ParseAbi(val(), abi)) { std::fprintf(stderr, "okay-apk: unknown ABI %s (arm64-v8a or x86_64)\n", v.c_str()); return 2; } r.abis.push_back(abi); }
        else if (k == "--lib") {
            const std::string s = val(); const size_t eq = s.find('='); Abi abi;
            if (eq == std::string::npos || !ParseAbi(s.substr(0, eq), abi)) { std::fprintf(stderr, "okay-apk: --lib wants ABI=PATH\n"); return 2; }
            r.prebuiltLibs.push_back({abi, s.substr(eq + 1)});
        }
        else if (k == "--engine") r.engineSource = val();
        else if (k == "--icon") r.iconPng = val();
        else if (k == "--debuggable") r.app.debuggable = true;
        else if (k == "--no-game") r.noGame = true;
        else if (k == "--debug") debug = true;
        else if (k == "--cmake") r.cmake = val();
        else if (k == "--java") r.sdk.java = val();
        else if (k == "--keytool") r.keytool = val();
        else if (k == "--release") r.signing.release = true;
        else if (k == "--keystore") r.signing.keystorePath = val();
        else if (k == "--alias") r.signing.keyAlias = val();
        else if (k == "--store-pass-env") r.signing.storePassEnv = val();
        else if (k == "--key-pass-env") r.signing.keyPassEnv = val();
        else { std::fprintf(stderr, "okay-apk: unknown option %s\n", k.c_str()); return Usage(); }
    }
    if (r.abis.empty()) r.abis.push_back(Abi::Arm64);

    if (cmd == "manifest") { std::fputs(ManifestXml(r.app).c_str(), stdout); return 0; }
    if (cmd == "check") {
        const auto miss = MissingTools(r.sdk, [](const std::string& p) { std::error_code ec; return std::filesystem::exists(std::filesystem::u8path(p), ec); });
        for (const std::string& m : miss) std::printf("%s\n", m.c_str());
        if (miss.empty()) std::printf("every Android tool the build needs is in %s\n", r.sdk.root.c_str());
        return miss.empty() ? 0 : 1;
    }
    if (cmd == "build") {
        if (r.workDir.empty() && !r.outApk.empty()) r.workDir = r.outApk + ".work";
        std::vector<std::string> problems;
        std::vector<Step> steps = PlanBuild(r, problems);
        if (!problems.empty()) { for (const auto& p : problems) std::fprintf(stderr, "okay-apk: %s\n", p.c_str()); return 1; }
        const int rc = RunJob(std::move(steps));
        if (rc == 0) {
            std::error_code ec;
            std::printf("APK: %s (%llu bytes)\n", r.outApk.c_str(), (unsigned long long)std::filesystem::file_size(std::filesystem::u8path(r.outApk), ec));
        }
        return rc;
    }
    if (cmd == "devices") {
        int code = 0;
        const auto devs = ParseDevices(RunToEnd(AdbDevices(r.sdk), &code));
        if (code != 0) { std::fprintf(stderr, "okay-apk: adb did not run (is %s there?)\n", r.sdk.Adb().c_str()); return 1; }
        for (const Device& d : devs) std::printf("%s\t%s\t%s%s\n", d.serial.c_str(), d.state.c_str(), d.model.c_str(), d.emulator ? " (emulator)" : "");
        if (devs.empty()) std::printf("no devices\n");
        return 0;
    }
    if (cmd == "run" || cmd == "stop" || cmd == "logcat") {
        if (r.app.packageId.empty()) { std::fprintf(stderr, "okay-apk: --package is needed\n"); return 2; }
        std::string why;
        const std::string dev = PickDevice(ParseDevices(RunToEnd(AdbDevices(r.sdk))), serial, why);
        if (dev.empty()) { std::fprintf(stderr, "okay-apk: %s\n", why.c_str()); return 1; }
        if (cmd == "stop") return RunJob({{"Stopping the app", AdbStop(r.sdk, dev, r.app.packageId), "", nullptr, false}});
        if (cmd == "run") {
            if (apk.empty()) { std::fprintf(stderr, "okay-apk: --apk is needed\n"); return 2; }
            if (RunJob(PlanDeploy(r.sdk, dev, r.app.packageId, apk, debug)) != 0) return 1;
            if (debug) for (const std::string& l : DebugSteps(r.sdk, dev, r.app.packageId, r.abis[0])) std::printf("%s\n", l.c_str());
        }
        return Logcat(r.sdk, dev, r.app.packageId);
    }
    return Usage();
}
