// The launcher's desktop notifications (launcher/DesktopNotify.hpp): which events pop up in the bottom-right corner,
// which stay in the launcher, which only go to the Notifications tab, bursts, rate limits, blocked senders, the queue
// (Windows shows one balloon at a time) and where a click on the pop-up goes. Also the balloon messages of the tray
// icon (launcher/TrayLogic.hpp ClassifyBalloonMessage) and the TrayController::Notify fallback. Also the Notifications
// feed model (launcher/NotifFeed.hpp): days, senders, filters, unread counts, read / unread, clear, the "seen" rule and
// notifications.cfg (an old file included). Headless; no Win32.
#include "DesktopNotify.hpp"
#include "NotifFeed.hpp"
#include "TrayLogic.hpp"
#include <cstdint>
#include <cstdio>
#include <string>

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

using namespace okl::notify;

static Event Msg(const std::string& uid, const std::string& name, const std::string& text) {
    Event e; e.kind = Kind::Message; e.fromUid = uid; e.fromName = name; e.title = name; e.body = text;
    e.target.place = Place::Chat; e.target.id = uid; e.target.name = name;
    return e;
}
static Context Away() { Context c; c.trayIcon = true; return c; }   // the launcher is in the tray / not focused

static void TestDecide() {
    Settings s;
    const Event m = Msg("u-sam", "Sam", "hi");
    // In the tray (not focused): a desktop pop-up. In front and focused: the in-app toast instead.
    CHECK(Decide(s, m, Away()) == Route::Desktop);
    Context front = Away(); front.appFocused = true;
    CHECK(Decide(s, m, front) == Route::InApp);
    // Reading that very conversation: nothing at all.
    Context reading = front; reading.conversationFocused = true;
    CHECK(Decide(s, m, reading) == Route::Drop);
    // The conversation is "open" but the launcher is in the background: it still pops up.
    Context openBg = Away(); openBg.conversationFocused = false;
    CHECK(Decide(s, m, openBg) == Route::Desktop);
    // No tray icon (both tray options off, or the shell refused it): in-app only.
    Context noTray; noTray.trayIcon = false;
    CHECK(Decide(s, m, noTray) == Route::InApp);
    // Toggles per kind and the master switch: only recorded in the Notifications tab.
    Settings noMsg; noMsg.messages = false;
    CHECK(Decide(noMsg, m, Away()) == Route::TabOnly);
    CHECK(Decide(noMsg, m, front) == Route::TabOnly);
    Settings off; off.enabled = false;
    CHECK(Decide(off, m, Away()) == Route::TabOnly);
    Event fr; fr.kind = Kind::FriendRequest; fr.title = "Friend request"; fr.body = "Sam wants to be friends";
    Settings noFr; noFr.friendRequests = false;
    CHECK(Decide(s, fr, Away()) == Route::Desktop);
    CHECK(Decide(noFr, fr, Away()) == Route::TabOnly);
    CHECK(Decide(noFr, m, Away()) == Route::Desktop);   // the other kinds are untouched
    Event inv; inv.kind = Kind::Invite; Settings noInv; noInv.invites = false;
    CHECK(Decide(noInv, inv, Away()) == Route::TabOnly);
    Event up; up.kind = Kind::Update; Settings noUp; noUp.updates = false;
    CHECK(Decide(noUp, up, Away()) == Route::TabOnly);
    Event dl; dl.kind = Kind::Download; Settings noDl; noDl.downloads = false;
    CHECK(Decide(noDl, dl, Away()) == Route::TabOnly);
    CHECK(Decide(s, dl, Away()) == Route::Desktop);
    // Do not disturb (the setting) and the Invisible / Do not disturb presence: quiet, recorded only.
    Settings dnd; dnd.doNotDisturb = true;
    CHECK(Decide(dnd, m, Away()) == Route::TabOnly);
    CHECK(Decide(dnd, m, front) == Route::TabOnly);
    Context invisible = Away(); invisible.presence = kPresenceInvisible;
    CHECK(Decide(s, m, invisible) == Route::TabOnly);
    Context busy = Away(); busy.presence = kPresenceDoNotDisturb;
    CHECK(Decide(s, m, busy) == Route::TabOnly);
    Context away = Away(); away.presence = kPresenceAway;
    CHECK(Decide(s, m, away) == Route::Desktop);   // Away is not quiet
    CHECK(Quiet(dnd, kPresenceOnline) && Quiet(s, kPresenceInvisible) && !Quiet(s, kPresenceAway) && !Quiet(s, kPresenceOnline));
    // A blocked sender: dropped, never shown, not even in the tab (their messages are hidden in the chat too).
    Context blocked = Away(); blocked.senderBlocked = true;
    CHECK(Decide(s, m, blocked) == Route::Drop);
    Event bfr = fr; bfr.fromUid = "u-x";
    CHECK(Decide(s, bfr, blocked) == Route::Drop);
    // A muted conversation: recorded, no pop-up.
    Context muted = Away(); muted.conversationMuted = true;
    CHECK(Decide(s, m, muted) == Route::TabOnly);
    // The test button ignores the toggles and Do not disturb (so it can be tried), but not a missing tray icon.
    Event t; t.kind = Kind::Test; t.title = "Test"; t.body = "x";
    CHECK(Decide(off, t, Away()) == Route::Desktop);
    CHECK(Decide(dnd, t, invisible) == Route::Desktop);
    CHECK(Decide(s, t, front) == Route::Desktop);   // even in front: the point is to see the real pop-up
    CHECK(Decide(s, t, noTray) == Route::InApp);
    // Route names (for logs).
    CHECK(std::string(RouteName(Route::Desktop)) == "desktop" && std::string(RouteName(Route::Drop)) == "drop");
    // Kind toggles read back.
    CHECK(KindOn(s, Kind::Message) && !KindOn(noMsg, Kind::Message) && KindOn(noMsg, Kind::System));
}

