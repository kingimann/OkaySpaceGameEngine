#pragma once
// Release notes as a small model (pure: no UI, no files, no globals), shared by the What's New page and anything else that shows
// notes (the update dialog can reuse it later). Written from the plain-text format of dist/CHANGELOG.txt and of the NOTES files the
// launcher fetches: our own code, no other project's.
//
//   Parse / ParseText   one release's lines -> a summary line, sections (New / Improved / Fixed / Other changes) and bullets
//   SummaryLine         the one line a folded release shows
//   SplitChangelog      a whole CHANGELOG.txt -> one block per version (with its date when the header has one)
//   Matches             the page's search: case-insensitive "contains", an empty search matches everything
//   FoldState           which releases are open: the newest by default, then what the person chose
//
// The full text is kept: nothing is dropped except one bullet longer than kMaxBulletBytes (cut with an ellipsis on a character
// boundary, so a broken notes file cannot fill the page).
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace okay::relnotes {

enum class Kind { New, Improved, Fixed, Other };
inline constexpr std::size_t kMaxBulletBytes = 1200;

struct Section {
    Kind kind = Kind::Other;
    std::string heading;                 // "New", "Improved", "Fixed", "Other changes"; empty for the one plain list of a release with no sections
    std::vector<std::string> bullets;    // wrapped source lines are joined with one space
};
struct Notes {
    std::string summary;                 // the line above the bullets in the changelog ("A web browser, JavaScript ..."), empty when there is none
    std::vector<Section> sections;
    int total = 0;                       // bullets in all sections
};
struct ChangelogBlock { std::string version, date; std::vector<std::string> lines; };

namespace detail {

inline std::string Lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a'); return s; }
inline std::string Trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}
inline std::vector<std::string> SplitLines(const std::string& t) {
    std::vector<std::string> out;
    for (std::size_t s = 0; s <= t.size();) {
        std::size_t e = t.find('\n', s);
        if (e == std::string::npos) { if (s < t.size()) out.push_back(t.substr(s)); break; }
        out.push_back(t.substr(s, e - s));
        s = e + 1;
    }
    return out;
}
inline std::string CutBullet(std::string s) {
    if (s.size() <= kMaxBulletBytes) return s;
    std::size_t cut = kMaxBulletBytes;
    while (cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80) --cut;   // not inside a UTF-8 character
    return s.substr(0, cut) + "\xE2\x80\xA6";
}
/// "- ", "* " or a bullet dot at the start (after the indent): the text after it, or false.
inline bool StripBullet(const std::string& t, std::string& rest) {
    if (t.size() >= 2 && (t[0] == '-' || t[0] == '*') && t[1] == ' ') { rest = Trim(t.substr(2)); return true; }
    if (t.size() >= 4 && t.compare(0, 3, "\xE2\x80\xA2") == 0 && t[3] == ' ') { rest = Trim(t.substr(4)); return true; }
    return false;
}
/// A section word on its own ("New", "## Fixed", "Improved:"): the kind, or false.
inline bool IsHeading(const std::string& t, Kind& k) {
    std::size_t a = 0;
    while (a < t.size() && (t[a] == '#' || t[a] == ' ')) ++a;
    std::size_t b = t.size();
    while (b > a && (t[b - 1] == ':' || t[b - 1] == ' ')) --b;
    const std::string w = Lower(t.substr(a, b - a));
    if (w == "new" || w == "added" || w == "what's new") k = Kind::New;
    else if (w == "improved" || w == "improvements" || w == "changed") k = Kind::Improved;
    else if (w == "fixed" || w == "fixes" || w == "bug fixes") k = Kind::Fixed;
    else return false;
    return true;
}
/// What a bullet says it is, from its first word. "New: x" / "Fixed: x" also lose the label (the section says it).
inline Kind Classify(std::string& text) {
    std::size_t e = 0;
    while (e < text.size() && text[e] != ' ' && text[e] != ':' && text[e] != ',') ++e;
    const std::string w = Lower(text.substr(0, e));
    Kind k = Kind::Other;
    if (w == "new" || w == "added" || w == "add" || w == "adds") k = Kind::New;
    else if (w == "improved" || w == "improves" || w == "faster" || w == "better" || w == "smoother") k = Kind::Improved;
    else if (w == "fixed" || w == "fix" || w == "fixes") k = Kind::Fixed;
    else return Kind::Other;
    if (e + 1 < text.size() && text[e] == ':' && text[e + 1] == ' ') {
        const std::string rest = Trim(text.substr(e + 1));
        if (!rest.empty()) text = rest;
    }
    return k;
}
inline const char* KindHeading(Kind k) {
    switch (k) { case Kind::New: return "New"; case Kind::Improved: return "Improved"; case Kind::Fixed: return "Fixed"; default: return "Other changes"; }
}

} // namespace detail

