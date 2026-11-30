// OkayLive round 1: the simulator provider (okay/Stream/SimProvider.hpp): timing, scripts, and the same crowd for the
// same seed. Written for this engine.
#include "test_framework.hpp"
#include "okay/Stream/SimProvider.hpp"
#include <set>
#include <string>
#include <vector>

using namespace okay::stream;

namespace {
std::vector<StreamEvent> RunCrowd(std::uint64_t seed) {
    SimProvider sim(seed);
    sim.Connect({}, 0.0);
    CrowdSpec c;
    c.viewers = 30;
    c.start = 1.0;
    c.duration = 20.0;
    c.messagesPerSecond = 5.0;
    c.texts = {"!jump", "!join", "hello", "!vote 2"};
    CHECK(sim.AddCrowd(c) == 100);
    std::vector<StreamEvent> out;
    for (int frame = 0; frame <= 25 * 60; ++frame) sim.Poll(frame / 60.0, out);
    return out;
}
std::vector<StreamEvent> Chats(const std::vector<StreamEvent>& in) {
    std::vector<StreamEvent> out;
    for (auto& e : in) if (e.Kind() == EventKind::Chat) out.push_back(e);
    return out;
}
} // namespace

int main() {
    RUN_SUITE("okaylive sim: connect, status, timing");
    {
        SimProvider sim(7, "mychannel");
        std::vector<StreamEvent> out;
        sim.Chat("bob", "early");
        CHECK(sim.Poll(0.0, out) == 0);   // not connected: nothing comes out, the event waits
        CHECK(sim.Queued() == 1);
        CHECK(sim.Connect({}, 1.0));
        CHECK(sim.IsConnected());
        CHECK(sim.Poll(1.0, out) == 3);
        CHECK(out.size() == 3);
        CHECK(out[0].As<Status>() && out[0].As<Status>()->state == LinkState::Connecting);
        CHECK(out[1].As<Status>() && out[1].As<Status>()->state == LinkState::Connected);
        CHECK(out[2].As<ChatMessage>() && out[2].As<ChatMessage>()->text == "early");
        CHECK(out[2].when == 1.0);   // Push: stamped with the Poll's time
        CHECK(out[2].channel == "mychannel" && out[2].platform == Platform::Simulator && !out[2].eventId.empty());
        CHECK(out[2].As<ChatMessage>()->user.userId == "sim:bob");

        out.clear();
        sim.Schedule(5.0, MakeFollow(SimProvider::MakeViewer("a")));
        sim.Schedule(3.0, MakeFollow(SimProvider::MakeViewer("b")));
        sim.Schedule(3.0, MakeFollow(SimProvider::MakeViewer("c")));   // same time as b: after b
        CHECK(sim.Poll(2.999, out) == 0);
        CHECK(sim.Poll(3.0, out) == 2);
        CHECK(out[0].Who()->displayName == "b" && out[1].Who()->displayName == "c");
        CHECK(out[0].when == 3.0);
        CHECK(sim.Poll(4.0, out) == 0);
        CHECK(sim.Poll(10.0, out) == 1 && out[2].Who()->displayName == "a" && out[2].when == 5.0);

        out.clear();
        sim.Disconnect(11.0);
        CHECK(!sim.IsConnected());
        CHECK(sim.Poll(11.0, out) == 1 && out[0].As<Status>()->state == LinkState::Disconnected);
        sim.Disconnect(12.0);   // twice: no second status
        CHECK(sim.Poll(12.0, out) == 0);
    }

    RUN_SUITE("okaylive sim: every kind, send, drop");
    {
        SimProvider sim;
        sim.Connect({}, 0.0);
        std::vector<StreamEvent> out;
        sim.Poll(0.0, out);
        out.clear();
        sim.Chat("Mod", "!reset", RoleModerator);
        sim.Follow("f");
        sim.Subscribe("s", 2, 3);
        sim.Cheer("c", 100, "go");
        sim.Redeem("r", "Hydrate", 300, "water");
        sim.RaidFrom("raider", 50);
        CHECK(sim.Poll(1.0, out) == 6);
        CHECK(out[0].Who()->Has(RoleModerator));
        CHECK(out[1].Kind() == EventKind::Follow);
        CHECK(out[2].As<Sub>()->tier == 2 && out[2].As<Sub>()->months == 3);
        CHECK(out[3].As<Cheer>()->amount == 100);
        CHECK(out[4].As<Redemption>()->rewardTitle == "Hydrate" && out[4].As<Redemption>()->cost == 300 &&
              out[4].As<Redemption>()->input == "water");
        CHECK(out[5].As<Raid>()->viewers == 50);
        std::set<std::string> ids;
        for (auto& e : out) ids.insert(e.eventId);
        CHECK(ids.size() == 6);   // every event has its own de-dup id

        CHECK(sim.Capabilities().canSend && sim.Capabilities().raids);
        CHECK(sim.Send("thanks!", 2.0));
        CHECK(!sim.Send("", 2.0));
        CHECK(sim.Sent().size() == 1 && sim.Sent()[0].text == "thanks!");
        for (int i = 0; i < 1000; ++i) sim.Send("x", 3.0);
        CHECK(sim.Sent().size() == SimProvider::kMaxSentKept);

        out.clear();
        sim.SimulateDrop(5.0, 2.0, "cable");
        sim.Poll(5.0, out);
        CHECK(out.size() == 2 && out[0].As<Status>()->state == LinkState::Error && out[0].As<Status>()->reason == "cable");
        CHECK(out[1].As<Status>()->state == LinkState::Reconnecting);
        sim.Poll(6.9, out);
        CHECK(out.size() == 2);
        sim.Poll(7.0, out);
        CHECK(out.size() == 3 && out[2].As<Status>()->state == LinkState::Connected);
    }

    RUN_SUITE("okaylive sim: same seed, same crowd");
    {
        auto a = RunCrowd(1234), b = RunCrowd(1234), c = RunCrowd(99);
        auto ca = Chats(a), cb = Chats(b), cc = Chats(c);
        CHECK(ca.size() == 100 && cb.size() == 100 && cc.size() == 100);
        CHECK(a == b);   // every field of every event, in the same order
        CHECK(ca != cc);
        bool sorted = true, inWindow = true;
        std::set<std::string> who;
        for (std::size_t i = 0; i < ca.size(); ++i) {
            if (i && ca[i].when < ca[i - 1].when) sorted = false;
            if (ca[i].when < 1.0 || ca[i].when >= 21.0) inWindow = false;
            who.insert(ca[i].Who()->displayName);
        }
        CHECK(sorted && inWindow);
        CHECK(who.size() > 10 && who.size() <= 30);
        for (const auto& n : who) CHECK(n.rfind("viewer", 0) == 0);

        // Numbering continues across crowds; a zero-length crowd is a burst at its start.
        SimProvider sim(5);
        sim.Connect({}, 0.0);
        CrowdSpec one; one.viewers = 3; one.duration = 1.0; one.messagesPerSecond = 3.0;
        CrowdSpec two; two.viewers = 2; two.start = 10.0; two.duration = 0.0; two.messagesPerSecond = 50.0;
        CHECK(sim.AddCrowd(one) == 3);
        CHECK(sim.AddCrowd(two) == 50);
        std::vector<StreamEvent> out;
        sim.Poll(9.99, out);
        std::size_t before = Chats(out).size();
        CHECK(before == 3);
        sim.Poll(10.0, out);
        auto all = Chats(out);
        CHECK(all.size() == 53);
        for (std::size_t i = 3; i < all.size(); ++i) {
            const std::string& n = all[i].Who()->displayName;
            CHECK(n == "viewer4" || n == "viewer5");
            CHECK(all[i].when == 10.0);
        }
        CrowdSpec bad; bad.viewers = 0;
        CHECK(sim.AddCrowd(bad) == 0);
    }

    RUN_SUITE("okaylive sim: scripts");
    {
        SimProvider sim(3);
        sim.Connect({}, 0.0);
        std::string err;
        const char* script =
            "# a little show\n"
            "0 chat bob !join\n"
            "0.5 chat carol[mod,sub]   !jump   high  \n"
            "1 follow dave\n"
            "1 sub erin 2 6\n"
            "1 gift frank 5\n"
            "2 cheer gina 250 big hit\n"
            "2 redeem hal Hydrate_Now 300 water please\n"
            "3 raid ivy 40\n"
            "3 status error link lost\n"
            "4 crowd 10 2 5 !jump | !join\n";
        CHECK(sim.LoadScript(script, 100.0, &err));
        CHECK(err.empty());
        std::vector<StreamEvent> out;
        sim.Poll(99.0, out);
        sim.Poll(0.0, out);
        CHECK(out.size() == 2 && Chats(out).empty());   // only the connect statuses
        out.clear();
        sim.Poll(103.0, out);
        CHECK(out.size() == 9);
        CHECK(out[0].As<ChatMessage>()->text == "!join" && out[0].when == 100.0);
        CHECK(out[1].As<ChatMessage>()->text == "!jump   high");   // the rest of the line keeps its inner spacing
        CHECK(out[1].Who()->Has(RoleModerator) && out[1].Who()->Has(RoleSubscriber) && out[1].when == 100.5);
        CHECK(out[2].Kind() == EventKind::Follow);
        CHECK(out[3].As<Sub>()->tier == 2 && out[3].As<Sub>()->months == 6 && !out[3].As<Sub>()->isGift);
        CHECK(out[4].As<Sub>()->isGift && out[4].As<Sub>()->giftCount == 5);
        CHECK(out[5].As<Cheer>()->amount == 250 && out[5].As<Cheer>()->text == "big hit");
        CHECK(out[6].As<Redemption>()->rewardTitle == "Hydrate Now" && out[6].As<Redemption>()->cost == 300 &&
              out[6].As<Redemption>()->input == "water please");
        CHECK(out[7].As<Raid>()->viewers == 40 && out[7].Who()->displayName == "ivy");
        CHECK(out[8].As<Status>()->state == LinkState::Error && out[8].As<Status>()->reason == "link lost");
        out.clear();
        sim.Poll(200.0, out);
        CHECK(out.size() == 10);
        for (auto& e : out) {
            const std::string& t = e.As<ChatMessage>()->text;
            CHECK(t == "!jump" || t == "!join");
            CHECK(e.when >= 104.0 && e.when < 106.0);
        }

        // A bad line loads nothing and names the line.
        SimProvider s2;
        const std::size_t q = s2.Queued();
        CHECK(!s2.LoadScript("0 chat bob hi\n1 dance bob\n", 0.0, &err));
        CHECK(err.rfind("line 2:", 0) == 0);
        CHECK(s2.Queued() == q);
        CHECK(!s2.LoadScript("x chat bob hi", 0.0, &err) && err.rfind("line 1:", 0) == 0);
        CHECK(!s2.LoadScript("0 chat bob", 0.0, &err));
        CHECK(!s2.LoadScript("0 sub bob 4", 0.0, &err));
        CHECK(!s2.LoadScript("0 chat bob[wizard] hi", 0.0, &err) && err.find("wizard") != std::string::npos);
        CHECK(!s2.LoadScript("-1 follow bob", 0.0, &err));
        CHECK(!s2.LoadScript("0 crowd 0 1 1 hi", 0.0, &err));
        CHECK(!s2.LoadScript("0 status sleepy", 0.0, &err));
        CHECK(s2.LoadScript("", 0.0, &err) && s2.LoadScript("\n# only a comment\n\n", 0.0, &err));
        CHECK(s2.Queued() == 0);
    }
    TEST_MAIN_RESULT();
}
