// OkayInstaller core: long paths on Windows (LongPath.hpp). Written from Microsoft's "Naming Files, Paths, and
// Namespaces" and "Maximum Path Length Limitation" pages; our own code. The Windows half is compiled with MinGW and was
// not run on Windows here (unverified).
#include "okayinstall/LongPath.hpp"

#include <vector>

namespace okayinstall {

namespace {

constexpr std::wstring_view kPrefix = L"\\\\?\\";        // \\?\  .
constexpr std::wstring_view kUncPrefix = L"\\\\?\\UNC\\"; // \\?\UNC\  .

bool Refuse(std::string* why, const char* text) {
    if (why) *why = text;
    return false;
}

bool StartsWith(std::wstring_view s, std::wstring_view head) { return s.size() >= head.size() && s.substr(0, head.size()) == head; }

bool IsAsciiLetter(wchar_t c) { return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z'); }

// The parts of `rest` between backslashes (empty parts dropped: "a\\b\" -> a, b). False when one may not go into the
// extended form.
bool SplitParts(std::wstring_view rest, std::vector<std::wstring_view>& parts, std::string* why) {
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

void Join(std::wstring& out, const std::vector<std::wstring_view>& parts) {
    for (std::size_t k = 0; k < parts.size(); ++k) {
        if (k) out += L'\\';
        out.append(parts[k].data(), parts[k].size());
    }
}

}  // namespace

std::wstring ToExtendedLength(std::wstring_view in, std::string* why) {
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

std::wstring FromExtendedLength(std::wstring_view p) {
    if (StartsWith(p, kUncPrefix)) return L"\\\\" + std::wstring(p.substr(kUncPrefix.size()));
    if (StartsWith(p, kPrefix)) return std::wstring(p.substr(kPrefix.size()));
    return std::wstring(p);
}

fs::path SysPath(const fs::path& p) {
#if defined(_WIN32)
    const std::wstring& w = p.native();
    if (w.size() < kExtendedFrom || StartsWith(w, kPrefix)) return p;
    std::error_code ec;
    fs::path full = p.is_absolute() ? p : fs::absolute(p, ec);
    if (ec) return p;
    full = full.lexically_normal();
    const std::wstring x = ToExtendedLength(full.native());
    return x.empty() ? p : fs::path(x);
#else
    return p;
#endif
}

bool MakeDirs(const fs::path& dir, std::error_code& ec) {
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

}  // namespace okayinstall