static void TestSignalsAndClip() {
    CHECK(IsSignalMessage("[Call] abc key"));
    CHECK(IsSignalMessage("[CallEnd] abc 12"));
    CHECK(IsSignalMessage("[Invite] Star Arena okay://join"));
    CHECK(IsSignalMessage("[Party] p1"));
    CHECK(!IsSignalMessage("[Voice] https://x"));   // a voice note is a message (shown as "Voice message")
    CHECK(!IsSignalMessage("hello [Call] there"));
    CHECK(!IsSignalMessage(""));
    // Clip counts UTF-16 units like NOTIFYICONDATAW (szInfoTitle 64, szInfo 256), never cuts inside a character.
    CHECK(Clip("hello", 10) == "hello");
    CHECK(Clip("hello world", 8) == "hello w\xE2\x80\xA6");
    const std::string e3 = "\xC3\xA9\xC3\xA9\xC3\xA9";   // three e-acute
    CHECK(Clip(e3, 3) == e3);
    CHECK(Clip(e3, 2) == "\xC3\xA9\xE2\x80\xA6");
    const std::string emoji = "\xF0\x9F\x98\x80";        // one emoji = two UTF-16 units
    CHECK(Utf16Units(emoji) == 2 && Utf16Units(e3) == 3 && Utf16Units("abc") == 3);
    CHECK(Clip("a" + emoji + "b", 3) == "a\xE2\x80\xA6");   // the emoji does not fit with the ellipsis
    CHECK(Clip(std::string(300, 'x'), kMaxBody).size() <= (size_t)kMaxBody + 2);
    CHECK(Utf16Units(Clip(std::string(300, 'x'), kMaxBody)) == kMaxBody);
}

