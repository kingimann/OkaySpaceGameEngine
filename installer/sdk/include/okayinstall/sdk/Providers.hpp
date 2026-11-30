#pragma once
// OkayInstaller stage 5: our providers. Detection only: they read the registry, folders, PATH and a few environment
// variables through a SystemView, so the Linux tests hand them a fake registry snapshot, a fake folder tree and fake
// vswhere JSON, and the same code runs on Windows with the real ones (Host.hpp). Nothing here installs or downloads.
//
//   windows-sdk  the Windows 10/11 SDK: HKLM "SOFTWARE\Microsoft\Windows Kits\Installed Roots" (KitsRoot10 and one subkey per
//                version, also under WOW6432Node), then the folders Include\<v>\um\windows.h and Lib\<v>\um\x64\kernel32.lib.
//                Written from Microsoft's documented "Windows Kits\10" layout (the same one platform/xbox_uwp/XboxSdkCheck.hpp
//                reads) and the Installed Roots key as remembered (UNVERIFIED on a real PC).
//   msvc         Visual Studio or the Build Tools with the C++ compiler: the installs vswhere lists (parsed by
//                platform/xbox_uwp/XboxVswhereJson.hpp, reused), then VC\Tools\MSVC\<version>\bin\Hostx64\x64\cl.exe.
//   mingw-w64    MinGW-w64 GCC on PATH: g++.exe or x86_64-w64-mingw32-g++.exe, its version from GCC's documented
//                <prefix>/lib/gcc/<target>/<version> folder (no program is run).
//   gdk          the Microsoft GDK: DETECTED / NOT DETECTED only (CLAUDE.md rule 24d: no GDK without the owner's approval).
//                %GameDK% or "Program Files (x86)\Microsoft GDK\<edition>\GRDK" (as remembered; UNVERIFIED).
//   emscripten   the Emscripten SDK for Web export (scripts/build-web.sh): %EMSDK% or emcc on PATH, the version from
//                emscripten-version.txt (as remembered; UNVERIFIED).
//   android-*    the mobile seam (MobileSeam.hpp): <user data>/OkaySpace/sdks.json, read only.
//
// The official pages ("Get it", licence) are written from memory: this machine cannot reach them (UNVERIFIED addresses).
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "XboxSdkCheck.hpp"   // okay::xbox::FsView, VsInstall (reused, platform/xbox_uwp)
#include "okayinstall/sdk/Sdk.hpp"

namespace okayinstall::win {
class Registry;
}

namespace okayinstall::sdk {

/// What the providers may look at. Paths use '/'.
struct SystemView {
    win::Registry* registry = nullptr;                 ///< null: no registry (not Windows)
    okay::xbox::FsView fs;                             ///< folder listings (case-insensitive names, as Windows)
    std::function<std::string(const std::string&)> readFile;   ///< a small file's bytes, "" when it cannot be read
    std::function<bool(const std::string&)> fileExists;        ///< optional; else fs.Exists
    std::string programFilesX86 = "C:/Program Files (x86)";
    // vswhere (platform/xbox_uwp/XboxSdkProbe.hpp ProbeThisPc on Windows; SetVswhereJson in tests)
    bool vswhereFound = false;
    std::vector<okay::xbox::VsInstall> vsInstalls;
    std::string vswhereProblem;                        ///< "" or why its answer is not usable
    std::string pathEnv;                               ///< PATH
    char pathSep = ';';
    std::map<std::string, std::string> env;            ///< EMSDK, GameDK, ... (names as Windows has them)
    std::string userData;                              ///< <user data> (Platform::Paths().userData), '/' separators
};

/// Feed vswhere's `-format json` answer (tests, and the host view). Unreadable text sets vswhereProblem.
void SetVswhereJson(SystemView& v, const std::string& json);
/// '\' -> '/', no trailing '/', surrounding quotes and spaces removed.
std::string CleanPath(const std::string& p);

// The official pages (UNVERIFIED addresses, see the top of the file).
struct Pages { const char* get; const char* licence; };
Pages PagesOf(const std::string& family);

std::unique_ptr<Provider> MakeWindowsSdkProvider(const SystemView& v);
std::unique_ptr<Provider> MakeMsvcProvider(const SystemView& v);
std::unique_ptr<Provider> MakeMingwProvider(const SystemView& v);
std::unique_ptr<Provider> MakeGdkProvider(const SystemView& v);
std::unique_ptr<Provider> MakeEmscriptenProvider(const SystemView& v);
std::unique_ptr<Provider> MakeAndroidSeamProvider(const SystemView& v);

/// Every provider, with what each target needs (the table in okayinstaller_app.md section 11). `v` must outlive it.
ProviderRegistry MakeStandardRegistry(const SystemView& v);

}  // namespace okayinstall::sdk
