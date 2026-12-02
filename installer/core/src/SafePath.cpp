// OkayInstaller core: safe relative paths and install-folder checks (SafePath.hpp). Written from Microsoft's "Naming
// Files, Paths, and Namespaces" page (reserved names, characters, trailing dots and spaces), POSIX lstat(2) and the
// C++17 <filesystem> documentation. Folder comparison reuses okayproj::Normalized / IsSameOrInside
// (shared/ProjectDelete.hpp), the launcher's own "is this folder inside that one".
#include "okayinstall/SafePath.hpp"
#include "okayinstall/LongPath.hpp"

#include <system_error>

#include "ProjectDelete.hpp"
#include "okay/Core/StringUtil.hpp"

namespace okayinstall {

namespace {

bool No(std::string* why, const char* w) {
    if (why) *why = w;
    return false;
}

}  // namespace

bool IsReservedDeviceName(std::string_view part) {
    // The name before the first dot is what Windows checks ("nul.txt" is the device too).
    const std::string stem = okay::str::LowerAscii(std::string(part.substr(0, part.find('.'))));
    static const char* const kNames[] = {"con", "prn", "aux", "nul", "conin$", "conout$"};
    for (const char* n : kNames)
        if (stem == n) return true;
    if (stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '1' && stem[3] <= '9')
        return true;
    return false;
}

namespace {

// The lower-case partner of `c` in the blocks FoldNameCase covers, or `c` itself.
char32_t FoldCodePoint(char32_t c) {
    auto evenToOdd = [&](char32_t lo, char32_t hi) { return c >= lo && c <= hi && (c - lo) % 2 == 0; };
    if (c >= U'A' && c <= U'Z') return c + 0x20;
    if (c < 0x80) return c;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 0x20;                       // Latin-1: À..Þ (not ×)
    if (evenToOdd(0x100, 0x12F) || evenToOdd(0x132, 0x137) || evenToOdd(0x14A, 0x177)) return c + 1;   // Latin Extended-A
    if (c >= 0x139 && c <= 0x148 && (c - 0x139) % 2 == 0) return c + 1;
    if (c >= 0x179 && c <= 0x17E && (c - 0x179) % 2 == 0) return c + 1;
    if (c == 0x178) return 0xFF;                                                    // Ÿ / ÿ
    if (c >= 0x391 && c <= 0x3AB && c != 0x3A2) return c + 0x20;                    // Greek capitals
    if (c >= 0x400 && c <= 0x40F) return c + 0x50;                                  // Cyrillic Ѐ..Џ
    if (c >= 0x410 && c <= 0x42F) return c + 0x20;                                  // Cyrillic А..Я
    if (evenToOdd(0x460, 0x481) || evenToOdd(0x48A, 0x4BF) || evenToOdd(0x4D0, 0x52F)) return c + 1;
    if (c >= 0xFF21 && c <= 0xFF3A) return c + 0x20;                                // full-width Ａ..Ｚ
    return c;
}

void PutUtf8(std::string& out, char32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    else {
        out += char(0xF0 | (c >> 18));
        out += char(0x80 | ((c >> 12) & 0x3F));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    }
}

}  // namespace

std::string FoldNameCase(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    std::size_t i = 0;
    while (i < s.size()) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        std::size_t n = b < 0x80 ? 1 : (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 0;
        char32_t c = n == 1 ? b : n == 2 ? (b & 0x1F) : n == 3 ? (b & 0x0F) : (b & 0x07);
        bool valid = n != 0 && i + n <= s.size();
        for (std::size_t k = 1; valid && k < n; ++k) {
            const unsigned char cb = static_cast<unsigned char>(s[i + k]);
            if ((cb & 0xC0) != 0x80) valid = false;
            else c = (c << 6) | (cb & 0x3F);
        }
        // Over-long forms and surrogates are not letters: kept byte for byte, never folded into a real letter.
        const char32_t minimum = n == 2 ? 0x80 : n == 3 ? 0x800 : 0x10000;
        if (!valid || (n > 1 && c < minimum) || (c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF) {
            out += s[i];
            ++i;
            continue;
        }
        PutUtf8(out, FoldCodePoint(c));
        i += n;
    }
    return out;
}

bool IsSafeRelative(std::string_view rel, std::string* why) {
    if (rel.empty()) return No(why, "empty path");
    if (rel.size() > 400) return No(why, "path too long");
    if (rel.front() == '/') return No(why, "absolute path");
    for (unsigned char c : rel) {
        if (c < 0x20 || c == 0x7f) return No(why, "control character");
        switch (c) {
        case '\\': return No(why, "backslash");
        case ':': return No(why, "drive or stream (':')");
        case '<': case '>': case '"': case '|': case '?': case '*': return No(why, "a character Windows cannot store");
        default: break;
        }
    }
    std::size_t start = 0;
    bool first = true;
    for (;;) {
        const std::size_t slash = rel.find('/', start);
        const std::string_view part = rel.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        if (part.empty()) return No(why, "empty path part");
        if (part == "." || part == "..") return No(why, "'.' or '..' in the path");
        if (part.back() == '.' || part.back() == ' ') return No(why, "a part ends in a dot or a space");
        if (part.size() > 255) return No(why, "a part is longer than 255 characters");
        if (IsReservedDeviceName(part)) return No(why, "a reserved device name");
        if (first && okay::str::LowerAscii(std::string(part)) == kMetaDir) return No(why, "the installer's own folder");
        first = false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return true;
}

fs::path ResolveInside(const fs::path& root, std::string_view rel, std::string* why) {
    if (!IsSafeRelative(rel, why)) return {};
    const fs::path relPath = RelPath(rel);
    fs::path cur = root;
    std::size_t index = 0;
    const std::size_t count = std::size_t(std::distance(relPath.begin(), relPath.end()));
    for (const fs::path& part : relPath) {
        cur /= part;
        ++index;
        std::error_code ec;
        const fs::file_status st = fs::symlink_status(SysPath(cur), ec);
        if (ec || st.type() == fs::file_type::not_found) break;   // the rest does not exist yet: nothing to follow
        if (st.type() == fs::file_type::symlink) { No(why, "the path goes through a link"); return {}; }
        if (index < count && st.type() != fs::file_type::directory) { No(why, "a part of the path is a file, not a folder"); return {}; }
    }
    return root / relPath;
}

namespace {

// The nearest folder at or above `p` that exists, with links resolved, followed by the parts that do not exist yet.
fs::path RealLocation(const fs::path& p) {
    fs::path existing = p, rest;
    std::error_code ec;
    while (!existing.empty() && !fs::exists(SysPath(existing), ec)) {
        rest = existing.filename() / rest;
        const fs::path up = existing.parent_path();
        if (up == existing) break;
        existing = up;
    }
    fs::path real = fs::canonical(existing, ec);
    if (ec) return p;
    if (!rest.empty()) real /= rest;
    return real.lexically_normal();
}

std::string BadFolderReason(const fs::path& n, Scope scope, const Locations& loc) {
    if (n.relative_path().empty()) return "that is the root of a drive";
    for (const fs::path& f : loc.forbiddenTrees)
        if (!f.empty() && okayproj::IsSameOrInside(n, okayproj::Normalized(f))) return "that is a system folder";
    for (const fs::path& f : loc.forbiddenExact)
        if (!f.empty() && okayproj::IsSameOrInside(n, okayproj::Normalized(f)) &&
            okayproj::IsSameOrInside(okayproj::Normalized(f), n))
            return "pick a folder inside it, not the folder itself";
    if (scope == Scope::PerUser && !loc.systemPrograms.empty() && okayproj::IsSameOrInside(n, okayproj::Normalized(loc.systemPrograms)))
        return "an install for one person cannot go into the folder for every user's programs; choose \"install for everyone\"";
    if (scope == Scope::AllUsers && !loc.home.empty() && okayproj::IsSameOrInside(n, okayproj::Normalized(loc.home)))
        return "an install for everyone cannot go into one person's home folder";
    return "";
}

}  // namespace

TargetVerdict CheckTarget(const fs::path& target, Scope scope, const Platform& platform) {
    TargetVerdict v;
    if (target.empty()) { v.reason = "no folder given"; return v; }
    if (!target.is_absolute()) { v.reason = "give the full path of the folder"; return v; }
    for (const fs::path& part : target)
        if (part == "." || part == "..") { v.reason = "the path may not contain '.' or '..'"; return v; }
    fs::path n = target.lexically_normal();
    if (n.filename().empty() && n.has_relative_path()) n = n.parent_path();
    v.folder = n;

    std::error_code ec;
    const fs::file_status st = fs::symlink_status(SysPath(n), ec);
    if (!ec && st.type() == fs::file_type::symlink) { v.reason = "the folder is a link; give the real folder"; return v; }
    if (!ec && st.type() != fs::file_type::not_found && st.type() != fs::file_type::directory) {
        v.reason = "a file with that name already exists";
        return v;
    }

    const Locations loc = platform.Paths();
    std::string bad = BadFolderReason(n, scope, loc);
    if (bad.empty()) {
        const fs::path real = RealLocation(n);   // a link higher up may lead somewhere forbidden
        if (real != n) {
            bad = BadFolderReason(real, scope, loc);
            if (!bad.empty()) bad = "the path goes through a link to a place where " + bad;
        }
    }
    if (!bad.empty()) { v.reason = bad; return v; }

    if (!platform.CanWrite(n)) {
        if (scope == Scope::PerUser) {
            v.reason = "you cannot write to that folder without administrator rights; choose a folder of your own, or "
                       "install for everyone";
            return v;
        }
        if (!platform.IsElevated()) {
            v.needsElevation = true;
            v.reason = "installing there needs administrator rights";
        }
    }
    v.ok = true;
    return v;
}

}  // namespace okayinstall
