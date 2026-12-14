#pragma once
// The whole Android build as a list of steps: compile the player library per ABI (CMake with the NDK's toolchain file),
// stage the APK (manifest, the asset index, lib/<abi>/), aapt2 link, aapt add the libraries, zipalign, make the debug
// keystore when missing, apksigner sign and verify. PlanBuild is pure (the tests check every command); RunJob runs the
// steps through a ProcessRunner, one at a time, without blocking (the editor calls Poll once a frame; okay-apk loops).
//
// This is the API the Build window calls (editor/BuildGame.cpp, target 2):
//   okay::android::BuildRequest r = ...;          // settings, signing, SDK root, export folder, ABIs, engine source or prebuilt libs
//   std::vector<std::string> problems;
//   okay::android::Job job(okay::android::PlanBuild(r, problems), runner);
//   while (job.Poll()) { show job.Progress(), job.StepLabel(), job.TakeLog(); }
//   job.Ok() / job.Error()
// Written by us; the tools' command lines are from Google's documentation (see AndroidCommands.hpp).
#include "AndroidAssets.hpp"
#include "AndroidCommands.hpp"
#include "AndroidManifest.hpp"
#include "AndroidSigning.hpp"
#include "okay/Core/FileCopy.hpp"   // okay::CopyFileOver: copy over a file left by an earlier build (MinGW-safe)
#include "../../shared/AppIcon.hpp"   // okay::AppIconPng: the OkaySpace app logo, drawn at each launcher icon size
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

namespace okay::android {

struct BuildRequest {
    AppSettings app;
    SigningConfig signing;
    SdkLayout sdk;
    std::string exportDir;        // holds assets/ (game.okayscene, game.okayconfig, the game's files)
    bool noGame = false;          // an app that ships no game (the OkaySpace app, okay-android-app): assets/ may be empty
    std::string workDir;          // scratch: stage/, obj/, build-<abi>/
    std::string outApk;           // the finished, signed APK
    std::vector<Abi> abis{Abi::Arm64};
    /// Where the player library comes from, per ABI: a prebuilt lib<libName>.so (shipped with the editor) wins; else it
    /// is compiled from `engineSource` (an engine checkout) with CMake and the NDK.
    std::vector<std::pair<Abi, std::string>> prebuiltLibs;
    std::string engineSource;
    std::string cmake = "cmake";   // CMake on PATH by default (the SDK's own cmake package also works)
    std::string ninja;             // "" = CMake finds it (Ninja is required by the NDK toolchain for speed, not correctness)
    std::string keytool = "keytool";
    std::string iconPng;           // optional launcher icon (PNG); with none, the OkaySpace app (noGame) gets its logo
    int jobs = 2;
};

struct Step {
    std::string label;             // plain words for the progress line
    Command cmd;                   // run this (empty: `internal` instead)
    std::string cwd;
    std::function<bool(std::string& err)> internal;
    bool optional = false;         // a failure is logged, the build goes on
};

inline std::string LibFileName(const AppSettings& a) { return "lib" + a.libName + ".so"; }

/// The OkaySpace app's launcher icon sizes, one per screen density folder (Android's mdpi 1x .. xxxhdpi 4x of 48 dp).
struct LauncherIcon { const char* dir; int px; };
inline const std::vector<LauncherIcon>& LauncherIcons() {
    static const std::vector<LauncherIcon> v = {{"mipmap-mdpi", 48}, {"mipmap-hdpi", 72}, {"mipmap-xhdpi", 96},
                                                {"mipmap-xxhdpi", 144}, {"mipmap-xxxhdpi", 192}};
    return v;
}
/// The 512 px store listing icon (Google Play asks for one, uploaded by hand; it is not part of the APK), written next to the
/// APK: <name>-store-icon-512.png.
constexpr int kStoreIconPx = 512;
inline std::string StoreIconPath(const std::string& outApk) {
    std::string base = outApk;
    if (base.size() > 4 && base.compare(base.size() - 4, 4, ".apk") == 0) base.resize(base.size() - 4);
    return base + "-store-icon-512.png";
}

/// Every file under `dir` (relative path, size), sorted, for the asset index.
inline std::vector<std::pair<std::string, uint64_t>> ListFiles(const std::string& dir) {
    namespace fs = std::filesystem;
    std::vector<std::pair<std::string, uint64_t>> out;
    std::error_code ec;
    if (!fs::is_directory(fs::u8path(dir), ec)) return out;
    for (fs::recursive_directory_iterator it(fs::u8path(dir), ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string rel = fs::relative(it->path(), fs::u8path(dir), ec).generic_u8string();
        if (rel == kAssetIndexName) continue;
        out.push_back({rel, (uint64_t)it->file_size(ec)});
    }
    std::sort(out.begin(), out.end());
    return out;
}

/// The CMake configure and build commands for one ABI's player library (engine checkout -> build-<abi>/).
inline std::vector<Command> CompileCommands(const BuildRequest& r, Abi abi) {
    const std::string bdir = JoinPath(r.workDir, std::string("build-") + AbiName(abi));
    Command conf{r.cmake, "-S", r.engineSource, "-B", bdir, "-G", "Ninja",
                 "-DCMAKE_TOOLCHAIN_FILE=" + r.sdk.NdkToolchainFile(), std::string("-DANDROID_ABI=") + AbiName(abi),
                 "-DANDROID_PLATFORM=android-" + std::to_string(r.app.minSdk), "-DCMAKE_BUILD_TYPE=" + std::string(r.app.debuggable ? "RelWithDebInfo" : "Release"),
                 "-DOKAY_BUILD_ANDROID=ON"};
    if (!r.ninja.empty()) conf.push_back("-DCMAKE_MAKE_PROGRAM=" + r.ninja);
    Command build{r.cmake, "--build", bdir, "--target", "okay-android-player", "-j", std::to_string(r.jobs < 1 ? 1 : r.jobs)};
    return {conf, build};
}
inline std::string CompiledLib(const BuildRequest& r, Abi abi) {
    return JoinPath(JoinPath(JoinPath(r.workDir, std::string("build-") + AbiName(abi)), "platform/android"), LibFileName(r.app));
}

inline bool WriteText(const std::string& path, const std::string& text, std::string& err) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::u8path(path).parent_path(), ec);
    std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
    f << text;
    f.flush();
    if (!f) { err = "could not write " + path; return false; }
    return true;
}

