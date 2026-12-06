// The engine's live-stream code (engine/src/Stream: StreamText, StreamEvents, StreamCommands, StreamModeration,
// ViewerTable, StreamHub, SimProvider) against its OkayScript port (okayscript/engine/stream/live_text.okay,
// live_events, live_commands, live_moderation, live_viewers, live_sim, live_hub, through live_c.okay). Every result must
// be the same bytes and the same bits.
//
// - Text: SanitizeText, SafeDisplayName, FoldCase, FoldCodePoint, the byte cut, on text with control bytes, bidi marks,
//   broken UTF-8, NUL bytes, Latin-1, Greek, Cyrillic and full-width letters; ParseCommand under random options; the
//   permission table; every fixed name; the hook names.
// - The simulator's number parsing (ToDouble, ToInt, which use the C library's strtod and strtoll): decimals, hex
//   floats, infinities, NaN, overflow and underflow, signs, spaces, NUL bytes and junk.
// - Whole hubs: random options, random operations (events fed by hand and by up to three simulators, scripts valid and
//   broken, crowds, drops, commands with aliases, cooldowns and limits, ignore lists, banned words, pause, clear,
//   replies, idle viewers, removals). After every operation the whole state of both hubs is written as text in one
//   fixed form (live_c.okay's Dump: every event sent, every drop, every viewer with its command state, the command
//   book, the filter, each simulator with its queue in (time, order) order) and the two texts must be the same.
//
// The C++ is compiled into this test with its private members opened, so its state can be written. Random draws are
// each in a statement or declaration of their own: C++ does not fix the order of the operands of `+` or of a call's
// arguments, and compilers for other processors (linux-arm64) take them in another order, which changed the inputs and
// the counts printed. Our own code.
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#define private public
#include "../../../engine/src/Stream/StreamText.cpp"
#include "../../../engine/src/Stream/StreamEvents.cpp"
#include "../../../engine/src/Stream/StreamCommands.cpp"
#include "../../../engine/src/Stream/StreamModeration.cpp"
#include "../../../engine/src/Stream/ViewerTable.cpp"
#include "../../../engine/src/Stream/StreamHub.cpp"
#include "../../../engine/src/Stream/SimProvider.cpp"
#undef private

#include "c_abi.hpp"
#include "compare_util.hpp"

using namespace okay::stream;

struct CStr {
    const char* p;
    uint64_t n;
};
struct CHubOptions {
    CStr prefix;
    uint64_t maxInputBytes, maxNameBytes, maxArgs, maxArgBytes, maxMessageBytes, maxNameCodePoints;
    double idleTimeout;
    uint64_t maxViewers, dedupWindow;
    bool exposeUserIds, persistViewers, repliesEnabled;
    double replyInterval;
    CStr pauseCommand, resumeCommand, clearCommand;
};
struct CEvent {
    int32_t platform;
    CStr channel, eventId;
    double when;
    int32_t kind;
    CStr userId, displayName;
    int32_t roles;
    CStr text;
    int32_t tier, months;
    bool isGift;
    int32_t giftCount;
    int64_t amount;
    CStr currency, rewardId, rewardTitle;
    int64_t cost;
    CStr input;
    int64_t viewers;
    CStr provider;
    int32_t state;
    CStr reason;
};
struct CSpec {
    CStr name;
    const CStr* aliases;
    uint64_t aliasCount;
    double cooldown, viewerCooldown;
    int32_t permission;
    bool modsSkipCooldowns;
};
struct CCrowd {
    int32_t viewers;
    double start, duration, messagesPerSecond;
    const CStr* texts;
    uint64_t textCount;
    double subscriberShare;
};

