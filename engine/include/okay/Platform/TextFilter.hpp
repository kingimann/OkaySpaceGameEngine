#pragma once
// Text filter for what players post: names, bios, status lines, messages and workshop text are checked before they are sent
// (Apple App Review guideline 1.2 asks apps with user content for a way to filter objectionable material; reporting and
// blocking already exist: shared/UserReports.hpp, BlockList.hpp).
//
// It is BASIC, on purpose and honestly so:
//   - a short built-in list we wrote ourselves of plain slurs and sexual terms (no third-party word list, CLAUDE.md rule 19a),
//     plus the player's own words (AddWord / LoadUserList), so the list can grow without a new release;
//   - the text is folded first: ASCII letters to lower case, common look-alike symbols to letters ("0"->o, "1"/"!"/"|"->i,
//     "3"->e, "4"/"@"->a, "5"/"$"->s, "7"/"+"->t, "8"->b, "9"->g), "l" and "i" counted as one letter, any letter repeated as
//     often as the player likes ("fuuuck"), and three or more single letters in a row joined ("f u c k", "f.u.c.k");
//   - most words match only as a whole word (with an ending -s, -es, -ed, -er, -ers or -ing, a dropped "e" put back), so "Scunthorpe", "cockpit",
//     "raccoon" and "analysis" pass; a few long, unambiguous slurs also match inside a longer word.
// It does not understand meaning, other languages' words, spellings split across words ("ni gger"), pictures or context.
// Server-side moderation (reports, the staff word list chat_word_filter in docs/sql/admin.sql) stays the real safety net.
//
// Pure: no I/O apart from the explicit Load/Save of the user list, no threads, no allocation beyond the strings it returns.
// Written by us from the guideline's requirement and plain string processing; the word list is our own.
#include <cstddef>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

namespace okay::textfilter {

/// What Check found. `allowed` false: `term` is the list word that matched (for a log or the block-list editor; never shown
/// back to other players).
struct Verdict {
    bool allowed = true;
    std::string term;
};

/// The message to show when a text is refused.
inline const char* RefusalText() { return "That text has words that aren't allowed here. Please change it and try again."; }

namespace detail {
/// One byte folded: a letter (lower case, look-alikes mapped, l->i), a byte of a non-ASCII character (kept, so words in other
/// scripts stay whole), or 0 for a separator.
inline char Fold(unsigned char c) {
    if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
    switch (c) {
        case '0': return 'o';
        case '1': case '!': case '|': case 'l': return 'i';
        case '3': return 'e';
        case '4': case '@': return 'a';
        case '5': case '$': return 's';
        case '7': case '+': return 't';
        case '8': return 'b';
        case '9': return 'g';
        default: break;
    }
    if (c >= 'a' && c <= 'z') return (char)c;
    if (c >= 0x80) return (char)c;
    return 0;
}
/// A word as runs of one letter: "nigger" -> n1 i1 g2 e1 r1.
struct Run { char c; std::size_t n; };
inline std::vector<Run> Runs(const std::string& w) {
    std::vector<Run> out;
    for (char c : w) {
        if (!out.empty() && out.back().c == c) ++out.back().n;
        else out.push_back({c, 1});
    }
    return out;
}
/// Does the word `t` (its runs) match `s` (its runs) from run `at` of `s`? Same letters, each run of `s` at least as long as
/// the term's; with `whole`, the runs must cover all of `s`. The first and last run of the term may sit inside a longer run.
inline bool RunsMatch(const std::vector<Run>& s, std::size_t at, const std::vector<Run>& t, bool whole) {
    if (t.empty() || at + t.size() > s.size()) return false;
    if (whole && (at != 0 || t.size() != s.size())) return false;
    for (std::size_t k = 0; k < t.size(); ++k)
        if (s[at + k].c != t[k].c || s[at + k].n < t[k].n) return false;
    return true;
}
/// The folded word of a list entry (look-alikes and case folded the same way as the text).
inline std::string FoldWord(const std::string& w) {
    std::string o;
    for (unsigned char c : w) { const char f = Fold(c); if (f) o += f; }
    return o;
}
}  // namespace detail

/// The words of `text` after folding (see the top of the file), with runs of three or more single letters joined. Exposed
/// for tests.
inline std::vector<std::string> Words(const std::string& text) {
    std::vector<std::string> raw;
    std::string cur;
    for (unsigned char c : text) {
        const char f = detail::Fold(c);
        if (f) { cur += f; continue; }
        if (!cur.empty()) raw.push_back(cur);
        cur.clear();
    }
    if (!cur.empty()) raw.push_back(cur);
    std::vector<std::string> out;
    for (std::size_t i = 0; i < raw.size();) {
        std::size_t j = i;
        while (j < raw.size() && raw[j].size() == 1) ++j;
        if (j - i >= 3) {   // "f u c k": joined (and each letter kept as its own word too)
            std::string joined;
            for (std::size_t k = i; k < j; ++k) joined += raw[k];
            out.push_back(joined);
        }
        for (std::size_t k = i; k < (j > i ? j : i + 1); ++k) out.push_back(raw[k]);
        i = j > i ? j : i + 1;
    }
    return out;
}

class Filter {
public:
    /// One list entry. `anywhere`: also matches inside a longer word (only for long words that are never part of an
    /// everyday word).
    struct Term { std::string word; bool anywhere = false; };