/// One release's lines (a leading "- " or an indent is fine, a line already stripped by the launcher is fine too).
inline Notes Parse(const std::vector<std::string>& lines) {
    using namespace detail;
    struct B { Kind kind; std::string text; };
    Notes n;
    std::vector<B> bs;
    bool anyMarker = false;
    for (const std::string& l : lines) { std::string r; if (StripBullet(Trim(l), r)) { anyMarker = true; break; } }
    bool open = false;            // the last bullet can take a wrapped line
    int bulletIndent = 0;
    bool headingSeen = false; Kind headKind = Kind::Other;
    std::vector<Kind> headOrder;  // headings in the order they appeared
    std::vector<int> bulletHeading;   // per bullet: index into headOrder, or -1
    int headIdx = -1;
    for (const std::string& raw : lines) {
        std::size_t ind = 0;
        while (ind < raw.size() && (raw[ind] == ' ' || raw[ind] == '\t')) ++ind;
        const std::string t = Trim(raw);
        if (t.empty()) { open = false; continue; }
        std::string rest;
        const bool isBullet = StripBullet(t, rest);
        Kind hk;
        if (!isBullet && IsHeading(t, hk)) {
            headingSeen = true; headKind = hk; open = false;
            headOrder.push_back(hk); headIdx = (int)headOrder.size() - 1;
            continue;
        }
        if (!isBullet && anyMarker && bs.empty() && n.summary.empty()) { n.summary = t; continue; }
        if (!isBullet && open && (int)ind > bulletIndent && !bs.empty()) { bs.back().text += " " + t; continue; }
        B b; b.text = isBullet ? rest : t;
        b.kind = headingSeen ? headKind : Classify(b.text);
        bs.push_back(b); bulletHeading.push_back(headingSeen ? headIdx : -1);
        open = true; bulletIndent = (int)ind;
    }
    for (B& b : bs) b.text = CutBullet(b.text);
    n.total = (int)bs.size();
    if (bs.empty()) return n;
    if (headingSeen) {   // the notes name their own sections: keep their order, merge repeats, loose bullets first as "Other changes"
        for (std::size_t i = 0; i < bs.size(); ++i) {
            const int hi = bulletHeading[i];
            Kind k = hi < 0 ? Kind::Other : headOrder[(std::size_t)hi];
            std::size_t s = 0;
            for (; s < n.sections.size(); ++s) if (n.sections[s].kind == k) break;
            if (s == n.sections.size()) { Section sec; sec.kind = k; sec.heading = KindHeading(k); n.sections.push_back(sec); }
            n.sections[s].bullets.push_back(bs[i].text);
        }
        return n;
    }
    bool any[4] = {false, false, false, false};
    for (const B& b : bs) any[(int)b.kind] = true;
    if (!any[0] && !any[1] && !any[2]) {   // nothing says what it is: one plain list
        Section sec; sec.kind = Kind::Other;
        for (const B& b : bs) sec.bullets.push_back(b.text);
        n.sections.push_back(sec);
        return n;
    }
    for (int k = 0; k < 4; ++k) {
        if (!any[k]) continue;
        Section sec; sec.kind = (Kind)k; sec.heading = KindHeading((Kind)k);
        for (const B& b : bs) if ((int)b.kind == k) sec.bullets.push_back(b.text);
        n.sections.push_back(sec);
    }
    return n;
}
inline Notes ParseText(const std::string& text) { return Parse(detail::SplitLines(text)); }

