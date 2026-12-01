#pragma once
// Long paths on Windows, header-only, for every program that touches install folders: OkayInstaller's core
// (installer/core/include/okayinstall/LongPath.hpp wraps this), its Windows backend and program, and the launcher's own file
// code (Verify files, the Versions page, the self-updater). docs/engine/okayinstaller_plan.md, stages 7 and 8.
//
// Windows limits a path to 260 characters (MAX_PATH) unless the path is written in the "extended-length" form: "\\?\"
// before a drive path ("\\?\C:\Games\...") or "\\?\UNC\" in place of the two backslashes of a network path
// ("\\?\UNC\server\share\..."). In that form the Unicode file functions take paths of about 32 767 characters. The form
// is passed to the file system as it is: Windows does not turn "/" into "\", does not resolve "." or "..", and does not
// trim a trailing dot or space. So only an absolute, normalised path may be put in that form; anything else is refused
// and used as it is (a short relative path still works the ordinary way).
//
// Two kinds of places, two forms:
//   * a file call (std::filesystem, CreateFileW, MoveFileExW, _wfopen, the streams, WinVerifyTrust's file, the .lnk file a
//     shortcut is saved to): SysPath(), the extended form for long paths;
//   * a path kept for, or handed to, another program (a value in the registry, the target, working folder and icon written
//     inside a .lnk, ShellExecuteExW, a command line, the Restart Manager's list, any text a person reads): PlainPath(),
//     never the extended form. Those places are read by Explorer, the shell and other programs, which take the path as
//     it is; past MAX_PATH they work only when the PC's LongPathsEnabled setting is on. PastMaxPath() says when that is so,
//     so the caller can log it. We never change that setting.
//
// Only paths of kExtendedFrom characters or more are converted: shorter ones work without it and keep the exact behaviour
// they had before. Written from Microsoft's "Naming Files, Paths, and Namespaces" and "Maximum Path Length Limitation"
// pages. Our own code. The conversions are pure functions, tested on every OS; their use is Windows only and was not run on
// Windows here.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <io.h>   // _wfindfirst64 / _wfindnext64 / _findclose: the C runtime's directory listing (see ListDir)
#endif

