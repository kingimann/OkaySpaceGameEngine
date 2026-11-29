#pragma once
// news.cfg (the What's New history) as plain data: read and written without the launcher's globals so a test can round-trip it.
// Lines, one per row, key and text split by a tab:
//   v<TAB>v2.904.0   starts a release            l<TAB><text>   one of its notes        (the original format, unchanged)
//   m<TAB>1          the file knows "seen" marks  s<TAB>v2.904.0 the person has opened that release (the "New" badge is gone)
// An older launcher reads only v and l lines and skips the rest, so one file works for both. A file that has releases but no m
// line is from before the marks: everything in it counts as seen (nobody gets a "New" badge on releases they already had).
#include <istream>
#include <ostream>
#include <set>
#include <string>
#include <vector>

namespace okl {

struct NewsRelease { std::string ver; std::vector<std::string> lines; };

struct NewsFileData {
    std::vector<NewsRelease> releases;   // newest first
    std::set<std::string> seen;          // versions the person has opened
    bool legacy = false;                 // the file had releases and no marker (read from an older launcher)
};

inline NewsFileData ParseNewsFile(std::istream& in) {
    NewsFileData d;
    bool marker = false;
    std::string ln;
    while (std::getline(in, ln)) {
        while (!ln.empty() && (ln.back() == '\r' || ln.back() == '\n')) ln.pop_back();
        if (ln.size() < 3 || ln[1] != '\t') continue;
        if (ln[0] == 'v') d.releases.push_back({ln.substr(2), {}});
        else if (ln[0] == 'l' && !d.releases.empty()) d.releases.back().lines.push_back(ln.substr(2));
        else if (ln[0] == 's') d.seen.insert(ln.substr(2));
        else if (ln[0] == 'm') marker = true;
    }
    d.legacy = !marker && !d.releases.empty();
    if (d.legacy) for (const NewsRelease& r : d.releases) d.seen.insert(r.ver);
    return d;
}

inline void WriteNewsFile(std::ostream& out, const NewsFileData& d) {
    out << "m\t1\n";
    for (const NewsRelease& r : d.releases) {
        out << "v\t" << r.ver << "\n";
        for (const std::string& l : r.lines) out << "l\t" << l << "\n";
    }
    for (const NewsRelease& r : d.releases) if (d.seen.count(r.ver)) out << "s\t" << r.ver << "\n";
}

inline bool IsNewRelease(const NewsFileData& d, const std::string& ver) { return d.seen.count(ver) == 0; }
inline void MarkSeen(NewsFileData& d, const std::string& ver) { d.seen.insert(ver); }

} // namespace okl