/// The steps. `problems` gets everything that stops the build before it starts (settings, signing, missing tools);
/// the plan is empty then.
template <class FileExists>
std::vector<Step> PlanBuild(const BuildRequest& r, std::vector<std::string>& problems, FileExists exists) {
    namespace fs = std::filesystem;
    std::vector<Step> steps;
    for (const std::string& p : CheckSettings(r.app)) problems.push_back(p);
    for (const std::string& p : MissingTools(r.sdk, exists)) problems.push_back(p);
    if (!r.noGame && !exists(JoinPath(JoinPath(r.exportDir, "assets"), "game.okayscene")) && !exists(JoinPath(JoinPath(r.exportDir, "assets"), "game.okayconfig")))
        problems.push_back("the export folder has no assets/game.okayscene: export the game's data first");
    if (r.abis.empty()) problems.push_back("choose at least one ABI (arm64-v8a for phones, x86_64 for emulators)");
    if (r.workDir.empty() || r.outApk.empty()) problems.push_back("no build folder or APK path was given");
    for (const std::string& p : CheckSigning(r.signing, [](const char* n) { return std::getenv(n); }, exists)) problems.push_back(p);
    std::vector<std::pair<Abi, std::string>> libs;
    for (Abi abi : r.abis) {
        std::string pre;
        for (const auto& pl : r.prebuiltLibs) if (pl.first == abi && exists(pl.second)) pre = pl.second;
        if (!pre.empty()) { libs.push_back({abi, pre}); continue; }
        if (r.engineSource.empty() || !exists(JoinPath(r.engineSource, "CMakeLists.txt"))) {
            problems.push_back(std::string("no player library for ") + AbiName(abi) + ": this editor has no prebuilt one and no engine source folder is set");
            continue;
        }
        const std::vector<Command> cc = CompileCommands(r, abi);
        steps.push_back({std::string("Configuring the engine for ") + AbiName(abi), cc[0], "", nullptr, false});
        steps.push_back({std::string("Compiling the player library for ") + AbiName(abi) + " (the first build takes a while)", cc[1], "", nullptr, false});
        libs.push_back({abi, CompiledLib(r, abi)});
    }
    if (!problems.empty()) return {};

    const std::string stage = JoinPath(r.workDir, "stage");
    const std::string assets = JoinPath(r.exportDir, "assets");
    const std::string manifest = JoinPath(stage, "AndroidManifest.xml");
    const std::string unsignedApk = JoinPath(r.workDir, "unsigned.apk");
    const std::string alignedApk = JoinPath(r.workDir, "aligned.apk");
    AppSettings app = r.app;
    std::string compiledIcon;
    if (!r.iconPng.empty()) {
        app.iconResource = "@mipmap/ic_launcher";
        const std::string resDir = JoinPath(stage, "res/mipmap-xxxhdpi");
        const std::string resPng = JoinPath(resDir, "ic_launcher.png");
        const std::string flatDir = JoinPath(r.workDir, "res-flat");
        const std::string icon = r.iconPng;
        steps.push_back({"Copying the launcher icon", {}, "", [icon, resPng, flatDir](std::string& err) {
            std::error_code ec;
            fs::create_directories(fs::u8path(resPng).parent_path(), ec);
            fs::create_directories(fs::u8path(flatDir), ec);
            okay::CopyFileOver(fs::u8path(icon), fs::u8path(resPng), ec);
            if (ec) { err = "could not copy the icon " + icon + ": " + ec.message(); return false; }
            return true; }, false});
        steps.push_back({"Compiling the launcher icon", Aapt2Compile(r.sdk, resPng, flatDir), "", nullptr, false});
        compiledIcon = JoinPath(flatDir, "mipmap-xxxhdpi_ic_launcher.png.flat");
    } else if (r.noGame) {
        // The OkaySpace app: its logo drawn at every density (rounded tile, see-through corners) and the opaque store icon;
        // one aapt2 compile of the whole res/ folder into a zip of compiled resources that the link step takes.
        app.iconResource = "@mipmap/ic_launcher";
        const std::string resDir = JoinPath(stage, "res");
        const std::string storeIcon = StoreIconPath(r.outApk);
        steps.push_back({"Drawing the app's launcher icons", {}, "", [resDir, storeIcon](std::string& err) {
            for (const LauncherIcon& ic : LauncherIcons())   // WriteText makes the folders
                if (!WriteText(JoinPath(JoinPath(resDir, ic.dir), "ic_launcher.png"), AppIconPng(ic.px, false), err)) return false;
            return WriteText(storeIcon, AppIconPng(kStoreIconPx, true), err); }, false});
        compiledIcon = JoinPath(r.workDir, "res-icons.zip");
        steps.push_back({"Compiling the launcher icons", Aapt2CompileDir(r.sdk, resDir, compiledIcon), "", nullptr, false});
    }
    const int vcode = EffectiveVersionCode(app);
    steps.push_back({"Writing AndroidManifest.xml and the asset index", {}, "", [app, manifest, assets, vcode](std::string& err) {
        if (!WriteText(manifest, ManifestXml(app), err)) return false;
        int refused = 0;
        const std::string idx = AssetIndexText(ListFiles(assets), vcode, &refused);
        if (refused > 0) { err = std::to_string(refused) + " file name(s) in the export cannot go into an APK (\"..\" or control characters)"; return false; }
        return WriteText(JoinPath(assets, kAssetIndexName), idx, err); }, false});
    std::vector<std::string> libRel;
    for (const auto& l : libs) {
        const std::string rel = std::string("lib/") + AbiName(l.first) + "/" + LibFileName(app);
        libRel.push_back(rel);
        const std::string src = l.second, dst = JoinPath(stage, rel);
        const bool strip = exists(r.sdk.Strip());
        steps.push_back({std::string("Staging the ") + AbiName(l.first) + " library", {}, "", [src, dst, strip](std::string& err) {
            std::error_code ec;
            fs::create_directories(fs::u8path(dst).parent_path(), ec);
            if (strip) return true;   // llvm-strip writes it (next step)
            okay::CopyFileOver(fs::u8path(src), fs::u8path(dst), ec);
            if (ec) { err = "could not copy " + src + ": " + ec.message(); return false; }
            return true; }, false});
        if (strip) steps.push_back({std::string("Taking the debug information out of the ") + AbiName(l.first) + " library (llvm-strip)",
                                    {r.sdk.Strip(), "--strip-debug", "-o", dst, src}, "", nullptr, false});
    }
    steps.push_back({"Linking the manifest and the game's files (aapt2)", Aapt2Link(r.sdk, manifest, assets, unsignedApk, app.minSdk, app.targetSdk, vcode, app.versionName, compiledIcon), "", nullptr, false});
    // aapt (v1, same build-tools) adds files under their path relative to the working folder: lib/<abi>/lib<name>.so.
    Command add{JoinPath(r.sdk.BuildTools(), r.sdk.host.windows ? "aapt.exe" : "aapt"), "add", unsignedApk};
    for (const std::string& rel : libRel) add.push_back(rel);
    steps.push_back({"Adding the native libraries", add, stage, nullptr, false});
    steps.push_back({"Aligning the APK (zipalign)", ZipalignApk(r.sdk, unsignedApk, alignedApk), "", nullptr, false});
    SigningConfig sc = r.signing;
    if (!sc.release) {
        if (sc.keystorePath.empty()) sc.keystorePath = JoinPath(r.workDir, "debug.keystore");
        if (!exists(sc.keystorePath)) {
            const std::string ks = sc.keystorePath;
            steps.push_back({"Making the debug keystore", {}, "", [ks](std::string&) {
                std::error_code ec; fs::create_directories(fs::u8path(ks).parent_path(), ec); return true; }, false});
            steps.push_back({"Making the debug keystore (keytool)", KeytoolDebugKeystore(r.keytool, ks), "", nullptr, false});
        }
    }
    steps.push_back({sc.release ? "Signing with your release key (apksigner)" : "Signing with the debug key (apksigner)", ApksignerSign(r.sdk, sc, alignedApk, r.outApk), "", nullptr, false});
    steps.push_back({"Checking the signature", ApksignerVerify(r.sdk, r.outApk), "", nullptr, false});
    return steps;
}