static void TestQueueAndBursts() {
    Centre c;
    uint64_t now = 100000;
    Popup p;
    CHECK(!c.Next(now, &p));   // nothing queued
    // One message: queued, then shown at once.
    PostResult r = c.Post(Msg("u-sam", "Sam", "hey"), Away(), now);
    CHECK(r.route == Route::Desktop && r.record);
    CHECK(c.Queued() == 1);
    CHECK(c.Next(now, &p));
    CHECK(p.title == "Sam" && p.body == "hey" && p.target.place == Place::Chat && p.target.id == "u-sam" && p.count == 1);
    CHECK(c.Showing());
    // Only one balloon at a time: a second event waits while the first shows.
    c.Post(Msg("u-ana", "Ana", "yo"), Away(), now + 100);
    CHECK(!c.Next(now + 200, &p));
    // A burst from Sam while Sam's pop-up was just shown: collapsed into one, shown after the burst gap.
    c.Post(Msg("u-sam", "Sam", "are you there"), Away(), now + 300);
    c.Post(Msg("u-sam", "Sam", "hello??"), Away(), now + 400);
    c.Post(Msg("u-sam", "Sam", "ok bye"), Away(), now + 500);
    CHECK(c.Queued() == 2);   // Ana's, and one for Sam's three
    c.OnClosed(now + 1000);
    CHECK(!c.Showing());
    CHECK(!c.Next(now + 1000 + kMinGapMs - 1, &p));   // the gap between two pop-ups
    CHECK(c.Next(now + 1000 + kMinGapMs, &p));
    CHECK(p.title == "Ana" && p.count == 1);   // Ana first: Sam's burst still inside its gap
    c.OnClosed(now + 3000);
    CHECK(!c.Next(now + 3000 + kMinGapMs, &p));   // Sam's burst gap (10 s from Sam's last pop-up) not over yet
    CHECK(c.Next(now + kBurstGapMs, &p));
    CHECK(p.title == "3 new messages from Sam" && p.body == "ok bye" && p.count == 3 && p.target.id == "u-sam");
    CHECK(c.Queued() == 0);
    // Windows does not always say the balloon went away: after kShowMs it counts as gone.
    c.Post(Msg("u-ana", "Ana", "again"), Away(), now + kBurstGapMs + 10);
    CHECK(!c.Next(now + kBurstGapMs + 20, &p));
    CHECK(c.Next(now + kBurstGapMs + kShowMs + kBurstGapMs, &p));
    CHECK(p.title == "Ana");

    // Not desktop: nothing queued; the result carries the texts for the toast / the tab.
    Centre d;
    Context front = Away(); front.appFocused = true;
    PostResult ir = d.Post(Msg("u-sam", "Sam", "hi"), front, 5);
    CHECK(ir.route == Route::InApp && ir.record && ir.title == "Sam" && ir.body == "hi" && d.Queued() == 0);
    Context blocked = Away(); blocked.senderBlocked = true;
    PostResult br = d.Post(Msg("u-bad", "Bad", "secret text"), blocked, 6);
    CHECK(br.route == Route::Drop && !br.record && br.body.empty() && br.title.empty() && d.Queued() == 0);
    d.settings.messages = false;
    PostResult tr = d.Post(Msg("u-sam", "Sam", "hi"), Away(), 7);
    CHECK(tr.route == Route::TabOnly && tr.record && d.Queued() == 0);
    Context reading = front; reading.conversationFocused = true;
    d.settings.messages = true;
    PostResult rr = d.Post(Msg("u-sam", "Sam", "hi"), reading, 8);
    CHECK(rr.route == Route::Drop && !rr.record);
}

static void TestOnceAndRateLimit() {
    Centre c;
    uint64_t t = 1000;
    Event up; up.kind = Kind::Update; up.title = "Update available"; up.body = "OkaySpace v2.1 is ready.";
    up.onceKey = "update:2.1"; up.target.place = Place::Update; up.target.id = "2.1";
    CHECK(c.Post(up, Away(), t).route == Route::Desktop);
    CHECK(c.Post(up, Away(), t + 1).route == Route::Drop);   // once per version
    CHECK(c.SeenOnce("update:2.1") && !c.SeenOnce("update:2.2"));
    Centre c2; c2.MarkSeenOnce("update:2.1");   // remembered across launches (the launcher saves it)
    CHECK(c2.Post(up, Away(), t).route == Route::Drop);
    Event up2 = up; up2.onceKey = "update:2.2";
    CHECK(c2.Post(up2, Away(), t).route == Route::Desktop);
    // A once-only event that was quiet (tab only) is still used up: it does not pop later.
    Centre c3; c3.settings.updates = false;
    CHECK(c3.Post(up, Away(), t).route == Route::TabOnly);
    c3.settings.updates = true;
    CHECK(c3.Post(up, Away(), t + 5).route == Route::Drop);

    // Rate limit: at most kMaxPerMinute pop-ups a minute, even when each one closes at once.
    Centre r;
    uint64_t now = 50000;
    int shown = 0;
    for (int i = 0; i < 20; ++i) {
        Event e; e.kind = Kind::System; e.title = "Item " + std::to_string(i); e.body = "b";
        e.burstKey = "sys:" + std::to_string(i);
        r.Post(e, Away(), now);
    }
    CHECK(r.Queued() == (size_t)kMaxQueue);   // the oldest are dropped past the queue size
    Popup p;
    for (int step = 0; step < 60; ++step) {   // 30 s, one look every 500 ms, each pop-up closed at once
        if (r.Next(now, &p)) { ++shown; r.OnClosed(now); }
        now += 500;
    }
    CHECK(shown == kMaxPerMinute);   // the rest wait for the minute to pass
    CHECK(r.Queued() == (size_t)(kMaxQueue - kMaxPerMinute));
    // The newest items are the ones kept (the oldest dropped).
    Centre q;
    for (int i = 0; i < kMaxQueue + 3; ++i) {
        Event e; e.kind = Kind::System; e.title = "N" + std::to_string(i); e.burstKey = "k" + std::to_string(i);
        q.Post(e, Away(), 10);
    }
    CHECK(q.Next(10, &p) && p.title == "N3");
}