    Filter() {
        // Our own short list: plain slurs and sexual terms, written for this filter. Kept small on purpose (see the top).
        static const Term kBuiltIn[] = {
            // slurs
            {"nigger", true}, {"nigga", true}, {"faggot", true}, {"fag", false}, {"retard", false}, {"tranny", false},
            {"kike", false}, {"spic", false}, {"chink", false}, {"wetback", true}, {"coon", false}, {"dyke", false},
            {"paki", false}, {"gook", false}, {"beaner", false}, {"towelhead", true},
            // sexual terms
            {"fuck", true}, {"cunt", false}, {"cock", false}, {"dick", false}, {"pussy", false}, {"slut", false},
            {"whore", false}, {"porn", false}, {"blowjob", true}, {"handjob", true}, {"dildo", true}, {"cum", false},
            {"rape", false}, {"rapist", false}, {"boobs", false}, {"tits", false}, {"anal", false}, {"hentai", false},
        };
        for (const Term& t : kBuiltIn) Add(t.word, t.anywhere, builtIn_);
    }

    /// Add a word of the player's own (whole-word match). Ignored when it folds to fewer than 2 letters. True when added.
    bool AddWord(const std::string& word) { return Add(word, false, user_); }
    /// Remove one of the player's own words (built-in words cannot be removed). True when removed.
    bool RemoveWord(const std::string& word) {
        const std::string f = detail::FoldWord(word);
        for (auto it = user_.begin(); it != user_.end(); ++it)
            if (it->word == f) { user_.erase(it); return true; }
        return false;
    }
    /// The player's own words, folded.
    std::vector<std::string> UserWords() const {
        std::vector<std::string> o;
        for (const Term& t : user_) o.push_back(t.word);
        return o;
    }

    /// Check a text. Empty text is allowed.
    Verdict Check(const std::string& text) const {
        Verdict v;
        const std::vector<std::string> words = Words(text);
        for (const std::string& w : words) {
            const std::vector<detail::Run> runs = detail::Runs(w);
            for (const std::vector<Term>* list : {&builtIn_, &user_})
                for (const Term& t : *list)
                    if (Matches(w, runs, t)) { v.allowed = false; v.term = t.word; return v; }
        }
        return v;
    }
    bool Allowed(const std::string& text) const { return Check(text).allowed; }

    /// The player's own words from a file: one word per line, "#" starts a comment. Adds to what is there. False when the
    /// file cannot be read (no file is not an error for a caller: it just means no words yet).
    bool LoadUserList(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        std::string line;
        while (std::getline(f, line)) {
            const std::size_t hash = line.find('#');
            if (hash != std::string::npos) line.erase(hash);
            AddWord(line);
        }
        return true;
    }
    bool SaveUserList(const std::string& path) const {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << "# Words this player does not want to send or see (one per line). okay/Platform/TextFilter.hpp\n";
        for (const Term& t : user_) f << t.word << '\n';
        return static_cast<bool>(f);
    }

private:
    std::vector<Term> builtIn_, user_;

    static bool Add(const std::string& word, bool anywhere, std::vector<Term>& list) {
        Term t{detail::FoldWord(word), anywhere};
        if (t.word.size() < 2) return false;
        for (const Term& e : list) if (e.word == t.word) return false;
        list.push_back(t);
        return true;
    }
    static bool Matches(const std::string& w, const std::vector<detail::Run>& runs, const Term& t) {
        const std::vector<detail::Run> tr = detail::Runs(t.word);
        if (t.anywhere) {
            for (std::size_t at = 0; at < runs.size(); ++at)
                if (detail::RunsMatch(runs, at, tr, false)) return true;
            return false;
        }
        if (detail::RunsMatch(runs, 0, tr, true)) return true;
        static const char* const kEndings[] = {"s", "es", "ed", "er", "ers", "ing"};
        for (const char* e : kEndings) {
            const std::string end(e);
            if (w.size() <= end.size() + 1 || w.compare(w.size() - end.size(), end.size(), end) != 0) continue;
            const std::string stem = w.substr(0, w.size() - end.size());
            if (detail::RunsMatch(detail::Runs(stem), 0, tr, true)) return true;
            if (end != "s" && detail::RunsMatch(detail::Runs(stem + "e"), 0, tr, true)) return true;   // "raping" -> "rape"
        }
        return false;
    }
};

/// The filter the programs share (the built-in list plus whatever the player added). Not locked: set it up on one thread
/// before others use it, as the launcher does with its settings.
inline Filter& Default() {
    static Filter f;
    return f;
}
/// Default().Check(text).
inline Verdict Check(const std::string& text) { return Default().Check(text); }
/// True when every text in `texts` passes Default().
inline bool AllAllowed(std::initializer_list<std::string> texts) {
    for (const std::string& t : texts) if (!Default().Allowed(t)) return false;
    return true;
}

}  // namespace okay::textfilter
