#pragma once
// The Android SDK and NDK tools as pure command builders (tested on Linux): where the tools are in an SDK folder, and the
// exact argument lists for aapt2, zipalign, apksigner, keytool and adb. Nothing runs here; AndroidPackage.hpp and
// tool/okay_apk.cpp run the lists through a Runner.
//
// Written by us from Google's documentation of each tool's command line: aapt2 (compile / link: -o, -I android.jar,
// --manifest, -A assets, --min-sdk-version, --target-sdk-version, --version-code, --version-name), zipalign (-p -f 4, -c to check), apksigner (sign --ks --ks-key-alias --ks-pass env:NAME --key-pass env:NAME --out, verify), keytool
// (-genkeypair -keystore -alias -keyalg RSA -keysize 2048 -validity -dname -storepass -keypass), adb (devices -l,
// -s SERIAL, install -r, shell am start -n PKG/android.app.NativeActivity [-D], shell am force-stop, shell pidof,
// logcat --pid, logcat -s), and the NDK's lldb documentation (lldb-server in the app's folder, run-as).
#include "AndroidSigning.hpp"
#include <string>
#include <vector>

namespace okay::android {

using Command = std::vector<std::string>;   // argv: [0] is the program

/// Host flavour: tool names differ on Windows (.exe / .bat).
struct Host { bool windows = false; };

inline std::string JoinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    const char last = a.back();
    return (last == '/' || last == '\\') ? a + b : a + "/" + b;
}

/// The pinned tool versions (tools/get_android_sdk.sh downloads exactly these).
constexpr const char* kNdkVersion = "27.3.13750724";        // NDK r27d (LTS)
constexpr const char* kBuildToolsVersion = "34.0.0";
constexpr const char* kPlatform = "android-34";

/// Where everything is inside one SDK root (the layout sdkmanager and our script make).
struct SdkLayout {
    std::string root;
    Host host;
    std::string BuildTools() const { return JoinPath(JoinPath(root, "build-tools"), kBuildToolsVersion); }
    std::string Ndk() const { return JoinPath(JoinPath(root, "ndk"), kNdkVersion); }
    std::string Aapt2() const { return JoinPath(BuildTools(), host.windows ? "aapt2.exe" : "aapt2"); }
    std::string Zipalign() const { return JoinPath(BuildTools(), host.windows ? "zipalign.exe" : "zipalign"); }
    /// apksigner is run as `java -jar lib/apksigner.jar` (what the apksigner script does), so Windows needs no .bat file
    /// (okaycli::Run never starts .bat / .cmd files).
    std::string Apksigner() const { return JoinPath(BuildTools(), "lib/apksigner.jar"); }
    std::string java = "java";   // the JDK's java (JAVA_HOME/bin/java or PATH)
    std::string Adb() const { return JoinPath(JoinPath(root, "platform-tools"), host.windows ? "adb.exe" : "adb"); }
    std::string AndroidJar() const { return JoinPath(JoinPath(JoinPath(root, "platforms"), kPlatform), "android.jar"); }
    std::string NdkToolchainFile() const { return JoinPath(Ndk(), "build/cmake/android.toolchain.cmake"); }
    /// The NDK's llvm-strip: the debug information comes out of the library that goes into the APK (the unstripped one stays
    /// in the build folder for the debugger).
    std::string Strip() const {
        return JoinPath(Ndk(), std::string("toolchains/llvm/prebuilt/") + (host.windows ? "windows-x86_64/bin/llvm-strip.exe" : "linux-x86_64/bin/llvm-strip"));
    }
    std::string Lldb() const {
        return JoinPath(Ndk(), host.windows ? "toolchains/llvm/prebuilt/windows-x86_64/bin/lldb.cmd" : "toolchains/llvm/prebuilt/linux-x86_64/bin/lldb.sh");
    }
    std::string LldbServer(const std::string& abiTriple) const {   // "aarch64" / "x86_64"
        return JoinPath(Ndk(), std::string("toolchains/llvm/prebuilt/") + (host.windows ? "windows-x86_64" : "linux-x86_64") +
                                   "/lib/clang/18/lib/linux/" + abiTriple + "/lldb-server");
    }
};

