// okay-winrun's path rule (paths.hpp says what it is).
#include "paths.hpp"

#include "text.hpp"

#include <cctype>
#include <cstring>
#include <climits>
#include <dirent.h>
#include <unistd.h>

namespace okaywinrun {
namespace {

std::string LinuxPathFromUtf8(std::string p) {
    for (char& c : p) if (c == '\\') c = '/';
    if (p.compare(0, 4, "//?/") == 0) p.erase(0, 4);
    const bool drive = p.size() >= 2 && p[1] == ':' && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z'));
    if (drive) {
        p.erase(0, 2);
        if (p.empty()) p = "/";
    }
    return p;
}

}  // namespace

std::string LinuxPathFromWide(const char16_t* path) { return LinuxPathFromUtf8(Utf16ToUtf8(path)); }

std::string LinuxPathFromAnsi(const char* path) { return LinuxPathFromUtf8(path ? std::string(path) : std::string()); }

std::u16string WidePathFromLinux(const std::string& path) {
    std::u16string w = Utf8ToUtf16(path);
    for (char16_t& c : w) if (c == u'/') c = u'\\';
    if (!w.empty() && w[0] == u'\\') w.insert(0, u"Z:");
    return w;
}

std::string AbsoluteLinuxPath(const std::string& linuxPath) {
    std::string p = linuxPath;
    if (p.empty() || p[0] != '/') {
        std::vector<char> buf(PATH_MAX);
        p = std::string(getcwd(buf.data(), buf.size()) ? buf.data() : "/") + "/" + p;
    }
    std::vector<std::string> parts;
    for (size_t i = 0;;) {
        const size_t j = p.find('/', i);
        const std::string part = p.substr(i, j == std::string::npos ? std::string::npos : j - i);
        if (part == "..") { if (!parts.empty()) parts.pop_back(); }
        else if (!part.empty() && part != ".") parts.push_back(part);
        if (j == std::string::npos) break;
        i = j + 1;
    }
    std::string out;
    for (const std::string& part : parts) out += "/" + part;
    if (out.empty() || (p.size() > 1 && p.back() == '/')) out += "/";
    return out;
}

bool WildcardMatch(const char* pat, const char* name) {
    if (std::strcmp(pat, "*.*") == 0) return true;
    const char* starP = nullptr;
    const char* starN = nullptr;
    auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
    while (*name) {
        if (*pat == '*') { starP = pat++; starN = name; continue; }
        if (*pat == '?' || (*pat && same(*pat, *name))) { ++pat; ++name; continue; }
        if (!starP) return false;
        pat = starP + 1;
        name = ++starN;
    }
    while (*pat == '*' || (*pat == '.' && pat[1] == '*' && pat[2] == 0)) pat += (*pat == '*') ? 1 : 2;
    return *pat == 0;
}

bool MatchingNames(const std::string& spec, std::string& dir, std::vector<std::string>& names) {
    const size_t cut = spec.find_last_of('/');
    dir = cut == std::string::npos ? "." : (cut == 0 ? "/" : spec.substr(0, cut));
    const std::string pattern = cut == std::string::npos ? spec : spec.substr(cut + 1);
    DIR* d = opendir(dir.c_str());
    if (!d) return false;
    std::vector<std::string> dots, rest;
    for (dirent* e; (e = readdir(d)) != nullptr;) {
        const std::string name = e->d_name;
        if (!WildcardMatch(pattern.c_str(), name.c_str())) continue;
        (name == "." || name == ".." ? dots : rest).push_back(name);
    }
    closedir(d);
    if (dots.size() == 2 && dots[0] == "..") std::swap(dots[0], dots[1]);
    names = dots;
    names.insert(names.end(), rest.begin(), rest.end());
    return true;
}

}  // namespace okaywinrun
