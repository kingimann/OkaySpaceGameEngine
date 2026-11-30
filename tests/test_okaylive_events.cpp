// OkayLive round 1: the event model is a plain value (okay/Stream/StreamEvents.hpp). Written for this engine.
#include "test_framework.hpp"
#include "okay/Stream/StreamEvents.hpp"
#include <string>
#include <type_traits>
#include <vector>

using namespace okay::stream;

int main() {
    RUN_SUITE("okaylive events: value semantics");
    static_assert(std::is_copy_constructible<StreamEvent>::value, "copyable");
    static_assert(std::is_copy_assignable<StreamEvent>::value, "assignable");
    static_assert(std::is_nothrow_move_constructible<Viewer>::value, "cheap to move");

    Viewer bob{"u1", "Bob", RoleSubscriber | RoleVip, "#FF0000"};
    CHECK(bob.Has(RoleSubscriber) && bob.Has(RoleVip) && !bob.Has(RoleModerator) && !bob.Has(RoleBroadcaster));

    StreamEvent a = MakeChat(bob, "!jump high", 1.5);
    a.eventId = "m1";
    a.channel = "chan";
    a.As<ChatMessage>()->emotes.push_back({0, 5, "e1"});
    StreamEvent b = a;   // copy
    CHECK(a == b);
    b.As<ChatMessage>()->text = "changed";
    CHECK(a != b);
    CHECK(a.As<ChatMessage>()->text == "!jump high");   // the copy did not share storage
    b = a;
    CHECK(a == b);
    b.As<ChatMessage>()->emotes[0].id = "e2";
    CHECK(a != b && a.As<ChatMessage>()->emotes[0].id == "e1");

    // Kinds, names, Who().
    struct Row { StreamEvent ev; EventKind kind; const char* name; bool hasWho; };
    std::vector<Row> rows = {
        {MakeChat(bob, "hi"), EventKind::Chat, "chat", true},
        {MakeFollow(bob), EventKind::Follow, "follow", true},
        {MakeSub(bob, 2, 7, true, 5), EventKind::Sub, "sub", true},
        {MakeCheer(bob, 100, "go"), EventKind::Cheer, "cheer", true},
        {MakeRedemption(bob, "r1", "Hydrate", 500, "now"), EventKind::Redemption, "redeem", true},
        {MakeRaid(bob, 42), EventKind::Raid, "raid", true},
        {MakeStatus("simulator", LinkState::Connected, "ok"), EventKind::Status, "status", false},
    };
    for (const Row& r : rows) {
        CHECK(r.ev.Kind() == r.kind);
        CHECK(std::string(EventKindName(r.ev.Kind())) == r.name);
        CHECK((r.ev.Who() != nullptr) == r.hasWho);
        if (r.hasWho) CHECK(*r.ev.Who() == bob);
        StreamEvent copy = r.ev;
        CHECK(copy == r.ev);
    }
    const Sub* s = rows[2].ev.As<Sub>();
    CHECK(s && s->tier == 2 && s->months == 7 && s->isGift && s->giftCount == 5);
    CHECK(rows[2].ev.As<ChatMessage>() == nullptr);
    const Cheer* c = rows[3].ev.As<Cheer>();
    CHECK(c && c->amount == 100 && c->currency.empty() && c->text == "go");
    const Redemption* rd = rows[4].ev.As<Redemption>();
    CHECK(rd && rd->rewardId == "r1" && rd->rewardTitle == "Hydrate" && rd->cost == 500 && rd->input == "now");
    CHECK(rows[5].ev.As<Raid>()->viewers == 42);
    CHECK(rows[6].ev.As<Status>()->state == LinkState::Connected);

    // Who() is writable through a non-const event.
    StreamEvent f = MakeFollow(bob);
    f.Who()->displayName = "Robert";
    CHECK(f.As<Follow>()->user.displayName == "Robert");

    // Different kinds never compare equal, even with the same viewer.
    CHECK(MakeFollow(bob) != MakeChat(bob, ""));
    // Changing the body changes the kind.
    StreamEvent g = MakeFollow(bob);
    g.body = Raid{bob, 3};
    CHECK(g.Kind() == EventKind::Raid);

    RUN_SUITE("okaylive events: names");
    CHECK(std::string(PlatformName(Platform::Twitch)) == "twitch");
    CHECK(std::string(PlatformName(Platform::YouTube)) == "youtube");
    CHECK(std::string(PlatformName(Platform::Simulator)) == "simulator");
    CHECK(std::string(LinkStateName(LinkState::Reconnecting)) == "reconnecting");
    CHECK(std::string(LinkStateName(LinkState::Error)) == "error");

    // A vector of events copies as a whole.
    std::vector<StreamEvent> list;
    for (int i = 0; i < 100; ++i) list.push_back(MakeChat(bob, std::to_string(i), i));
    std::vector<StreamEvent> list2 = list;
    CHECK(list2 == list);
    list2[50].when = -1;
    CHECK(list2 != list);
    TEST_MAIN_RESULT();
}