/// What is missing from an SDK root, in plain words (empty = every tool the build needs is there).
template <class FileExists>
std::vector<std::string> MissingTools(const SdkLayout& s, FileExists exists) {
    std::vector<std::string> out;
    if (s.root.empty()) { out.push_back("no Android SDK folder is set (Get the Android tools downloads one)"); return out; }
    const struct { std::string path; const char* what; } need[] = {
        {s.NdkToolchainFile(), "the Android NDK " "27.3.13750724" " (compiles the game's native library)"},
        {s.Aapt2(), "aapt2 from build-tools 34.0.0 (packs the manifest)"},
        {s.Zipalign(), "zipalign from build-tools 34.0.0"},
        {s.Apksigner(), "apksigner from build-tools 34.0.0 (signs the APK)"},
        {s.AndroidJar(), "the android-34 platform (android.jar)"},
        {s.Adb(), "adb from platform-tools (installs on a device)"},
    };
    for (const auto& n : need) if (!exists(n.path)) out.push_back(std::string("missing ") + n.what + ": " + n.path);
    return out;
}

/// The ABIs we build and their NDK names.
enum class Abi { Arm64, X86_64 };
inline const char* AbiName(Abi a) { return a == Abi::Arm64 ? "arm64-v8a" : "x86_64"; }
inline const char* AbiTriple(Abi a) { return a == Abi::Arm64 ? "aarch64" : "x86_64"; }
inline bool ParseAbi(const std::string& s, Abi& a) {
    if (s == "arm64-v8a" || s == "arm64") { a = Abi::Arm64; return true; }
    if (s == "x86_64") { a = Abi::X86_64; return true; }
    return false;
}

// ---- Packaging ----------------------------------------------------------------------------------------------------------
inline Command Aapt2Link(const SdkLayout& s, const std::string& manifest, const std::string& assetsDir, const std::string& outApk,
                         int minSdk, int targetSdk, int versionCode, const std::string& versionName, const std::string& compiledRes = "") {
    Command c{s.Aapt2(), "link", "-o", outApk, "-I", s.AndroidJar(), "--manifest", manifest,
              "--min-sdk-version", std::to_string(minSdk), "--target-sdk-version", std::to_string(targetSdk),
              "--version-code", std::to_string(versionCode), "--version-name", versionName};
    if (!assetsDir.empty()) { c.push_back("-A"); c.push_back(assetsDir); }
    if (!compiledRes.empty()) c.push_back(compiledRes);
    return c;
}
/// aapt2 compile of one resource (the launcher icon PNG under res/mipmap-*/) into a .flat in outDir.
inline Command Aapt2Compile(const SdkLayout& s, const std::string& resFile, const std::string& outDir) {
    return {s.Aapt2(), "compile", resFile, "-o", outDir};
}
/// aapt2 compile of a whole res/ folder (--dir) into one zip of compiled resources, which aapt2 link takes as it is.
inline Command Aapt2CompileDir(const SdkLayout& s, const std::string& resDir, const std::string& outZip) {
    return {s.Aapt2(), "compile", "--dir", resDir, "-o", outZip};
}
/// 4-byte alignment for everything, and page alignment for uncompressed .so files (-p; build-tools 34's zipalign has no
/// -P <KB> option, the libraries are linked with 16 KB pages instead: platform/android/CMakeLists.txt).
inline Command ZipalignApk(const SdkLayout& s, const std::string& in, const std::string& out) {
    return {s.Zipalign(), "-p", "-f", "4", in, out};
}
inline Command ZipalignCheck(const SdkLayout& s, const std::string& apk) { return {s.Zipalign(), "-c", "-p", "4", apk}; }

