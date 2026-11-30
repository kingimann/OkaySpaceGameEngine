// OkayLive round 1: the hub / dispatcher (okay/Stream/StreamHub.hpp): event order, de-dup, moderation, commands,
// privacy defaults, built-in moderator commands, replies, and the hook names round 3 hands to scripts. Written for
// this engine.
#include "test_framework.hpp"
#include "okay/Stream/SimProvider.hpp"
#include "okay/Stream/StreamHub.hpp"
#include <memory>
#include <string>
#include <vector>

using namespace okay::stream;

namespace {
struct Recorder {
    std::vector<EngineEvent> all;
    std::vector<std::string> Hooks() const {
        std::vector<std::string> h;
        for (auto& e : all) h.push_back(e.Hook());
        return h;
    }
};
using Hooks = std::vector<std::string>;
} // namespace

int main() {
    RUN_SUITE("okaylive hub: dispatch order");
    {
        StreamHub hub;
        CommandSpec jump; jump.name = "jump"; jump.aliases = {"j"};
        hub.Commands().Add(jump);
        auto& sim = static_cast<SimProvider&>(hub.AddProvider(std::make_unique<SimProvider>(1, "chan")));
        Recorder rec;
        hub.On("*", [&](const EngineEvent& e) { rec.all.push_back(e); });
        hub.ConnectAll({}, 0.0);
        sim.Chat("Bob", "!J now");
        sim.Chat("Bob", "hello");
        sim.Follow("Cat");
        CHECK(hub.Poll(1.0) == 8);
        CHECK((rec.Hooks() == Hooks{"status", "status", "join", "chat", "command:jump", "chat", "join", "follow"}));
        const EngineEvent& cmd = rec.all[4];
        CHECK(cmd.name == "command" && cmd.command == "jump" && cmd.args == std::vector<std::string>{"now"} &&
              cmd.text == "now" && cmd.viewer == "Bob");
        CHECK(rec.all[3].text == "!J now" && rec.all[3].viewerHandle == cmd.viewerHandle && cmd.viewerHandle == 1);
        CHECK(rec.all[0].extra == "connecting" && rec.all[1].extra == "connected" && rec.all[1].args[0] == "simulator");
        CHECK(hub.LastStatus("simulator") && hub.LastStatus("simulator")->state == LinkState::Connected);
        CHECK(!hub.LastStatus("twitch-chat"));
        CHECK(hub.Viewers().Size() == 2);

        // Two providers: the first one's events, then the second's.
        auto& sim2 = static_cast<SimProvider&>(hub.AddProvider(std::make_unique<SimProvider>(2, "other")));
        sim2.Connect({}, 1.0);
        rec.all.clear();
        sim2.Chat("Zed", "from two");
        sim.Chat("Ann", "from one");
        hub.Poll(2.0);
        CHECK((rec.Hooks() == Hooks{"join", "chat", "status", "status", "join", "chat"}));
        CHECK(rec.all[1].text == "from one" && rec.all[5].text == "from two");
        // The same simulator user id on two simulators is the same viewer key (same platform): no second join.
        rec.all.clear();
        sim2.Chat("Ann", "again");
        hub.Poll(3.0);
        CHECK((rec.Hooks() == Hooks{"chat"}));

        // Idle viewers leave after every provider has been read, oldest first.
        hub.Options().idleTimeout = 10.0;
        rec.all.clear();
        sim.Chat("Bob", "still here");
        hub.Poll(12.5);
        CHECK((rec.Hooks() == Hooks{"chat", "leave", "leave"}));   // Cat (1.0) and Zed (2.0) idle; Bob just spoke; Ann at 3
        CHECK(rec.all[1].viewer == "Cat" && rec.all[2].viewer == "Zed");
    }

    RUN_SUITE("okaylive hub: privacy defaults");
    {
        StreamHub hub;
        Recorder rec;
        hub.On("*", [&](const EngineEvent& e) { rec.all.push_back(e); });
        Viewer v{"secret-id-123", "Dana", RoleSubscriber, "#00FF00"};
        hub.Feed(MakeChat(v, "hi"), 1.0);
        bool leaked = false;
        for (auto& e : rec.all) if (!e.userId.empty() || e.viewer.find("secret") != std::string::npos) leaked = true;
        CHECK(!leaked && rec.all.size() == 2 && rec.all[1].viewer == "Dana" && rec.all[1].roles == RoleSubscriber);
        CHECK(!hub.Options().persistViewers && !hub.Options().repliesEnabled && !hub.Options().exposeUserIds);
        hub.Options().exposeUserIds = true;   // the creator's opt-in
        rec.all.clear();
        hub.Feed(MakeChat(v, "hi again"), 2.0);
        CHECK(rec.all.size() == 1 && rec.all[0].userId == "secret-id-123");
        rec.all.clear();
        hub.ClearViewers(3.0);
        CHECK(rec.all.size() == 1 && rec.all[0].name == "leave" && rec.all[0].userId == "secret-id-123");
        // Names are made safe for drawing.
        rec.all.clear();
        hub.Options().exposeUserIds = false;
        hub.Feed(MakeChat(Viewer{"z", std::string("  Bad\x01Name") + std::string(60, 'x'), 0, ""}, "x"), 4.0);
        CHECK(rec.all.size() == 2 && rec.all[0].viewer.size() == 25 && rec.all[0].viewer.find('\x01') == std::string::npos);
    }

    RUN_SUITE("okaylive hub: de-dup, ignore, banned words");
    {
        StreamHub hub;
        Recorder rec;
        hub.On("*", [&](const EngineEvent& e) { rec.all.push_back(e); });
        CommandSpec say; say.name = "say";
        hub.Commands().Add(say);
        StreamEvent e = MakeChat(Viewer{"u1", "Al", 0, ""}, "once");
        e.platform = Platform::Twitch;
        e.eventId = "abc";
        CHECK(hub.Feed(e, 1.0) == 2);
        CHECK(hub.Feed(e, 1.1) == 0);   // the same id again (a reconnect replay)
        CHECK(hub.DropCount(DropReason::Duplicate) == 1);
        e.platform = Platform::YouTube;  // the same id on another platform is another event
        CHECK(hub.Feed(e, 1.2) == 2);

        hub.Moderation().Ignore("nightbot");
        CHECK(hub.Feed(MakeChat(Viewer{"b", "NightBot", 0, ""}, "!say spam"), 2.0) == 0);
        CHECK(hub.DropCount(DropReason::Ignored) == 1);
        CHECK(!hub.Viewers().Find("simulator:b"));   // an ignored bot never joins

        hub.Moderation().AddBannedWord("rude");
        rec.all.clear();
        CHECK(hub.Feed(MakeChat(Viewer{"c", "Cy", 0, ""}, "you are RUDE"), 3.0) == 2);
        CHECK(rec.all[1].name == "chat" && rec.all[1].hidden && rec.all[1].text == "(message hidden)");
        rec.all.clear();
        hub.Feed(MakeChat(Viewer{"c", "Cy", 0, ""}, "!say rude"), 3.5);   // the banned word is in the command's words
        CHECK((rec.Hooks() == Hooks{"chat"}) && hub.DropCount(DropReason::BannedWord) == 1);
        // A name with a banned word is shown as "viewer".
        rec.all.clear();
        hub.Feed(MakeFollow(Viewer{"d", "RudeDude rude", 0, ""}), 4.0);
        CHECK(rec.all.size() == 2 && rec.all[1].viewer == "viewer");
        // Drop mode: the message goes entirely (no join, no chat).
        hub.Moderation().action = BannedAction::Drop;
        rec.all.clear();
        CHECK(hub.Feed(MakeChat(Viewer{"e", "Ed", 0, ""}, "rude"), 5.0) == 0 && rec.all.empty());
        CHECK(hub.DropCount(DropReason::BannedWord) == 2);
        // Paid events are never dropped for words: their text is hidden.
        rec.all.clear();
        hub.Feed(MakeCheer(Viewer{"f", "Fi", 0, ""}, 100, "rude"), 6.0);
        CHECK(rec.all.size() == 2 && rec.all[1].name == "cheer" && rec.all[1].amount == 100 && rec.all[1].hidden);
        CHECK(!hub.DropLog().empty() && hub.DropLog().back().reason == DropReason::BannedWord);
    }

    RUN_SUITE("okaylive hub: commands, cooldowns, pause");
    {
        StreamHub hub;
        Recorder rec;
        hub.On("*", [&](const EngineEvent& e) { rec.all.push_back(e); });
        CommandSpec boss; boss.name = "boss"; boss.cooldown = 10.0;
        CommandSpec reset; reset.name = "reset"; reset.permission = Permission::Moderator;
        hub.Commands().Add(boss);
        hub.Commands().Add(reset);
        Viewer a{"a", "A", 0, ""}, m{"m", "M", RoleModerator, ""};
        hub.Feed(MakeChat(a, "!boss"), 0.0);
        hub.Feed(MakeChat(a, "!boss"), 1.0);
        hub.Feed(MakeChat(a, "!reset"), 2.0);
        hub.Feed(MakeChat(m, "!reset"), 3.0);
        hub.Feed(MakeChat(a, "!unknown thing"), 4.0);
        CHECK((rec.Hooks() == Hooks{"join", "chat", "command:boss", "chat", "chat", "join", "chat", "command:reset", "chat"}));
        CHECK(hub.DropCount(DropReason::Cooldown) == 1 && hub.DropCount(DropReason::NotPermitted) == 1);
        CHECK(hub.DropLog().size() == 2 && hub.DropLog()[0].what == "boss" && hub.DropLog()[0].viewer == "A");

        rec.all.clear();
        hub.Feed(MakeChat(a, "!okaypause"), 5.0);   // not a mod: plain chat, no pause
        CHECK(!hub.Paused() && (rec.Hooks() == Hooks{"chat"}));
        rec.all.clear();
        hub.Feed(MakeChat(m, "!OkayPause"), 6.0);
        CHECK(hub.Paused() && (rec.Hooks() == Hooks{"chat", "paused"}));
        rec.all.clear();
        hub.Feed(MakeChat(a, "!boss"), 20.0);
        CHECK((rec.Hooks() == Hooks{"chat"}) && hub.DropCount(DropReason::Paused) == 1);
        hub.Feed(MakeChat(m, "!reset"), 21.0);   // mods still work while paused
        CHECK(rec.all.back().Hook() == "command:reset");
        rec.all.clear();
        hub.Feed(MakeChat(m, "!okayresume"), 22.0);
        hub.Feed(MakeChat(a, "!boss"), 23.0);
        CHECK((rec.Hooks() == Hooks{"chat", "resumed", "chat", "command:boss"}));
        rec.all.clear();
        hub.Feed(MakeChat(m, "!okayclear"), 24.0);
        CHECK((rec.Hooks() == Hooks{"chat", "leave", "leave"}) && hub.Viewers().Size() == 0);
        hub.Options().clearCommand.clear();   // turned off: plain chat
        rec.all.clear();
        hub.Feed(MakeChat(m, "!okayclear"), 25.0);
        CHECK((rec.Hooks() == Hooks{"join", "chat"}));
    }

    RUN_SUITE("okaylive hub: every kind reaches game code");
    {
        StreamHub hub;
        Recorder rec;
        hub.On("*", [&](const EngineEvent& e) { if (e.name != "join") rec.all.push_back(e); });
        Viewer v{"v", "Vi", 0, ""};
        hub.Feed(MakeSub(v, 3, 12), 1);
        hub.Feed(MakeSub(v, 1, 1, true, 10), 2);
        hub.Feed(MakeCheer(v, 500, "cheer500 go"), 3);
        hub.Feed(MakeRedemption(v, "rid", "Spawn Boss", 1000, "big"), 4);
        hub.Feed(MakeRaid(v, 77), 5);
        CHECK((rec.Hooks() == Hooks{"sub", "sub", "cheer", "redeem", "raid"}));
        CHECK(rec.all[0].tier == 3 && rec.all[0].amount == 12 && rec.all[0].extra.empty());
        CHECK(rec.all[1].amount == 10 && rec.all[1].extra == "gift");
        CHECK(rec.all[2].amount == 500 && rec.all[2].text == "cheer500 go");
        CHECK(rec.all[3].amount == 1000 && rec.all[3].extra == "Spawn Boss" && rec.all[3].text == "big" && rec.all[3].args[0] == "rid");
        CHECK(rec.all[4].amount == 77);
    }

    RUN_SUITE("okaylive hub: listeners (the dispatcher seam)");
    {
        StreamHub hub;
        std::vector<std::string> log;
        int added = 0;
        const int id1 = hub.On("chat", [&](const EngineEvent&) { log.push_back("chat-1"); });
        hub.On("command:jump", [&](const EngineEvent& e) { log.push_back("jump:" + e.viewer); });
        int selfId = 0;
        selfId = hub.On("chat", [&](const EngineEvent&) {
            log.push_back("once");
            hub.Off(selfId);                                                         // removes itself mid-dispatch
            added = hub.On("chat", [&](const EngineEvent&) { log.push_back("late"); });   // added mid-dispatch
        });
        CommandSpec jump; jump.name = "jump";
        hub.Commands().Add(jump);
        hub.Feed(MakeChat(Viewer{"x", "X", 0, ""}, "!jump"), 1.0);
        CHECK((log == std::vector<std::string>{"chat-1", "once", "jump:X"}));   // the late one waits for the next event
        log.clear();
        hub.Feed(MakeChat(Viewer{"x", "X", 0, ""}, "hi"), 2.0);
        CHECK((log == std::vector<std::string>{"chat-1", "late"}));
        hub.Off(id1);
        hub.Off(added);
        CHECK(hub.ListenerCount() == 1);
        // A handler may feed the hub again (live.fake_chat from inside a handler): nested events are delivered.
        std::vector<std::string> nested;
        hub.On("*", [&](const EngineEvent& e) {
            nested.push_back(e.Hook() + ":" + e.text);
            if (e.text == "ping") hub.Feed(MakeChat(Viewer{"y", "Y", 0, ""}, "pong"), 3.0);
        });
        hub.Feed(MakeChat(Viewer{"x", "X", 0, ""}, "ping"), 3.0);
        CHECK((nested == std::vector<std::string>{"chat:ping", "join:", "chat:pong"}));

        // The names round 3 gives to visual scripts and OkayScript.
        CHECK(VisualEntryName("command:jump") == "OnStreamEvent:command_jump");
        CHECK(VisualEntryName("chat") == "OnStreamEvent:chat");
        CHECK(ScriptFunctionName("command:jump") == "live_event:command:jump");
        CHECK(std::string(DropReasonName(DropReason::ViewerCooldown)) == "viewer cooldown");
    }

    RUN_SUITE("okaylive hub: replies are off by default and rate capped");
    {
        StreamHub hub;
        auto& sim = static_cast<SimProvider&>(hub.AddProvider(std::make_unique<SimProvider>()));
        hub.ConnectAll({}, 0.0);
        CHECK(!hub.Reply("hello chat", 1.0));
        CHECK(sim.Sent().empty());
        hub.Options().repliesEnabled = true;
        CHECK(hub.Reply("hello chat", 1.0));
        CHECK(!hub.Reply("again", 3.0));    // within 5 s
        CHECK(hub.Reply("again", 6.0));
        CHECK(!hub.Reply("", 20.0));
        CHECK(sim.Sent().size() == 2 && sim.Sent()[1].text == "again");
        hub.DisconnectAll(30.0);
        CHECK(!hub.Reply("nobody listening", 40.0));
    }
    TEST_MAIN_RESULT();
}