static void TestClickTarget() {
    Centre c;
    Popup p;
    // Nothing shown yet: a click goes nowhere.
    CHECK(c.OnClicked(10).place == Place::None);
    Event inv; inv.kind = Kind::Invite; inv.title = "Maya invited you to play Star Arena"; inv.body = "Click to open the chat.";
    inv.fromUid = "u-maya"; inv.target.place = Place::Invite; inv.target.id = "77"; inv.target.name = "Maya";
    c.Post(inv, Away(), 100);
    CHECK(c.Next(100, &p));
    const Target tg = c.OnClicked(900);
    CHECK(tg.place == Place::Invite && tg.id == "77" && tg.name == "Maya");
    CHECK(!c.Showing());
    // The Action Center keeps old ones; a click there (after the balloon timed out) still goes to the last one shown.
    c.OnClosed(1000);
    CHECK(c.OnClicked(60000).place == Place::Invite);
    // A new pop-up replaces the remembered target.
    Event dl; dl.kind = Kind::Download; dl.title = "Download finished"; dl.target.place = Place::Versions; dl.target.id = "2.0";
    c.Post(dl, Away(), 70000);
    CHECK(c.Next(70000, &p) && p.target.place == Place::Versions);
    CHECK(c.OnClicked(70500).place == Place::Versions && c.OnClicked(70600).id == "2.0");
    // Default targets per kind when the caller gives none.
    Event fr; fr.kind = Kind::FriendRequest; fr.title = "Friend request";
    CHECK(ClickTargetOf(fr).place == Place::FriendRequests);
    Event up; up.kind = Kind::Update;
    CHECK(ClickTargetOf(up).place == Place::Update);
    Event m = Msg("u-sam", "Sam", "x"); m.target = Target();
    CHECK(ClickTargetOf(m).place == Place::Chat && ClickTargetOf(m).id == "u-sam");
    Event sys; sys.kind = Kind::System;
    CHECK(ClickTargetOf(sys).place == Place::Notifications);
    // Sound follows the setting (NIIF_NOSOUND when off).
    Centre s; s.settings.sound = false;
    s.Post(Msg("u-sam", "Sam", "x"), Away(), 5);
    CHECK(s.Next(5, &p) && !p.sound);
    Centre s2;
    s2.Post(Msg("u-sam", "Sam", "x"), Away(), 5);
    CHECK(s2.Next(5, &p) && p.sound);
    // Burst titles per kind.
    Event f1; f1.kind = Kind::FriendRequest; f1.title = "Friend request";
    CHECK(BurstTitle(f1, 1) == "Friend request" && BurstTitle(f1, 4) == "4 new friend requests");
    Event i1; i1.kind = Kind::Invite; i1.fromName = "Maya"; i1.title = "Maya invited you";
    CHECK(BurstTitle(i1, 2) == "2 invites from Maya");
    CHECK(BurstTitle(Msg("u", "Sam", "x"), 2) == "2 new messages from Sam");
    // A message with no name never shows an empty title.
    CHECK(BurstTitle(Msg("u", "", "x"), 1) == "New message" && BurstTitle(Msg("u", "", "x"), 3) == "3 new messages");
}