inline std::vector<Step> PlanBuild(const BuildRequest& r, std::vector<std::string>& problems) {
    return PlanBuild(r, problems, [](const std::string& p) { std::error_code ec; return std::filesystem::exists(std::filesystem::u8path(p), ec); });
}

/// Build and Run / Debug after the APK exists: install on `serial`, stop an old copy, start it (`debug`: am start -D, then
/// the debugger steps are printed). Logcat is started by the caller afterwards (it never ends by itself).
inline std::vector<Step> PlanDeploy(const SdkLayout& sdk, const std::string& serial, const std::string& pkg, const std::string& apk, bool debug) {
    std::vector<Step> steps;
    steps.push_back({"Installing on " + serial + " (adb install)", AdbInstall(sdk, serial, apk), "", nullptr, false});
    steps.push_back({"Stopping the running copy", AdbStop(sdk, serial, pkg), "", nullptr, true});
    steps.push_back({debug ? "Starting the app; it waits for a debugger" : "Starting the app", AdbLaunch(sdk, serial, pkg, debug), "", nullptr, false});
    return steps;
}

/// Runs one program without blocking (okaycli::Child in the editor and okay-apk; a fake in the tests).
class ProcessRunner {
public:
    virtual ~ProcessRunner() = default;
    virtual bool Start(const Command& cmd, const std::string& cwd, std::string& err) = 0;
    /// Append new output; false once the program ended and everything was read.
    virtual bool Poll(std::string& out) = 0;
    virtual int ExitCode() const = 0;
    virtual void Stop() = 0;
};