/// The one line a folded release shows: its own summary line, else "12 changes: 3 new, 2 fixed".
inline std::string SummaryLine(const Notes& n) {
    if (!n.summary.empty()) return n.summary;
    std::string s = std::to_string(n.total) + (n.total == 1 ? " change" : " changes");
    const char* words[3] = {"new", "improved", "fixed"};
    std::string detail;
    for (int k = 0; k < 3; ++k)
        for (const Section& sec : n.sections)
            if ((int)sec.kind == k && !sec.bullets.empty()) { if (!detail.empty()) detail += ", "; detail += std::to_string(sec.bullets.size()) + " " + words[k]; }
    return detail.empty() ? s : s + ": " + detail;
}

/// The search box: `hay` contains `needle` ignoring case; an empty (or blank) needle matches everything.
inline bool Matches(const std::string& hay, const std::string& needle) {
    const std::string n = detail::Lower(detail::Trim(needle));
    return n.empty() || detail::Lower(hay).find(n) != std::string::npos;
}

/// A whole CHANGELOG.txt: a version line at the left edge ("v2.904.1", "v2.904.0 (2026-11-20)", "v2.903.2 - 2026-11-18") starts a block.
inline std::vector<ChangelogBlock> SplitChangelog(const std::string& text) {
    using namespace detail;
    auto isDate = [](const std::string& d) {
        if (d.size() != 10) return false;
        for (std::size_t i = 0; i < 10; ++i) { if (i == 4 || i == 7) { if (d[i] != '-') return false; } else if (d[i] < '0' || d[i] > '9') return false; }
        return true;
    };
    std::vector<ChangelogBlock> out;
    for (const std::string& raw : SplitLines(text)) {
        std::string line = raw; while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        bool header = false;
        if (!line.empty() && line[0] != ' ' && line[0] != '\t') {
            std::size_t i = line[0] == 'v' ? 1 : 0, dots = 0, j = i;
            while (j < line.size() && ((line[j] >= '0' && line[j] <= '9') || line[j] == '.')) { if (line[j] == '.') ++dots; ++j; }
            if (j > i && dots >= 1 && line[i] >= '0' && line[i] <= '9' && line[j - 1] != '.') {
                std::string ver = line.substr(i, j - i), date;
                const std::string tail = Trim(line.substr(j));
                bool ok = tail.empty();
                if (!ok) {
                    std::size_t a = 0;
                    while (a < tail.size() && (tail[a] == '(' || tail[a] == '-' || tail[a] == ' ' || tail.compare(a, 3, "\xE2\x80\x94") == 0 || tail.compare(a, 3, "\xE2\x80\x93") == 0)) a += (tail[a] & 0x80) ? 3 : 1;
                    if (a + 10 <= tail.size() && isDate(tail.substr(a, 10))) { date = tail.substr(a, 10); ok = true; }
                }
                if (ok) { header = true; out.push_back({"v" + ver, date, {}}); }
            }
        }
        if (!header && !out.empty()) out.back().lines.push_back(line);
    }
    for (ChangelogBlock& b : out) {   // no blank lines at either end
        while (!b.lines.empty() && Trim(b.lines.back()).empty()) b.lines.pop_back();
        std::size_t a = 0; while (a < b.lines.size() && Trim(b.lines[a]).empty()) ++a;
        b.lines.erase(b.lines.begin(), b.lines.begin() + (std::ptrdiff_t)a);
    }
    return out;
}

/// Which releases are open on the page: the newest by default, older ones folded, then whatever the person chose. While a
/// search is typed, every release that matches is shown open (and goes back to the person's choice afterwards).
class FoldState {
public:
    bool IsOpen(const std::string& version, int index, bool searching) const {
        if (searching) return true;
        auto it = chosen_.find(version);
        return it != chosen_.end() ? it->second : index == 0;
    }
    void Set(const std::string& version, bool open) { chosen_[version] = open; }
private:
    std::map<std::string, bool> chosen_;
};

} // namespace okay::relnotes