static void TestTrayBalloonMessages() {
    using namespace okaytray;
    // NIN_BALLOONSHOW 0x402, NIN_BALLOONHIDE 0x403, NIN_BALLOONTIMEOUT 0x404, NIN_BALLOONUSERCLICK 0x405 (WM_USER + 2..5).
    const auto ev = [](unsigned code) { return DecodeIconMessage(kIconVersion4, 0, (int64_t)(code | (1u << 16))).event; };
    CHECK(ClassifyBalloonMessage(ev(0x405)) == BalloonEvent::Clicked);
    CHECK(ClassifyBalloonMessage(ev(0x402)) == BalloonEvent::Shown);
    CHECK(ClassifyBalloonMessage(ev(0x403)) == BalloonEvent::Closed);
    CHECK(ClassifyBalloonMessage(ev(0x404)) == BalloonEvent::Closed);
    CHECK(ClassifyBalloonMessage(ev(kNinSelect)) == BalloonEvent::None);
    CHECK(ClassifyBalloonMessage(kWmContextMenu) == BalloonEvent::None);
    // The balloon messages never count as an icon click (no restore, no menu).
    CHECK(ClassifyIconMessage(0x405, kIconVersion4) == IconEvent::None);
    CHECK(ClassifyIconMessage(0x404, kIconVersion4) == IconEvent::None);

    struct Shell : TrayShell {
        bool icon = false; int notes = 0; bool lastSound = true; bool refuse = false; std::string title;
        bool AddIcon(const std::string&) override { icon = true; return true; }
        void RemoveIcon() override { icon = false; }
        bool IconAlive() override { return icon; }
        void HideWindow() override {}
        void ShowWindow() override {}
        int RunMenu(const std::vector<MenuItem>&) override { return kIdNone; }
        void Balloon(const std::string&, const std::string&) override {}
        bool Notify(const std::string& t, const std::string&, bool sound) override {
            if (refuse) return false;
            ++notes; lastSound = sound; title = t; return true;
        }
    } sh;
    TrayController off(&sh, true);
    off.settings.closeToTray = false; off.settings.minimizeToTray = false;
    off.Sync();
    CHECK(!off.IconShown() && !off.Notify("a", "b", true) && sh.notes == 0);   // no icon: the caller falls back to in-app
    TrayController on(&sh, true);
    on.Sync();
    CHECK(on.IconShown() && on.Notify("Sam", "hey", false) && sh.notes == 1 && !sh.lastSound && sh.title == "Sam");
    sh.refuse = true;
    CHECK(!on.Notify("Sam", "hey", true));
    TrayController unsupported(nullptr, false);
    CHECK(!unsupported.Notify("a", "b", true));
}

static void TestChatEvents() {
    using CK = okay::chat::Event::Kind;
    // A group chat message: pops up as "Maya in Game Jam Team", opens that group, one burst and tab row per group.
    okay::chat::Event g; g.kind = CK::GroupMessage; g.fromName = "Maya"; g.groupId = 7; g.messageId = 90; g.text = "[File] x";
    Event ev = FromChatEvent(g, "File: x", "Game Jam Team");
    CHECK(ev.kind == Kind::Message && ev.title == "Maya in Game Jam Team" && ev.body == "File: x");
    CHECK(ev.target.place == Place::GroupChat && ev.target.id == "7" && ev.burstKey == "group:7" && ev.tabKey == "group:7");
    CHECK(FromChatEvent(g).title == "Maya in a group" && FromChatEvent(g).body == "[File] x");
    {   // three in a row collapse into one pop-up that names the group
        Centre c;
        for (int i = 0; i < 3; ++i) c.Post(ev, Away(), 1000 + i);
        CHECK(c.Queued() == 1);
        Popup p; CHECK(c.Next(5000, &p) && p.title == "3 new messages from Game Jam Team" && p.target.place == Place::GroupChat);
    }
    // A new invite record: shown once, whether the record poll or the chat message's pop-up gets there first.
    okay::chat::Event inv; inv.kind = CK::Invite; inv.fromUid = "u-maya"; inv.fromName = "Maya"; inv.peerUid = "u-maya";
    inv.inviteId = 55; inv.text = "Maya invited you to play Star Arena";
    ev = FromChatEvent(inv);
    CHECK(ev.kind == Kind::Invite && ev.title == "Maya invited you to play Star Arena" && ev.onceKey == "invite:55");
    CHECK(ev.tabKey == InviteTabKey(0, 55) && ev.tabKey == "invite:r55" && InviteTabKey(812, 0) == "invite:812");
    CHECK(ev.target.place == Place::Invite && ev.target.id == "u-maya");
    {
        Centre c;
        CHECK(c.Post(ev, Away(), 1000).route == Route::Desktop);
        Event fromMessage = ev; fromMessage.title = "Maya invited you to play Star Arena"; fromMessage.tabKey = InviteTabKey(812, 55);
        CHECK(c.Post(fromMessage, Away(), 2000).route == Route::Drop);   // the same record: not twice
    }
    CHECK(InviteOnceKey(0).empty());
    // Invite answered: says who and what, opens the chat with them, once per invite.
    okay::chat::Event ans; ans.kind = CK::InviteAnswered; ans.fromUid = "u-jon"; ans.fromName = "Jonas"; ans.peerUid = "u-jon";
    ans.inviteId = 20; ans.text = "Jonas accepted your invite to play Star Arena.";
    ev = FromChatEvent(ans);
    CHECK(ev.kind == Kind::Invite && ev.title == ans.text && ev.target.place == Place::Chat && ev.target.id == "u-jon");
    CHECK(ev.onceKey == "invite-answer:20" && ev.burstKey != FromChatEvent(inv).burstKey);
    {   // a blocked person's answer is never shown
        Context blocked = Away(); blocked.senderBlocked = true;
        CHECK(Decide(Settings(), ev, blocked) == Route::Drop);
    }
    // A direct message keeps the existing row per conversation.
    okay::chat::Event dm; dm.kind = CK::Message; dm.fromUid = "u-sam"; dm.fromName = "Sam"; dm.text = "hi";
    ev = FromChatEvent(dm);
    CHECK(ev.target.place == Place::Chat && ev.target.id == "u-sam" && ev.tabKey == "msg:u-sam" && ev.body == "hi");
}

