#pragma once
// Where a file named inside a model file may come from: OBJ/MTL textures (`map_Kd` and friends), the `mtllib` material
// files, Mesh::LoadOBJ, and (through ResolveInsideDir in engine/src/Render/SceneRefPath.hpp) the files a scene file names.
//
// A downloaded model must not be able to point the engine at any file on the machine (#753). So:
//   * First, on the text alone and before anything touches the disk, a path is refused when it is empty, holds a NUL,
//     a wildcard or device character (? * " < > |), starts with two slashes or backslashes (a network share
//     "\\host\share" or a device path "\\?\C:\x": opening one can make Windows connect to another machine and send the
//     user's login hash), or holds a ':' other than one drive letter followed by a slash ("C:/x"; "C:x" is refused).
//     The same screen, on every platform, also refuses a path component that is a Windows reserved device name (CON,
//     PRN, AUX, NUL, COM1-COM9, LPT1-LPT9, in any case, with or without an extension: "con.png") and a component that
//     ends in a '.' or a space (other than "." and ".."), which Windows silently trims to another name. A name that is
//     not valid UTF-8 is refused on every platform too (on Windows std::filesystem::u8path throws on it; an old .mtl
//     saved as Latin-1 with "caf\xE9.png" is the usual case). Each name refused here logs one warning that names the
//     file (bytes that are not UTF-8 shown as \xNN), the model's folder and the reason, so a missing texture is
//     explained in the log.
//   * A relative path that stays inside the model's own folder is kept (its "." and ".." resolved on the text), as
//     before, unless links on the disk lead it out of that folder (and out of every allowed root): then it is dropped.
//   * An absolute path, or a relative one whose ".." climbs out of the model's folder, is kept only when its text lies
//     inside one of the allowed roots, and then also the real file (links followed) does. Otherwise it is dropped.
// The allowed roots are empty by default, which is exactly the behaviour since #753 (nothing outside the model's folder).
// The editor sets them to the open project's folder (EditorState::setProjectDir), so a model inside a project may use
// textures from anywhere in that project, written as an absolute path or with "..", as exporters often do. A root must
// be an existing, absolute folder at least two levels deep that is neither a drive or file-system root nor the user's
// home folder (or a folder holding it); other roots are refused.
//
// Written for this engine from the path rules of the file systems (POSIX path resolution, the Windows path formats);
// no other project's code was used.
#include "okay/Core/Log.hpp"
#include "okay/Core/Utf8.hpp"
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace okay {

namespace texture_path_detail {
struct Root { std::filesystem::path lexical, canonical; };
// A tiny spin lock (std::mutex is missing from the MinGW "win32" thread model); the guarded work is a vector copy or swap.
inline std::atomic_flag& LockFlag() { static std::atomic_flag f = ATOMIC_FLAG_INIT; return f; }
struct Guard {
    Guard() { while (LockFlag().test_and_set(std::memory_order_acquire)) { } }
    ~Guard() { LockFlag().clear(std::memory_order_release); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
};
inline std::vector<Root>& Roots() { static std::vector<Root> r; return r; }
// How many times a path was sent to the file system for canonicalisation (a test hook: a path refused on the text must
// leave this unchanged).
inline std::atomic<unsigned long>& CanonicalCalls() { static std::atomic<unsigned long> n{0}; return n; }

// `p` made absolute and canonical as far as it exists (links followed), without throwing.
inline bool Canonical(const std::filesystem::path& p, std::filesystem::path& out) {
    ++CanonicalCalls();
    std::error_code ec;
    std::filesystem::path abs = std::filesystem::absolute(p, ec);
    if (ec) return false;
    out = std::filesystem::weakly_canonical(abs, ec);
    if (ec) return false;
    out = out.lexically_normal();
    return true;
}

inline bool SameComponent(const std::filesystem::path& a, const std::filesystem::path& b) {
#ifdef _WIN32
    std::wstring x = a.native(), y = b.native();   // Windows paths compare without regard to case
    if (x.size() != y.size()) return false;
    for (std::size_t i = 0; i < x.size(); ++i) if (towlower(x[i]) != towlower(y[i])) return false;
    return true;
#else
    return a == b;
#endif
}

// True when `p` is `root` or lies below it, component by component (so "/proj2" is not inside "/proj").
inline bool Inside(const std::filesystem::path& p, const std::filesystem::path& root) {
    auto r = root.begin(), q = p.begin();
    for (; r != root.end(); ++r, ++q) {
        if (r->empty()) continue;   // a trailing separator
        if (q == p.end() || !SameComponent(*r, *q)) return false;
    }
    return true;
}

enum class Kind { Refused, Relative, Absolute };

// A Windows reserved device name: CON PRN AUX NUL COM1-9 LPT1-9, any case, with or without an extension ("con.png",
// "NUL.tar.gz"); spaces before the extension are ignored ("con .png"). Text only.
inline bool IsReservedDeviceName(const std::string& comp) {
    std::string stem = comp.substr(0, comp.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    if (stem.size() != 3 && stem.size() != 4) return false;
    std::string u;
    for (char c : stem) u += (char)std::toupper((unsigned char)c);
    if (u == "CON" || u == "PRN" || u == "AUX" || u == "NUL") return true;
    return u.size() == 4 && (u.compare(0, 3, "COM") == 0 || u.compare(0, 3, "LPT") == 0) && u[3] >= '1' && u[3] <= '9';
}

// A component Windows would not keep as written: a reserved device name, or a trailing '.' or space ("." and ".." are
// the normal dot components). Refused on every platform so a model behaves the same everywhere.
inline bool IsWindowsHostileComponent(const std::string& comp) {
    if (comp.empty() || comp == "." || comp == "..") return false;
    if (comp.back() == '.' || comp.back() == ' ') return true;
    return IsReservedDeviceName(comp);
}

// The text-only screen (slashes already forward). Nothing here touches the disk.
inline Kind Screen(const std::string& p, std::string* why) {
    auto refuse = [&](const char* w) { if (why) *why = w; return Kind::Refused; };
    if (p.empty()) return refuse("an empty file name");
    if (p.find('\0') != std::string::npos) return refuse("a file name with a NUL character");
    // Not UTF-8: on Windows std::filesystem::u8path throws on such text, and no real file has that name.
    if (!utf8::IsValid(p)) return refuse("a file name that is not valid UTF-8");
    if (p.find_first_of("?*\"<>|") != std::string::npos) return refuse("a file name with a wildcard or device character");
    if (p.size() >= 2 && p[0] == '/' && p[1] == '/') return refuse("a network or device path (\\\\host\\share, \\\\?\\) is not allowed");
    {
        std::size_t i = 0;
        while (i <= p.size()) {
            std::size_t j = p.find('/', i);
            if (j == std::string::npos) j = p.size();
            if (IsWindowsHostileComponent(p.substr(i, j - i)))
                return refuse("a file name Windows reads as another name (a device name such as CON or NUL, or a trailing '.' or space)");
            i = j + 1;
        }
    }
    const std::size_t colon = p.find(':');
    if (colon != std::string::npos) {
        const bool drive = colon == 1 && std::isalpha((unsigned char)p[0]) && p.size() > 2 && p[2] == '/' &&
                           p.find(':', 2) == std::string::npos;
        if (!drive) return refuse("a ':' is only allowed after a drive letter (C:/...)");
        return Kind::Absolute;
    }
    return p[0] == '/' ? Kind::Absolute : Kind::Relative;
}

// A file name as it can be shown in a log line: control bytes, and every byte above 127 when the text is not valid UTF-8,
// are written as \xNN ("caf\xE9.png"); valid UTF-8 ("café.png") is left as it is.
inline std::string Printable(const std::string& s) {
    const bool utf8ok = utf8::IsValid(s);
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        const unsigned char c = (unsigned char)ch;
        if (c < 0x20 || c == 0x7F || (!utf8ok && c >= 0x80)) { out += "\\x"; out += hex[c >> 4]; out += hex[c & 15]; }
        else out += ch;
    }
    return out;
}

// "a/./b/../c" -> {"a", "c"}. False when a ".." climbs above the start.
inline bool NormalizeRelative(const std::string& p, std::vector<std::string>& parts) {
    parts.clear();
    std::size_t i = 0;
    while (i <= p.size()) {
        std::size_t j = p.find('/', i);
        if (j == std::string::npos) j = p.size();
        const std::string comp = p.substr(i, j - i);
        i = j + 1;
        if (comp.empty() || comp == ".") continue;
        if (comp == "..") {
            if (parts.empty()) return false;
            parts.pop_back();
            continue;
        }
        parts.push_back(comp);
    }
    return true;
}

inline int Depth(const std::filesystem::path& p) {
    int n = 0;
    for (const auto& c : p.relative_path()) if (!c.empty()) ++n;
    return n;
}

// Every home folder the environment names: HOME, USERPROFILE, and HOMEDRIVE + HOMEPATH. All three are looked at on every
// platform (so the check can be tested anywhere); the ones that are unset or empty are skipped.
inline std::vector<std::filesystem::path> HomeFolders() {
    std::vector<std::string> names;
    auto add = [&](const char* v) { if (v && *v) names.push_back(v); };
    add(std::getenv("HOME"));
#if !defined(OKAY_XBOX_UWP)   // no user profile folder in a UWP app
    add(std::getenv("USERPROFILE"));
#endif
    const char* drive = std::getenv("HOMEDRIVE");
    const char* path = std::getenv("HOMEPATH");
    if (drive && *drive && path && *path) names.push_back(std::string(drive) + path);
    std::vector<std::filesystem::path> out;
    for (const std::string& n : names) {
        std::filesystem::path c;
        if (Canonical(std::filesystem::u8path(n), c)) out.push_back(std::move(c));
    }
    return out;
}
} // namespace texture_path_detail

/// Set the folders whose files a model may name by absolute path or by "..". Replaces the previous list. A folder is
/// refused (left out) unless it is absolute, exists, is at least two levels deep, and is neither a drive or file-system
/// root nor the user's home folder or a folder holding it. Empty entries are ignored. Returns how many were kept.
/// Thread-safe.
inline std::size_t SetModelTextureRoots(const std::vector<std::string>& roots) {
    namespace d = texture_path_detail;
    std::vector<d::Root> list;
    const std::vector<std::filesystem::path> homes = d::HomeFolders();
    for (const std::string& r : roots) {
        if (r.empty() || r.find('\0') != std::string::npos) continue;
        const std::filesystem::path given = std::filesystem::u8path(r);
        if (!given.is_absolute()) continue;
        std::error_code ec;
        if (!std::filesystem::is_directory(given, ec) || ec) continue;
        d::Root root;
        root.lexical = given.lexically_normal();
        if (!d::Canonical(given, root.canonical)) continue;
        if (d::Depth(root.lexical) < 2 || d::Depth(root.canonical) < 2) continue;   // "/", "C:/", "/home"
        bool holdsHome = false;                                                    // the home folder or above it
        for (const auto& home : homes) if (d::Inside(home, root.canonical)) holdsHome = true;
        if (holdsHome) continue;
        list.push_back(std::move(root));
    }
    const std::size_t kept = list.size();
    d::Guard lock;
    d::Roots() = std::move(list);
    return kept;
}

/// The allowed roots (canonical, UTF-8).
inline std::vector<std::string> ModelTextureRoots() {
    texture_path_detail::Guard lock;
    std::vector<std::string> out;
    for (const auto& p : texture_path_detail::Roots()) out.push_back(p.canonical.u8string());
    return out;
}

/// The path to load for a file a model names (`written`, as the file wrote it), or "" when it must not be loaded.
/// `modelDir` is the model file's folder with its trailing slash, or "" for the current folder.
inline std::string ResolveModelTexturePath(std::string written, const std::string& modelDir) {
    namespace d = texture_path_detail;
    namespace fs = std::filesystem;
    for (char& c : written) if (c == '\\') c = '/';
    std::string why;
    const d::Kind kind = d::Screen(written, &why);
    if (kind == d::Kind::Refused) {
        Log::Warning("File '", d::Printable(written), "' (named by a model in '", d::Printable(modelDir.empty() ? std::string(".") : modelDir),
                     "') was not loaded: ", why, ".");
        return {};
    }
    std::vector<d::Root> roots;
    {
        d::Guard lock;
        roots = d::Roots();
    }
    auto insideARoot = [&](const fs::path& real) {
        for (const auto& root : roots) if (d::Inside(real, root.canonical)) return true;
        return false;
    };
    std::vector<std::string> parts;
    if (kind == d::Kind::Relative && d::NormalizeRelative(written, parts)) {
        if (parts.empty()) return {};   // "." or "./": the folder itself is not a file
        std::string rel;
        for (const std::string& p : parts) { if (!rel.empty()) rel += '/'; rel += p; }
        const std::string joined = modelDir + rel;
        // Inside the model's folder on the text; links on the disk must not lead out of it (or out of every root).
        fs::path base, real;
        if (!d::Canonical(fs::u8path(modelDir.empty() ? std::string(".") : modelDir), base)) return {};
        if (!d::Canonical(fs::u8path(joined), real)) return {};
        if (d::Inside(real, base) || insideARoot(real)) return joined;
        return {};
    }
    // Absolute, or climbing out of the model's folder: only inside an allowed root, first on the text, then for real.
    if (roots.empty()) return {};
    std::error_code ec;
    fs::path lexical;
    if (kind == d::Kind::Absolute) lexical = fs::u8path(written).lexically_normal();
    else {
        const fs::path base = fs::absolute(fs::u8path(modelDir.empty() ? std::string(".") : modelDir), ec);
        if (ec) return {};
        lexical = (base / fs::u8path(written)).lexically_normal();
    }
    bool textInside = false;
    for (const auto& root : roots)
        if (d::Inside(lexical, root.lexical) || d::Inside(lexical, root.canonical)) { textInside = true; break; }
    if (!textInside) return {};   // refused before the disk is touched
    fs::path real;
    if (!d::Canonical(lexical, real)) return {};
    return insideARoot(real) ? real.u8string() : std::string();
}

/// Find the picture a model names when the written path does not lead to it as written: the exporter's machine had
/// another folder layout (an absolute "C:\\Users\\...\\Assets\\Game\\Art\\Textures\\x.png"), or the model was moved.
/// Tried in order, each through ResolveModelTexturePath (so the same safety rules hold: nothing outside the model's
/// folder unless it is inside an allowed root, normally the open project) and kept only when the file exists:
///   1. the path as written;
///   2. the written path's trailing parts, longest first, under the model's folder and each folder above it (at most
///      `maxUp` levels): "Art/Textures/x.png", then "Textures/x.png", then "x.png";
///   3. "Textures/x.png" and "textures/x.png" under the model's folder and each folder above it (a sibling Textures
///      folder, as Unity projects keep them).
/// `modelDir` ends with a slash, or is "" for the current folder. Returns "" when nothing was found.
inline std::string FindModelTexture(std::string written, const std::string& modelDir, int maxUp = 6) {
    namespace fs = std::filesystem;
    for (char& c : written) if (c == '\\') c = '/';
    auto found = [&](const std::string& candidate) -> std::string {
        const std::string r = ResolveModelTexturePath(candidate, modelDir);
        std::error_code ec;
        return (!r.empty() && fs::is_regular_file(fs::u8path(r), ec)) ? r : std::string();
    };
    if (std::string r = found(written); !r.empty()) return r;
    std::vector<std::string> parts;
    for (std::size_t a = 0; a <= written.size();) {
        std::size_t b = written.find('/', a);
        if (b == std::string::npos) b = written.size();
        const std::string part = written.substr(a, b - a);
        if (!part.empty() && part != "." && part != ".." && part.find(':') == std::string::npos) parts.push_back(part);
        a = b + 1;
    }
    if (parts.empty()) return {};
    std::string up;
    std::vector<std::string> ups;
    for (int u = 0; u <= maxUp; ++u) { ups.push_back(up); up += "../"; }
    const std::size_t n = parts.size();
    for (std::size_t k = n; k >= 1; --k) {   // the longest trailing part first: the most specific match wins
        std::string tail;
        for (std::size_t i = n - k; i < n; ++i) { if (!tail.empty()) tail += '/'; tail += parts[i]; }
        for (const std::string& u : ups) if (std::string r = found(u + tail); !r.empty()) return r;
        if (k == 1) break;
    }
    for (const std::string& u : ups)
        for (const char* dir : {"Textures/", "textures/"})
            if (std::string r = found(u + dir + parts.back()); !r.empty()) return r;
    return {};
}

} // namespace okay
