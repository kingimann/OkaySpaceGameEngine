// OkayLive simulator provider (okay/Stream/SimProvider.hpp). Written for this engine from docs/engine/okaylive_plan.md
// 4.2. The script format is our own (documented in the header). Random crowds draw from okay::Rng (PCG32).
#include "okay/Stream/SimProvider.hpp"
#include "okay/Stream/StreamText.hpp"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace okay::stream {

namespace {
const char* kName = "simulator";

struct Later {
    template <class I> bool operator()(const I& a, const I& b) const {
        return a.at > b.at || (a.at == b.at && a.seq > b.seq);
    }
};

// One word of a script line and where it starts, so "the rest of the line" keeps its spacing.
struct Tok { std::string text; std::size_t pos; };
std::vector<Tok> Split(const std::string& line) {
    std::vector<Tok> out;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && IsAsciiSpace(line[i])) ++i;
        if (i >= line.size()) break;
        const std::size_t s = i;
        while (i < line.size() && !IsAsciiSpace(line[i])) ++i;
        out.push_back({line.substr(s, i - s), s});
    }
    return out;
}
std::string RestFrom(const std::string& line, const std::vector<Tok>& t, std::size_t k) {
    if (k >= t.size()) return {};
    std::string r = line.substr(t[k].pos);
    while (!r.empty() && IsAsciiSpace(r.back())) r.pop_back();
    return r;
}
bool ToDouble(const std::string& s, double& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    errno = 0;
    v = std::strtod(s.c_str(), &end);
    return errno == 0 && end && *end == '\0' && std::isfinite(v);
}
bool ToInt(const std::string& s, std::int64_t& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    errno = 0;
    v = std::strtoll(s.c_str(), &end, 10);
    return errno == 0 && end && *end == '\0';
}
// "carol[mod,sub]" -> name carol with roles.
bool ParseViewer(const std::string& tok, Viewer& v, std::string& err) {
    std::string name = tok;
    Roles roles = RoleNone;
    const std::size_t lb = tok.find('[');
    if (lb != std::string::npos) {
        if (tok.back() != ']') { err = "a viewer's roles end with ]"; return false; }
        name = tok.substr(0, lb);
        std::string list = tok.substr(lb + 1, tok.size() - lb - 2);
        std::size_t s = 0;
        while (s <= list.size()) {
            std::size_t c = list.find(',', s);
            if (c == std::string::npos) c = list.size();
            const std::string r = FoldCase(list.substr(s, c - s));
            if (r == "mod" || r == "moderator") roles |= RoleModerator;
            else if (r == "sub" || r == "subscriber") roles |= RoleSubscriber;
            else if (r == "vip") roles |= RoleVip;
            else if (r == "broadcaster") roles |= RoleBroadcaster;
            else if (!r.empty()) { err = "unknown role '" + r + "'"; return false; }
            s = c + 1;
        }
    }
    if (name.empty()) { err = "a viewer needs a name"; return false; }
    v = SimProvider::MakeViewer(name, roles);
    return true;
}
bool ParseState(const std::string& s, LinkState& st) {
    const std::string f = FoldCase(s);
    for (LinkState k : {LinkState::Connecting, LinkState::Connected, LinkState::Reconnecting, LinkState::Disconnected,
                        LinkState::Error})
        if (f == LinkStateName(k)) { st = k; return true; }
    return false;
}
} // namespace

SimProvider::SimProvider(std::uint64_t seed, std::string channel)
    : m_seed(seed), m_rng(seed), m_channel(std::move(channel)) {}

ProviderCaps SimProvider::Capabilities() const {
    ProviderCaps c;
    c.chat = c.follows = c.subs = c.cheers = c.redemptions = c.raids = true;
    c.canSend = true;
    return c;
}

bool SimProvider::Connect(const ProviderSettings& settings, double now) {
    if (!settings.channel.empty()) m_channel = settings.channel;
    if (m_connected) return true;
    m_connected = true;
    for (LinkState s : {LinkState::Connecting, LinkState::Connected}) {
        StreamEvent e = MakeStatus(kName, s, {}, now);
        e.platform = Platform::Simulator;
        e.channel = m_channel;
        m_statusOut.push_back(std::move(e));
    }
    return true;
}

void SimProvider::Disconnect(double now) {
    if (!m_connected) return;
    m_connected = false;
    StreamEvent e = MakeStatus(kName, LinkState::Disconnected, "stopped", now);
    e.channel = m_channel;
    m_statusOut.push_back(std::move(e));
}

