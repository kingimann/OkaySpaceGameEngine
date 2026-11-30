// OkayLive hub (okay/Stream/StreamHub.hpp). Written for this engine from docs/engine/okaylive_plan.md 4.1 to 4.6; the
// listener shape follows the engine's own NetworkManager events (engine/src/Net/NetworkManagerEvents.cpp). It writes no
// log lines and no files (privacy, plan 4.6).
#include "okay/Stream/StreamHub.hpp"
#include "okay/Stream/StreamText.hpp"
#include <algorithm>
#include <utility>

namespace okay::stream {

std::string VisualEntryName(const std::string& hook) {
    std::string t = hook;
    for (char& c : t) if (c == ' ' || c == '\t' || c == ':' || c == '/') c = '_';
    return "OnStreamEvent:" + t;
}
std::string ScriptFunctionName(const std::string& hook) { return "live_event:" + hook; }

const char* DropReasonName(DropReason r) {
    switch (r) {
    case DropReason::Duplicate: return "duplicate";
    case DropReason::Ignored: return "ignored";
    case DropReason::BannedWord: return "banned word";
    case DropReason::NotPermitted: return "not permitted";
    case DropReason::GlobalCap: return "global cap";
    case DropReason::ViewerRateLimit: return "viewer rate limit";
    case DropReason::Cooldown: return "cooldown";
    case DropReason::ViewerCooldown: return "viewer cooldown";
    case DropReason::Paused: return "paused";
    case DropReason::Count: break;
    }
    return "unknown";
}

namespace {
DropReason FromVerdict(CommandVerdict v) {
    switch (v) {
    case CommandVerdict::NotPermitted: return DropReason::NotPermitted;
    case CommandVerdict::GlobalCap: return DropReason::GlobalCap;
    case CommandVerdict::ViewerRateLimit: return DropReason::ViewerRateLimit;
    case CommandVerdict::Cooldown: return DropReason::Cooldown;
    case CommandVerdict::ViewerCooldown: return DropReason::ViewerCooldown;
    default: return DropReason::NotPermitted;
    }
}
bool Staff(Roles r) { return (r & (RoleModerator | RoleBroadcaster)) != 0; }
} // namespace

StreamHub::StreamHub(HubOptions opt) : m_opt(std::move(opt)) { m_viewers.maxViewers = m_opt.maxViewers; }

StreamProvider& StreamHub::AddProvider(std::unique_ptr<StreamProvider> p) {
    m_providers.push_back(std::move(p));
    return *m_providers.back();
}
void StreamHub::ConnectAll(const ProviderSettings& s, double now) { for (auto& p : m_providers) p->Connect(s, now); }
void StreamHub::DisconnectAll(double now) { for (auto& p : m_providers) p->Disconnect(now); }

int StreamHub::On(const std::string& hook, Handler fn) {
    const int id = m_nextListener++;
    m_listeners.push_back({id, hook, std::move(fn)});
    return id;
}
void StreamHub::Off(int id) {
    m_listeners.erase(std::remove_if(m_listeners.begin(), m_listeners.end(), [&](const Listener& l) { return l.id == id; }),
                      m_listeners.end());
}

void StreamHub::Emit(EngineEvent&& e) {
    ++m_eventsOut;
    const std::string hook = e.Hook();
    const std::vector<Listener> snap = m_listeners;   // a handler may add or remove listeners
    for (const Listener& l : snap)
        if (l.fn && (l.hook == "*" || l.hook == hook)) l.fn(e);
}

void StreamHub::Drop(DropReason r, const std::string& viewer, const std::string& what, double now) {
    ++m_dropCounts[(int)r];
    m_dropLog.push_back({now, viewer, what, r});
    while (m_dropLog.size() > kMaxDropLog) m_dropLog.pop_front();
}

bool StreamHub::SeenBefore(const std::string& eventId) {
    if (m_opt.dedupWindow == 0) return false;
    if (m_seen.count(eventId)) return true;
    m_seen.insert(eventId);
    m_seenOrder.push_back(eventId);
    while (m_seenOrder.size() > m_opt.dedupWindow) {
        m_seen.erase(m_seenOrder.front());
        m_seenOrder.pop_front();
    }
    return false;
}

EngineEvent StreamHub::Base(const char* name, const ViewerEntry* v, const StreamEvent& ev) const {
    EngineEvent e;
    e.name = name;
    e.platform = ev.platform;
    e.when = ev.when;
    if (const Viewer* who = ev.Who()) {
        e.roles = who->roles;
        if (m_opt.exposeUserIds) e.userId = who->userId;
    }
    if (v) { e.viewer = v->displayName; e.viewerHandle = v->handle; }
    return e;
}

void StreamHub::EmitLeave(const ViewerEntry& v, double now) {
    EngineEvent e;
    e.name = "leave";
    e.viewer = v.displayName;
    e.viewerHandle = v.handle;
    e.platform = v.platform;
    e.roles = v.roles;
    e.when = now;
    if (m_opt.exposeUserIds) {
        const std::size_t colon = v.key.find(':');
        e.userId = colon == std::string::npos ? std::string() : v.key.substr(colon + 1);
    }
    Emit(std::move(e));
}

void StreamHub::SetPaused(bool paused, double now) {
    if (paused == m_paused) return;
    m_paused = paused;
    EngineEvent e;
    e.name = paused ? "paused" : "resumed";
    e.when = now;
    Emit(std::move(e));
}

void StreamHub::ClearViewers(double now) {
    for (const ViewerEntry& v : m_viewers.Clear()) EmitLeave(v, now);
}

bool StreamHub::BuiltIn(const ParsedCommand& cmd, Roles roles, double now) {
    if (!Staff(roles)) return false;
    auto is = [&](const std::string& n) { return !n.empty() && cmd.name == FoldCase(n); };
    if (is(m_opt.pauseCommand)) { SetPaused(true, now); return true; }
    if (is(m_opt.resumeCommand)) { SetPaused(false, now); return true; }
    if (is(m_opt.clearCommand)) { ClearViewers(now); return true; }
    return false;
}

const Status* StreamHub::LastStatus(const std::string& provider) const {
    for (const Status& s : m_status) if (s.provider == provider) return &s;
    return nullptr;
}

std::size_t StreamHub::Feed(const StreamEvent& ev, double now) {
    const std::uint64_t before = m_eventsOut;
    Handle(ev, now, "feed");
    return (std::size_t)(m_eventsOut - before);
}

std::size_t StreamHub::Handle(const StreamEvent& in, double now, const std::string& source) {
    ++m_eventsIn;
    const std::uint64_t before = m_eventsOut;
    m_viewers.maxViewers = m_opt.maxViewers;   // Options() may have changed since the last event
    StreamEvent ev = in;
    if (ev.when == 0.0) ev.when = now;
    const char* kindName = EventKindName(ev.Kind());

    // De-dup within one source (a provider, or Feed): ids are only unique inside the stream that made them.
    if (!ev.eventId.empty() && SeenBefore(source + ":" + PlatformName(ev.platform) + ":" + ev.eventId)) {
        const Viewer* w = ev.Who();
        Drop(DropReason::Duplicate, w ? SafeDisplayName(w->displayName, m_opt.maxNameCodePoints) : std::string(), kindName, now);
        return 0;
    }

    if (const Status* st = ev.As<Status>()) {
        auto it = std::find_if(m_status.begin(), m_status.end(), [&](const Status& s) { return s.provider == st->provider; });
        if (it == m_status.end()) m_status.push_back(*st);
        else *it = *st;
        EngineEvent e = Base("status", nullptr, ev);
        e.extra = LinkStateName(st->state);
        e.text = SanitizeText(st->reason, m_opt.maxMessageBytes);
        e.args = {st->provider, e.extra};
        Emit(std::move(e));
        return (std::size_t)(m_eventsOut - before);
    }

    const Viewer& who = *ev.Who();
    std::string safeName = SafeDisplayName(who.displayName, m_opt.maxNameCodePoints);
    if (m_moderation.IsIgnored(who)) { Drop(DropReason::Ignored, safeName, kindName, now); return 0; }
    if (m_moderation.HasBannedWord(safeName)) safeName = SafeDisplayName(m_moderation.hiddenName, m_opt.maxNameCodePoints);

    // The text this event carries, cleaned; a banned word hides it (a chat message may be dropped instead).
    std::string text;
    if (const ChatMessage* m = ev.As<ChatMessage>()) text = m->text;
    else if (const Sub* s = ev.As<Sub>()) text = s->text;
    else if (const Cheer* c = ev.As<Cheer>()) text = c->text;
    else if (const Redemption* r = ev.As<Redemption>()) text = r->input;
    text = SanitizeText(text, m_opt.maxMessageBytes);
    const bool hidden = m_moderation.HasBannedWord(text);
    if (hidden && ev.Kind() == EventKind::Chat && m_moderation.action == BannedAction::Drop) {
        Drop(DropReason::BannedWord, safeName, kindName, now);
        return 0;
    }

    std::vector<ViewerEntry> evicted;
    bool joined = false;
    ViewerEntry* entry = m_viewers.Touch(ev.platform, who, safeName, now, joined, &evicted);
    const std::uint32_t handle = entry ? entry->handle : 0;
    for (const ViewerEntry& v : evicted) EmitLeave(v, now);
    // A handler may change the table (clear it, remove a viewer): look the entry up again by handle after each emit.
    auto current = [&]() { return handle ? m_viewers.FindHandle(handle) : nullptr; };
    if (joined) Emit(Base("join", current(), ev));
    if (ev.Kind() == EventKind::Chat) if (ViewerEntry* v = current()) ++v->messages;

    EngineEvent e = Base(kindName, current(), ev);
    if (!e.viewerHandle) e.viewer = safeName;
    e.text = hidden ? m_moderation.hiddenText : text;
    e.hidden = hidden;
    if (const Sub* s = ev.As<Sub>()) { e.tier = s->tier; e.amount = s->isGift ? s->giftCount : s->months; e.extra = s->isGift ? "gift" : ""; }
    else if (const Cheer* c = ev.As<Cheer>()) { e.amount = c->amount; e.extra = c->currency; }
    else if (const Redemption* r = ev.As<Redemption>()) {
        e.amount = r->cost;
        e.extra = SanitizeText(r->rewardTitle, 100);
        e.args = {SanitizeText(r->rewardId, 100)};
    } else if (const Raid* rd = ev.As<Raid>()) e.amount = rd->viewers;
    Emit(std::move(e));

    if (ev.Kind() != EventKind::Chat) return (std::size_t)(m_eventsOut - before);
    const ParsedCommand cmd = ParseCommand(text, m_opt.parse);
    if (!cmd.isCommand) return (std::size_t)(m_eventsOut - before);
    if (BuiltIn(cmd, who.roles, now)) return (std::size_t)(m_eventsOut - before);
    if (hidden && m_moderation.HasBannedWord(cmd.argText)) {
        if (m_commands.Find(cmd.name)) Drop(DropReason::BannedWord, safeName, cmd.name, now);
        return (std::size_t)(m_eventsOut - before);
    }
    if (m_paused && !Staff(who.roles)) {
        if (m_commands.Find(cmd.name)) Drop(DropReason::Paused, safeName, cmd.name, now);
        return (std::size_t)(m_eventsOut - before);
    }
    ViewerCommandState loose;   // a viewer with no table entry (maxViewers 0) has no lasting command state
    ViewerEntry* v = current();
    std::string canonical;
    const CommandVerdict verdict = m_commands.Check(cmd, who.roles, v ? v->commands : loose, now, &canonical);
    if (verdict == CommandVerdict::Unknown) return (std::size_t)(m_eventsOut - before);   // plain chat
    if (verdict != CommandVerdict::Accepted) {
        Drop(FromVerdict(verdict), safeName, canonical, now);
        return (std::size_t)(m_eventsOut - before);
    }
    EngineEvent c = Base("command", v, ev);
    if (!c.viewerHandle) c.viewer = safeName;
    c.command = canonical;
    c.args = cmd.args;
    c.text = cmd.argText;
    Emit(std::move(c));
    return (std::size_t)(m_eventsOut - before);
}

std::size_t StreamHub::Poll(double now) {
    const std::uint64_t before = m_eventsOut;
    for (std::size_t k = 0; k < m_providers.size(); ++k) {
        m_scratch.clear();
        m_providers[k]->Poll(now, m_scratch);
        std::vector<StreamEvent> batch;
        batch.swap(m_scratch);   // a handler may Feed (re-entering the hub): keep this batch to ourselves
        const std::string source = "p" + std::to_string(k);
        for (const StreamEvent& ev : batch) Handle(ev, now, source);
        if (m_scratch.capacity() < batch.capacity()) { batch.clear(); m_scratch.swap(batch); }
    }
    for (const ViewerEntry& v : m_viewers.ExpireIdle(now, m_opt.idleTimeout)) EmitLeave(v, now);
    return (std::size_t)(m_eventsOut - before);
}

bool StreamHub::Reply(const std::string& text, double now) {
    if (!m_opt.repliesEnabled || text.empty()) return false;
    if (now - m_lastReply < m_opt.replyInterval) return false;
    const std::string clean = SanitizeText(text, m_opt.maxMessageBytes);
    for (auto& p : m_providers) {
        if (!p->IsConnected() || !p->Capabilities().canSend) continue;
        if (p->Send(clean, now)) { m_lastReply = now; return true; }
    }
    return false;
}

} // namespace okay::stream
