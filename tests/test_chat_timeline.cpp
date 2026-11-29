// Message runs, the "New messages" divider, the jump-to-unread button and friend notes (launcher/ChatTimeline.hpp).
#include "ChatTimeline.hpp"
#include <cstdio>
#include <string>
#include <vector>

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
using namespace okaychat;
struct M { long id; bool mine; };

int main() {
    // runs
    CHECK(ContinuesRun(false, true, 1000, 1100));
    CHECK(!ContinuesRun(true, true, 1000, 1100));          // first in view / after a separator
    CHECK(!ContinuesRun(false, false, 1000, 1100));        // someone else
    CHECK(!ContinuesRun(false, true, 1000, 1000 + kRunSeconds));   // 5 minutes: new run
    CHECK(ContinuesRun(false, true, 1000, 1000 + kRunSeconds - 1));
    CHECK(!ContinuesRun(false, true, 0, 0));               // no time: never groups
    // first unread
    std::vector<M> log = {{1, false}, {2, true}, {3, false}, {4, false}, {5, true}};
    CHECK(FirstUnreadId(log, 2) == 3);
    CHECK(FirstUnreadId(log, 4) == 0);                     // only my own message is newer
    CHECK(FirstUnreadId(log, 0) == 0);                     // unknown: no divider
    CHECK(FirstUnreadId(std::vector<M>{}, 5) == 0);
    CHECK(UnreadAfter(log, 2) == 2);
    CHECK(UnreadAfter(log, 0) == 0);
    CHECK(UnreadAfter(log, 5) == 0);
    // button
    CHECK(NewMessagesLabel(0).empty());
    CHECK(NewMessagesLabel(1) == "1 new message");
    CHECK(NewMessagesLabel(7) == "7 new messages");
    CHECK(NewMessagesLabel(250) == "99+ new messages");
    CHECK(ShowJumpToUnread(true, 10.0f, 100.0f));
    CHECK(!ShowJumpToUnread(true, 150.0f, 100.0f));        // divider visible or below: no button
    CHECK(!ShowJumpToUnread(false, 10.0f, 100.0f));        // not laid out (filtered out)
    CHECK(ScrollForDivider(500.0f, 100.0f, 40.0f, 30.0f) == 410.0f);
    CHECK(ScrollForDivider(10.0f, 100.0f, 40.0f, 30.0f) == 0.0f);
    // notes
    CHECK(CleanNote("  met in the jam \n  ") == "met in the jam");
    CHECK(CleanNote("a\nb") == "a b");
    CHECK(CleanNote("   ").empty());
    CHECK(CleanNote(std::string(500, 'x')).size() == kNoteMax);
    {   // a cut never splits a 2-byte character
        std::string s(kNoteMax - 1, 'a'); s += "\xC3\xA9\xC3\xA9";
        const std::string c = CleanNote(s);
        CHECK(c.size() == kNoteMax - 1);
    }
    std::string uid, note;
    CHECK(DecodeNote(EncodeNote("u-1", " plays at night "), uid, note) && uid == "u-1" && note == "plays at night");
    CHECK(EncodeNote("u-1", "  ").empty());
    CHECK(EncodeNote("", "x").empty());
    CHECK(!DecodeNote("nobar", uid, note));
    CHECK(!DecodeNote("|text", uid, note));
    CHECK(!DecodeNote("u|", uid, note));
    CHECK(DecodeNote("u|a|b", uid, note) && uid == "u" && note == "a|b");   // a bar inside the note is kept
    std::printf("chat_timeline: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
