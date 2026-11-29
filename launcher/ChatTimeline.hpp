#pragma once
// How a conversation's message list is laid out, with no window system: which messages share a run (no new avatar or
// name), where the "New messages" divider goes, how many messages are unread, the text of the "N new messages" jump
// button, and the private notes you keep about a friend. Used by the direct-message view (DrawChatWindow in
// launcher/main.cpp) and the group view (launcher/GroupConversation.cpp), which each had their own copy of these
// rules. tests/test_chat_timeline.cpp checks it on Linux. Written from the owner's request (2026-11-29: "expand the
// friend system and chat system. improve gui for them and functionality"), our own code.
#include <cstddef>
#include <string>
#include <vector>

namespace okaychat {

/// Messages sent within this many seconds by the same person form one run (one avatar, one name).
constexpr long kRunSeconds = 300;

/// Does this message continue the run of the one before it? `first` = no earlier message in view, or a day separator or
/// the "New messages" divider was just drawn (a run never crosses either). Messages with no time never group.
inline bool ContinuesRun(bool first, bool sameSender, long prevWhen, long when) {
    return !first && sameSender && when > 0 && (when - prevWhen) < kRunSeconds;
}

/// The id of the first message from someone else that is newer than `seenUpTo` (the newest id you had viewed);
/// 0 = nothing unread. `seenUpTo` <= 0 means "unknown": no divider (a conversation you never opened is not "all new").
/// `Msg` needs `.id` and `.mine`.
template <class Msg>
inline long FirstUnreadId(const std::vector<Msg>& log, long seenUpTo) {
    if (seenUpTo <= 0) return 0;
    for (const Msg& m : log) if (!m.mine && m.id > seenUpTo) return m.id;
    return 0;
}
/// How many messages from others are newer than `seenUpTo` (0 when `seenUpTo` is unknown).
template <class Msg>
inline int UnreadAfter(const std::vector<Msg>& log, long seenUpTo) {
    if (seenUpTo <= 0) return 0;
    int n = 0;
    for (const Msg& m : log) if (!m.mine && m.id > seenUpTo) ++n;
    return n;
}

/// The jump button's text: "1 new message", "5 new messages", "99+ new messages".
inline std::string NewMessagesLabel(int n) {
    if (n <= 0) return std::string();
    if (n == 1) return "1 new message";
    return (n > 99 ? std::string("99+") : std::to_string(n)) + " new messages";
}
/// Show the jump button only while the divider is above the part of the list you are looking at.
/// `dividerY` and `viewTop` are on the same axis (screen y); `dividerDrawn` = the divider was laid out this frame.
inline bool ShowJumpToUnread(bool dividerDrawn, float dividerY, float viewTop) {
    return dividerDrawn && dividerY < viewTop;
}
/// The scroll position that puts the divider a little below the top edge. `scrollY` = current scroll, `viewTop` and
/// `dividerY` as above; never negative.
inline float ScrollForDivider(float scrollY, float viewTop, float dividerY, float margin) {
    const float y = scrollY + (dividerY - viewTop) - margin;
    return y < 0.0f ? 0.0f : y;
}

// ---- Private notes about a friend (kept on this PC, like nicknames) ------------------------------------------------
constexpr std::size_t kNoteMax = 200;
/// Trim spaces from both ends, turn line breaks inside into spaces, cut to kNoteMax bytes without splitting a UTF-8
/// character.
inline std::string CleanNote(const std::string& in) {
    std::string s;
    for (char c : in) s += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    const std::size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    if (a == std::string::npos) return std::string();
    s = s.substr(a, b - a + 1);
    if (s.size() > kNoteMax) {
        std::size_t cut = kNoteMax;
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;   // do not stop inside a character
        s = s.substr(0, cut);
        while (!s.empty() && s.back() == ' ') s.pop_back();
    }
    return s;
}
/// One line of the settings file: "uid|note" (the launcher writes "note=" in front). "" when there is nothing to keep.
inline std::string EncodeNote(const std::string& uid, const std::string& note) {
    const std::string n = CleanNote(note);
    return uid.empty() || n.empty() ? std::string() : uid + "|" + n;
}
/// Reads what EncodeNote wrote. False for a line with no id or no note.
inline bool DecodeNote(const std::string& line, std::string& uid, std::string& note) {
    const std::size_t bar = line.find('|');
    if (bar == std::string::npos || bar == 0) return false;
    uid = line.substr(0, bar);
    note = CleanNote(line.substr(bar + 1));
    return !note.empty();
}

} // namespace okaychat