extern "C" {
OKAY_C uint64_t okay_live_sanitize(CStr t, uint64_t maxBytes, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_live_safe_name(CStr t, uint64_t maxCodePoints, uint8_t* out, uint64_t room);
OKAY_C uint32_t okay_live_fold_code_point(uint32_t cp);
OKAY_C uint64_t okay_live_fold_case(CStr t, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_live_truncate_bytes(CStr t, uint64_t maxBytes, uint8_t* out, uint64_t room);
OKAY_C bool okay_live_allowed(int32_t p, int32_t roles);
OKAY_C bool okay_live_to_double(CStr t, double* v);
OKAY_C bool okay_live_to_int(CStr t, int64_t* v);
OKAY_C uint64_t okay_live_names(uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_live_parse(CStr t, CStr prefix, uint64_t maxInput, uint64_t maxName, uint64_t maxArgs,
                                uint64_t maxArgBytes, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_live_hooks(CStr hook, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_live_create(CHubOptions o);
OKAY_C void okay_live_destroy(uint64_t h);
OKAY_C void okay_live_set_options(uint64_t h, CHubOptions o);
OKAY_C uint64_t okay_live_dump(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_live_clear_out(uint64_t h);
OKAY_C uint64_t okay_live_feed(uint64_t h, CEvent e, double now);
OKAY_C uint64_t okay_live_poll(uint64_t h, double now);
OKAY_C bool okay_live_reply(uint64_t h, CStr text, double now);
OKAY_C void okay_live_set_paused(uint64_t h, bool paused, double now);
OKAY_C void okay_live_clear_viewers(uint64_t h, double now);
OKAY_C void okay_live_connect_all(uint64_t h, CStr channel, double now);
OKAY_C void okay_live_disconnect_all(uint64_t h, double now);
OKAY_C uint64_t okay_live_expire_idle(uint64_t h, double now, double idleTimeout);
OKAY_C bool okay_live_remove_viewer(uint64_t h, uint32_t handle);
OKAY_C bool okay_live_add_command(uint64_t h, CSpec s);
OKAY_C bool okay_live_remove_command(uint64_t h, CStr name);
OKAY_C void okay_live_clear_commands(uint64_t h);
OKAY_C void okay_live_reset_cooldowns(uint64_t h);
OKAY_C int64_t okay_live_find_command(uint64_t h, CStr name, uint8_t* out, uint64_t room);
OKAY_C void okay_live_set_limits(uint64_t h, double perSecond, double burst, int32_t viewerMax, double window);
OKAY_C void okay_live_ignore(uint64_t h, CStr name);
OKAY_C void okay_live_unignore(uint64_t h, CStr name);
OKAY_C void okay_live_add_banned(uint64_t h, CStr word, bool wholeWord);
OKAY_C void okay_live_clear_banned(uint64_t h);
OKAY_C bool okay_live_has_banned(uint64_t h, CStr text);
OKAY_C bool okay_live_is_ignored(uint64_t h, CStr userId, CStr displayName);
OKAY_C void okay_live_set_moderation(uint64_t h, int32_t action, CStr hiddenText, CStr hiddenName);
OKAY_C uint64_t okay_live_add_sim(uint64_t h, uint64_t seed, CStr channel);
OKAY_C bool okay_live_sim_connect(uint64_t h, uint64_t k, CStr channel, double now);
OKAY_C void okay_live_sim_disconnect(uint64_t h, uint64_t k, double now);
OKAY_C void okay_live_sim_schedule(uint64_t h, uint64_t k, double at, CEvent e);
OKAY_C void okay_live_sim_push(uint64_t h, uint64_t k, CEvent e);
OKAY_C void okay_live_sim_chat(uint64_t h, uint64_t k, CStr viewer, CStr text, int32_t roles);
OKAY_C void okay_live_sim_follow(uint64_t h, uint64_t k, CStr viewer);
OKAY_C void okay_live_sim_subscribe(uint64_t h, uint64_t k, CStr viewer, int32_t tier, int32_t months);
OKAY_C void okay_live_sim_cheer(uint64_t h, uint64_t k, CStr viewer, int64_t bits, CStr text);
OKAY_C void okay_live_sim_redeem(uint64_t h, uint64_t k, CStr viewer, CStr title, int64_t cost, CStr input);
OKAY_C void okay_live_sim_raid(uint64_t h, uint64_t k, CStr viewer, int64_t viewers);
OKAY_C void okay_live_sim_drop(uint64_t h, uint64_t k, double at, double downFor, CStr reason);
OKAY_C uint64_t okay_live_sim_crowd(uint64_t h, uint64_t k, CCrowd c);
OKAY_C bool okay_live_sim_script(uint64_t h, uint64_t k, CStr script, double startAt, uint8_t* error, uint64_t room,
                                 uint64_t* errorLength);
OKAY_C void okay_live_sim_clear(uint64_t h, uint64_t k);
OKAY_C bool okay_live_sim_send(uint64_t h, uint64_t k, CStr text, double now);
}

namespace {

// Text for a message: bytes outside printable ASCII as \xNN.
std::string Shown(const std::string& s) {
    std::string o;
    char t[8];
    for (unsigned char ch : s) {
        if (ch >= 32 && ch < 127 && ch != '\\') o += (char)ch;
        else {
            std::snprintf(t, sizeof t, "\\x%02x", ch);
            o += t;
        }
    }
    return o;
}

CStr C(const std::string& s) { return CStr{s.data(), s.size()}; }

// Calls f(out, room) with more room until the whole result fits.
template <class F>
std::string Grow(F f) {
    std::string out(256, '\0');
    uint64_t n = f(reinterpret_cast<uint8_t*>(&out[0]), out.size());
    if (n > out.size()) {
        out.assign(n, '\0');
        n = f(reinterpret_cast<uint8_t*>(&out[0]), out.size());
    }
    out.resize(n);
    return out;
}

// ---- the dump, written the way live_c.okay's DumpHub writes it

void S(std::string& d, const std::string& s) {
    d += std::to_string(s.size());
    d += ':';
    d += s;
    d += ' ';
}
void D(std::string& d, double v) {
    uint64_t b;
    std::memcpy(&b, &v, 8);
    char t[24];
    std::snprintf(t, sizeof t, "%016llx ", (unsigned long long)b);
    d += t;
}
void N(std::string& d, long long v) {
    d += std::to_string(v);
    d += ' ';
}
void B(std::string& d, bool v) { d += v ? "1 " : "0 "; }

template <class M>
std::vector<std::string> SortedKeys(const M& m) {
    std::vector<std::string> k;
    for (const auto& e : m) k.push_back(e.first);
    std::sort(k.begin(), k.end());
    return k;
}

void DumpEvent(std::string& d, const StreamEvent& e) {
    N(d, (int)e.Kind());
    N(d, (int)e.platform);
    S(d, e.channel);
    S(d, e.eventId);
    D(d, e.when);
    if (const Viewer* w = e.Who()) {
        S(d, w->userId);
        S(d, w->displayName);
        N(d, w->roles);
    }
    if (auto* c = e.As<ChatMessage>()) S(d, c->text);
    if (auto* s = e.As<Sub>()) {
        N(d, s->tier);
        N(d, s->months);
        B(d, s->isGift);
        N(d, s->giftCount);
        S(d, s->text);
    }
    if (auto* c = e.As<Cheer>()) {
        N(d, c->amount);
        S(d, c->currency);
        S(d, c->text);
    }
    if (auto* r = e.As<Redemption>()) {
        S(d, r->rewardId);
        S(d, r->rewardTitle);
        N(d, r->cost);
        S(d, r->input);
    }
    if (auto* r = e.As<Raid>()) N(d, r->viewers);
    if (auto* s = e.As<Status>()) {
        S(d, s->provider);
        N(d, (int)s->state);
        S(d, s->reason);
    }
}

void DumpViewer(std::string& d, const ViewerEntry& v) {
    d += "v ";
    N(d, v.handle);
    S(d, v.key);
    S(d, v.displayName);
    N(d, (int)v.platform);
    N(d, v.roles);
    D(d, v.firstSeen);
    D(d, v.lastSeen);
    N(d, (long long)v.messages);
    N(d, v.object);
    d += "lu ";
    const auto keys = SortedKeys(v.commands.lastUse);
    N(d, (long long)keys.size());
    for (const auto& k : keys) {
        S(d, k);
        D(d, v.commands.lastUse.at(k));
    }
    d += "rc ";
    N(d, (long long)v.commands.recent.size());
    for (double t : v.commands.recent) D(d, t);
    d += "\n";
}

struct CppHub {
    std::unique_ptr<StreamHub> hub;
    std::vector<SimProvider*> sims;
    std::vector<EngineEvent> out;
};

std::string DumpHub(CppHub& c) {
    StreamHub& h = *c.hub;
    std::string d = "hub ";
    N(d, (long long)h.m_eventsIn);
    N(d, (long long)h.m_eventsOut);
    B(d, h.m_paused);
    D(d, h.m_lastReply);
    N(d, (long long)h.m_seen.size());
    std::vector<std::string> seen(h.m_seen.begin(), h.m_seen.end());
    std::sort(seen.begin(), seen.end());
    for (const auto& k : seen) S(d, k);
    d += "\ndrops ";
    for (int k = 0; k < (int)DropReason::Count; ++k) N(d, (long long)h.m_dropCounts[k]);
    d += "\n";
    for (const DropRecord& r : h.m_dropLog) {
        d += "d ";
        D(d, r.when);
        S(d, r.viewer);
        S(d, r.what);
        N(d, (int)r.reason);
        d += "\n";
    }
    for (const Status& st : h.m_status) {
        d += "s ";
        S(d, st.provider);
        N(d, (int)st.state);
        S(d, st.reason);
        d += "\n";
    }
    for (const EngineEvent& e : c.out) {
        d += "e ";
        S(d, e.name);
        S(d, e.command);
        S(d, e.viewer);
        N(d, e.viewerHandle);
        S(d, e.userId);
        N(d, (int)e.platform);
        N(d, e.roles);
        S(d, e.text);
        N(d, (long long)e.args.size());
        for (const auto& a : e.args) S(d, a);
        N(d, e.amount);
        N(d, e.tier);
        S(d, e.extra);
        B(d, e.hidden);
        D(d, e.when);
        S(d, e.Hook());
        d += "\n";
    }
    d += "viewers ";
    N(d, (long long)h.m_viewers.Size());
    N(d, (long long)h.m_viewers.maxViewers);
    d += "\n";
    for (uint32_t hd : h.m_viewers.Handles()) DumpViewer(d, *h.m_viewers.FindHandle(hd));
    const CommandBook& b = h.m_commands;
    d += "lim ";
    D(d, b.limits.globalPerSecond);
    D(d, b.limits.globalBurst);
    N(d, b.limits.viewerMaxInWindow);
    D(d, b.limits.viewerWindow);
    d += "\n";
    for (const CommandSpec& s : b.m_specs) {
        d += "c ";
        S(d, s.name);
        N(d, (long long)s.aliases.size());
        for (const auto& a : s.aliases) S(d, a);
        D(d, s.cooldown);
        D(d, s.viewerCooldown);
        N(d, (int)s.permission);
        B(d, s.modsSkipCooldowns);
        d += "\n";
    }
    for (const auto& k : SortedKeys(b.m_index)) {
        d += "ci ";
        S(d, k);
        N(d, (long long)b.m_index.at(k));
        d += "\n";
    }
    for (const auto& k : SortedKeys(b.m_lastUse)) {
        d += "cl ";
        S(d, k);
        D(d, b.m_lastUse.at(k));
        d += "\n";
    }
    d += "cg ";
    D(d, b.m_global.burst);
    D(d, b.m_global.perSecond);
    D(d, b.m_global.tokens);
    D(d, b.m_global.last);
    d += "\n";
    const ModerationFilter& m = h.m_moderation;
    d += "m ";
    N(d, (int)m.action);
    S(d, m.hiddenText);
    S(d, m.hiddenName);
    std::vector<std::string> ig(m.m_ignored.begin(), m.m_ignored.end());
    std::sort(ig.begin(), ig.end());
    N(d, (long long)ig.size());
    for (const auto& k : ig) S(d, k);
    N(d, (long long)m.m_words.size());
    for (const auto& w : m.m_words) {
        S(d, w.folded);
        B(d, w.wholeWord);
    }
    d += "\n";
    for (SimProvider* s : c.sims) {
        d += "sim ";
        N(d, (long long)s->m_seed);
        S(d, s->m_channel);
        B(d, s->m_connected);
        N(d, (long long)s->m_queue.size());
        N(d, (long long)s->m_droppedOverCap);
        N(d, (long long)s->m_nextId);
        N(d, (long long)s->m_seq);
        N(d, s->m_nextCrowdViewer);
        N(d, (long long)s->m_statusOut.size());
        N(d, (long long)s->m_sent.size());
        for (const auto& r : s->m_sent) {
            D(d, r.when);
            S(d, r.text);
        }
        d += "\n";
        std::vector<const SimProvider::Item*> q;
        for (const auto& it : s->m_queue) q.push_back(&it);
        std::sort(q.begin(), q.end(), [](const SimProvider::Item* a, const SimProvider::Item* b) {
            return a->at < b->at || (a->at == b->at && a->seq < b->seq);
        });
        for (const auto* it : q) {
            d += "q ";
            D(d, it->at);
            N(d, (long long)it->seq);
            DumpEvent(d, it->ev);
            d += "\n";
        }
    }
    return d;
}

// ---- inputs

// Pieces of text: words that matter to the hub, spaces, control bytes, bidi marks, broken UTF-8, NUL, letters with
// case folds, punctuation the parsers look at.
const char* const kPieces[] = {
    "a", "B", "jump", "JUMP", "Jump", "j", "join", "okaypause", "OKAYRESUME", "okayclear", "hello", "hi", "go", "x",
    "1", "42", "-3", "1.5", " ", " ", "  ", "\t", "\n", "\r\n", "\f", "\v", "\x01", "\x1f", "\x7f", "\xc2\x85", "\xc2\xa0",
    "\xe2\x80\xae", "\xe2\x81\xa6", "\xe2\x81\xa9", "\xe2\x80\x8b", "\xc3", "\xff", "\xe2\x80", "\xc0\xaf",
    "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xf0\x9f\x98\x80", "", "\xc3\x89", "\xc3\xa9",
    "\xc3\x9f", "\xce\xa3", "\xcf\x82", "\xcf\x83", "\xd0\x94", "\xd0\xb4", "\xef\xbc\xa1", "\xef\xbd\x81", "\xc4\xb0",
    "\xe1\xba\x9e", "\xc4\xb1", "\xc5\xbf", "\"", "'", "#", "|", "[", "]", ",", "!", "!!", "?", "_", "-", ".", "bad",
    "BadWord", "word", "mod", "sub", "vip", "broadcaster",
};
constexpr int kPieceCount = int(sizeof kPieces / sizeof kPieces[0]);

struct Gen {
    InputRandom r;
    explicit Gen(uint64_t seed) : r(seed) {}
    std::string Piece() {
        const int k = (int)r.Below(kPieceCount);
        if (kPieces[k][0] == '\0') return std::string(1, '\0');
        return kPieces[k];
    }
    std::string Text(int maxPieces) {
        std::string s;
        const int n = (int)r.Below((uint32_t)maxPieces + 1);
        for (int i = 0; i < n; ++i) s += Piece();
        if (r.OneIn(20)) s += std::string(r.Between(30, 700), 'w');
        return s;
    }
    std::string Prefix() {
        static const char* const p[] = {"!", "!", "!", "!!", "?", "", "\xc3\xa9", "! "};
        return p[r.Below(8)];
    }
    std::string Name() {
        static const char* const n[] = {"alice", "Alice", "ALICE", "bob", "carol", "D\xc3\xa4vid", " eve ", "",
                                        "\xce\xa3\xce\xbf\xcf\x86\xce\xaf\xce\xb1", "mod_guy", "x\xe2\x80\xaey",
                                        "a\x01" "b", "viewer1", "viewer2"};
        if (r.OneIn(15)) return Text(6);
        if (r.OneIn(30)) return std::string(r.Between(20, 40), 'n');
        return n[r.Below(sizeof n / sizeof n[0])];
    }
    std::string Command() {
        std::string s = Prefix();
        if (r.OneIn(4)) s = "!";
        static const char* const c[] = {"jump", "JUMP", "j", "join", "okaypause", "okayresume", "OkayClear", "nope",
                                        "\xc3\x89" "cho", "go"};
        s += c[r.Below(10)];
        const int n = (int)r.Below(4);
        for (int i = 0; i < n; ++i) {
            s += r.OneIn(3) ? "  " : " ";   // each draw its own statement: the order of operands is not fixed in C++
            s += Piece();
        }
        return s;
    }
    std::string ChatText() { return r.OneIn(2) ? Command() : Text(8); }
    double Real(double lo, double hi) { return lo + (hi - lo) * double(r.Below(1u << 30)) / double(1u << 30); }
};

// One event in both forms.
struct RawEvent {
    int platform = 0, kind = 0, roles = 0, tier = 1, months = 1, giftCount = 0, state = 0;
    std::string channel, eventId, userId, displayName, text, currency, rewardId, rewardTitle, input, provider, reason;
    double when = 0.0;
    bool isGift = false;
    int64_t amount = 0, cost = 0, viewers = 0;

    CEvent ToC() const {
        return CEvent{platform, C(channel), C(eventId), when, kind, C(userId), C(displayName), roles, C(text), tier,
                      months, isGift, giftCount, amount, C(currency), C(rewardId), C(rewardTitle), cost, C(input),
                      viewers, C(provider), state, C(reason)};
    }
    StreamEvent ToCpp() const {
        StreamEvent e;
        e.platform = (Platform)platform;
        e.channel = channel;
        e.eventId = eventId;
        e.when = when;
        Viewer v;
        v.userId = userId;
        v.displayName = displayName;
        v.roles = (Roles)roles;
        switch (kind) {
        case 0: e.body = ChatMessage{v, text, {}}; break;
        case 1: e.body = Follow{v}; break;
        case 2: e.body = Sub{v, tier, months, isGift, giftCount, text}; break;
        case 3: e.body = Cheer{v, amount, currency, text}; break;
        case 4: e.body = Redemption{v, rewardId, rewardTitle, cost, input}; break;
        case 5: e.body = Raid{v, viewers}; break;
        default: e.body = Status{provider, (LinkState)state, reason}; break;
        }
        return e;
    }
};

RawEvent RandomEvent(Gen& g, double now) {
    RawEvent e;
    e.platform = (int)g.r.Below(5);
    e.kind = (int)g.r.Below(7);
    e.roles = (int)g.r.Below(16);
    if (g.r.OneIn(3)) e.roles = 0;
    e.channel = g.r.OneIn(3) ? std::string() : g.Name();
    static const char* const ids[] = {"", "", "e1", "e2", "e3", "E1", "sim-1", "sim-2"};
    e.eventId = g.r.OneIn(4) ? "id" + std::to_string(g.r.Below(100000)) : ids[g.r.Below(8)];
    e.when = g.r.OneIn(4) ? now : g.Real(-5.0, now + 5.0);
    e.displayName = g.Name();
    e.userId = g.r.OneIn(4) ? std::string() : (g.r.OneIn(5) ? g.Name() : "u" + std::to_string(g.r.Below(12)));
    e.text = g.ChatText();
    e.tier = g.r.Between(0, 4);
    e.months = g.r.Between(-1, 30);
    e.isGift = g.r.OneIn(3);
    e.giftCount = g.r.Between(0, 50);
    e.amount = (int64_t)g.r.Below(100000) - 10;
    e.currency = g.r.OneIn(2) ? std::string() : "USD";
    e.rewardId = g.Name();
    e.rewardTitle = g.Text(4);
    e.cost = (int64_t)g.r.Below(5000);
    e.input = g.Text(4);
    e.viewers = (int64_t)g.r.Below(3000);
    e.provider = g.r.OneIn(2) ? "simulator" : g.Name();
    e.state = (int)g.r.Below(5);
    e.reason = g.Text(3);
    return e;
}

std::string RandomScript(Gen& g) {
    std::string s;
    const int lines = (int)g.r.Below(8);
    static const char* const times[] = {"0", "1", "2.5", "0.25", "10", "-1", "x", "1e1", "0x1p2", "", "inf", "3"};
    static const char* const kinds[] = {"chat", "CHAT", "follow", "sub", "gift", "cheer", "redeem", "raid", "status",
                                        "crowd", "dance"};
    static const char* const viewers[] = {"bob", "carol[mod]", "Dave[sub,vip]", "eve[broadcaster]", "x[]", "y[mod",
                                          "[mod]", "z[king]", "w[MOD, SUB]", "q[,]"};
    static const char* const states[] = {"connected", "ERROR", "reconnecting", "disconnected", "connecting", "up"};
    static const char* const nums[] = {"1", "2", "3", "4", "0", "-1", "100", "x", "99999999999999999999", "2.5"};
    const bool good = g.r.OneIn(2);   // lines that should load (most scripts with them do)
    for (int l = 0; l < lines; ++l) {
        if (good) {
            static const char* const okViewers[] = {"bob", "carol[mod]", "Dave[sub,vip]", "eve[Broadcaster]", "w[MOD, SUB]",
                                                    "q[,]", "\xce\xa3\xce\xbf\xcf\x86\xce\xaf\xce\xb1"};
            const std::string v = okViewers[g.r.Below(7)];
            s += std::to_string(g.r.Below(6));
            s += g.r.OneIn(2) ? ".5" : "";
            switch (g.r.Below(9)) {
            case 0: case 1: s += " chat " + v + " " + g.Command(); break;
            case 2: s += " follow " + v; break;
            case 3: {
                const int a = g.r.Between(1, 3), b = g.r.Between(1, 9);
                s += " sub " + v + " " + std::to_string(a) + " " + std::to_string(b);
                break;
            }
            case 4: {
                const int a = g.r.Between(1, 9), b = g.r.Between(1, 3);
                s += " gift " + v + " " + std::to_string(a) + " " + std::to_string(b);
                break;
            }
            case 5: {
                const int a = g.r.Between(1, 900);
                s += " cheer " + v + " " + std::to_string(a) + " " + g.Text(3);
                break;
            }
            case 6: {
                const uint32_t a = g.r.Below(500);
                s += " redeem " + v + " Hydrate_Now " + std::to_string(a) + " " + g.Text(3);
                break;
            }
            case 7: s += " raid " + v + " " + std::to_string(g.r.Below(300)); break;
            default: {
                const int a = g.r.Between(1, 8);
                const uint32_t b = g.r.Below(4);
                const int c = g.r.Between(1, 4);
                s += " crowd " + std::to_string(a) + " " + std::to_string(b) + " " + std::to_string(c) + " !jump | hello | " +
                     g.Command();
                break;
            }
            }
            if (g.r.OneIn(5)) s += "  # done";
            s += "\n";
            continue;
        }
        if (g.r.OneIn(8)) {
            s += g.r.OneIn(2) ? "# a comment" : "   ";
        } else {
            s += times[g.r.Below(12)];
            const char* k = kinds[g.r.Below(11)];
            if (!g.r.OneIn(15)) {
                s += (g.r.OneIn(4) ? "\t" : " ");
                s += k;
            }
            const std::string kind = k;
            if (kind == "status") {
                if (!g.r.OneIn(10)) s += std::string(" ") + states[g.r.Below(6)];
                if (g.r.OneIn(2)) s += " " + g.Text(3);
            } else if (kind == "crowd") {
                s += " " + std::to_string(g.r.Between(0, 6));
                s += std::string(" ") + (g.r.OneIn(5) ? "x" : std::to_string(g.r.Between(0, 4)));
                s += std::string(" ") + (g.r.OneIn(5) ? "0" : std::to_string(g.r.Between(1, 5)));
                if (g.r.OneIn(2)) s += " !jump | hello |  | !join " + g.Piece();
            } else if (!g.r.OneIn(12)) {
                s += std::string(" ") + viewers[g.r.Below(10)];
                const int n = (int)g.r.Below(4);
                for (int i = 0; i < n; ++i) s += std::string(" ") + (g.r.OneIn(2) ? nums[g.r.Below(10)] : g.Piece());
                if (g.r.OneIn(3)) s += " some_title  " + g.ChatText() + " # tail";
            }
        }
        if (l + 1 < lines || g.r.OneIn(2)) s += g.r.OneIn(6) ? "\r\n" : "\n";
    }
    return s;
}

std::string RandomNumber(Gen& g) {
    static const char* const fixed[] = {
        "0", "-0", "1", "1.5", "+2", ".5", "5.", "1e308", "1e309", "-1e309", "1e-307", "1e-320", "4.9e-324", "2e-324",
        "1e-400", "0x1p-1074", "0x1p-1075", "0x1.8p3", "0X1P+4", "0x.8p1", "0x", "0xp1", "0x1p", "0x1.", "0x1p99999",
        "0x1p-99999", "0x0p0", "0x1.fffffffffffff8p1023", "0x1.fffffffffffff7p1023", "0x0.00000000000008p-1022",
        "0x1.00000000000008p0", "0x1.00000000000018p0", "0x1.000000000000081p0", "0x123456789abcdef0123p0",
        "inf", "-inf", "INFINITY", "infinity", "nan", "NaN", "nan(123)", "-nan", "  1", "\t2", "1 ", "1e", "1e+", "e1",
        "", "-", "+", ".", "1_0", "1,5", "0012", "9223372036854775807", "9223372036854775808", "-9223372036854775808",
        "-9223372036854775809", "99999999999999999999", "+-1", "--1", " -5", "1\x00" "5", "0.1", "2.2250738585072011e-308",
        "2.2250738585072014e-308", "1.7976931348623157e308", "1.7976931348623158e308", "1.7976931348623159e308",
        "123456789012345678901234567890", "0.000000000000000000000000000001e30", "1e0000000000000000000001",
        "1e-99999999999999999999", "1e99999999999999999999", "0x1P-1022", "0x1.ffffffffffffep-1023",
    };
    constexpr int nf = int(sizeof fixed / sizeof fixed[0]);
    if (g.r.OneIn(2)) {
        const int k = (int)g.r.Below(nf);
        if (std::strcmp(fixed[k], "1") == 0 && g.r.OneIn(3)) return std::string("1\0" "5", 3);
        return fixed[k];
    }
    static const char alpha[] = "0123456789012345678901234567890123456789..eE+-xXpPaAfFinNtyY \t\r\n\v\f";
    std::string s;
    const int n = (int)g.r.Below(14);
    for (int i = 0; i < n; ++i) s += alpha[g.r.Below(sizeof alpha - 1)];
    if (g.r.OneIn(40)) s += '\0';
    return s;
}

// ---- the checks

int PureChecks() {
    Gen g(0x5eed1234abcdULL);
    int bad = 0, compared = 0;
    auto same = [&](const std::string& a, const std::string& b, const char* what, const std::string& in) {
        ++compared;
        if (a == b) return;
        if (bad++ < 10) std::printf("  %s of [%s]: C++ [%s], OkayScript [%s]\n", what, Shown(in).c_str(), Shown(a).c_str(), Shown(b).c_str());
    };
    for (int i = 0; i < 20000; ++i) {
        const std::string t = g.r.OneIn(3) ? g.ChatText() : g.Text(12);
        const uint64_t maxBytes = g.r.OneIn(5) ? 500 : g.r.Below(40);
        same(SanitizeText(t, maxBytes), Grow([&](uint8_t* o, uint64_t n) { return okay_live_sanitize(C(t), maxBytes, o, n); }),
             "SanitizeText", t);
        const uint64_t maxCp = g.r.Below(30);
        same(SafeDisplayName(t, maxCp), Grow([&](uint8_t* o, uint64_t n) { return okay_live_safe_name(C(t), maxCp, o, n); }),
             "SafeDisplayName", t);
        same(FoldCase(t), Grow([&](uint8_t* o, uint64_t n) { return okay_live_fold_case(C(t), o, n); }), "FoldCase", t);
        same(okay::utf8::TruncateBytes(t, maxBytes),
             Grow([&](uint8_t* o, uint64_t n) { return okay_live_truncate_bytes(C(t), maxBytes, o, n); }), "TruncateBytes", t);
        ParseOptions po;
        po.prefix = g.Prefix();
        po.maxInputBytes = g.r.OneIn(3) ? 500 : g.r.Below(40);
        po.maxNameBytes = g.r.OneIn(3) ? 32 : g.r.Below(8);
        po.maxArgs = g.r.OneIn(3) ? 16 : g.r.Below(4);
        po.maxArgBytes = g.r.OneIn(3) ? 100 : g.r.Below(6);
        const ParsedCommand pc = ParseCommand(t, po);
        std::string pd;
        B(pd, pc.isCommand);
        S(pd, pc.name);
        pd += std::to_string(pc.args.size()) + " ";
        for (const auto& a : pc.args) S(pd, a);
        S(pd, pc.argText);
        same(pd, Grow([&](uint8_t* o, uint64_t n) {
                 return okay_live_parse(C(t), C(po.prefix), po.maxInputBytes, po.maxNameBytes, po.maxArgs, po.maxArgBytes, o, n);
             }),
             "ParseCommand", t);
        std::string hd;
        S(hd, VisualEntryName(t));
        S(hd, ScriptFunctionName(t));
        same(hd, Grow([&](uint8_t* o, uint64_t n) { return okay_live_hooks(C(t), o, n); }), "hook names", t);
    }
    // Every code point a fold may touch, and some beyond.
    for (uint32_t cp = 0; cp < 0x11000; ++cp) {
        ++compared;
        const uint32_t a = (uint32_t)FoldCodePoint(cp), b = okay_live_fold_code_point(cp);
        if (a != b && bad++ < 10) std::printf("  FoldCodePoint %x: C++ %x, OkayScript %x\n", cp, a, b);
    }
    for (int p = 0; p < 5; ++p)
        for (int roles = 0; roles < 16; ++roles) {
            ++compared;
            if (Allowed((Permission)p, (Roles)roles) != okay_live_allowed(p, roles) && bad++ < 10)
                std::printf("  Allowed %d %d differs\n", p, roles);
        }
    std::string names;
    for (int k = 0; k <= 5; ++k) names += std::string(PlatformName((Platform)k)) + "\n";
    for (int k = 0; k <= 5; ++k) names += std::string(LinkStateName((LinkState)k)) + "\n";
    for (int k = 0; k <= 7; ++k) names += std::string(EventKindName((EventKind)k)) + "\n";
    for (int k = 0; k <= 7; ++k) names += std::string(VerdictName((CommandVerdict)k)) + "\n";
    for (int k = 0; k <= 9; ++k) names += std::string(DropReasonName((DropReason)k)) + "\n";
    same(names, Grow([](uint8_t* o, uint64_t n) { return okay_live_names(o, n); }), "names", "");
    ReportCount("text, commands, names", compared, bad);
    return bad;
}

int NumberChecks() {
    Gen g(0x7e57abcdULL);
    int bad = 0, compared = 0;
    for (int i = 0; i < 40000; ++i) {
        const std::string s = RandomNumber(g);
        double a = 0.0, b = 0.0;
        const bool okA = ToDouble(s, a), okB = okay_live_to_double(C(s), &b);
        ++compared;
        if ((okA != okB || (okA && std::memcmp(&a, &b, 8) != 0)) && bad++ < 10)
            std::printf("  ToDouble [%s]: C++ %d %a, OkayScript %d %a\n", Shown(s).c_str(), okA, a, okB, b);
        int64_t x = 0, y = 0;
        const bool okX = ToInt(s, x), okY = okay_live_to_int(C(s), &y);
        ++compared;
        if ((okX != okY || (okX && x != y)) && bad++ < 10)
            std::printf("  ToInt [%s]: C++ %d %lld, OkayScript %d %lld\n", Shown(s).c_str(), okX, (long long)x, okY, (long long)y);
    }
    ReportCount("script numbers", compared, bad);
    return bad;
}

struct Totals {
    long long ops = 0, dumps = 0, events = 0, drops = 0, viewers = 0, scriptsOk = 0, scriptsBad = 0, queued = 0;
    long long dropBy[(int)DropReason::Count] = {};
    std::map<std::string, long long> byName;
};

CHubOptions ToC(const HubOptions& o) {
    return CHubOptions{C(o.parse.prefix), o.parse.maxInputBytes, o.parse.maxNameBytes, o.parse.maxArgs,
                       o.parse.maxArgBytes, o.maxMessageBytes, o.maxNameCodePoints, o.idleTimeout, o.maxViewers,
                       o.dedupWindow, o.exposeUserIds, o.persistViewers, o.repliesEnabled, o.replyInterval,
                       C(o.pauseCommand), C(o.resumeCommand), C(o.clearCommand)};
}

HubOptions RandomOptions(Gen& g) {
    HubOptions o;
    if (g.r.OneIn(4)) return o;
    o.parse.prefix = g.Prefix();
    o.parse.maxInputBytes = g.r.OneIn(2) ? 500 : g.r.Below(60);
    o.parse.maxNameBytes = g.r.OneIn(2) ? 32 : g.r.Below(8);
    o.parse.maxArgs = g.r.OneIn(2) ? 16 : g.r.Below(4);
    o.parse.maxArgBytes = g.r.OneIn(2) ? 100 : g.r.Below(8);
    o.maxMessageBytes = g.r.OneIn(2) ? 500 : g.r.Below(40);
    o.maxNameCodePoints = g.r.OneIn(2) ? 25 : g.r.Below(10);
    o.idleTimeout = g.r.OneIn(3) ? 300.0 : (g.r.OneIn(4) ? 0.0 : g.Real(-1.0, 20.0));
    o.maxViewers = g.r.OneIn(3) ? 5000 : g.r.Below(8);
    o.dedupWindow = g.r.OneIn(3) ? 4096 : g.r.Below(6);
    o.exposeUserIds = g.r.OneIn(2);
    o.persistViewers = g.r.OneIn(2);
    o.repliesEnabled = g.r.OneIn(2);
    o.replyInterval = g.r.OneIn(3) ? 5.0 : g.Real(-1.0, 4.0);
    if (g.r.OneIn(3)) o.pauseCommand = g.r.OneIn(2) ? "Stop" : "";
    if (g.r.OneIn(3)) o.resumeCommand = g.r.OneIn(2) ? "\xc3\x89" "cho" : "okaypause";
    if (g.r.OneIn(3)) o.clearCommand = g.r.OneIn(2) ? "jump" : "";
    return o;
}

int HubChecks(int rounds, int opsPerRound, uint64_t seed, Totals& tot) {
    Gen g(seed);
    int bad = 0, compared = 0;
    for (int round = 0; round < rounds && bad == 0; ++round) {
        HubOptions opt = RandomOptions(g);
        CppHub c;
        c.hub = std::make_unique<StreamHub>(opt);
        c.hub->On("*", [&c, &tot](const EngineEvent& e) {
            c.out.push_back(e);
            ++tot.byName[e.name];
        });
        const uint64_t os = okay_live_create(ToC(opt));
        double now = g.Real(-2.0, 2.0);
        std::string lastOp;
        for (int op = 0; op < opsPerRound; ++op) {
            if (g.r.OneIn(3)) now += g.r.OneIn(25) ? g.Real(0.0, 40.0) : g.Real(0.0, 0.5);
            if (g.r.OneIn(60)) now -= g.Real(0.0, 3.0);   // a clock that steps back
            const uint32_t what = g.r.Below(100);
            const size_t nsim = c.sims.size();
            const uint64_t k = nsim ? g.r.Below((uint32_t)nsim) : 0;
            char opName[64];
            std::snprintf(opName, sizeof opName, "op %u", what);
            lastOp = opName;
            bool okA = true, okB = true;
            uint64_t nA = 0, nB = 0;
            if (what < 22) {   // an event fed by hand
                RawEvent e = RandomEvent(g, now);
                if (g.r.OneIn(2)) {   // a command in the hub's own form from one of a few viewers
                    static const char* const nm[] = {"jump", "JUMP", "j", "join", "go", "spin", "\xc3\xa9" "cho",
                                                     "okaypause", "okayresume", "okayclear"};
                    e.kind = 0;
                    e.text = opt.parse.prefix + nm[g.r.Below(10)];
                    if (g.r.OneIn(2)) e.text += " " + g.Piece();
                    e.userId = "u" + std::to_string(g.r.Below(3));
                    e.displayName = e.userId;
                    if (g.r.OneIn(3)) e.eventId.clear();
                    if (g.r.OneIn(2)) e.when = now;
                }
                if (g.r.OneIn(12)) {   // a flood: one viewer sends a known command many times at once
                    const std::string name = g.r.OneIn(2) ? "jump" : "go";
                    // Times on a grid of quarter seconds and cooldowns and windows of whole quarters, so a time is
                    // sometimes exactly at a cooldown's or a window's edge.
                    const bool grid = g.r.OneIn(2);
                    if (grid) now = std::ceil(now);
                    if (!c.hub->Commands().Find(name) || g.r.OneIn(3)) {
                        CommandSpec sp;
                        sp.name = name;
                        sp.cooldown = grid ? 0.25 * g.r.Below(3) : 0.0;
                        sp.viewerCooldown = grid ? 0.25 * g.r.Below(3) : (g.r.OneIn(2) ? 0.0 : g.Real(0.0, 0.2));
                        c.hub->Commands().Add(sp);
                        okay_live_add_command(os, CSpec{C(sp.name), nullptr, 0, sp.cooldown, sp.viewerCooldown, 0, false});
                    }
                    if (grid && g.r.OneIn(2)) {
                        CommandLimits l;
                        l.globalPerSecond = 4.0;
                        l.globalBurst = 6.0;
                        l.viewerMaxInWindow = g.r.Between(2, 4);
                        l.viewerWindow = 0.25 * g.r.Between(1, 4);
                        c.hub->Commands().limits = l;
                        okay_live_set_limits(os, l.globalPerSecond, l.globalBurst, l.viewerMaxInWindow, l.viewerWindow);
                    }
                    e.kind = 0;
                    e.platform = 1;
                    e.text = opt.parse.prefix + name;
                    e.eventId.clear();
                    const int n = g.r.Between(3, 12);
                    for (int i = 0; i < n; ++i) {
                        e.when = now;
                        nA += c.hub->Feed(e.ToCpp(), now);
                        nB += okay_live_feed(os, e.ToC(), now);
                        now += grid ? 0.25 * g.r.Below(3) : g.Real(0.0, 0.3);
                    }
                    lastOp = "flood";
                }
                nA += c.hub->Feed(e.ToCpp(), now);
                nB += okay_live_feed(os, e.ToC(), now);
                if (lastOp != "flood") lastOp = "feed";
            } else if (what < 34) {
                nA = c.hub->Poll(now);
                nB = okay_live_poll(os, now);
                lastOp = "poll";
            } else if (what < 37) {
                if (nsim < 3) {
                    const uint64_t s = g.r.OneIn(4) ? g.r.Next() : g.r.Below(5);
                    const std::string ch = g.r.OneIn(3) ? std::string() : g.Name();
                    c.sims.push_back(&static_cast<SimProvider&>(c.hub->AddProvider(std::make_unique<SimProvider>(s, ch))));
                    nA = c.hub->ProviderCount() - 1;
                    nB = okay_live_add_sim(os, s, C(ch));
                    lastOp = "add sim";
                }
            } else if (what < 40) {
                const std::string ch = g.r.OneIn(2) ? std::string() : g.Name();
                ProviderSettings ps;
                ps.channel = ch;
                c.hub->ConnectAll(ps, now);
                okay_live_connect_all(os, C(ch), now);
                lastOp = "connect all";
            } else if (what < 41) {
                c.hub->DisconnectAll(now);
                okay_live_disconnect_all(os, now);
                lastOp = "disconnect all";
            } else if (nsim > 0 && what < 66) {   // simulator calls
                SimProvider& s = *c.sims[k];
                const uint32_t w = g.r.Below(16);
                const std::string v = g.Name(), t = g.ChatText(), t2 = g.Text(4);
                if (w == 0) {
                    ProviderSettings ps;
                    ps.channel = g.r.OneIn(2) ? std::string() : v;
                    okA = s.Connect(ps, now);
                    okB = okay_live_sim_connect(os, k, C(ps.channel), now);
                    lastOp = "sim connect";
                } else if (w == 1) {
                    s.Disconnect(now);
                    okay_live_sim_disconnect(os, k, now);
                    lastOp = "sim disconnect";
                } else if (w == 2) {
                    RawEvent e = RandomEvent(g, now);
                    if (g.r.OneIn(3)) {
                        e.channel.clear();
                        e.eventId.clear();
                    }
                    const double at = g.r.OneIn(6) ? -1e300 : now + g.Real(-2.0, 6.0);
                    s.Schedule(at, e.ToCpp());
                    okay_live_sim_schedule(os, k, at, e.ToC());
                    lastOp = "sim schedule";
                } else if (w == 3) {
                    RawEvent e = RandomEvent(g, now);
                    if (g.r.OneIn(2)) e.eventId.clear();
                    s.Push(e.ToCpp());
                    okay_live_sim_push(os, k, e.ToC());
                    lastOp = "sim push";
                } else if (w <= 5) {
                    const int roles = (int)g.r.Below(16);
                    s.Chat(v, t, (Roles)roles);
                    okay_live_sim_chat(os, k, C(v), C(t), roles);
                    lastOp = "sim chat";
                } else if (w == 6) {
                    s.Follow(v);
                    okay_live_sim_follow(os, k, C(v));
                    lastOp = "sim follow";
                } else if (w == 7) {
                    const int tier = g.r.Between(0, 4), months = g.r.Between(-1, 20);
                    s.Subscribe(v, tier, months);
                    okay_live_sim_subscribe(os, k, C(v), tier, months);
                    lastOp = "sim subscribe";
                } else if (w == 8) {
                    const int64_t bits = (int64_t)g.r.Below(1000) - 5;
                    s.Cheer(v, bits, t2);
                    okay_live_sim_cheer(os, k, C(v), bits, C(t2));
                    lastOp = "sim cheer";
                } else if (w == 9) {
                    const int64_t cost = (int64_t)g.r.Below(1000);
                    s.Redeem(v, t2, cost, t);
                    okay_live_sim_redeem(os, k, C(v), C(t2), cost, C(t));
                    lastOp = "sim redeem";
                } else if (w == 10) {
                    const int64_t n = (int64_t)g.r.Below(500);
                    s.RaidFrom(v, n);
                    okay_live_sim_raid(os, k, C(v), n);
                    lastOp = "sim raid";
                } else if (w == 11) {
                    const double at = now + g.Real(-1.0, 5.0), down = g.Real(-2.0, 5.0);
                    s.SimulateDrop(at, down, t2);
                    okay_live_sim_drop(os, k, at, down, C(t2));
                    lastOp = "sim drop";
                } else if (w == 12) {
                    CrowdSpec cs;
                    cs.viewers = g.r.Between(-1, 12);
                    cs.start = now + g.Real(-1.0, 4.0);
                    cs.duration = g.r.OneIn(6) ? 0.0 : g.Real(-1.0, 6.0);
                    cs.messagesPerSecond = g.r.OneIn(8) ? 0.0 : g.Real(0.0, 6.0);
                    const int nt = (int)g.r.Below(4);
                    for (int i = 0; i < nt; ++i) cs.texts.push_back(g.ChatText());
                    cs.subscriberShare = g.Real(-0.2, 1.2);
                    std::vector<CStr> ct;
                    for (const auto& x : cs.texts) ct.push_back(C(x));
                    nA = s.AddCrowd(cs);
                    nB = okay_live_sim_crowd(os, k, CCrowd{cs.viewers, cs.start, cs.duration, cs.messagesPerSecond,
                                                             ct.data(), ct.size(), cs.subscriberShare});
                    lastOp = "sim crowd";
                } else if (w == 13) {
                    const std::string script = RandomScript(g);
                    const double at = now + g.Real(-1.0, 3.0);
                    std::string errA = "untouched";
                    okA = s.LoadScript(script, at, &errA);
                    uint64_t len = 0;
                    std::string errB(512, '\0');
                    okB = okay_live_sim_script(os, k, C(script), at, reinterpret_cast<uint8_t*>(&errB[0]), errB.size(), &len);
                    errB.resize(std::min<uint64_t>(len, 512));
                    ++compared;
                    if (errA != errB) {
                        if (bad++ < 10) std::printf("  script error [%s]: C++ [%s], OkayScript [%s]\n", Shown(script).c_str(),
                                                    Shown(errA).c_str(), Shown(errB).c_str());
                    }
                    (okA ? tot.scriptsOk : tot.scriptsBad)++;
                    lastOp = "sim script: " + script;
                } else if (w == 14) {
                    if (g.r.OneIn(3)) {
                        s.ClearQueue();
                        okay_live_sim_clear(os, k);
                        lastOp = "sim clear";
                    }
                } else {
                    okA = s.Send(t, now);
                    okB = okay_live_sim_send(os, k, C(t), now);
                    lastOp = "sim send";
                }
            } else if (what < 70) {
                const std::string t = g.ChatText();
                okA = c.hub->Reply(t, now);
                okB = okay_live_reply(os, C(t), now);
                lastOp = "reply";
            } else if (what < 72) {
                const bool p = g.r.OneIn(2);
                c.hub->SetPaused(p, now);
                okay_live_set_paused(os, p, now);
                lastOp = "set paused";
            } else if (what < 73) {
                c.hub->ClearViewers(now);
                okay_live_clear_viewers(os, now);
                lastOp = "clear viewers";
            } else if (what < 75) {
                double t = g.r.OneIn(4) ? 0.0 : g.Real(-1.0, 30.0);
                const auto hs = c.hub->Viewers().Handles();
                if (!hs.empty() && g.r.OneIn(2))   // exactly one viewer's idle time: that viewer is at the edge
                    t = now - c.hub->Viewers().FindHandle(hs[g.r.Below((uint32_t)hs.size())])->lastSeen;
                nA = c.hub->Viewers().ExpireIdle(now, t).size();
                nB = okay_live_expire_idle(os, now, t);
                lastOp = "expire idle";
            } else if (what < 77) {
                const uint32_t hd = g.r.Below(c.hub->Viewers().m_nextHandle + 2);
                okA = c.hub->Viewers().Remove(hd);
                okB = okay_live_remove_viewer(os, hd);
                lastOp = "remove viewer";
            } else if (what < 84) {
                CommandSpec sp;
                static const char* const nm[] = {"jump", "JUMP", "j", "join", "go", "", " Spin ", "\xc3\x89" "cho",
                                                 "okaypause", "a b"};
                sp.name = nm[g.r.Below(10)];
                const int na = (int)g.r.Below(3);
                for (int i = 0; i < na; ++i) sp.aliases.push_back(nm[g.r.Below(10)]);
                sp.cooldown = g.r.OneIn(2) ? 0.0 : g.Real(-1.0, 5.0);
                sp.viewerCooldown = g.r.OneIn(2) ? 0.0 : g.Real(-1.0, 5.0);
                sp.permission = (Permission)g.r.Below(5);
                sp.modsSkipCooldowns = g.r.OneIn(2);
                std::vector<CStr> al;
                for (const auto& a : sp.aliases) al.push_back(C(a));
                okA = c.hub->Commands().Add(sp);
                okB = okay_live_add_command(os, CSpec{C(sp.name), al.data(), al.size(), sp.cooldown, sp.viewerCooldown,
                                                      (int32_t)sp.permission, sp.modsSkipCooldowns});
                lastOp = "add command";
            } else if (what < 85) {
                const std::string n = g.r.OneIn(2) ? "jump" : g.Name();
                okA = c.hub->Commands().Remove(n);
                okB = okay_live_remove_command(os, C(n));
                lastOp = "remove command";
            } else if (what < 86) {
                if (g.r.OneIn(4)) {
                    c.hub->Commands().Clear();
                    okay_live_clear_commands(os);
                    lastOp = "clear commands";
                } else {
                    c.hub->Commands().ResetCooldowns();
                    okay_live_reset_cooldowns(os);
                    lastOp = "reset cooldowns";
                }
            } else if (what < 88) {
                static const char* const nm[] = {"jump", "JUMP", "j", "J", "nope", "", " jump", "\xc3\xa9" "CHO"};
                const std::string n = nm[g.r.Below(8)];
                const CommandSpec* f = c.hub->Commands().Find(n);
                std::string out(64, '\0');
                const int64_t r = okay_live_find_command(os, C(n), reinterpret_cast<uint8_t*>(&out[0]), out.size());
                const std::string a = f ? f->name : std::string("(none)");
                const std::string b = r < 0 ? std::string("(none)") : out.substr(0, (size_t)r);
                ++compared;
                if (a != b && bad++ < 10) std::printf("  find command [%s]: C++ [%s], OkayScript [%s]\n", n.c_str(), a.c_str(), b.c_str());
                lastOp = "find command";
            } else if (what < 89) {
                CommandLimits l;
                if (!g.r.OneIn(3)) {
                    l.globalPerSecond = g.r.OneIn(4) ? 0.0 : g.Real(-1.0, 5.0);
                    l.globalBurst = g.Real(-1.0, 6.0);
                    l.viewerMaxInWindow = g.r.Between(-1, 4);
                    l.viewerWindow = g.Real(-1.0, 8.0);
                }
                c.hub->Commands().limits = l;
                okay_live_set_limits(os, l.globalPerSecond, l.globalBurst, l.viewerMaxInWindow, l.viewerWindow);
                lastOp = "set limits";
            } else if (what < 91) {
                const std::string n = g.Name();
                if (g.r.OneIn(3)) {
                    c.hub->Moderation().Unignore(n);
                    okay_live_unignore(os, C(n));
                    lastOp = "unignore";
                } else {
                    c.hub->Moderation().Ignore(n);
                    okay_live_ignore(os, C(n));
                    lastOp = "ignore";
                }
            } else if (what < 93) {
                static const char* const w[] = {"bad", "BadWord", " word ", "\xc3\x89", "a b", "", "_", "!jump", "\xce\xa3",
                                                "a a", "aba"};
                const std::string word = g.r.OneIn(5) ? g.Text(2) : w[g.r.Below(11)];
                const bool whole = g.r.OneIn(2);
                c.hub->Moderation().AddBannedWord(word, whole);
                okay_live_add_banned(os, C(word), whole);
                lastOp = "add banned";
            } else if (what < 94) {
                if (g.r.OneIn(3)) {
                    c.hub->Moderation().ClearBannedWords();
                    okay_live_clear_banned(os);
                    lastOp = "clear banned";
                } else {
                    const std::string ht = g.r.OneIn(2) ? "(hidden)" : g.Text(3), hn = g.r.OneIn(2) ? "someone" : g.Text(2);
                    const int a = (int)g.r.Below(2);
                    c.hub->Moderation().action = (BannedAction)a;
                    c.hub->Moderation().hiddenText = ht;
                    c.hub->Moderation().hiddenName = hn;
                    okay_live_set_moderation(os, a, C(ht), C(hn));
                    lastOp = "set moderation";
                }
            } else if (what < 96) {
                // Words found where they overlap: the first place fails the word-boundary test, a later one that
                // starts inside it passes.
                static const char* const tricky[] = {"ba a a", "xa a", "a a", "a ab", "_bad bad", "badbad bad",
                                                     "xababa aba", "abab aba"};
                const std::string t = g.r.OneIn(4) ? tricky[g.r.Below(8)] : g.ChatText();
                okA = c.hub->Moderation().HasBannedWord(t);
                okB = okay_live_has_banned(os, C(t));
                Viewer v;
                v.userId = g.r.OneIn(2) ? std::string() : g.Name();
                v.displayName = g.Name();
                const bool iA = c.hub->Moderation().IsIgnored(v), iB = okay_live_is_ignored(os, C(v.userId), C(v.displayName));
                ++compared;
                if (iA != iB && bad++ < 10) std::printf("  is ignored [%s|%s] differs\n", v.userId.c_str(), v.displayName.c_str());
                lastOp = "has banned / is ignored";
            } else if (what < 97) {
                opt = RandomOptions(g);
                c.hub->Options() = opt;
                okay_live_set_options(os, ToC(opt));
                lastOp = "set options";
            } else {
                c.out.clear();
                okay_live_clear_out(os);
                lastOp = "clear out";
            }
            ++tot.ops;
            compared += 2;
            if (okA != okB && bad++ < 10) std::printf("  round %d op %d (%s): C++ said %d, OkayScript %d\n", round, op, lastOp.c_str(), okA, okB);
            if (nA != nB && bad++ < 10)
                std::printf("  round %d op %d (%s): C++ count %llu, OkayScript %llu\n", round, op, lastOp.c_str(),
                            (unsigned long long)nA, (unsigned long long)nB);
            const std::string dA = DumpHub(c);
            const std::string dB = Grow([&](uint8_t* o, uint64_t n) { return okay_live_dump(os, o, n); });
            ++compared;
            ++tot.dumps;
            if (dA != dB) {
                if (bad++ < 10) {
                    size_t at = 0;
                    while (at < dA.size() && at < dB.size() && dA[at] == dB[at]) ++at;
                    const size_t from = dA.rfind('\n', at == 0 ? 0 : at - 1);
                    const size_t s = from == std::string::npos ? 0 : from + 1;
                    std::printf("  round %d op %d (%s): the hubs differ at byte %zu\n    C++:        %s\n    OkayScript: %s\n",
                                round, op, Shown(lastOp).c_str(), at, Shown(dA.substr(s, 300)).c_str(), Shown(dB.substr(s, 300)).c_str());
                }
                break;
            }
            if (c.out.size() > 400) {   // keep the dumps short
                c.out.clear();
                okay_live_clear_out(os);
            }
        }
        tot.events += (long long)c.hub->EventsOut();
        for (int r = 0; r < (int)DropReason::Count; ++r) {
            tot.drops += (long long)c.hub->DropCount((DropReason)r);
            tot.dropBy[r] += (long long)c.hub->DropCount((DropReason)r);
        }
        tot.viewers += (long long)c.hub->Viewers().m_nextHandle - 1;
        for (SimProvider* s : c.sims) tot.queued += (long long)s->m_seq;
        okay_live_destroy(os);
    }
    ReportCount("hubs", compared, bad);
    return bad;
}

} // namespace

int main() {
    PureChecks();
    NumberChecks();
    Totals tot;
    HubChecks(400, 250, 0xfeed5eedULL, tot);
    std::printf("hubs: %lld operations, %lld whole-state dumps; %lld events sent, %lld dropped, %lld viewers joined, "
                "%lld simulator events queued, %lld scripts loaded and %lld refused\n",
                tot.ops, tot.dumps, tot.events, tot.drops, tot.viewers, tot.queued, tot.scriptsOk, tot.scriptsBad);
    std::printf("events by name:");
    for (const auto& e : tot.byName) std::printf(" %s %lld", e.first.c_str(), e.second);
    std::printf("\ndrops by reason:");
    for (int r = 0; r < (int)DropReason::Count; ++r) std::printf(" %s %lld", DropReasonName((DropReason)r), tot.dropBy[r]);
    std::printf("\n%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