/// The steps, run one at a time. Poll() advances without waiting; true while there is more to do.
class Job {
public:
    Job(std::vector<Step> steps, ProcessRunner& runner) : steps_(std::move(steps)), runner_(runner) {}
    bool Poll() {
        if (done_) return false;
        if (running_) {
            std::string out;
            const bool more = runner_.Poll(out);
            log_ += out;
            if (more) return true;
            running_ = false;
            const int code = runner_.ExitCode();
            if (code != 0) {
                if (steps_[i_].optional) log_ += "(" + steps_[i_].label + " failed with exit code " + std::to_string(code) + "; going on)\n";
                else return Fail(steps_[i_].label + " failed (exit code " + std::to_string(code) + "). The log above says why.");
            }
            ++i_;
            return true;
        }
        if (i_ >= steps_.size()) { done_ = true; ok_ = true; log_ += "Done.\n"; return false; }
        const Step& s = steps_[i_];
        log_ += "== " + s.label + "\n";
        if (!s.cmd.empty()) {
            log_ += CommandLine(s.cmd) + "\n";
            std::string err;
            if (!runner_.Start(s.cmd, s.cwd, err)) {
                if (s.optional) { log_ += err + "\n"; ++i_; return true; }
                return Fail(s.label + ": " + err);
            }
            running_ = true;
            return true;
        }
        std::string err;
        if (s.internal && !s.internal(err) && !s.optional) return Fail(s.label + ": " + err);
        ++i_;
        return true;
    }
    void Cancel() { if (running_) runner_.Stop(); running_ = false; if (!done_) Fail("cancelled"); }
    bool Done() const { return done_; }
    bool Ok() const { return ok_; }
    const std::string& Error() const { return error_; }
    float Progress() const { return steps_.empty() ? 1.0f : (float)(i_ < steps_.size() ? i_ : steps_.size()) / (float)steps_.size(); }
    std::string StepLabel() const { return i_ < steps_.size() ? steps_[i_].label : std::string(done_ ? (ok_ ? "Finished" : "Stopped") : ""); }
    std::string TakeLog() { std::string l; l.swap(log_); return l; }
    size_t StepCount() const { return steps_.size(); }

private:
    bool Fail(const std::string& why) { done_ = true; ok_ = false; error_ = why; log_ += "FAILED: " + why + "\n"; return false; }
    std::vector<Step> steps_;
    ProcessRunner& runner_;
    size_t i_ = 0;
    bool running_ = false, done_ = false, ok_ = false;
    std::string log_, error_;
};

} // namespace okay::android