namespace okaylongpath {

namespace fs = std::filesystem;

/// Paths at least this long (in UTF-16 units) are put in the extended form on Windows. CreateDirectoryW's ordinary limit
/// is MAX_PATH minus 12 (248); 240 leaves room for the temporary names a caller adds to a path.
inline constexpr std::size_t kExtendedFrom = 240;

/// MAX_PATH: 260 UTF-16 units including the terminating NUL, so an ordinary path holds at most 259 characters.
inline constexpr std::size_t kMaxPath = 260;

namespace detail {

inline constexpr std::wstring_view kPrefix = L"\\\\?\\";        // \\?\  .
inline constexpr std::wstring_view kUncPrefix = L"\\\\?\\UNC\\"; // \\?\UNC\  .

inline bool Refuse(std::string* why, const char* text) {
    if (why) *why = text;
    return false;
}

inline bool StartsWith(std::wstring_view s, std::wstring_view head) { return s.size() >= head.size() && s.substr(0, head.size()) == head; }

inline bool IsAsciiLetter(wchar_t c) { return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z'); }

// The parts of `rest` between backslashes (empty parts dropped: "a\\b\" -> a, b). False when one may not go into the
// extended form.
inline bool SplitParts(std::wstring_view rest, std::vector<std::wstring_view>& parts, std::string* why) {
    std::size_t i = 0;
    while (i <= rest.size()) {
        std::size_t j = rest.find(L'\\', i);
        if (j == std::wstring_view::npos) j = rest.size();
        const std::wstring_view part = rest.substr(i, j - i);
        if (!part.empty()) {
            if (part == L"." || part == L"..") return Refuse(why, "the path has a \".\" or \"..\" part (normalise it first)");
            if (part.back() == L'.' || part.back() == L' ') return Refuse(why, "a part of the path ends in a dot or a space");
            parts.push_back(part);
        }
        i = j + 1;
    }
    return true;
}

inline void Join(std::wstring& out, const std::vector<std::wstring_view>& parts) {
    for (std::size_t k = 0; k < parts.size(); ++k) {
        if (k) out += L'\\';
        out.append(parts[k].data(), parts[k].size());
    }
}

}  // namespace detail

/// True when `p` (wide characters) is already in the extended form ("\\?\...").
inline bool IsExtended(std::wstring_view p) { return detail::StartsWith(p, detail::kPrefix); }

/// The extended-length form of a Windows path (written with wide characters, either slash). Rules:
///   "C:\a\b" or "C:/a/b"      -> "\\?\C:\a\b"
///   "\\server\share\a"        -> "\\?\UNC\server\share\a"
///   "\\?\..." already          -> unchanged
/// Slashes become backslashes, repeated separators become one, and a trailing separator is dropped (except after the
/// drive: "\\?\C:\"). Refused (empty result, `why` says why): relative paths ("a\b"), drive-relative ones ("C:a"),
/// rooted ones without a drive ("\a"), device paths ("\\.\"), a UNC path without a share, "." or ".." parts, parts that
/// end in a dot or a space (the extended form would keep them, and Explorer could not open the result), and NUL.
inline std::wstring ToExtendedLength(std::wstring_view in, std::string* why = nullptr) {
    using namespace detail;
    if (in.empty()) { Refuse(why, "the path is empty"); return {}; }
    if (in.find(L'\0') != std::wstring_view::npos) { Refuse(why, "the path holds a NUL character"); return {}; }
    if (StartsWith(in, kPrefix)) return std::wstring(in);   // already in the extended form: Windows takes it as it is
    std::wstring s(in);
    for (wchar_t& c : s)
        if (c == L'/') c = L'\\';
    if (StartsWith(s, L"\\\\.\\") || StartsWith(s, kPrefix)) {   // "\\.\" devices, or "//?/" written with slashes
        Refuse(why, "device paths are not converted");
        return {};
    }
    std::vector<std::wstring_view> parts;
    std::wstring out;
    const std::wstring_view sv(s);
    if (StartsWith(sv, L"\\\\")) {   // \\server\share\...
        if (!SplitParts(sv.substr(2), parts, why)) return {};
        if (parts.size() < 2) { Refuse(why, "a network path needs a server and a share"); return {}; }
        out.assign(kUncPrefix.data(), kUncPrefix.size());
        Join(out, parts);
        return out;
    }
    if (sv.size() >= 2 && IsAsciiLetter(sv[0]) && sv[1] == L':') {
        if (sv.size() == 2 || sv[2] != L'\\') { Refuse(why, "a drive-relative path (\"C:folder\") is not absolute"); return {}; }
        if (!SplitParts(sv.substr(3), parts, why)) return {};
        out.assign(kPrefix.data(), kPrefix.size());
        out += sv[0];
        out += L":\\";
        Join(out, parts);
        return out;
    }
    if (!sv.empty() && sv[0] == L'\\') { Refuse(why, "a path from the root of the current drive (\"\\folder\") has no drive"); return {}; }
    Refuse(why, "a relative path cannot be put in the extended form");
    return {};
}

/// The ordinary form of an extended-length path ("\\?\C:\a" -> "C:\a", "\\?\UNC\s\x" -> "\\s\x"); others unchanged.
inline std::wstring FromExtendedLength(std::wstring_view p) {
    using namespace detail;
    if (StartsWith(p, kUncPrefix)) return L"\\\\" + std::wstring(p.substr(kUncPrefix.size()));
    if (StartsWith(p, kPrefix)) return std::wstring(p.substr(kPrefix.size()));
    return std::wstring(p);
}

/// SysPath's decision on a Windows path that is already absolute and normalised: its extended form when it is at least
/// kExtendedFrom characters long and can be converted; otherwise the path as it is. Pure, so it is tested on every OS.
inline std::wstring ExtendedIfLong(std::wstring_view absoluteNormal) {
    if (absoluteNormal.size() < kExtendedFrom || IsExtended(absoluteNormal)) return std::wstring(absoluteNormal);
    std::wstring x = ToExtendedLength(absoluteNormal);
    return x.empty() ? std::wstring(absoluteNormal) : x;
}

/// True when a path kept for, or handed to, another program (PlainPath) is too long for Windows' ordinary limit, so that
/// program opens it only when the PC's LongPathsEnabled setting is on (and the program itself opts in). Pure.
inline bool PastMaxPath(std::wstring_view plain) { return FromExtendedLength(plain).size() >= kMaxPath; }

/// The path to give the operating system's file calls: on Windows, the extended form of an absolute path of kExtendedFrom
/// characters or more (made absolute and normalised first; when it cannot be converted, `p` as it is). Elsewhere `p` itself.
inline fs::path SysPath(const fs::path& p) {
#if defined(_WIN32)
    const std::wstring& w = p.native();
    if (w.size() < kExtendedFrom || IsExtended(w)) return p;
    std::error_code ec;
    fs::path full = p.is_absolute() ? p : fs::absolute(p, ec);
    if (ec) return p;
    full = full.lexically_normal();
    return fs::path(ExtendedIfLong(full.native()));
#else
    return p;
#endif
}

/// The ordinary form of `p`: what to keep in the registry or a shortcut, hand to the shell or another program, compare with
/// paths the person gave, or show. A path from a directory listing of SysPath(dir) is in the extended form; this undoes it.
inline fs::path PlainPath(const fs::path& p) {
#if defined(_WIN32)
    if (!IsExtended(p.native())) return p;
    return fs::path(FromExtendedLength(p.native()));
#else
    return p;
#endif
}

/// The length of PlainPath(p) in UTF-16 units, as Windows counts it, on every OS (pure: on other systems the UTF-8 text is
/// counted, a character above U+FFFF as two units).
inline std::size_t WindowsLength(const fs::path& p) {
#if defined(_WIN32)
    return PlainPath(p).native().size();
#else
    const std::string s = p.u8string();
    std::size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) == 0x80) continue;   // a continuation byte
        n += c >= 0xF0 ? 2 : 1;             // four-byte sequences are a surrogate pair in UTF-16
    }
    return n;
