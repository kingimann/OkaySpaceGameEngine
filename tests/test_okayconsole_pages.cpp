// OkayConsole's Friends, Messages and Store pages (console/src/Pages.hpp), headless: the friend list in the launcher's groups
// with "Add a friend" first, the focus moving over people and their buttons (the launcher's friend menu, the parts OkayConsole
// does), conversations and the open one (scrolling, writing), the Store's grid and an item's page, the install queue's rows and
// their buttons, and where each piece goes.
#include "test_framework.hpp"
#include "Pages.hpp"

#include <string>

namespace C = okay::console;
namespace F = okayfriends;

namespace {
C::Input Press(const std::string& w) {
    C::Input in;
    in.up = w == "up"; in.down = w == "down"; in.left = w == "left"; in.right = w == "right";
    in.accept = w == "a"; in.back = w == "b"; in.sort = w == "x";
    return in;
}
F::Person Person(const char* id, const char* name, bool online, F::Kind kind = F::Kind::Friend, const char* playing = "") {
    F::Person p; p.id = id; p.name = name; p.username = name; p.online = online; p.kind = kind; p.playing = playing; p.rowId = 7;
    return p;
}
float Measure(const std::string& s, float px) { return (float)s.size() * px * 0.52f; }
}  // namespace

int main() {
    RUN_SUITE("friends");
    {
        C::FriendsPage f;
        CHECK(f.Lines().size() == 1 && f.Lines()[0].kind == C::FriendsPage::Line::Add);
        CHECK(f.Step(Press("a")).cmd == C::PageCmd::AddFriend);
        CHECK(f.Step(Press("up")).cmd == C::PageCmd::LeaveUp);
        CHECK(f.Step(Press("b")).cmd == C::PageCmd::LeaveBack);
        f.SetPeople({Person("u1", "Maya", true, F::Kind::Friend, "Playing Orbit"), Person("u2", "Leo", true),
                     Person("u3", "Sam", false), Person("u5", "Kai", false, F::Kind::Incoming)},
                    {{"u1", C::FriendProfile{"Makes levels", "Orbit Hopper", "Lisbon"}}});
        // Add, then the launcher's groups: Friend requests, In a game, Online, Offline.
        const auto& L = f.Lines();
        CHECK(L.size() == 1 + 4 + 4);
        CHECK(L[1].kind == C::FriendsPage::Line::Heading && L[1].group == F::Group::Requests && L[2].p.id == "u5");
        CHECK(L[3].group == F::Group::InGame && L[4].p.id == "u1");
        CHECK(L[5].group == F::Group::Online && L[6].p.id == "u2");
        CHECK(L[7].group == F::Group::Offline && L[8].p.id == "u3");
        CHECK(f.Focused() == nullptr && f.LineIndex() == 0);
        CHECK(f.Step(Press("down")).cmd == C::PageCmd::Moved && f.FocusedId() == "u5");   // headings are skipped
        // A request: Accept and Decline (the launcher's menu, the parts OkayConsole does).
        auto acts = f.Actions();
        CHECK(acts.size() == 2 && acts[0].act == F::Act::Accept && acts[1].act == F::Act::Decline);
        CHECK(f.Step(Press("right")).cmd == C::PageCmd::Moved && f.Column() == 1);
        f.Step(Press("down")); CHECK(f.ActionIndex() == 1);
        f.Step(Press("down")); CHECK(f.ActionIndex() == 1);   // clamps
        { const C::PageResult r = f.Step(Press("a")); CHECK(r.cmd == C::PageCmd::FriendAction && r.act == (int)F::Act::Decline && r.key == "u5"); }
        CHECK(f.Step(Press("b")).cmd == C::PageCmd::Moved && f.Column() == 0);
        f.Step(Press("down")); CHECK(f.FocusedId() == "u1");
        acts = f.Actions();
        CHECK(acts.size() == 2 && acts[0].act == F::Act::Message && acts[1].act == F::Act::Remove && acts[1].confirm);
        CHECK(f.ProfileOf("u1") && f.ProfileOf("u1")->favoriteGame == "Orbit Hopper" && !f.ProfileOf("u2"));
        f.Step(Press("a")); CHECK(f.Column() == 1);   // A opens the buttons
        { const C::PageResult r = f.Step(Press("a")); CHECK(r.cmd == C::PageCmd::FriendAction && r.act == (int)F::Act::Message); }
        f.Step(Press("left"));
        // The list changes (Leo goes offline): the focus stays on Maya.
        f.SetPeople({Person("u1", "Maya", true, F::Kind::Friend, "Playing Orbit"), Person("u2", "Leo", false), Person("u3", "Sam", false)});
        CHECK(f.FocusedId() == "u1");
        f.Step(Press("down")); f.Step(Press("down")); f.Step(Press("down"));
        CHECK(f.Step(Press("down")).cmd == C::PageCmd::None);   // the end
        f.FocusLine(0); CHECK(f.LineIndex() == 0 && f.Activate().cmd == C::PageCmd::AddFriend);
        f.FocusLine(1); CHECK(f.LineIndex() == 0);   // a heading cannot have the focus
        CHECK(C::ConsoleDoes(F::Act::Accept) && !C::ConsoleDoes(F::Act::InviteGame) && !C::ConsoleDoes(F::Act::Block));
    }

    RUN_SUITE("messages");
    {
        C::MessagesPage m;
        CHECK(m.Step(Press("up")).cmd == C::PageCmd::LeaveUp && m.Step(Press("b")).cmd == C::PageCmd::LeaveBack);
        C::Conversation a; a.key = "d:u1"; a.title = "Maya"; a.unread = 2; a.lastId = 41;
        C::Conversation g; g.key = "g:7"; g.title = "Jam"; g.group = true; g.unread = 1; g.members = 5;
        m.SetConversations({a, g});
        CHECK(C::TotalUnread(m.Conversations()) == 3);
        CHECK(m.Step(Press("right")).cmd == C::PageCmd::None);   // nothing open yet: right needs A first
        m.Step(Press("down")); CHECK(m.FocusedKey() == "g:7");
        { const C::PageResult r = m.Step(Press("a")); CHECK(r.cmd == C::PageCmd::OpenConversation && r.key == "g:7" && m.Column() == 1 && m.OpenKey() == "g:7"); }
        CHECK(m.Open() && m.Open()->group);
        m.SetThread("g:7", {{1, false, "Leo", "hi", 0}, {2, true, "", "hello", 0}, {3, false, "Ana", "yo", 0}});
        CHECK(m.Scroll() == 0);
        m.Step(Press("up")); m.Step(Press("up")); CHECK(m.Scroll() == 2);
        CHECK(m.Step(Press("up")).cmd == C::PageCmd::None && m.Scroll() == 2);   // the oldest
        m.SetThread("g:7", {{1, false, "Leo", "hi", 0}, {2, true, "", "hello", 0}, {3, false, "Ana", "yo", 0}, {4, true, "", "new", 0}});
        CHECK(m.Scroll() == 0);   // a new message: back to the newest
        { const C::PageResult r = m.Step(Press("a")); CHECK(r.cmd == C::PageCmd::Compose && r.key == "g:7"); }
        CHECK(m.Step(Press("b")).cmd == C::PageCmd::Moved && m.Column() == 0);
        m.Step(Press("up")); CHECK(m.FocusedKey() == "d:u1");
        CHECK(m.Step(Press("right")).cmd == C::PageCmd::OpenConversation && m.OpenKey() == "d:u1" && m.Thread().empty());
        // From a friend's "Send message": the conversation opens with the focus on the right.
        m.FocusConversation(1);
        CHECK(m.OpenFor("d:u9").cmd == C::PageCmd::OpenConversation && m.Column() == 1 && m.OpenKey() == "d:u9");
        m.SetConversations({g});   // the list changed: the focus stays on the group
        CHECK(m.FocusedKey() == "g:7");
    }

    RUN_SUITE("store and the install queue");
    {
        C::StorePage s;
        s.SetColumns(3);
        std::vector<C::StoreItem> items;
        for (int i = 0; i < 7; ++i) { C::StoreItem it; it.id = 10 + i; it.title = "Game " + std::to_string(i); items.push_back(it); }
        items[1].state = C::ItemState::Installed; items[2].state = C::ItemState::Update;
        s.SetItems(items);
        CHECK(s.CurrentView() == C::StorePage::Browse && s.ItemIndex() == 0 && !s.OnSwitch());
        s.Step(Press("right")); s.Step(Press("right")); CHECK(s.ItemIndex() == 2);
        CHECK(s.Step(Press("right")).cmd == C::PageCmd::None);   // the row's end
        s.Step(Press("down")); CHECK(s.ItemIndex() == 5);
        s.Step(Press("down")); CHECK(s.ItemIndex() == 6);        // the short last row: its last item
        CHECK(s.Step(Press("down")).cmd == C::PageCmd::None);
        s.Step(Press("up")); s.Step(Press("up")); CHECK(s.ItemIndex() == 0);
        s.Step(Press("up")); CHECK(s.OnSwitch());
        CHECK(s.Step(Press("up")).cmd == C::PageCmd::LeaveUp);
        s.Step(Press("down")); CHECK(!s.OnSwitch() && s.ItemIndex() == 0);
        // An item's page: A gets it; an installed one cannot be got again; an update can.
        { const C::PageResult r = s.Step(Press("a")); CHECK(r.cmd == C::PageCmd::OpenItem && s.Details()); }
        { const C::PageResult r = s.Step(Press("a")); CHECK(r.cmd == C::PageCmd::Get && r.index == 0); }
        s.Step(Press("b")); CHECK(!s.Details());
        s.FocusItem(1); s.Step(Press("a")); CHECK(s.Step(Press("a")).cmd == C::PageCmd::None);
        s.Step(Press("b")); s.FocusItem(2); s.Step(Press("a")); CHECK(s.Step(Press("a")).cmd == C::PageCmd::Get);
        CHECK(C::ItemStatePressable(C::ItemState::Failed) && !C::ItemStatePressable(C::ItemState::Downloading));
        CHECK(std::string(C::ItemStateLabel(C::ItemState::Downloading)) == "Installing");
        // X: the install queue.
        CHECK(s.Step(Press("x")).cmd == C::PageCmd::SwitchView && s.CurrentView() == C::StorePage::Downloads && !s.Details());
        C::QueueRow q1; q1.id = 1; q1.title = "A"; q1.status = 1;
        C::QueueRow q2; q2.id = 2; q2.title = "B"; q2.status = 5;
        C::QueueRow q3; q3.id = 3; q3.title = "C"; q3.status = 3;
        s.SetQueue({q1, q2, q3});
        CHECK(s.Buttons().size() == 2 && s.Buttons()[0] == C::QueueAct::Pause && s.Buttons()[1] == C::QueueAct::Cancel);
        { const C::PageResult r = s.Step(Press("a")); CHECK(r.cmd == C::PageCmd::QueueAction && r.act == (int)C::QueueAct::Pause && r.id == 1); }
        s.Step(Press("right")); CHECK(s.ButtonIndex() == 1);
        { const C::PageResult r = s.Step(Press("a")); CHECK(r.act == (int)C::QueueAct::Cancel); }
        s.Step(Press("down")); CHECK(s.RowIndex() == 1 && s.ButtonIndex() == 0 && s.Buttons()[0] == C::QueueAct::Resume);
        s.Step(Press("down")); CHECK(s.Buttons()[0] == C::QueueAct::Retry && s.Buttons()[1] == C::QueueAct::Remove);
        // The queue changes (A finished and left): the focus stays on C.
        s.SetQueue({q2, q3}); CHECK(s.RowIndex() == 1);
        s.Step(Press("up")); s.Step(Press("up")); CHECK(s.OnSwitch());
        CHECK(s.Step(Press("left")).cmd == C::PageCmd::SwitchView && s.CurrentView() == C::StorePage::Browse);
        CHECK(C::QueueActsFor(2).size() == 1 && C::QueueActsFor(2)[0] == C::QueueAct::Remove);
        CHECK(C::QueueActsFor(0)[0] == C::QueueAct::MoveToFront && C::QueueActsFor(0)[1] == C::QueueAct::Cancel);   // only a running one pauses
        CHECK(std::string(C::QueueStatusText(5)) == "Paused");
    }

    RUN_SUITE("where things go");
    {
        C::LayoutIn li; li.w = 1920; li.h = 1080;
        for (int i = 0; i < (int)C::Section::Count; ++i) li.tabNames.push_back(C::SectionName((C::Section)i));
        const C::Layout lo = C::ComputeLayout(li, Measure);
        const okay::launcherlayout::Rect a = C::PageArea(lo);
        CHECK(a.y >= lo.topBar.B() && a.B() <= lo.hints.y && a.x == lo.s.margin);
        const C::TwoColumns tc = C::ComputeTwoColumns(lo);
        CHECK(tc.list.R() < tc.detail.x && tc.detail.R() <= lo.screen.w - lo.s.margin + 0.5f && tc.rowH >= lo.s.bodyPx * 2.0f);
        const C::StoreGrid g = C::ComputeStoreGrid(lo);
        CHECK(g.cols >= 2 && g.cols * g.cardW + (g.cols - 1) * g.gap <= g.area.w + 0.5f && g.area.y > g.switchRow.B());
        CHECK(g.downloads.x >= g.browse.R());
        CHECK(C::ListTop(20, 0, 0, 100, 450) == 0);
        CHECK(C::ListTop(20, 10, 0, 100, 450) == 7);   // the focused line becomes the last that shows
        CHECK(C::ListTop(20, 8, 7, 100, 450) == 7);    // it already shows: no jump
        CHECK(C::ListTop(3, 2, 0, 100, 450) == 0);
        // At 1280 x 720 too.
        li.w = 1280; li.h = 720;
        const C::Layout small = C::ComputeLayout(li, Measure);
        CHECK(C::ComputeStoreGrid(small).cols >= 2 && C::PageArea(small).h > 200);
        CHECK(C::IsPageSection(C::Section::Store) && C::IsPageSection(C::Section::Messages) && !C::IsPageSection(C::Section::Library));
    }
    TEST_MAIN_RESULT();
}
