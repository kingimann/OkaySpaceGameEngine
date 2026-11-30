#pragma once
// The app bundle as the engine's read-only asset reader (okay::Paths::AssetReader, Core/Paths.hpp), and the sandbox home the
// engine's folders come from. Pure C++ (std::filesystem, no Apple headers), compiled and tested on Linux with a temporary
// folder standing in for the bundle.
//
// An iOS app's bundle (NSBundle.mainBundle.resourcePath) is read-only and signed: the game reads its shipped files from it and
// never writes there. app/IosHost.mm installs a BundleAssetReader with Paths::SetAssetReader, and sets the sandbox home
// (NSHomeDirectory) through Paths::SetEnvOverride, so Paths' iOS rules give Application Support (saves, settings) and Caches.
//
// Asset paths are relative, '/'-separated, inside the bundle's game folder: "..", backslashes, NULs and empty or "." parts are
// refused, so a scene file cannot name something outside the bundle. An absolute path is read as a plain file, as every
// AssetReader does.
//
// Written from Apple's File System Programming Guide ("iOS standard directories"), NSBundle documentation and the C++17
// <filesystem> standard.
#include "okay/Core/Paths.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace okay::ios {

/// A relative asset path made safe: "" when it has "..", a backslash, a NUL, or an empty / "." part.
inline std::string CleanAssetPath(const std::string& rel) {
    if (rel.empty() || rel.front() == '/' || rel.find('\\') != std::string::npos || rel.find('\0') != std::string::npos) return std::string();
    std::string out, part;
    auto flush = [&]() -> bool {
        if (part.empty() || part == "." || part == "..") return false;
        if (!out.empty()) out += '/';
        out += part; part.clear();
        return true;
    };
    for (char c : rel) {
        if (c == '/') { if (!flush()) return std::string(); }
        else part += c;
    }
    if (!flush()) return std::string();
    return out;
}

class BundleAssetReader : public Paths::AssetReader {
public:
    /// `resourceRoot` = NSBundle.mainBundle.resourcePath; `gameFolder` = the folder inside it the game's files are in ("" = the
    /// resource root itself). Files over `maxBytes` are refused (a hostile size cannot exhaust a phone's memory).
    explicit BundleAssetReader(const std::string& resourceRoot, const std::string& gameFolder = std::string(), std::uint64_t maxBytes = 1ull << 31)
        : root_(gameFolder.empty() ? std::filesystem::path(resourceRoot) : std::filesystem::path(resourceRoot) / gameFolder), max_(maxBytes) {}

    const char* Name() const override { return "ios-bundle"; }
    const std::filesystem::path& Root() const { return root_; }
    /// The full path of an asset, or "" for a refused path.
    std::string FullPath(const std::string& rel) const {
        if (Paths::IsAbsolute(rel)) return rel;
        const std::string c = CleanAssetPath(rel);
        return c.empty() ? std::string() : (root_ / c).string();
    }
    bool Exists(const std::string& rel) override {
        const std::string p = FullPath(rel);
        std::error_code ec;
        return !p.empty() && std::filesystem::is_regular_file(p, ec);
    }
    bool Read(const std::string& rel, std::string& bytes) override {
        bytes.clear();
        const std::string p = FullPath(rel);
        if (p.empty()) return false;
        std::error_code ec;
        const std::uintmax_t size = std::filesystem::file_size(p, ec);
        if (ec || size > max_) return false;
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        bytes.resize((std::size_t)size);
        if (size && !f.read(&bytes[0], (std::streamsize)size)) { bytes.clear(); return false; }
        return true;
    }
    bool List(const std::string& folder, std::vector<std::string>& names) override {
        names.clear();
        std::filesystem::path d = root_;
        if (!folder.empty()) { const std::string c = CleanAssetPath(folder); if (c.empty()) return false; d /= c; }
        std::error_code ec;
        if (!std::filesystem::is_directory(d, ec)) return false;
        for (std::filesystem::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) names.push_back(it->path().filename().string());
        std::sort(names.begin(), names.end());
        return true;
    }

private:
    std::filesystem::path root_;
    std::uint64_t max_;
};

/// The Paths environment of an iOS app: only the sandbox home matters (Paths' iOS rules put Application Support and Caches
/// under it).
inline Paths::Env SandboxEnv(const std::string& home) { Paths::Env e; e.home = home; return e; }

/// platform::Backend::PrefPath on iOS: the engine's user data folder for iOS (Application Support inside the sandbox; the
/// sandbox is already per app, so the org and app names add no folder), created, with a trailing '/'. "" when it cannot be made.
inline std::string PrefPath(const std::string& home) {
    if (home.empty()) return std::string();
    const std::string d = Paths::UserDataDirFor(Paths::Platform::IOS, SandboxEnv(home), Paths::AppName());
    if (!Paths::EnsureDir(d)) return std::string();
    return d.back() == '/' ? d : d + "/";
}

} // namespace okay::ios