// ---- The feed model (launcher/NotifFeed.hpp) ----
namespace nf = okl::feed;
static long FakeDay(long t) { return t < 0 ? 0 : t / 86400; }   // UTC days: enough to test the buckets
static const long kNow = 10 * 86400L + 12 * 3600L;               // day 10, noon

static void TestFeedKindMapAndSwitches() {
    // Every desktop kind lands in one feed kind, and its own switch, Do not disturb and presence decide the pop-up.
    CHECK(FeedKindOf(Kind::Message) == nf::kMessage && FeedKindOf(Kind::Invite) == nf::kMessage);
    CHECK(FeedKindOf(Kind::FriendRequest) == nf::kFriend);
    CHECK(FeedKindOf(Kind::Update) == nf::kUpdate && FeedKindOf(Kind::Download) == nf::kUpdate);
    CHECK(FeedKindOf(Kind::System) == nf::kSystem);
    const Kind kinds[] = {Kind::Message, Kind::FriendRequest, Kind::Invite, Kind::Update, Kind::Download};
    for (Kind k : kinds) {
        Event e; e.kind = k; e.title = "t"; e.fromUid = "u";
        Settings on;
        CHECK(Decide(on, e, Away()) == Route::Desktop);
        Settings off = on;
        Settings only; only.messages = only.friendRequests = only.invites = only.updates = only.downloads = false;
        switch (k) {
            case Kind::Message: off.messages = false; only.messages = true; break;
            case Kind::FriendRequest: off.friendRequests = false; only.friendRequests = true; break;
            case Kind::Invite: off.invites = false; only.invites = true; break;
            case Kind::Update: off.updates = false; only.updates = true; break;
            default: off.downloads = false; only.downloads = true; break;
        }
        CHECK(Decide(off, e, Away()) == Route::TabOnly);              // switched off: only the feed
        Settings dnd = on; dnd.doNotDisturb = true;
        CHECK(Decide(dnd, e, Away()) == Route::TabOnly);              // Do not disturb: only the feed
        Context inv = Away(); inv.presence = kPresenceInvisible;
        CHECK(Decide(on, e, inv) == Route::TabOnly);                  // Invisible: only the feed
        CHECK(Decide(only, e, Away()) == Route::Desktop);            // the other kinds' switches do not matter
    }
}

