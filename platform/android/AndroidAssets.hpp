#pragma once
// The game's files inside the APK, as pure functions (tested on Linux).
//
// The export writes the game's data into <export>/assets/ (editor/BuildGame.cpp); aapt2 link -A puts that folder into the
// APK's assets/. On the device the files are read through the NDK's AAssetManager (<android/asset_manager.h>). Its
// AAssetDir lists only files, never sub-folders, so the packer also writes assets/okay_assets.txt: a stamp line and every
// file's path; it is also how Paths::AssetReader::List answers on Android (native/AndroidBackend.cpp, ApkAssetReader).
// Paths::Assets() reads straight from the APK. The engine's loaders (scenes, images, sounds, models, the config) still open
// plain files, so the runtime also copies the files to the app's internal storage (filesDir/game/) once per stamp; that copy
// goes away when they read through Paths::ReadAsset.
// Written by us from the AAssetManager / AAssetDir reference and the APK layout (assets/, lib/<abi>/).
#include "okay/Core/StringId.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay::android {

constexpr const char* kAssetIndexName = "okay_assets.txt";
constexpr const char* kAssetIndexMagic = "okay-android-assets 1";

/// An export-relative path as it may appear in the APK: forward slashes, no "." or ".." parts, not absolute, no empty
/// parts. Returns "" when the path must be refused.
inline std::string SafeAssetPath(const std::string& in) {
    std::string p;
    for (char c : in) p += (c == '\\') ? '/' : c;
    if (p.empty() || p[0] == '/' || (p.size() > 1 && p[1] == ':')) return std::string();
    std::string out;
    size_t start = 0;
    for (;;) {
        const size_t slash = p.find('/', start);
        const std::string part = p.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part.empty() || part == "." || part == "..") return std::string();
        for (char c : part) if ((unsigned char)c < 0x20) return std::string();
        if (!out.empty()) out += '/';
        out += part;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return out;
}

/// A stamp that changes whenever the packed files change: the engine's string hash (okay::StringId::HashOf, FNV-1a 64) of
/// the version code and every path and size.
inline std::string AssetStamp(const std::vector<std::pair<std::string, uint64_t>>& files, int versionCode) {
    std::string all = std::to_string(versionCode);
    for (const auto& f : files) { all += '\n'; all += f.first; all += '\t'; all += std::to_string(f.second); }
    const uint64_t h = (uint64_t)okay::StringId::HashOf(all);
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (int i = 15; i >= 0; --i) s += hex[(h >> (i * 4)) & 15];
    return s;
}

/// The index text: the magic line, "stamp <stamp>", then one path per line. Unsafe paths are left out (and counted).
inline std::string AssetIndexText(const std::vector<std::pair<std::string, uint64_t>>& files, int versionCode, int* refused = nullptr) {
    std::vector<std::pair<std::string, uint64_t>> ok;
    int bad = 0;
    for (const auto& f : files) {
        const std::string s = SafeAssetPath(f.first);
        if (s.empty() || s == kAssetIndexName) { ++bad; continue; }
        ok.push_back({s, f.second});
    }
    if (refused) *refused = bad;
    std::string t = std::string(kAssetIndexMagic) + "\nstamp " + AssetStamp(ok, versionCode) + "\n";
    for (const auto& f : ok) t += f.first + "\n";
    return t;
}

struct AssetIndex {
    std::string stamp;
    std::vector<std::string> files;
};
/// Parse the index; false when it is not one (wrong magic, no stamp). Unsafe lines are dropped.
inline bool ParseAssetIndex(const std::string& text, AssetIndex& out) {
    out = AssetIndex();
    std::vector<std::string> lines;
    size_t p = 0;
    while (p <= text.size()) {
        size_t e = text.find('\n', p);
        std::string l = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(l);
        if (e == std::string::npos) break;
        p = e + 1;
    }
    if (lines.size() < 2 || lines[0] != kAssetIndexMagic || lines[1].rfind("stamp ", 0) != 0) return false;
    out.stamp = lines[1].substr(6);
    if (out.stamp.empty()) return false;
    for (size_t i = 2; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        const std::string s = SafeAssetPath(lines[i]);
        if (!s.empty()) out.files.push_back(s);
    }
    return true;
}

/// Copy the files again? Only when the stamp of the copy on the device differs from the packed one (a new install or an
/// update), or there is no copy yet.
inline bool NeedsExtract(const std::string& packedStamp, const std::string& extractedStamp) {
    return packedStamp.empty() || packedStamp != extractedStamp;
}

/// Where things live on the device, from the activity's internalDataPath (filesDir).
struct DeviceDirs {
    std::string files;
    std::string Game() const { return files + "/game/"; }      // the extracted game data (--game-dir)
    std::string Saves() const { return files + "/save/"; }     // saves and settings (--save-dir; Backend::PrefPath)
    std::string StampFile() const { return files + "/game.stamp"; }
};

} // namespace okay::android