std::size_t SimProvider::Poll(double now, std::vector<StreamEvent>& out) {
    std::size_t n = m_statusOut.size();
    for (auto& e : m_statusOut) out.push_back(std::move(e));
    m_statusOut.clear();
    if (!m_connected) return n;
    while (!m_queue.empty() && m_queue.front().at <= now) {
        std::pop_heap(m_queue.begin(), m_queue.end(), Later{});
        Item it = std::move(m_queue.back());
        m_queue.pop_back();
        if (it.at == kNow) it.ev.when = now;
        out.push_back(std::move(it.ev));
        ++n;
    }
    return n;
}

bool SimProvider::Send(const std::string& text, double now) {
    if (!m_connected || text.empty()) return false;
    if (m_sent.size() >= kMaxSentKept) m_sent.erase(m_sent.begin());
    m_sent.push_back({now, text});
    return true;
}

void SimProvider::PushItem(double at, StreamEvent&& ev) {
    if (m_queue.size() >= kMaxQueued) { ++m_droppedOverCap; return; }
    ev.platform = Platform::Simulator;
    if (ev.channel.empty()) ev.channel = m_channel;
    if (ev.eventId.empty()) ev.eventId = "sim-" + std::to_string(m_nextId++);
    if (at != kNow) ev.when = at;
    m_queue.push_back({at, m_seq++, std::move(ev)});
    std::push_heap(m_queue.begin(), m_queue.end(), Later{});
}

void SimProvider::Schedule(double at, StreamEvent ev) { PushItem(at, std::move(ev)); }

Viewer SimProvider::MakeViewer(const std::string& name, Roles roles) {
    Viewer v;
    v.userId = "sim:" + FoldCase(name);
    v.displayName = name;
    v.roles = roles;
    return v;
}

void SimProvider::Chat(const std::string& viewer, const std::string& text, Roles roles) {
    Push(MakeChat(MakeViewer(viewer, roles), text));
}
void SimProvider::Follow(const std::string& viewer) { Push(MakeFollow(MakeViewer(viewer))); }
void SimProvider::Subscribe(const std::string& viewer, int tier, int months) {
    Push(MakeSub(MakeViewer(viewer, RoleSubscriber), tier, months));
}
void SimProvider::Cheer(const std::string& viewer, std::int64_t bits, const std::string& text) {
    Push(MakeCheer(MakeViewer(viewer), bits, text));
}
void SimProvider::Redeem(const std::string& viewer, const std::string& rewardTitle, std::int64_t cost, const std::string& input) {
    Push(MakeRedemption(MakeViewer(viewer), "sim-reward:" + FoldCase(rewardTitle), rewardTitle, cost, input));
}
void SimProvider::RaidFrom(const std::string& viewer, std::int64_t viewers) {
    Push(MakeRaid(MakeViewer(viewer, RoleBroadcaster), viewers));
}

void SimProvider::SimulateDrop(double at, double downFor, const std::string& reason) {
    Schedule(at, MakeStatus(kName, LinkState::Error, reason));
    Schedule(at, MakeStatus(kName, LinkState::Reconnecting));
    Schedule(at + std::max(0.0, downFor), MakeStatus(kName, LinkState::Connected));
}

std::size_t SimProvider::AddCrowd(const CrowdSpec& spec) {
    if (spec.viewers <= 0 || spec.duration < 0.0 || !(spec.messagesPerSecond > 0.0)) return 0;
    const int first = m_nextCrowdViewer;
    m_nextCrowdViewer += spec.viewers;
    std::vector<Viewer> crowd;
    crowd.reserve((std::size_t)spec.viewers);
    for (int k = 0; k < spec.viewers; ++k)
        crowd.push_back(MakeViewer("viewer" + std::to_string(first + k),
                                   m_rng.ValueDouble() < spec.subscriberShare ? RoleSubscriber : RoleNone));
    double want = std::floor(spec.messagesPerSecond * spec.duration + 0.5);
    if (spec.duration == 0.0) want = std::floor(spec.messagesPerSecond + 0.5);   // a burst all at `start`
    const std::size_t room = kMaxQueued - std::min(kMaxQueued, m_queue.size());
    const std::size_t total = (std::size_t)std::min<double>(want, (double)room);
    for (std::size_t m = 0; m < total; ++m) {
        const Viewer& v = crowd[(std::size_t)m_rng.Range(0, spec.viewers)];
        const double t = spec.start + m_rng.ValueDouble() * spec.duration;
        const std::string text =
            spec.texts.empty() ? std::string("hello") : spec.texts[(std::size_t)m_rng.Range(0, (int)spec.texts.size())];
        Schedule(t, MakeChat(v, text));
    }
    return total;
}