#endif
}

/// PastMaxPath for a path object, counted as Windows counts it (WindowsLength), on every OS: the decision is the same
/// everywhere, so it is tested on Linux; only Windows has the limit.
inline bool PastMaxPath(const fs::path& p) { return WindowsLength(p) >= kMaxPath; }

/// std::filesystem::create_directories through SysPath: each missing folder from the deepest existing one down is made
/// with its own extended path, so a long chain of folders can be made on Windows. False with `ec` set when a folder
/// could not be made (or something that is not a folder is in the way); true otherwise, also when all were there.
inline bool MakeDirs(const fs::path& dir, std::error_code& ec) {
    ec.clear();
    if (dir.empty()) { ec = std::make_error_code(std::errc::invalid_argument); return false; }
    // From the folder up to the first one that is there: those are the ones to make.
    std::vector<fs::path> missing;
    fs::path cur = dir.lexically_normal();
    if (cur.filename().empty() && cur.has_relative_path()) cur = cur.parent_path();   // "a/b/" -> "a/b"
    while (!cur.empty() && cur.has_relative_path()) {
        std::error_code e;
        const fs::file_status st = fs::status(SysPath(cur), e);
        if (st.type() == fs::file_type::directory) break;
        if (st.type() != fs::file_type::not_found) {
            ec = e ? e : std::make_error_code(std::errc::not_a_directory);
            return false;
        }
        missing.push_back(cur);
        const fs::path parent = cur.parent_path();
        if (parent == cur) break;
        cur = parent;
    }
    for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
        std::error_code e;
        if (fs::create_directory(SysPath(*it), e) || !e) continue;
        std::error_code e2;
        if (fs::is_directory(SysPath(*it), e2)) continue;   // made by someone else in the meantime
        ec = e;
        return false;
    }
    return true;
}

// ---- folders: listing, walking, removing (stage 8) ----------------------------------------------------------------------
// MinGW's std::filesystem lists a folder through the C runtime's _wopendir, which first makes the path absolute in a buffer
// of MAX_PATH characters. A path longer than that (even in the "\\?\" form) does not fit, and the listing that comes back
// was found, under Wine, to be the CURRENT folder's: so directory_iterator, recursive_directory_iterator, remove_all and
// is_empty must never be given a path that long. These functions list with _wfindfirst64 on the "\\?\" form instead (it
// hands the pattern to FindFirstFileW as it is) and build every child's path from the folder's ordinary path, so callers
// never see the prefix. On other systems they are std::filesystem's own walks.

/// One entry of a folder: its path (the folder's path as given, plus the name), and what it is. A link or junction is never
/// followed: `link` is true and `directory` false for it.
struct DirEntry {
    fs::path path;
    bool directory = false;
    bool link = false;
};

