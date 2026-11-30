// OkayLive moderation (okay/Stream/StreamModeration.hpp). Written for this engine from docs/engine/okaylive_plan.md 4.5.
// No word list ships with it.
#include "okay/Stream/StreamModeration.hpp"
#include "okay/Stream/StreamText.hpp"

namespace okay::stream {

namespace {
// A byte that belongs to a word: ASCII letters and digits, '_' and any byte of a non-ASCII character (letters of other
// scripts). Simple on purpose: a boundary is anything else (spaces, punctuation).
bool WordByte(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}
std::string Trimmed(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && IsAsciiSpace(s[a])) ++a;
    while (b > a && IsAsciiSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}
} // namespace

void ModerationFilter::Ignore(const std::string& nameOrId) {
    const std::string f = FoldCase(Trimmed(nameOrId));
    if (!f.empty()) m_ignored.insert(f);
}
void ModerationFilter::Unignore(const std::string& nameOrId) { m_ignored.erase(FoldCase(Trimmed(nameOrId))); }

bool ModerationFilter::IsIgnored(const Viewer& v) const {
    if (m_ignored.empty()) return false;
    if (!v.userId.empty() && m_ignored.count(FoldCase(v.userId))) return true;
    return !v.displayName.empty() && m_ignored.count(FoldCase(Trimmed(v.displayName))) != 0;
}

void ModerationFilter::AddBannedWord(const std::string& word, bool wholeWord) {
    std::string f = FoldCase(Trimmed(word));
    if (f.empty()) return;
    for (const Word& w : m_words) if (w.folded == f && w.wholeWord == wholeWord) return;
    m_words.push_back({std::move(f), wholeWord});
}
void ModerationFilter::ClearBannedWords() { m_words.clear(); }

bool ModerationFilter::HasBannedWord(std::string_view text) const {
    if (m_words.empty() || text.empty()) return false;
    const std::string t = FoldCase(text);
    for (const Word& w : m_words) {
        std::size_t at = t.find(w.folded);
        while (at != std::string::npos) {
            if (!w.wholeWord) return true;
            const std::size_t end = at + w.folded.size();
            const bool leftOk = at == 0 || !WordByte((unsigned char)t[at - 1]) || !WordByte((unsigned char)w.folded.front());
            const bool rightOk = end >= t.size() || !WordByte((unsigned char)t[end]) || !WordByte((unsigned char)w.folded.back());
            if (leftOk && rightOk) return true;
            at = t.find(w.folded, at + 1);
        }
    }
    return false;
}

} // namespace okay::stream
