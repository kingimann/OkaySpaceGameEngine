#pragma once
// OkayLive (code name okay::stream): the one event model every stream platform is turned into.
// Plan: docs/engine/okaylive_plan.md, section 4.1. Written for this engine from that plan (no outside source).
//
// Every event is a plain value: copy it, keep it, compare it. Nothing here owns a socket, a pointer or a handle.
// Times are seconds on the caller's clock (the hub and the providers are given "now"; tests use a fake clock).
//
// Privacy (plan 4.6): the platform user id is kept here because the hub needs it to tell viewers apart, but the
// hub does not pass it on to game code unless the creator turns that on (HubOptions::exposeUserIds).
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace okay::stream {

enum class Platform : std::uint8_t { Simulator, Twitch, YouTube, Kick, Other };
const char* PlatformName(Platform p);   // "simulator", "twitch", "youtube", "kick", "other"

/// A viewer's roles, as badges. A bit set so "is a mod or the broadcaster" is one test.
enum Role : std::uint8_t {
    RoleNone        = 0,
    RoleSubscriber  = 1u << 0,
    RoleVip         = 1u << 1,
    RoleModerator   = 1u << 2,
    RoleBroadcaster = 1u << 3,
};
using Roles = std::uint8_t;

/// Who did something. userId is the platform's own id (kept inside the hub only, see above).
struct Viewer {
    std::string userId;
    std::string displayName;
    Roles roles = RoleNone;
    std::string color;   // "#RRGGBB" when the platform gives one; empty otherwise
    bool Has(Role r) const { return (roles & r) != 0; }
    bool operator==(const Viewer& o) const {
        return userId == o.userId && displayName == o.displayName && roles == o.roles && color == o.color;
    }
    bool operator!=(const Viewer& o) const { return !(*this == o); }
};

/// One emote inside a chat message: bytes [begin, end) of ChatMessage::text, and the platform's emote id.
struct EmoteRange {
    std::uint32_t begin = 0, end = 0;
    std::string id;
    bool operator==(const EmoteRange& o) const { return begin == o.begin && end == o.end && id == o.id; }
};

struct ChatMessage {
    Viewer user;
    std::string text;
    std::vector<EmoteRange> emotes;
    bool operator==(const ChatMessage& o) const { return user == o.user && text == o.text && emotes == o.emotes; }
};
struct Follow {
    Viewer user;
    bool operator==(const Follow& o) const { return user == o.user; }
};
/// A subscription. tier 1, 2 or 3 (Twitch Prime counts as 1). isGift: someone gave it; giftCount > 1 is a gift bomb
/// (user is then the giver).
struct Sub {
    Viewer user;
    int tier = 1;
    int months = 1;
    bool isGift = false;
    int giftCount = 0;
    std::string text;
    bool operator==(const Sub& o) const {
        return user == o.user && tier == o.tier && months == o.months && isGift == o.isGift && giftCount == o.giftCount &&
               text == o.text;
    }
};
/// Bits on Twitch; on platforms that pay in money, amount is in cents and currency is set ("USD").
struct Cheer {
    Viewer user;
    std::int64_t amount = 0;
    std::string currency;   // empty = bits
    std::string text;
    bool operator==(const Cheer& o) const {
        return user == o.user && amount == o.amount && currency == o.currency && text == o.text;
    }
};
/// A channel-points (or similar) reward redeemed.
struct Redemption {
    Viewer user;
    std::string rewardId;
    std::string rewardTitle;
    std::int64_t cost = 0;
    std::string input;   // what the viewer typed, when the reward asks for text
    bool operator==(const Redemption& o) const {
        return user == o.user && rewardId == o.rewardId && rewardTitle == o.rewardTitle && cost == o.cost && input == o.input;
    }
};
struct Raid {
    Viewer fromUser;
    std::int64_t viewers = 0;
    bool operator==(const Raid& o) const { return fromUser == o.fromUser && viewers == o.viewers; }
};
enum class LinkState : std::uint8_t { Connecting, Connected, Reconnecting, Disconnected, Error };
const char* LinkStateName(LinkState s);   // "connecting", "connected", "reconnecting", "disconnected", "error"
/// A provider's link changed ("Twitch chat: connected"). reason is plain words for people, never a token.
struct Status {
    std::string provider;
    LinkState state = LinkState::Disconnected;
    std::string reason;
    bool operator==(const Status& o) const { return provider == o.provider && state == o.state && reason == o.reason; }
};

enum class EventKind : std::uint8_t { Chat, Follow, Sub, Cheer, Redemption, Raid, Status };
const char* EventKindName(EventKind k);   // "chat", "follow", "sub", "cheer", "redeem", "raid", "status"

/// One event from one provider. The variant's order matches EventKind.
struct StreamEvent {
    Platform platform = Platform::Simulator;
    std::string channel;
    std::string eventId;   // the platform's id (de-dup); may be empty, then the hub does not de-dup it
    double when = 0.0;     // seconds on the caller's clock
    std::variant<ChatMessage, Follow, Sub, Cheer, Redemption, Raid, Status> body;

    EventKind Kind() const { return static_cast<EventKind>(body.index()); }
    /// The viewer the event is about (the raider for a raid); nullptr for Status.
    const Viewer* Who() const;
    Viewer* Who();
    template <class T> const T* As() const { return std::get_if<T>(&body); }
    template <class T> T* As() { return std::get_if<T>(&body); }

    bool operator==(const StreamEvent& o) const {
        return platform == o.platform && channel == o.channel && eventId == o.eventId && when == o.when && body == o.body;
    }
    bool operator!=(const StreamEvent& o) const { return !(*this == o); }
};

// Small makers, so tests and the simulator read in one line.
StreamEvent MakeChat(Viewer who, std::string text, double when = 0.0);
StreamEvent MakeFollow(Viewer who, double when = 0.0);
StreamEvent MakeSub(Viewer who, int tier, int months, bool isGift = false, int giftCount = 0, double when = 0.0);
StreamEvent MakeCheer(Viewer who, std::int64_t bits, std::string text = {}, double when = 0.0);
StreamEvent MakeRedemption(Viewer who, std::string rewardId, std::string title, std::int64_t cost, std::string input = {},
                           double when = 0.0);
StreamEvent MakeRaid(Viewer from, std::int64_t viewers, double when = 0.0);
StreamEvent MakeStatus(std::string provider, LinkState state, std::string reason = {}, double when = 0.0);

} // namespace okay::stream