/// The debug keystore, made once (the documented debug certificate values).
inline Command KeytoolDebugKeystore(const std::string& keytool, const std::string& keystore) {
    return {keytool, "-genkeypair", "-keystore", keystore, "-alias", kDebugAlias, "-keyalg", "RSA", "-keysize", "2048",
            "-validity", "10000", "-dname", "CN=Android Debug,O=Android,C=US", "-storepass", kDebugPassword, "-keypass", kDebugPassword,
            "-noprompt"};
}
/// apksigner sign. Release passwords are "env:NAME" (apksigner reads the variable itself, so they never appear in argv).
inline Command ApksignerSign(const SdkLayout& s, const SigningConfig& c, const std::string& in, const std::string& out) {
    Command cmd{s.java, "-jar", s.Apksigner(), "sign", "--ks", c.keystorePath};
    if (c.release) {
        cmd.insert(cmd.end(), {"--ks-key-alias", c.keyAlias, "--ks-pass", "env:" + c.storePassEnv});
        cmd.insert(cmd.end(), {"--key-pass", "env:" + (c.keyPassEnv.empty() ? c.storePassEnv : c.keyPassEnv)});
    } else {
        cmd.insert(cmd.end(), {"--ks-key-alias", kDebugAlias, "--ks-pass", std::string("pass:") + kDebugPassword,
                               "--key-pass", std::string("pass:") + kDebugPassword});
    }
    cmd.insert(cmd.end(), {"--out", out, in});
    return cmd;
}
inline Command ApksignerVerify(const SdkLayout& s, const std::string& apk) { return {s.java, "-jar", s.Apksigner(), "verify", "--print-certs", apk}; }

// ---- Deploy and debug (adb) ---------------------------------------------------------------------------------------------
inline Command AdbBase(const SdkLayout& s, const std::string& serial) {
    Command c{s.Adb()};
    if (!serial.empty()) { c.push_back("-s"); c.push_back(serial); }
    return c;
}
inline Command AdbDevices(const SdkLayout& s) { return {s.Adb(), "devices", "-l"}; }
inline Command AdbInstall(const SdkLayout& s, const std::string& serial, const std::string& apk) {
    Command c = AdbBase(s, serial); c.insert(c.end(), {"install", "-r", apk}); return c;
}
inline std::string ActivityName(const std::string& pkg) { return pkg + "/android.app.NativeActivity"; }
/// `waitForDebugger`: am start -D (the app waits for a debugger before running).
inline Command AdbLaunch(const SdkLayout& s, const std::string& serial, const std::string& pkg, bool waitForDebugger = false) {
    Command c = AdbBase(s, serial);
    c.insert(c.end(), {"shell", "am", "start"});
    if (waitForDebugger) c.push_back("-D");
    c.insert(c.end(), {"-n", ActivityName(pkg)});
    return c;
}
inline Command AdbStop(const SdkLayout& s, const std::string& serial, const std::string& pkg) {
    Command c = AdbBase(s, serial); c.insert(c.end(), {"shell", "am", "force-stop", pkg}); return c;
}
inline Command AdbPidof(const SdkLayout& s, const std::string& serial, const std::string& pkg) {
    Command c = AdbBase(s, serial); c.insert(c.end(), {"shell", "pidof", pkg}); return c;
}
/// logcat for the app's process only (pid from AdbPidof), or, with no pid yet, the engine's log tag and crashes.
inline Command AdbLogcat(const SdkLayout& s, const std::string& serial, const std::string& pid) {
    Command c = AdbBase(s, serial);
    c.push_back("logcat");
    if (!pid.empty()) { c.push_back("--pid"); c.push_back(pid); }
    else c.insert(c.end(), {"-s", "OkaySpace:V", "AndroidRuntime:E", "DEBUG:V", "libc:F"});
    return c;
}
inline Command AdbUninstall(const SdkLayout& s, const std::string& serial, const std::string& pkg) {
    Command c = AdbBase(s, serial); c.insert(c.end(), {"uninstall", pkg}); return c;
}

