#pragma once
// The iOS app bundle (<Name>.app) and the .ipa as plans: which files go where, with which Unix permissions. Pure C++ (no Apple
// headers; std::filesystem, the engine's Info.plist text, PNG writer and zip writer), compiled and tested on Linux. The packer
// tool/okay_ipa.cpp runs it on Linux, Windows or a Mac: one iOS player executable (built on a GitHub macOS runner,
// tools/build_ios.sh) serves every game, as libokayplayer.so does on Android.
//
//   <Name>.app/<Name>                     the player executable (0755)
//   <Name>.app/Info.plist                 MakeInfoPlist (IosInfoPlist.hpp), XML
//   <Name>.app/PkgInfo                    "APPL????"
//   <Name>.app/AppIcon60x60@2x.png ...    the icons (CFBundleIconFiles; no asset catalog, so no Xcode is needed to pack): the
//                                         OkaySpace app's logo (shared/AppIcon.hpp), a game's own picture, or a plain colour
//   <Name>.app/game/...                   the game's files (--game-dir of the player, app/IosMain.mm)
//   <Name>.ipa = zip of Payload/<Name>.app/...
//
// The .ipa is UNSIGNED: the executable carries only the linker's own ad-hoc signature, and a sideloading tool (Sideloadly with
// a free Apple ID) signs the whole app for the person's phone. Signing with a real certificate and provisioning profile is
// tools/sign_ipa.sh on a Mac (codesign), with the identity from environment variables, never from the repository.
//
// Written from Apple's "Bundle Structures" (iOS app bundle layout), "Information Property List" key reference
// (CFBundleIcons / CFBundleIconFiles, CFBundleSupportedPlatforms, UIUserInterfaceStyle), the human interface guidelines' app
// icon sizes (120, 152, 167, 180 and the 1024 App Store size; opaque, no alpha), and the zip
// APPNOTE (an .ipa is a zip with a Payload folder). No other project's code.
#include "IosInfoPlist.hpp"
#include "okay/Core/BuildPipeline.hpp"
#include "okay/Core/FileCopy.hpp"   // okay::CopyFileOver (MinGW-safe copy over an existing file)
#include "okay/Core/ImageWrite.hpp"
#include "okay/Math/ColorSpace.hpp"
#include "../../shared/AppIcon.hpp"   // okay::AppIconRgba: the OkaySpace app logo, drawn at each icon size

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace okay::ios {

/// The lowest iOS the player is built for (tools/build_ios.sh's CMAKE_OSX_DEPLOYMENT_TARGET; the C++ library's floating-point
/// from_chars needs 16.3). The plist's MinimumOSVersion must not be lower than what the executable was built for.
constexpr const char* kPlayerMinOs = "17.0";
/// What the bundle needs to run the test game (tools/build_ios.sh, the CI workflow).
constexpr const char* kTestBundleId = "com.okayspace.testgame";

struct AppIcon { const char* file; int px; };
/// The icon files written into the bundle root: iPhone 60 pt @2x / @3x, iPad 76 pt @2x, iPad Pro 83.5 pt @2x (named in the
/// plist's CFBundleIconFiles), and the 1024 px App Store size (not in the plist: iOS does not use it from a loose file; it is
/// there for an App Store asset catalog and for sideloading tools that show the app's picture).
inline const std::vector<AppIcon>& AppIcons() {
    static const std::vector<AppIcon> v = {{"AppIcon60x60@2x.png", 120}, {"AppIcon60x60@3x.png", 180},
                                           {"AppIcon76x76@2x.png", 152}, {"AppIcon83.5x83.5@2x.png", 167},
                                           {"AppIcon1024x1024.png", 1024}};
    return v;
}

/// One file of the bundle: its path inside <Name>.app ('/' separators) and either its bytes or a file on disk.
struct BundleFile {
    std::string path;
    std::string data;
    std::string source;
    std::uint32_t mode = 0644;
};

struct PackRequest {
    mobile::Settings settings;     // ios.bundleId, ios.version, ios.build, ios.deploymentTarget, orientations, permissions, usage
    PlistApp app;                  // the name under the icon and the executable's name
    bool simulator = false;        // CFBundleSupportedPlatforms iPhoneSimulator (else iPhoneOS)
    std::string executablePath;    // the iOS player executable (platform/ios: okay-ios-player)
    std::string gameDir;           // the game's folder (game.okayscene, game.okayconfig, assets): copied to <Name>.app/game/
    bool noGame = false;           // an app that ships no game (the OkaySpace app, okay-ios-app): gameDir must be empty
    std::string iconPng;           // a square PNG for every icon size; "" = the app logo (noGame) or a plain colour (iconColor)
    std::string iconColor = "#24427A";   // the plain icon's colour (hex); no outside artwork is used
};

inline std::string AppFolderName(const PlistApp& a) { return a.executable + ".app"; }

/// A plain, opaque square of one colour as PNG bytes (iOS icons have no transparency).
inline std::string PlainIconPng(int px, const std::string& hex) {
    Color c(0.14f, 0.26f, 0.48f, 1.0f);
    ColorSpace::ParseHex(hex, c);
    auto u8 = [](float v) { return (std::uint8_t)((!(v > 0) ? 0.0f : v > 1 ? 1.0f : v) * 255.0f + 0.5f); };
    const std::uint8_t r = u8(c.r), g = u8(c.g), b = u8(c.b);
    std::vector<std::uint8_t> rgb((std::size_t)px * (std::size_t)px * 3);
    for (std::size_t i = 0; i < rgb.size(); i += 3) { rgb[i] = r; rgb[i + 1] = g; rgb[i + 2] = b; }
    const std::vector<std::uint8_t> png = ImageWrite::EncodePNG(px, px, 3, rgb.data());
    return std::string(png.begin(), png.end());
}

/// The plist facts the packer sets on top of the request's: the platform, the icon names, no asset catalog colour, and for
/// the OkaySpace app the dark interface style (its launch screen is then the system's dark background, close to the app's
/// page colour; a coloured or drawn launch screen needs an asset catalog, which only Xcode's actool can compile).
inline PlistApp BundlePlistApp(const PackRequest& r) {
    PlistApp a = r.app;
    a.platform = r.simulator ? "iPhoneSimulator" : "iPhoneOS";
    a.iphoneIcons = {"AppIcon60x60"};
    a.ipadIcons = a.ipad ? std::vector<std::string>{"AppIcon60x60", "AppIcon76x76", "AppIcon83.5x83.5"} : std::vector<std::string>{};
    a.launchColorAsset = false;   // no Assets.car without Xcode's actool: the launch screen is the system background
    if (r.noGame) a.interfaceStyle = "Dark";
    return a;
}

/// Problems that stop a pack (empty = fine): the plist part, the bundle id and versions (mobile::Validate's iOS errors), the
/// executable and the game folder (none for a no-game app).
inline std::vector<std::string> CheckRequest(const PackRequest& r) {
    std::vector<std::string> err = CheckApp(r.app);
    for (const mobile::Issue& i : mobile::Validate(r.settings, mobile::Target::Ios))
        if (i.error && i.field.compare(0, 4, "ios.") == 0) err.push_back(i.text);
    std::error_code ec;
    if (r.executablePath.empty() || !std::filesystem::is_regular_file(std::filesystem::u8path(r.executablePath), ec))
        err.push_back("the iOS player executable was not found: " + r.executablePath);
    if (r.noGame) {
        if (!r.gameDir.empty()) err.push_back("an app with no game takes no game folder: " + r.gameDir);
    } else if (r.gameDir.empty() || !std::filesystem::is_directory(std::filesystem::u8path(r.gameDir), ec))
        err.push_back("the game folder was not found: " + r.gameDir);
    else if (!std::filesystem::is_regular_file(std::filesystem::u8path(r.gameDir) / "game.okayscene", ec))
        err.push_back("the game folder has no game.okayscene: " + r.gameDir);
    if (!r.iconPng.empty() && !std::filesystem::is_regular_file(std::filesystem::u8path(r.iconPng), ec))
        err.push_back("the icon was not found: " + r.iconPng);
    return err;
}

/// Every file of <Name>.app, in a fixed order (Info.plist, PkgInfo, the executable, the icons, then the game's files sorted).
/// Call CheckRequest first; a game file that cannot be listed is left out with `warning` set.
inline std::vector<BundleFile> PlanBundle(const PackRequest& r, std::string* warning = nullptr) {
    std::vector<BundleFile> out;
    out.push_back({"Info.plist", MakeInfoPlist(r.settings, BundlePlistApp(r)), "", 0644});
    out.push_back({"PkgInfo", "APPL????", "", 0644});
    out.push_back({r.app.executable, "", r.executablePath, 0755});
    for (const AppIcon& ic : AppIcons()) {
        if (!r.iconPng.empty()) out.push_back({ic.file, "", r.iconPng, 0644});   // one picture for every size: iOS scales it
        else if (r.noGame) out.push_back({ic.file, AppIconPng(ic.px, true), "", 0644});   // the OkaySpace app: its logo, opaque
        else out.push_back({ic.file, PlainIconPng(ic.px, r.iconColor), "", 0644});
    }
    if (r.noGame) return out;
    std::vector<std::string> game;
    std::error_code ec;
    const std::filesystem::path root = std::filesystem::u8path(r.gameDir);
    for (std::filesystem::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        game.push_back(std::filesystem::relative(it->path(), root, ec).generic_u8string());
    }
    if (ec && warning) *warning = "the game folder could not be listed in full: " + ec.message();
    std::sort(game.begin(), game.end());
    for (const std::string& g : game) out.push_back({"game/" + g, "", (root / std::filesystem::u8path(g)).u8string(), 0644});
    return out;
}

/// The .ipa's zip entries: Payload/<Name>.app/<path>, each with its permissions (the executable stays runnable after unzip).
inline std::vector<buildpipe::ZipInput> IpaEntries(const std::vector<BundleFile>& files, const PlistApp& a) {
    std::vector<buildpipe::ZipInput> z;
    const std::string pre = "Payload/" + AppFolderName(a) + "/";
    for (const BundleFile& f : files) {
        buildpipe::ZipInput e;
        e.name = pre + f.path;
        e.data = f.data;
        e.sourcePath = f.source;
        e.unixMode = f.mode;
        z.push_back(std::move(e));
    }
    return z;
}

/// Write the bundle as a folder (`appDir` is the <Name>.app folder; it is emptied first). False with `error` on failure.
inline bool WriteBundleFolder(const std::vector<BundleFile>& files, const std::string& appDir, std::string& error) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::u8path(appDir);
    fs::remove_all(root, ec);
    for (const BundleFile& f : files) {
        const fs::path p = root / fs::u8path(f.path);
        fs::create_directories(p.parent_path(), ec);
        if (ec) { error = "cannot make " + p.parent_path().u8string() + ": " + ec.message(); return false; }
        if (!f.source.empty()) {
            okay::CopyFileOver(fs::u8path(f.source), p, ec);
            if (ec) { error = "cannot copy " + f.source + ": " + ec.message(); return false; }
        } else {
            std::ofstream o(p, std::ios::binary | std::ios::trunc);
            o.write(f.data.data(), (std::streamsize)f.data.size());
            if (!o) { error = "cannot write " + p.u8string(); return false; }
        }
        fs::permissions(p, (fs::perms)(f.mode & 0777), fs::perm_options::replace, ec);
    }
    return true;
}

/// Write the .ipa (an unsigned zip of Payload/<Name>.app). False with `error` on failure.
inline bool WriteIpa(const std::vector<BundleFile>& files, const PlistApp& a, const std::string& ipaPath, std::string& error,
                     buildpipe::ZipStats* stats = nullptr) {
    return buildpipe::WriteZipEntries(ipaPath, IpaEntries(files, a), true, stats, &error);
}

} // namespace okay::ios
