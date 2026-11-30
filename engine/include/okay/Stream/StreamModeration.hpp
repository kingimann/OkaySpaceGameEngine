#pragma once
// OkayLive moderation: the ignore list and the banned-words filter. Plan: docs/engine/okaylive_plan.md 4.5.
// Written for this engine from that plan (no outside source). We ship no word list (rule 19a: no third-party data);
// the creator or the streamer types their own.
#include "okay/Stream/StreamEvents.hpp"
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace okay::stream {

/// What happens to a chat message with a banned word in it.
enum class BannedAction : std::uint8_t {
    Hide,   // the message still counts (commands still run) but its text is shown as `hiddenText`
    Drop,   // the message is dropped: no chat event, no command
};

class ModerationFilter {
public:
    // ---- ignore list (bots, by display name or by platform user id; matched folded) ----
    void Ignore(const std::string& nameOrId);
    void Unignore(const std::string& nameOrId);
    bool IsIgnored(const Viewer& v) const;
    std::size_t IgnoredCount() const { return m_ignored.size(); }

    // ---- banned words ----
    /// Adds a word or phrase. wholeWord: it only matches between word boundaries ("ass" does not hit "class"); otherwise
    /// it matches anywhere. Matching is on folded text (FoldCase), so case and full-width letters do not get round it.
    void AddBannedWord(const std::string& word, bool wholeWord = true);
    void ClearBannedWords();
    std::size_t BannedWordCount() const { return m_words.size(); }
    /// True when `text` holds a banned word.
    bool HasBannedWord(std::string_view text) const;

    BannedAction action = BannedAction::Hide;
    std::string hiddenText = "(message hidden)";
    std::string hiddenName = "viewer";   // shown instead of a display name that holds a banned word

private:
    struct Word { std::string folded; bool wholeWord; };
    std::unordered_set<std::string> m_ignored;   // folded
    std::vector<Word> m_words;
};

} // namespace okay::stream