/// One line of `adb devices -l` output: "SERIAL<spaces>device product:... model:X ...". Lines that are not a ready device
/// (offline, unauthorized, the header) give false.
struct Device { std::string serial, state, model; bool emulator = false; };
inline bool ParseDeviceLine(const std::string& line, Device& d) {
    size_t i = 0;
    while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
    if (i == 0 || i >= line.size()) return false;
    d.serial = line.substr(0, i);
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    size_t j = i;
    while (j < line.size() && line[j] != ' ') ++j;
    d.state = line.substr(i, j - i);
    if (d.serial == "List" || d.state.empty()) return false;
    const size_t m = line.find("model:");
    if (m != std::string::npos) { size_t e = line.find(' ', m); d.model = line.substr(m + 6, e == std::string::npos ? std::string::npos : e - m - 6); }
    d.emulator = d.serial.rfind("emulator-", 0) == 0;
    return true;
}
inline std::vector<Device> ParseDevices(const std::string& out) {
    std::vector<Device> v;
    size_t p = 0;
    while (p < out.size()) {
        size_t e = out.find('\n', p);
        std::string line = out.substr(p, e == std::string::npos ? std::string::npos : e - p);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        Device d;
        if (ParseDeviceLine(line, d)) v.push_back(d);
        if (e == std::string::npos) break;
        p = e + 1;
    }
    return v;
}
/// The device to use: `want` when it is listed and ready; else the only ready one; else none ("" and a reason).
inline std::string PickDevice(const std::vector<Device>& devs, const std::string& want, std::string& why) {
    std::vector<const Device*> ready;
    for (const Device& d : devs) if (d.state == "device") ready.push_back(&d);
    if (!want.empty()) {
        for (const Device* d : ready) if (d->serial == want) return d->serial;
        why = "the device " + want + " is not connected (or not authorised: accept the USB debugging prompt on it)";
        return std::string();
    }
    if (ready.size() == 1) return ready[0]->serial;
    if (ready.empty()) {
        bool unauth = false;
        for (const Device& d : devs) if (d.state == "unauthorized") unauth = true;
        why = unauth ? "a device is connected but has not allowed USB debugging: accept the prompt on its screen"
                     : "no Android device or emulator found: plug one in with USB debugging on, or start an emulator";
        return std::string();
    }
    why = "more than one device is connected: choose one in Build Settings > Android";
    return std::string();
}

/// The steps to attach the NDK's lldb to the app after `am start -D` (printed for the person; the editor does not attach
/// a debugger itself yet).
inline std::vector<std::string> DebugSteps(const SdkLayout& s, const std::string& serial, const std::string& pkg, Abi abi) {
    const std::string adb = s.Adb() + (serial.empty() ? "" : " -s " + serial);
    return {
        "1. The app was started with am start -D and waits for a debugger.",
        "2. " + adb + " push \"" + s.LldbServer(AbiTriple(abi)) + "\" /data/local/tmp/lldb-server",
        "3. " + adb + " shell run-as " + pkg + " cp /data/local/tmp/lldb-server ./lldb-server",
        "4. " + adb + " shell run-as " + pkg + " chmod 700 ./lldb-server",
        "5. " + adb + " shell run-as " + pkg + " ./lldb-server platform --listen unix-abstract:///" + pkg + "/debug.sock --server &",
        "6. Run " + s.Lldb() + " and type: platform select remote-android",
        "7.   platform connect unix-abstract-connect:///" + pkg + "/debug.sock",
        "8.   process attach --pid $(" + adb + " shell pidof " + pkg + ")",
        "9. The app's library needs the debuggable build (Build Settings > Android > Debug build) for run-as to work.",
    };
}

/// A command as one line for the log (arguments with spaces quoted). Release passwords never appear: they are env: names.
inline std::string CommandLine(const Command& c) {
    std::string out;
    for (const std::string& a : c) {
        if (!out.empty()) out += ' ';
        if (a.find_first_of(" \t\"") != std::string::npos) { out += '"'; for (char ch : a) { if (ch == '"') out += '\\'; out += ch; } out += '"'; }
        else out += a;
    }
    return out;
}

} // namespace okay::android
