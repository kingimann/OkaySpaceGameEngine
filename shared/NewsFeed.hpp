#pragma once
// The news feed: the release notes the launcher has seen, kept in news.cfg beside it (newest release first, up to 12). The
// file part was moved out of launcher/NewsHistory.cpp (2026-11-30) so OkayConsole's News cards show the same notes as the
// launcher's What's New page (docs/platform/okayconsole.md "One experience"); the launcher still fetches and records them.
// The file: "v\t<version>" starts a release, "l\t<text>" is one of its notes. Pure, header-only, no threads. Our own code.
// Tests: tests/test_program_link.cpp (the news part).
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace okaynews {

struct Release { std::string ver; std::vector<std::string> lines; };

inline std::vector<Release> ParseHistory(const std::string& text) {
    std::vector<Release> out;
    std::istringstream f(text);
    std::string ln;
    while (std::getline(f, ln)) {
        while (!ln.empty() && (ln.back() == '\r' || ln.back() == '\n')) ln.pop_back();
        if (ln.size() < 3 || ln[1] != '\t') continue;
        if (ln[0] == 'v') out.push_back({ln.substr(2), {}});
        else if (ln[0] == 'l' && !out.empty()) out.back().lines.push_back(ln.substr(2));
    }
    return out;
}
inline std::string HistoryText(const std::vector<Release>& history) {
    std::string t;
    for (const Release& r : history) {
        t += "v\t" + r.ver + "\n";
        for (const std::string& l : r.lines) t += "l\t" + l + "\n";
    }
    return t;
}
inline std::vector<Release> ReadHistory(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    return ParseHistory(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
}

/// One news card: a note of a release and the line under it ("What's new in v2.910.0").
struct Card { std::string key, title, line; };
/// Up to `max` cards: the newest release's notes first, then the one before it. A note's leading "- " / "* " is dropped.
inline std::vector<Card> Cards(const std::vector<Release>& history, std::size_t max) {
    std::vector<Card> out;
    for (const Release& r : history) {
        const std::string v = r.ver.empty() || r.ver[0] == 'v' ? r.ver : "v" + r.ver;
        for (std::size_t i = 0; i < r.lines.size() && out.size() < max; ++i) {
            std::string t = r.lines[i];
            while (!t.empty() && (t[0] == '-' || t[0] == '*' || t[0] == ' ')) t.erase(0, 1);
            if (t.empty()) continue;
            out.push_back({"news:" + r.ver + ":" + std::to_string(i), t, "What's new in " + v});
        }
        if (out.size() >= max) break;
    }
    return out;
}

}  // namespace okaynews