/// The entries of `dir` (not "." or ".."), in the order the system gives them. False with `ec` set when it cannot be listed.
inline bool ListDir(const fs::path& dir, std::vector<DirEntry>& out, std::error_code& ec) {
    out.clear();
    ec.clear();
#if defined(_WIN32)
    const fs::path sys = SysPath(dir);
    std::error_code e;
    const fs::file_status st = fs::symlink_status(sys, e);
    if (e || st.type() != fs::file_type::directory) {
        ec = e ? e : std::make_error_code(std::errc::not_a_directory);
        return false;
    }
    std::wstring pattern = sys.native();
    if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/') pattern += L'\\';
    pattern += L'*';
    _wfinddata64_t d;
    const intptr_t h = _wfindfirst64(pattern.c_str(), &d);
    if (h == -1) { ec = std::make_error_code(std::errc::io_error); return false; }
    do {
        const std::wstring name = d.name;
        if (name == L"." || name == L"..") continue;
        DirEntry entry;
        entry.path = dir / name;
        entry.directory = (d.attrib & _A_SUBDIR) != 0;
        if (d.attrib & 0x400u) {   // FILE_ATTRIBUTE_REPARSE_POINT: a link or a junction, whatever the library says
            entry.directory = false;
            entry.link = true;
        } else if (entry.directory) {   // a junction or a folder link is listed as a folder: never walk into it
            std::error_code e2;
            if (fs::symlink_status(SysPath(entry.path), e2).type() != fs::file_type::directory) { entry.directory = false; entry.link = true; }
        } else {
            std::error_code e2;
            entry.link = fs::symlink_status(SysPath(entry.path), e2).type() == fs::file_type::symlink;
        }
        out.push_back(std::move(entry));
    } while (_wfindnext64(h, &d) == 0);
    _findclose(h);
    return true;
#else
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        DirEntry entry;
        entry.path = it->path();
        entry.link = it->is_symlink(e2);
        entry.directory = !entry.link && it->is_directory(e2);
        out.push_back(std::move(entry));
    }
    if (ec) { out.clear(); return false; }
    return true;
#endif
}

/// Every entry below `dir`, folders before their contents, links never followed. `visit` returns false to stop. At most
/// `maxEntries` entries. False with `ec` set when a folder could not be listed (what was visited stays visited).
inline bool WalkTree(const fs::path& dir, const std::function<bool(const DirEntry&)>& visit, std::error_code& ec,
                     std::size_t maxEntries = SIZE_MAX) {
    ec.clear();
    std::vector<fs::path> todo{dir};
    std::size_t seen = 0;
    while (!todo.empty()) {
        const fs::path cur = todo.back();
        todo.pop_back();
        std::vector<DirEntry> entries;
        if (!ListDir(cur, entries, ec)) return false;
        for (const DirEntry& e : entries) {
            if (seen++ >= maxEntries) return true;
            if (!visit(e)) return true;
            if (e.directory) todo.push_back(e.path);
        }
    }
    return true;
}

/// True when `dir` is a folder with nothing in it (std::filesystem::is_empty for folders, safe for long paths).
inline bool IsEmptyDir(const fs::path& dir, std::error_code& ec) {
    std::vector<DirEntry> entries;
    return ListDir(dir, entries, ec) && entries.empty();
}

/// std::filesystem::remove_all, safe for long paths: a link is removed, never followed. Returns how many entries were
/// removed; `ec` is set when one could not be (the walk goes on with the rest, as remove_all's does not, so as much as
/// possible is gone). Nothing there: 0, no error.
inline std::uintmax_t RemoveAll(const fs::path& p, std::error_code& ec) {
    ec.clear();
    std::error_code e;
    const fs::file_status st = fs::symlink_status(SysPath(p), e);
    if (st.type() == fs::file_type::not_found) return 0;
    if (e) { ec = e; return 0; }
    std::uintmax_t n = 0;
    if (st.type() == fs::file_type::directory) {
        std::vector<DirEntry> entries;
        if (!ListDir(p, entries, ec)) return 0;
        for (const DirEntry& c : entries) {
            std::error_code ce;
            if (c.directory) n += RemoveAll(c.path, ce);
            else if (fs::remove(SysPath(c.path), ce)) ++n;
            if (ce && !ec) ec = ce;
        }
    }
    std::error_code re;
    if (fs::remove(SysPath(p), re)) ++n;
    if (re && !ec) ec = re;
    return n;
}

}  // namespace okaylongpath