static void TestFeedGroupingAndFilters() {
    nf::Feed f;
    CHECK(f.Upsert("a", "Update installed", "v2", nf::kUpdate, -1, kNow - 100));
    CHECK(f.Upsert("m1", "Sam", "hi", nf::kMessage, 6, kNow - 600, "msg:sam", "Sam"));
    CHECK(f.Upsert("m2", "Sam", "you there?", nf::kMessage, 6, kNow - 300, "msg:sam", "Sam"));
    CHECK(f.Upsert("m3", "Ava", "hello", nf::kMessage, 6, kNow - 200, "msg:ava", "Ava"));
    CHECK(f.Upsert("y", "What's new in v3", "notes", nf::kNews, 0, kNow - 86400L));   // yesterday
    CHECK(f.Upsert("e", "Friend request", "1 pending", nf::kFriend, 6, kNow - 5 * 86400L));
    CHECK(!f.Upsert("a", "Update installed", "v2", nf::kUpdate, -1, kNow));   // same key: an update, not new
    CHECK(f.Total() == 6 && f.Unread() == 6);
    auto rows = f.View(nf::Filter::All, kNow, FakeDay);
    CHECK(rows.size() == 5);                                   // the two Sam messages fold
    CHECK(rows[0].day == nf::Day::Today && rows[0].title == "Update installed");
    bool sam = false;
    for (auto& r : rows) if (r.title == "2 new messages from Sam") { sam = true; CHECK(r.count == 2 && r.keys.size() == 2 && r.keys[0] == "m2"); }
    CHECK(sam);
    CHECK(rows[3].day == nf::Day::Yesterday && rows[3].title == "What's new in v3");
    CHECK(rows[4].day == nf::Day::Earlier);
    CHECK(f.View(nf::Filter::Messages, kNow, FakeDay).size() == 2);
    CHECK(f.View(nf::Filter::Updates, kNow, FakeDay).size() == 1);
    CHECK(f.View(nf::Filter::News, kNow, FakeDay).size() == 1);
    CHECK(f.View(nf::Filter::Friends, kNow, FakeDay).size() == 1);
    CHECK(f.View(nf::Filter::Account, kNow, FakeDay).empty());
    // Chips: All and Unread, then only the kinds that have something (plus the chosen one).
    auto chips = f.VisibleFilters(nf::Filter::All);
    CHECK(chips.size() == 6 && chips[2] == nf::Filter::Friends && chips[3] == nf::Filter::Messages);
    CHECK(f.VisibleFilters(nf::Filter::Account).size() == 7);
    // Messages from different days do not fold.
    nf::Feed g;
    g.Upsert("o", "Sam", "old", nf::kMessage, 6, kNow - 3 * 86400L, "msg:sam", "Sam");
    g.Upsert("n", "Sam", "new", nf::kMessage, 6, kNow - 5, "msg:sam", "Sam");
    CHECK(g.View(nf::Filter::All, kNow, FakeDay).size() == 2);
}

static void TestFeedReadClear() {
    nf::Feed f;
    f.Upsert("a", "A", "x", nf::kUpdate, -1, kNow - 50);
    f.Upsert("b", "B", "y", nf::kFriend, 6, kNow - 40);
    f.Upsert("c", "C", "z", nf::kMessage, 6, kNow - 30, "g", "Sam");
    f.Upsert("d", "D", "w", nf::kMessage, 6, kNow - 20, "g", "Sam");
    CHECK(f.Unread() == 4);
    f.MarkRead("a", true);
    CHECK(f.Unread() == 3 && f.View(nf::Filter::Unread, kNow, FakeDay).size() == 2);   // b, and c with d folded
    f.MarkRead("a", false);
    CHECK(f.Unread() == 4 && f.readSigs.count("a\nx") == 0);
    // A folded row is read and cleared as a whole.
    auto rows = f.View(nf::Filter::Messages, kNow, FakeDay);
    CHECK(rows.size() == 1 && rows[0].keys.size() == 2);
    f.MarkRead(rows[0].keys, true);
    CHECK(f.Unread() == 2);
    f.Clear(rows[0].keys);
    CHECK(f.Total() == 2);
    CHECK(!f.Upsert("c", "C", "z", nf::kMessage, 6, kNow, "g", "Sam"));     // a cleared text does not come back
    CHECK(f.Upsert("c", "C", "z2", nf::kMessage, 6, kNow, "g", "Sam"));     // new text is new
    f.MarkAllRead();
    CHECK(f.Unread() == 0);
    f.ClearAll();
    CHECK(f.Total() == 0 && f.goneSigs.size() >= 4);
    // A text that changes is unread again, unless that very text was read before.
    nf::Feed h;
    h.Upsert("dyn:f", "Friend requests", "1 pending", nf::kFriend, 6, kNow);
    h.MarkRead("dyn:f", true);
    h.Upsert("dyn:f", "Friend requests", "2 pending", nf::kFriend, 6, kNow + 10);
    CHECK(h.Unread() == 1);
    h.Upsert("dyn:f", "Friend requests", "1 pending", nf::kFriend, 6, kNow + 20);
    CHECK(h.Unread() == 0);
    h.Remove("dyn:f");
    CHECK(h.Total() == 0 && h.goneSigs.empty());
    // At most 50 items.
    nf::Feed big;
    for (int i = 0; i < 60; ++i) big.Upsert("k" + std::to_string(i), "t", "b", nf::kSystem, -1, kNow + i);
    CHECK(big.Total() == 50);
}