bool SimProvider::LoadScript(const std::string& text, double startAt, std::string* error) {
    struct Planned { double at; StreamEvent ev; bool crowd; CrowdSpec spec; };
    std::vector<Planned> plan;
    std::size_t lineNo = 0, pos = 0;
    auto fail = [&](const std::string& why) {
        if (error) *error = "line " + std::to_string(lineNo) + ": " + why;
        return false;
    };
    while (pos <= text.size()) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        ++lineNo;
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        const std::vector<Tok> t = Split(line);
        if (t.empty()) { if (nl == text.size()) break; continue; }
        double at = 0.0;
        if (!ToDouble(t[0].text, at) || at < 0.0) return fail("a line starts with a time in seconds (0 or more)");
        if (t.size() < 2) return fail("missing what happens after the time");
        const std::string kind = FoldCase(t[1].text);
        Planned p{startAt + at, {}, false, {}};
        Viewer v;
        std::string err;
        const bool needsViewer = kind != "status" && kind != "crowd";
        if (needsViewer) {
            if (t.size() < 3) return fail("'" + kind + "' needs a viewer");
            if (!ParseViewer(t[2].text, v, err)) return fail(err);
        }
        std::int64_t a = 0, b = 0;
        if (kind == "chat") {
            const std::string msg = RestFrom(line, t, 3);
            if (msg.empty()) return fail("'chat' needs a message");
            p.ev = MakeChat(v, msg);
        } else if (kind == "follow") {
            p.ev = MakeFollow(v);
        } else if (kind == "sub") {
            a = 1; b = 1;
            if (t.size() > 3 && (!ToInt(t[3].text, a) || a < 1 || a > 3)) return fail("a sub tier is 1, 2 or 3");
            if (t.size() > 4 && (!ToInt(t[4].text, b) || b < 1)) return fail("sub months is 1 or more");
            v.roles |= RoleSubscriber;
            p.ev = MakeSub(v, (int)a, (int)b);
        } else if (kind == "gift") {
            b = 1;
            if (t.size() < 4 || !ToInt(t[3].text, a) || a < 1) return fail("'gift' needs a count of 1 or more");
            if (t.size() > 4 && (!ToInt(t[4].text, b) || b < 1 || b > 3)) return fail("a sub tier is 1, 2 or 3");
            p.ev = MakeSub(v, (int)b, 1, true, (int)a);
        } else if (kind == "cheer") {
            if (t.size() < 4 || !ToInt(t[3].text, a) || a < 1) return fail("'cheer' needs bits (1 or more)");
            p.ev = MakeCheer(v, a, RestFrom(line, t, 4));
        } else if (kind == "redeem") {
            if (t.size() < 4) return fail("'redeem' needs a reward name");
            std::string title = t[3].text;
            std::replace(title.begin(), title.end(), '_', ' ');
            if (t.size() > 4 && (!ToInt(t[4].text, a) || a < 0)) return fail("a reward cost is a whole number");
            p.ev = MakeRedemption(v, "sim-reward:" + FoldCase(t[3].text), title, a, RestFrom(line, t, 5));
        } else if (kind == "raid") {
            if (t.size() < 4 || !ToInt(t[3].text, a) || a < 0) return fail("'raid' needs a viewer count");
            v.roles |= RoleBroadcaster;
            p.ev = MakeRaid(v, a);
        } else if (kind == "status") {
            LinkState st{};
            if (t.size() < 3 || !ParseState(t[2].text, st)) return fail("'status' needs a state (connected, error ...)");
            p.ev = MakeStatus(kName, st, RestFrom(line, t, 3));
        } else if (kind == "crowd") {
            double secs = 0.0, mps = 0.0;
            if (t.size() < 5 || !ToInt(t[2].text, a) || a < 1 || a > 1000000 || !ToDouble(t[3].text, secs) || secs < 0.0 ||
                !ToDouble(t[4].text, mps) || mps <= 0.0)
                return fail("'crowd' needs viewers, seconds and messages per second");
            p.crowd = true;
            p.spec.viewers = (int)a;
            p.spec.start = p.at;
            p.spec.duration = secs;
            p.spec.messagesPerSecond = mps;
            const std::string rest = RestFrom(line, t, 5);
            std::size_t s = 0;
            while (s <= rest.size() && !rest.empty()) {
                std::size_t bar = rest.find('|', s);
                if (bar == std::string::npos) bar = rest.size();
                std::string one = rest.substr(s, bar - s);
                while (!one.empty() && IsAsciiSpace(one.front())) one.erase(one.begin());
                while (!one.empty() && IsAsciiSpace(one.back())) one.pop_back();
                if (!one.empty()) p.spec.texts.push_back(one);
                s = bar + 1;
            }
        } else {
            return fail("unknown event '" + kind + "'");
        }
        plan.push_back(std::move(p));
        if (nl == text.size()) break;
    }
    for (auto& p : plan) {
        if (p.crowd) AddCrowd(p.spec);
        else Schedule(p.at, std::move(p.ev));
    }
    if (error) error->clear();
    return true;
}

void SimProvider::ClearQueue() { m_queue.clear(); }

} // namespace okay::stream
