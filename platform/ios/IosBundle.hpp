#pragma once
// The app bundle as a read-only asset reader, and the app's writable folders. Pure C++ (std::filesystem, no Apple
// headers), compiled and tested on Linux with a temporary folder standing in for the bundle.
//
// An iOS app's bundle (NSBundle.mainBundle.resourcePath) is read-only and signed: the game reads its assets from it and
// never writes there. Writable data lives in the app's container: Application Support for saves and settings
// (NSFileManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask; it is NOT created for the app,
// so PrefPath creates it), Caches for things the system may delete, tmp for scratch. app/IosHost.mm asks Foundation for
// the three roots once and passes them as strings.
//
// Asset paths are relative, '/'-separated, inside the bundle's game folder: "..", absolute paths, backslashes and empty
// parts are refused, so a scene file cannot name something outside the bundle. The read-only asset-reader seam another
// helper is adding to the engine (not on main yet) takes this reader as its iOS implementation.
//
// Written from Apple's File System Programming Guide ("iOS standard directories", "Where you should put your app's
// files"), NSBundle and NSFileManager documentation, and the C++17 <filesystem> standard.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace okay::ios {

/// A relative asset path made safe: "" when it is absolute, has "..", a backslash, a NUL, or an empty / "." part.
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

class BundleReader {
public:
    /// `resourceRoot` = NSBundle.mainBundle.resourcePath; `gameFolder` = the folder inside it the game's files are in
    /// ("" = the resource root itself).
    BundleReader(const std::string& resourceRoot, const std::string& gameFolder = std::string())
        : root_(gameFolder.empty() ? std::filesystem::path(resourceRoot) : std::filesystem::path(resourceRoot) / gameFolder) {}

    const std::filesystem::path& Root() const { return root_; }
    /// The full path of an asset, or "" for a refused path.
    std::string FullPath(const std::string& rel) const {
        const std::string c = CleanAssetPath(rel);
        return c.empty() ? std::string() : (root_ / c).string();
    }
    bool Exists(const std::string& rel) const {
        const std::string p = FullPath(rel);
        std::error_code ec;
        return !p.empty() && std::filesystem::is_regular_file(p, ec);
    }
    /// The whole file; false for a refused path or a read error. Files over `maxBytes` are refused (a corrupt or
    /// hostile size cannot exhaust a phone's memory).
    bool Read(const std::string& rel, std::vector<std::uint8_t>& out, std::uint64_t maxBytes = 1ull << 31) const {
        out.clear();
        const std::string p = FullPath(rel);
        if (p.empty()) return false;
        std::error_code ec;
        const std::uintmax_t size = std::filesystem::file_size(p, ec);
        if (ec || size > maxBytes) return false;
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        out.resize((std::size_t)size);
        if (size && !f.read(reinterpret_cast<char*>(out.data()), (std::streamsize)size)) { out.clear(); return false; }
        return true;
    }
    /// The files and folders directly in `relDir` ("" = the root), names only, sorted; folders end with '/'.
    std::vector<std::string> List(const std::string& relDir) const {
        std::vector<std::string> v;
        std::filesystem::path d = root_;
        if (!relDir.empty()) { const std::string c = CleanAssetPath(relDir); if (c.empty()) return v; d /= c; }
        std::error_code ec;
        for (std::filesystem::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) {
            std::string n = it->path().filename().string();
            if (it->is_directory(ec)) n += '/';
            v.push_back(n);
        }
        std::sort(v.begin(), v.end());
        return v;
    }
    /// Writing is never allowed (the bundle is signed and read-only).
    bool Write(const std::string&, const void*, std::size_t) const { return false; }

private:
    std::filesystem::path root_;
};

/// The app container's writable roots (from Foundation).
struct ContainerRoots {
    std::string applicationSupport;   // .../Library/Application Support
    std::string caches;               // .../Library/Caches
    std::string tmp;                  // NSTemporaryDirectory()
};

/// platform::Backend::PrefPath on iOS: Application Support/<org>/<app>/ (created), with a trailing '/'. The parts are
/// cleaned like asset paths ("" parts are skipped); "" when the folder cannot be made.
inline std::string PrefPath(const ContainerRoots& r, const std::string& org, const std::string& app) {
    if (r.applicationSupport.empty()) return std::string();
    std::filesystem::path p(r.applicationSupport);
    for (const std::string& part : {org, app}) {
        if (part.empty()) continue;
        const std::string c = CleanAssetPath(part);
        if (c.empty() || c.find('/') != std::string::npos) return std::string();
        p /= c;
    }
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    if (!std::filesystem::is_directory(p, ec)) return std::string();
    std::string s = p.string();
    if (s.empty() || s.back() != '/') s += '/';
    return s;
}

} // namespace okay::ios