static void TestFeedSeenAndText() {
    nf::SeenTracker t;
    CHECK(t.Tick({"a", "b"}, 1.0f).empty());
    CHECK(t.Tick({"a"}, 0.4f).empty());                  // b scrolled away: it starts again
    auto seen = t.Tick({"a"}, 0.4f);
    CHECK(seen.size() == 1 && seen[0] == "a");           // a was visible 1.8 s
    CHECK(t.Tick({"b"}, 1.0f).empty());                  // b: only 1 s since it came back
    CHECK(nf::AgeText(10) == "Just now" && nf::AgeText(60) == "1 min ago" && nf::AgeText(300) == "5 min ago");
    CHECK(nf::AgeText(3600) == "1 hour ago" && nf::AgeText(3 * 3600) == "3 hours ago");
    CHECK(nf::AgeText(86400) == "1 day ago" && nf::AgeText(3 * 86400) == "3 days ago" && nf::AgeText(21 * 86400) == "3 weeks ago");
    CHECK(nf::AgeText(90 * 86400L) == "3 months ago" && nf::AgeText(-5) == "Just now");
    CHECK(nf::BadgeText(0).empty() && nf::BadgeText(7) == "7" && nf::BadgeText(250) == "99+");
}

static void TestFeedSaveLoad() {
    nf::Feed f;
    f.Upsert("m1", "Sam", "hi\tthere\nline", nf::kMessage, 6, kNow - 600, "msg:sam", "Sam", 3);
    f.Upsert("dyn:dms", "New messages", "2 unread", nf::kMessage, 6, kNow);   // live counts are not saved
    f.Upsert("n", "News", "body", nf::kNews, 0, kNow - 90);
    f.MarkRead("n", true);
    f.Upsert("gone", "G", "x", nf::kSystem, -1, kNow);
    f.Clear("gone");
    f.Fingerprint();
    nf::Feed g;
    g.Load(f.Save(), kNow);
    CHECK(g.Total() == 2 && g.items[1].key == "m1" && g.items[1].body == "hi\tthere\nline");
    CHECK(g.items[1].group == "msg:sam" && g.items[1].who == "Sam" && g.items[1].count == 3 && g.items[1].kind == nf::kMessage);
    CHECK(g.items[0].key == "n" && g.items[0].read && g.items[0].kind == nf::kNews);
    CHECK(!g.Upsert("gone", "G", "x", nf::kSystem, -1, kNow));
    // An OLD file (8 columns, kinds 0 to 3, no group columns) still loads.
    const std::string old =
        "n\tcrash:1\t0\t4\t0\t" + std::to_string(kNow - 500) + "\tThe editor crashed\tAccess violation\n"
        "n\tnews:v2\t0\t0\t1\t" + std::to_string(kNow - 90000) + "\tWhat's new in vv2.1\tNotes\n"
        "n\tmsg:u\t2\t6\t0\t" + std::to_string(kNow + 99999) + "\tSam\thello\n"
        "n\tbad\t9\t-1\t0\t5\tT\tB\n"
        "r\tnews:v2\\nNotes\n"
        "x\tmsg:u\\nhello\n";
    nf::Feed o;
    o.Load(old, kNow);
    CHECK(o.Total() == 3);                                      // msg:u was cleared by its x line
    CHECK(o.items[0].key == "crash:1" && o.items[0].kind == nf::kSystem && o.items[0].gotoTab == 4 && !o.items[0].read);
    CHECK(o.items[0].group.empty() && o.items[0].count == 1);
    CHECK(o.items[1].title == "What's new in v2.1" && o.items[1].read);
    CHECK(o.items[2].key == "bad" && o.items[2].kind == nf::kSystem);   // an unknown kind becomes System
    CHECK(o.readSigs.count("news:v2\nNotes") == 1 && o.goneSigs.count("msg:u\nhello") == 1);
    // A time in the future is clamped to now.
    nf::Feed fut;
    fut.Load("n\tk\t2\t6\t0\t" + std::to_string(kNow + 5000) + "\tT\tB\n", kNow);
    CHECK(fut.items.size() == 1 && fut.items[0].wall == kNow);
}

int main() {
    TestDecide();
    TestSignalsAndClip();
    TestQueueAndBursts();
    TestOnceAndRateLimit();
    TestClickTarget();
    TestTrayBalloonMessages();
    TestChatEvents();
    TestFeedKindMapAndSwitches();
    TestFeedGroupingAndFilters();
    TestFeedReadClear();
    TestFeedSeenAndText();
    TestFeedSaveLoad();
    std::printf("launcher_notify: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
