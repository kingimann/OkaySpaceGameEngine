// OkayLive event model (okay/Stream/StreamEvents.hpp). Written for this engine from docs/engine/okaylive_plan.md 4.1.
#include "okay/Stream/StreamEvents.hpp"
#include <utility>

namespace okay::stream {

const char* PlatformName(Platform p) {
    switch (p) {
    case Platform::Simulator: return "simulator";
    case Platform::Twitch: return "twitch";
    case Platform::YouTube: return "youtube";
    case Platform::Kick: return "kick";
    case Platform::Other: return "other";
    }
    return "other";
}

const char* LinkStateName(LinkState s) {
    switch (s) {
    case LinkState::Connecting: return "connecting";
    case LinkState::Connected: return "connected";
    case LinkState::Reconnecting: return "reconnecting";
    case LinkState::Disconnected: return "disconnected";
    case LinkState::Error: return "error";
    }
    return "error";
}

const char* EventKindName(EventKind k) {
    switch (k) {
    case EventKind::Chat: return "chat";
    case EventKind::Follow: return "follow";
    case EventKind::Sub: return "sub";
    case EventKind::Cheer: return "cheer";
    case EventKind::Redemption: return "redeem";
    case EventKind::Raid: return "raid";
    case EventKind::Status: return "status";
    }
    return "status";
}

namespace {
struct WhoVisitor {
    Viewer* operator()(ChatMessage& m) const { return &m.user; }
    Viewer* operator()(Follow& m) const { return &m.user; }
    Viewer* operator()(Sub& m) const { return &m.user; }
    Viewer* operator()(Cheer& m) const { return &m.user; }
    Viewer* operator()(Redemption& m) const { return &m.user; }
    Viewer* operator()(Raid& m) const { return &m.fromUser; }
    Viewer* operator()(Status&) const { return nullptr; }
};
StreamEvent Wrap(double when) { StreamEvent e; e.when = when; return e; }
} // namespace

Viewer* StreamEvent::Who() { return std::visit(WhoVisitor{}, body); }
const Viewer* StreamEvent::Who() const { return const_cast<StreamEvent*>(this)->Who(); }

StreamEvent MakeChat(Viewer who, std::string text, double when) {
    StreamEvent e = Wrap(when);
    ChatMessage m; m.user = std::move(who); m.text = std::move(text);
    e.body = std::move(m);
    return e;
}
StreamEvent MakeFollow(Viewer who, double when) {
    StreamEvent e = Wrap(when);
    Follow f; f.user = std::move(who);
    e.body = std::move(f);
    return e;
}
StreamEvent MakeSub(Viewer who, int tier, int months, bool isGift, int giftCount, double when) {
    StreamEvent e = Wrap(when);
    Sub s; s.user = std::move(who); s.tier = tier; s.months = months; s.isGift = isGift; s.giftCount = giftCount;
    e.body = std::move(s);
    return e;
}
StreamEvent MakeCheer(Viewer who, std::int64_t bits, std::string text, double when) {
    StreamEvent e = Wrap(when);
    Cheer c; c.user = std::move(who); c.amount = bits; c.text = std::move(text);
    e.body = std::move(c);
    return e;
}
StreamEvent MakeRedemption(Viewer who, std::string rewardId, std::string title, std::int64_t cost, std::string input,
                           double when) {
    StreamEvent e = Wrap(when);
    Redemption r; r.user = std::move(who); r.rewardId = std::move(rewardId); r.rewardTitle = std::move(title);
    r.cost = cost; r.input = std::move(input);
    e.body = std::move(r);
    return e;
}
StreamEvent MakeRaid(Viewer from, std::int64_t viewers, double when) {
    StreamEvent e = Wrap(when);
    Raid r; r.fromUser = std::move(from); r.viewers = viewers;
    e.body = std::move(r);
    return e;
}
StreamEvent MakeStatus(std::string provider, LinkState state, std::string reason, double when) {
    StreamEvent e = Wrap(when);
    Status s; s.provider = std::move(provider); s.state = state; s.reason = std::move(reason);
    e.body = std::move(s);
    return e;
}

} // namespace okay::stream
