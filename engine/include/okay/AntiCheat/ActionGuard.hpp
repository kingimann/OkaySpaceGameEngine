#pragma once
// ---------------------------------------------------------------------------
// ActionGuard.hpp : OkayAntiCheat's server-authoritative action checks (anti-bot, docs/status/anti_bot.md part A).
//
// The server decides what a player may do; the client only asks. A game (inside OkayEngine or not) registers its actions,
// progression rules and assets here, then asks before applying each request:
//
//   * ActionRules: per action a cooldown, a rate limit (token bucket: `rate` a second, `burst` at once), the largest
//     amount one request may carry, and an optional "flow" (another action that must come first within N seconds, e.g.
//     "open_shop" before "buy": a client that calls the API directly skips the screen and is refused).
//   * Adaptive rate limits: the bucket refills slower for a player the anti-bot is throttling (a factor the caller sets)
//     and halves again while the player keeps hitting the limit (refusals in the last minute), then recovers.
//   * RequestGuard: request validation and replay prevention for direct requests (HTTP, a game's own protocol). Each
//     session gets a key derived from the server's secret with HMAC-SHA256 (AntiCheatCrypto.hpp's mac::, libsodium in every release; no new
//     cryptography); every request carries a sequence number, a timestamp and a MAC over its canonical text. A request
//     with a bad MAC, an old or repeated sequence number (a 64-wide window, as SecureChannel's), or a timestamp outside the
//     allowed skew is refused.
//   * TxLedger: transactions with idempotency keys. The same id again with the same content returns the first answer
//     (a retry is safe); the same id with different content is refused (a duplicate-transaction exploit).
//   * AssetLedger: currencies and unique items held by players. Every change is a grant (from a named source), a spend
//     (into a named sink) or a transfer between holders. Balances never go negative, a unique item has one holder, and
//     the books always balance: sum of balances == granted - spent (Audit() checks it). Transfers are recorded as value
//     flow between accounts (for coordinated-account detection).
//   * ProgressRules: the fastest a progress counter (xp, level, a resource) may rise per online second, the largest single
//     step, and the game's intended passive income: gain while offline up to `passive` a second for at most `offlineCap`
//     seconds is always allowed (idle and offline progression is never botting).
//
// Time is passed in (seconds, any origin; the same origin for one guard). Nothing here reads a clock or does I/O except
// RandomBytes for a server secret when none is given. Engine-independent: only the anti-cheat home, okay/Crypto and the
// number reader. Written for OkayAntiCheat from the design (docs/status/anti_bot.md), RFC 2104 (HMAC, through
// AntiCheatCrypto.hpp: libsodium, or okay::crypto where libsodium is not built) and the general token-bucket idea; no outside code.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "RulePack.hpp"   // rules_detail::ValidId / ParseNumber / PrintableAscii, ToHex / FromHex, Sha256Hex

namespace okayac {

namespace bot_detail {
// "k=v k=v ..." after an id: the pairs in order. False on a token without '=' or an empty key.
inline bool KeyValues(const std::string& text, std::vector<std::pair<std::string, std::string>>& out) {
    out.clear();
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
        if (i >= text.size()) break;
        std::size_t j = i;
        while (j < text.size() && text[j] != ' ' && text[j] != '\t') ++j;
        const std::string tok = text.substr(i, j - i);
        const std::size_t eq = tok.find('=');
        if (eq == std::string::npos || eq == 0) return false;
        out.push_back({tok.substr(0, eq), tok.substr(eq + 1)});
        i = j;
    }
    return true;
}
// The id before the first space and the rest.
inline void TakeId(const std::string& v, std::string& id, std::string& rest) {
    const std::size_t sp = v.find(' ');
    id = v.substr(0, sp);
    rest = sp == std::string::npos ? std::string() : v.substr(sp + 1);
}
inline bool Num(const std::string& s, double& out, double lo, double hi) { return rules_detail::ParseNumber(s, out, lo, hi); }
inline bool Flag(const std::string& s, bool& out) {
    if (s == "true" || s == "1") { out = true; return true; }
    if (s == "false" || s == "0") { out = false; return true; }
    return false;
}
// Shortest text for a number ("2", "0.5"): round-trips through the strict reader.
inline std::string NumText(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}
inline bool Subject(const std::string& s) { return !s.empty() && s.size() <= 128 && rules_detail::PrintableAscii(s, 128) && s.find(' ') == std::string::npos; }
} // namespace bot_detail

// ---- Actions -----------------------------------------------------------------------------------------------------
struct ActionRule {
    std::string id;               // [a-z0-9._-], at most 64
    double cooldown = 0.0;        // seconds between two of these by one player (0 = none)
    double rate = 0.0;            // sustained requests a second (0 = no rate limit)
    double burst = 1.0;           // ...and at most this many at once
    double maxAmount = 0.0;       // the largest amount one request may carry (0 = any)
    std::string after;            // flow: this action must have come first ("" = none) ...
    double within = 600.0;        // ... at most this many seconds before
    bool stimulus = false;        // the game reports what the player reacted to (reaction times are measured)
    bool challenge = true;        // refused while a verification challenge is pending for the player
    bool restrictable = true;     // refused while the player is under a temporary restriction
    bool market = false;          // a trade, purchase or bid (market checks)

    // "bot.action <id> cooldown=0.5 rate=2 burst=4 max=1 after=open_shop within=600 stimulus=true challenge=true
    //  restrict=true market=false"
    static bool Parse(const std::string& value, ActionRule& out, std::string* err) {
        auto fail = [&](const std::string& w) { if (err) *err = "bot.action: " + w; return false; };
        ActionRule r;
        std::string rest;
        bot_detail::TakeId(value, r.id, rest);
        if (!rules_detail::ValidId(r.id)) return fail("an action id is 1-64 characters of a-z 0-9 . _ -");
        std::vector<std::pair<std::string, std::string>> kv;
        if (!bot_detail::KeyValues(rest, kv)) return fail("settings are key=value");
        for (const auto& [k, v] : kv) {
            double d = 0;
            bool b = false;
            if (k == "cooldown") { if (!bot_detail::Num(v, d, 0, 86400 * 7)) return fail("cooldown is 0 to 604800 seconds"); r.cooldown = d; }
            else if (k == "rate") { if (!bot_detail::Num(v, d, 0, 1e6)) return fail("rate is a number of requests a second"); r.rate = d; }
            else if (k == "burst") { if (!bot_detail::Num(v, d, 1, 1e6)) return fail("burst is at least 1"); r.burst = d; }
            else if (k == "max") { if (!bot_detail::Num(v, d, 0, 1e15)) return fail("max is a number >= 0"); r.maxAmount = d; }
            else if (k == "after") { if (!rules_detail::ValidId(v)) return fail("after names an action id"); r.after = v; }
            else if (k == "within") { if (!bot_detail::Num(v, d, 0.001, 86400 * 7)) return fail("within is seconds"); r.within = d; }
            else if (k == "stimulus") { if (!bot_detail::Flag(v, b)) return fail("stimulus is true or false"); r.stimulus = b; }
            else if (k == "challenge") { if (!bot_detail::Flag(v, b)) return fail("challenge is true or false"); r.challenge = b; }
            else if (k == "restrict") { if (!bot_detail::Flag(v, b)) return fail("restrict is true or false"); r.restrictable = b; }
            else if (k == "market") { if (!bot_detail::Flag(v, b)) return fail("market is true or false"); r.market = b; }
            else return fail("unknown setting '" + k + "'");
        }
        out = std::move(r);
        return true;
    }
    std::string ToText() const {
        using bot_detail::NumText;
        std::string o = id;
        if (cooldown > 0) o += " cooldown=" + NumText(cooldown);
        if (rate > 0) o += " rate=" + NumText(rate) + " burst=" + NumText(burst);
        if (maxAmount > 0) o += " max=" + NumText(maxAmount);
        if (!after.empty()) o += " after=" + after + " within=" + NumText(within);
        if (stimulus) o += " stimulus=true";
        if (!challenge) o += " challenge=false";
        if (!restrictable) o += " restrict=false";
        if (market) o += " market=true";
        return o;
    }
};

// Why a request was refused (or Ok). The names are stable: they appear in the JSON contract and the evidence.
enum class Refusal : std::uint8_t {
    Ok, UnknownAction, BadAmount, Cooldown, RateLimit, FlowSkipped, Restricted, ChallengePending,
    BadRequest, BadMac, Replay, Stale, NoSession, DuplicateTx, TxConflict, Overdraw, ItemHeld, ItemMissing,
    ImpossibleProgress, UnknownAsset, Count
};
inline const char* RefusalName(Refusal r) {
    static const char* n[] = {"ok", "unknown_action", "bad_amount", "cooldown", "rate_limit", "flow_skipped", "restricted",
                              "challenge_pending", "bad_request", "bad_mac", "replay", "stale", "no_session", "duplicate_tx",
                              "tx_conflict", "overdraw", "item_held", "item_missing", "impossible_progress", "unknown_asset"};
    return (std::size_t)r < sizeof(n) / sizeof(n[0]) ? n[(int)r] : "?";
}

// Cooldowns, rate limits (adaptive) and flows per player and action. The player's state is bounded: kMaxSubjects players
// (the quietest are forgotten first), each with at most one bucket per registered action.
class ActionGate {
public:
    static constexpr std::size_t kMaxSubjects = 100000;

    void SetRule(const ActionRule& r) {
        for (ActionRule& x : rules_) if (x.id == r.id) { x = r; return; }
        rules_.push_back(r);
    }
    const ActionRule* Find(const std::string& id) const {
        for (const ActionRule& r : rules_) if (r.id == id) return &r;
        return nullptr;
    }
    const std::vector<ActionRule>& Rules() const { return rules_; }

    // `throttle` (0..1]: the refill factor the anti-bot applies to this player (1 = none). Does NOT apply restrictions or
    // challenges (AntiBot does, it knows the player's measures). On Ok the action is counted.
    Refusal Check(const std::string& subject, const std::string& action, double amount, double t, double throttle = 1.0) {
        const ActionRule* r = Find(action);
        if (!r) return Refusal::UnknownAction;
        if (!(amount >= 0.0) || !std::isfinite(amount) || (r->maxAmount > 0.0 && amount > r->maxAmount)) return Refusal::BadAmount;
        Player& p = Touch(subject, t);
        Slot& s = p.slots[action];
        if (!r->after.empty()) {
            auto it = p.slots.find(r->after);
            if (it == p.slots.end() || it->second.last < 0.0 || t - it->second.last > r->within)
                return Refuse(p, Refusal::FlowSkipped, t);
        }
        if (r->cooldown > 0.0 && s.last >= 0.0 && t - s.last < r->cooldown) return Refuse(p, Refusal::Cooldown, t);
        if (r->rate > 0.0) {
            // Adaptive: while this player keeps hitting limits (refusals in the last minute), the refill halves for every
            // `kAdaptStep` refusals, down to 1/8; it comes back as the refusals age out.
            while (!p.refusals.empty() && p.refusals.front() < t - 60.0) p.refusals.pop_front();
            double factor = std::clamp(throttle, 0.05, 1.0);
            const int steps = std::min(3, (int)(p.refusals.size() / kAdaptStep));
            factor /= (double)(1 << steps);
            if (!s.bucketInit) { s.tokens = r->burst; s.bucketT = t; s.bucketInit = true; }
            if (t > s.bucketT) s.tokens = std::min(r->burst, s.tokens + (t - s.bucketT) * r->rate * factor);
            s.bucketT = std::max(s.bucketT, t);
            if (s.tokens < 1.0) return Refuse(p, Refusal::RateLimit, t);
            s.tokens -= 1.0;
        }
        s.last = t;
        ++s.count;
        return Refusal::Ok;
    }
    // The refusals of this player in the last minute (rate, cooldown and flow), for the rate signal.
    int RecentRefusals(const std::string& subject, double t) const {
        auto it = players_.find(subject);
        if (it == players_.end()) return 0;
        int n = 0;
        for (double x : it->second.refusals) n += x >= t - 60.0;
        return n;
    }
    std::uint64_t FlowSkips(const std::string& subject) const {
        auto it = players_.find(subject);
        return it == players_.end() ? 0 : it->second.flowSkips;
    }
    double LastOf(const std::string& subject, const std::string& action) const {
        auto it = players_.find(subject);
        if (it == players_.end()) return -1.0;
        auto s = it->second.slots.find(action);
        return s == it->second.slots.end() ? -1.0 : s->second.last;
    }
    void Forget(const std::string& subject) { players_.erase(subject); }
    std::size_t Subjects() const { return players_.size(); }
    static constexpr std::size_t kAdaptStep = 10;

private:
    struct Slot { double last = -1.0, tokens = 0.0, bucketT = 0.0; bool bucketInit = false; std::uint64_t count = 0; };
    struct Player {
        double lastSeen = 0.0;
        std::unordered_map<std::string, Slot> slots;
        std::deque<double> refusals;
        std::uint64_t flowSkips = 0;
    };
    Player& Touch(const std::string& subject, double t) {
        if (players_.size() >= kMaxSubjects && !players_.count(subject)) {
            auto q = std::min_element(players_.begin(), players_.end(),
                                      [](const auto& a, const auto& b) { return a.second.lastSeen < b.second.lastSeen; });
            players_.erase(q);
        }
        Player& p = players_[subject];
        p.lastSeen = t;
        return p;
    }
    Refusal Refuse(Player& p, Refusal r, double t) {
        if (p.refusals.size() < 4096) p.refusals.push_back(t);
        if (r == Refusal::FlowSkipped) ++p.flowSkips;
        return r;
    }
    std::vector<ActionRule> rules_;
    std::unordered_map<std::string, Player> players_;
};

// ---- Request validation and replay prevention ---------------------------------------------------------------------
// A direct request (HTTP or a game's own protocol): what was asked, by whom, in which session, its sequence number and
// timestamp, and the MAC. Canonical text (what the MAC covers):
//   "okayac-bot-req/1\n" subject "\n" session "\n" seq "\n" ts (as sent, text) "\n" op "\n" body
// where body is the request's own fields in a fixed order the caller built (the JSON contract uses the raw "body" text).
struct SignedRequest {
    std::string subject, session, op, body;
    std::uint64_t seq = 0;
    std::string ts;          // the timestamp as text (seconds, the server's origin); parsed strictly
    std::string mac;         // 64 hex
};
inline std::string RequestSignedText(const SignedRequest& r) {
    return "okayac-bot-req/1\n" + r.subject + "\n" + r.session + "\n" + std::to_string(r.seq) + "\n" + r.ts + "\n" + r.op + "\n" + r.body;
}
inline std::string HmacHex(const std::string& key, const std::string& msg) {
    const auto d = mac::HmacSha256(key, msg);   // libsodium in release builds (AntiCheatCrypto.hpp)
    return ToHex(d.data(), d.size());
}
// Sign a request with a session key (hex, as OpenSession gave it). For clients and tests.
inline std::string SignRequest(const SignedRequest& r, const std::string& sessionKeyHex) {
    std::vector<std::uint8_t> k;
    if (!FromHex(sessionKeyHex, k)) return std::string();
    return HmacHex(std::string(k.begin(), k.end()), RequestSignedText(r));
}

class RequestGuard {
public:
    double maxSkew = 30.0;          // seconds a request's timestamp may differ from the server's clock
    double sessionIdle = 3600.0;    // a session unused this long is closed
    static constexpr std::size_t kMaxSessions = 100000;

    RequestGuard() {
        std::uint8_t s[32];
        mac::Random(s, sizeof s);
        secret_.assign(reinterpret_cast<const char*>(s), sizeof s);
        Wipe(s, sizeof s);
    }
    ~RequestGuard() { if (!secret_.empty()) Wipe(&secret_[0], secret_.size()); }
    RequestGuard(const RequestGuard&) = delete;
    RequestGuard& operator=(const RequestGuard&) = delete;
    // A fixed secret (hex, at least 32 bytes) so sessions survive a restart or are shared by several server processes.
    bool SetSecretHex(const std::string& hex) {
        std::vector<std::uint8_t> b;
        if (!FromHex(hex, b) || b.size() < 32) return false;
        if (!secret_.empty()) Wipe(&secret_[0], secret_.size());
        secret_.assign(b.begin(), b.end());
        Wipe(b.data(), b.size());
        return true;
    }

    // Open (or reopen) a session for a player the caller has authenticated (a ticket, a sign-in). Returns the session key
    // (64 hex) the client signs with; the server can always derive it again, so nothing secret is stored per session.
    std::string OpenSession(const std::string& subject, const std::string& session, double t) {
        if (!bot_detail::Subject(subject) || !bot_detail::Subject(session)) return std::string();
        Evict(t);
        Sess& s = sessions_[subject + "\n" + session];
        s.lastUse = t;
        s.highest = 0; s.window = 0; s.any = false;
        return KeyHex(subject, session);
    }
    void CloseSession(const std::string& subject, const std::string& session) { sessions_.erase(subject + "\n" + session); }

    // Check one request. Ok, or why it was refused. A refused request changes nothing (a forged one cannot burn a
    // sequence number of the real client).
    Refusal Check(const SignedRequest& r, double now) {
        if (!bot_detail::Subject(r.subject) || !bot_detail::Subject(r.session) || r.op.empty() || r.op.size() > 64 ||
            r.body.size() > kMaxBody || r.mac.size() != 64)
            return Refusal::BadRequest;
        auto it = sessions_.find(r.subject + "\n" + r.session);
        if (it == sessions_.end() || now - it->second.lastUse > sessionIdle) return Refusal::NoSession;
        std::vector<std::uint8_t> k;
        if (!FromHex(KeyHex(r.subject, r.session), k)) return Refusal::BadRequest;
        const std::string want = HmacHex(std::string(k.begin(), k.end()), RequestSignedText(r));
        Wipe(k.data(), k.size());
        const std::string got = og::Lower(r.mac);
        if (!mac::Equal(want.data(), got.data(), 64)) return Refusal::BadMac;
        double ts = 0;
        if (!rules_detail::ParseNumber(r.ts, ts, -1e12, 1e12) || std::fabs(ts - now) > maxSkew) return Refusal::Stale;
        Sess& s = it->second;
        // 64-wide window: a number above the highest moves it; one inside the window is taken once; older is refused.
        if (s.any && r.seq <= s.highest) {
            const std::uint64_t back = s.highest - r.seq;
            if (back >= 64 || (s.window >> back) & 1u) return Refusal::Replay;
            s.window |= (1ull << back);
        } else {
            const std::uint64_t shift = s.any ? r.seq - s.highest : 64;
            s.window = shift >= 64 ? 0 : s.window << shift;
            s.window |= 1u;
            s.highest = r.seq;
            s.any = true;
        }
        s.lastUse = now;
        return Refusal::Ok;
    }
    std::size_t Sessions() const { return sessions_.size(); }
    static constexpr std::size_t kMaxBody = 8192;

private:
    struct Sess { double lastUse = 0.0; std::uint64_t highest = 0, window = 0; bool any = false; };
    std::string KeyHex(const std::string& subject, const std::string& session) const {
        return HmacHex(secret_, "okayac-bot-session/1\n" + subject + "\n" + session);
    }
    void Evict(double now) {
        if (sessions_.size() < kMaxSessions) return;
        for (auto it = sessions_.begin(); it != sessions_.end();)
            it = now - it->second.lastUse > sessionIdle ? sessions_.erase(it) : std::next(it);
        while (sessions_.size() >= kMaxSessions) {
            auto q = std::min_element(sessions_.begin(), sessions_.end(),
                                      [](const auto& a, const auto& b) { return a.second.lastUse < b.second.lastUse; });
            sessions_.erase(q);
        }
    }
    std::string secret_;
    std::unordered_map<std::string, Sess> sessions_;
};

// ---- Transactions: each carries an idempotency id ----
class TxLedger {
public:
    double keepSeconds = 86400.0;            // an id is remembered this long
    static constexpr std::size_t kMaxIds = 200000;

    struct Begin {
        Refusal refusal = Refusal::Ok;       // Ok (new), DuplicateTx (same content: `answer` is the first answer), TxConflict
        std::string answer;
    };
    // `content`: the request's canonical content (subject, kind, amounts, parties). Only its hash is kept.
    Begin Start(const std::string& txId, const std::string& subject, const std::string& content, double t) {
        Begin b;
        if (txId.empty() || txId.size() > 128 || !rules_detail::PrintableAscii(txId, 128)) { b.refusal = Refusal::BadRequest; return b; }
        Expire(t);
        const std::string h = Sha256Hex(subject + "\n" + content);
        auto it = ids_.find(txId);
        if (it != ids_.end()) {
            if (it->second.hash == h) { b.refusal = Refusal::DuplicateTx; b.answer = it->second.answer; ++dups_[subject]; }
            else { b.refusal = Refusal::TxConflict; ++conflicts_[subject]; }
            return b;
        }
        while (ids_.size() >= kMaxIds && !order_.empty()) { ids_.erase(order_.front().second); order_.pop_front(); }
        ids_[txId] = Entry{h, std::string(), t, false};
        order_.push_back({t, txId});
        return b;
    }
    // The answer the first request got (returned to retries).
    void Finish(const std::string& txId, const std::string& answer) {
        auto it = ids_.find(txId);
        if (it != ids_.end()) { it->second.answer = answer; it->second.done = true; }
    }
    // A failed transaction may be tried again with the same id.
    void Abort(const std::string& txId) { ids_.erase(txId); }
    std::uint64_t Duplicates(const std::string& subject) const { auto it = dups_.find(subject); return it == dups_.end() ? 0 : it->second; }
    std::uint64_t Conflicts(const std::string& subject) const { auto it = conflicts_.find(subject); return it == conflicts_.end() ? 0 : it->second; }
    std::size_t Size() const { return ids_.size(); }

private:
    struct Entry { std::string hash, answer; double t = 0.0; bool done = false; };
    void Expire(double t) {
        while (!order_.empty() && (order_.front().first < t - keepSeconds || ids_.size() > kMaxIds)) {
            auto it = ids_.find(order_.front().second);
            if (it != ids_.end() && it->second.t == order_.front().first) ids_.erase(it);
            order_.pop_front();
        }
    }
    std::unordered_map<std::string, Entry> ids_;
    std::deque<std::pair<double, std::string>> order_;
    std::unordered_map<std::string, std::uint64_t> dups_, conflicts_;
};

// ---- Currencies and unique items -------------------------------------------------------------------------------
struct AssetRule {
    std::string id;                // [a-z0-9._-]
    bool unique = false;           // items: each item id has exactly one holder
    double maxBalance = 0.0;       // the most one player may hold (0 = any)
    double value = 1.0;            // reference value of one unit (for value-flow and unfair-trade checks)
    // "bot.asset <id> unique=false max=1000000 value=1"
    static bool Parse(const std::string& v, AssetRule& out, std::string* err) {
        auto fail = [&](const std::string& w) { if (err) *err = "bot.asset: " + w; return false; };
        AssetRule a;
        std::string rest;
        bot_detail::TakeId(v, a.id, rest);
        if (!rules_detail::ValidId(a.id)) return fail("an asset id is 1-64 characters of a-z 0-9 . _ -");
        std::vector<std::pair<std::string, std::string>> kv;
        if (!bot_detail::KeyValues(rest, kv)) return fail("settings are key=value");
        for (const auto& [k, val] : kv) {
            double d = 0;
            if (k == "unique") { if (!bot_detail::Flag(val, a.unique)) return fail("unique is true or false"); }
            else if (k == "max") { if (!bot_detail::Num(val, d, 0, 1e15)) return fail("max is a number >= 0"); a.maxBalance = d; }
            else if (k == "value") { if (!bot_detail::Num(val, d, 0, 1e12)) return fail("value is a number >= 0"); a.value = d; }
            else return fail("unknown setting '" + k + "'");
        }
        out = std::move(a);
        return true;
    }
    std::string ToText() const {
        std::string o = id;
        if (unique) o += " unique=true";
        if (maxBalance > 0) o += " max=" + bot_detail::NumText(maxBalance);
        if (value != 1.0) o += " value=" + bot_detail::NumText(value);
        return o;
    }
};

// One value movement between two players (for coordinated-account detection and the admin tools).
struct ValueFlow {
    std::string from, to, asset, item, txId;
    double amount = 0.0, value = 0.0, paid = 0.0;   // paid: the value that went back (a trade); 0 for a gift
    double t = 0.0;
};

class AssetLedger {
public:
    static constexpr std::size_t kMaxFlows = 20000;   // the most recent value movements kept

    void SetRule(const AssetRule& r) {
        for (AssetRule& x : rules_) if (x.id == r.id) { x = r; return; }
        rules_.push_back(r);
    }
    const AssetRule* Find(const std::string& id) const {
        for (const AssetRule& r : rules_) if (r.id == id) return &r;
        return nullptr;
    }
    const std::vector<AssetRule>& Rules() const { return rules_; }

    // The server's own grant (a reward, a purchase with real money, passive income) from a named source.
    Refusal Grant(const std::string& to, const std::string& asset, double amount, const std::string& source, double t) {
        (void)source; (void)t;
        const AssetRule* a = Find(asset);
        if (!a) return Refusal::UnknownAsset;
        if (a->unique || !(amount > 0.0) || !std::isfinite(amount)) return Refusal::BadAmount;
        double& b = bal_[to][asset];
        if (a->maxBalance > 0.0 && b + amount > a->maxBalance) return Refusal::BadAmount;
        b += amount;
        granted_[asset] += amount;
        return Refusal::Ok;
    }
    // The player spends into a sink (a shop, a fee, crafting).
    Refusal Spend(const std::string& from, const std::string& asset, double amount, double t) {
        (void)t;
        const AssetRule* a = Find(asset);
        if (!a) return Refusal::UnknownAsset;
        if (a->unique || !(amount > 0.0) || !std::isfinite(amount)) return Refusal::BadAmount;
        double& b = bal_[from][asset];
        if (b < amount) { ++overdraws_[from]; return Refusal::Overdraw; }
        b -= amount;
        spent_[asset] += amount;
        return Refusal::Ok;
    }
    // A currency moves between players. `paid` is the value the receiver gave back in the same trade (0 = a gift).
    Refusal Transfer(const std::string& from, const std::string& to, const std::string& asset, double amount, double paid,
                     const std::string& txId, double t) {
        const AssetRule* a = Find(asset);
        if (!a) return Refusal::UnknownAsset;
        if (a->unique || !(amount > 0.0) || !std::isfinite(amount) || from == to) return Refusal::BadAmount;
        double& b = bal_[from][asset];
        if (b < amount) { ++overdraws_[from]; return Refusal::Overdraw; }
        double& c = bal_[to][asset];
        if (a->maxBalance > 0.0 && c + amount > a->maxBalance) return Refusal::BadAmount;
        b -= amount;
        c += amount;
        Flow({from, to, asset, std::string(), txId, amount, amount * a->value, paid, t});
        return Refusal::Ok;
    }
    // Unique items: created by the server, moved between players, destroyed into a sink.
    Refusal CreateItem(const std::string& to, const std::string& asset, const std::string& itemId, double t) {
        (void)t;
        const AssetRule* a = Find(asset);
        if (!a) return Refusal::UnknownAsset;
        if (!a->unique || itemId.empty() || itemId.size() > 128) return Refusal::BadAmount;
        if (holder_.count(asset + "\n" + itemId)) { ++dupItems_[to]; return Refusal::ItemHeld; }
        holder_[asset + "\n" + itemId] = to;
        ++itemCount_[to][asset];
        granted_[asset] += 1.0;
        return Refusal::Ok;
    }
    Refusal MoveItem(const std::string& from, const std::string& to, const std::string& asset, const std::string& itemId, double paid,
                     const std::string& txId, double t) {
        const AssetRule* a = Find(asset);
        if (!a) return Refusal::UnknownAsset;
        auto it = holder_.find(asset + "\n" + itemId);
        if (!a->unique || from == to) return Refusal::BadAmount;
        if (it == holder_.end() || it->second != from) { ++dupItems_[from]; return Refusal::ItemMissing; }
        it->second = to;
        --itemCount_[from][asset];
        ++itemCount_[to][asset];
        Flow({from, to, asset, itemId, txId, 1.0, a->value, paid, t});
        return Refusal::Ok;
    }
    Refusal DestroyItem(const std::string& from, const std::string& asset, const std::string& itemId) {
        auto it = holder_.find(asset + "\n" + itemId);
        if (it == holder_.end() || it->second != from) { ++dupItems_[from]; return Refusal::ItemMissing; }
        holder_.erase(it);
        --itemCount_[from][asset];
        spent_[asset] += 1.0;
        return Refusal::Ok;
    }

    double Balance(const std::string& who, const std::string& asset) const {
        const AssetRule* a = Find(asset);
        if (a && a->unique) {
            auto p = itemCount_.find(who);
            if (p == itemCount_.end()) return 0.0;
            auto q = p->second.find(asset);
            return q == p->second.end() ? 0.0 : (double)q->second;
        }
        auto p = bal_.find(who);
        if (p == bal_.end()) return 0.0;
        auto q = p->second.find(asset);
        return q == p->second.end() ? 0.0 : q->second;
    }
    std::string HolderOf(const std::string& asset, const std::string& itemId) const {
        auto it = holder_.find(asset + "\n" + itemId);
        return it == holder_.end() ? std::string() : it->second;
    }
    // A client's claim of its own balance: false (and counted) when it is not what the books say (a client-side edit).
    bool Reconcile(const std::string& who, const std::string& asset, double claimed) {
        const double b = Balance(who, asset);
        if (std::fabs(b - claimed) <= 1e-6 * std::max(1.0, std::fabs(b))) return true;
        ++mismatches_[who];
        return false;
    }
    // The books balance: for every asset, the sum of all holdings equals what was granted minus what was spent. Returns
    // the assets that do not (empty = all good). A server bug or a memory edit on the server breaks this; a client cannot.
    std::vector<std::string> Audit() const {
        std::vector<std::string> bad;
        for (const AssetRule& a : rules_) {
            double held = 0.0;
            if (a.unique) {
                for (const auto& [who, m] : itemCount_) { auto q = m.find(a.id); if (q != m.end()) held += (double)q->second; }
            } else {
                for (const auto& [who, m] : bal_) { auto q = m.find(a.id); if (q != m.end()) held += q->second; }
            }
            const double want = Get(granted_, a.id) - Get(spent_, a.id);
            if (std::fabs(held - want) > 1e-6 * std::max(1.0, std::fabs(want))) bad.push_back(a.id);
        }
        return bad;
    }
    // Counted problems per player (for the economy signal and the evidence).
    std::uint64_t Overdraws(const std::string& who) const { return GetN(overdraws_, who); }
    std::uint64_t ItemProblems(const std::string& who) const { return GetN(dupItems_, who); }
    std::uint64_t Mismatches(const std::string& who) const { return GetN(mismatches_, who); }
    const std::deque<ValueFlow>& Flows() const { return flows_; }

private:
    static double Get(const std::map<std::string, double>& m, const std::string& k) { auto it = m.find(k); return it == m.end() ? 0.0 : it->second; }
    static std::uint64_t GetN(const std::unordered_map<std::string, std::uint64_t>& m, const std::string& k) {
        auto it = m.find(k);
        return it == m.end() ? 0 : it->second;
    }
    void Flow(ValueFlow f) {
        flows_.push_back(std::move(f));
        while (flows_.size() > kMaxFlows) flows_.pop_front();
    }
    std::vector<AssetRule> rules_;
    std::unordered_map<std::string, std::unordered_map<std::string, double>> bal_;
    std::unordered_map<std::string, std::unordered_map<std::string, std::int64_t>> itemCount_;
    std::unordered_map<std::string, std::string> holder_;
    std::map<std::string, double> granted_, spent_;
    std::unordered_map<std::string, std::uint64_t> overdraws_, dupItems_, mismatches_;
    std::deque<ValueFlow> flows_;
};

// ---- Progression ------------------------------------------------------------------------------------------------
struct ProgressRule {
    std::string key;               // [a-z0-9._-]: xp, level, wood ...
    double rate = 0.0;             // the fastest gain per ONLINE second (0 = no rate check)
    double step = 0.0;             // the largest single gain (0 = none)
    double passive = 0.0;          // intended gain per OFFLINE second (idle / offline progression; never botting)
    double offlineCap = 0.0;       // ... for at most this many offline seconds (0 = no cap)
    double tolerance = 0.1;        // a gain may exceed the allowance by this fraction
    // "bot.progress <key> rate=5 step=500 passive=0.2 offlineCap=43200 tolerance=0.1"
    static bool Parse(const std::string& v, ProgressRule& out, std::string* err) {
        auto fail = [&](const std::string& w) { if (err) *err = "bot.progress: " + w; return false; };
        ProgressRule r;
        std::string rest;
        bot_detail::TakeId(v, r.key, rest);
        if (!rules_detail::ValidId(r.key)) return fail("a progress key is 1-64 characters of a-z 0-9 . _ -");
        std::vector<std::pair<std::string, std::string>> kv;
        if (!bot_detail::KeyValues(rest, kv)) return fail("settings are key=value");
        for (const auto& [k, val] : kv) {
            double d = 0;
            if (!bot_detail::Num(val, d, 0, 1e15)) return fail(k + " is a number >= 0");
            if (k == "rate") r.rate = d;
            else if (k == "step") r.step = d;
            else if (k == "passive") r.passive = d;
            else if (k == "offlineCap") r.offlineCap = d;
            else if (k == "tolerance") { if (d > 10) return fail("tolerance is a fraction, at most 10"); r.tolerance = d; }
            else return fail("unknown setting '" + k + "'");
        }
        out = std::move(r);
        return true;
    }
    std::string ToText() const {
        using bot_detail::NumText;
        std::string o = key;
        if (rate > 0) o += " rate=" + NumText(rate);
        if (step > 0) o += " step=" + NumText(step);
        if (passive > 0) o += " passive=" + NumText(passive);
        if (offlineCap > 0) o += " offlineCap=" + NumText(offlineCap);
        if (tolerance != 0.1) o += " tolerance=" + NumText(tolerance);
        return o;
    }
};

// What the server allows a counter to rise by. A player's online time is counted from SessionStart to SessionEnd; between
// sessions the game's passive rate applies. The server applies gains itself (it is authoritative): Gain() says whether a
// gain it is asked to apply (or a client claimed) is possible, and by how much it is over.
class ProgressGuard {
public:
    void SetRule(const ProgressRule& r) {
        for (ProgressRule& x : rules_) if (x.key == r.key) { x = r; return; }
        rules_.push_back(r);
    }
    const ProgressRule* Find(const std::string& key) const {
        for (const ProgressRule& r : rules_) if (r.key == key) return &r;
        return nullptr;
    }
    const std::vector<ProgressRule>& Rules() const { return rules_; }

    void SessionStart(const std::string& who, double t) {
        P& p = players_[who];
        if (p.online) return;
        p.online = true;
        p.since = t;
        if (p.endedAt >= 0.0) p.offlineBank += t - p.endedAt;
    }
    void SessionEnd(const std::string& who, double t) {
        P& p = players_[who];
        if (!p.online) return;
        p.online = false;
        p.endedAt = t;
    }

    struct Check {
        Refusal refusal = Refusal::Ok;
        double allowed = 0.0;     // what the rules allowed at this moment
        double ratio = 0.0;       // gain / allowed (> 1 = over)
    };
    // A gain of `amount` to `key` at `t`. Ok when within the allowance (online rate x online time since the last gain,
    // plus passive x offline time, plus tolerance, capped per step). Not Ok: the server should refuse it.
    Check Gain(const std::string& who, const std::string& key, double amount, double t) {
        Check c;
        const ProgressRule* r = Find(key);
        if (!r) return c;   // no rule: nothing to check
        P& p = players_[who];
        Ctr& k = p.ctr[key];
        if (!k.init) { k.init = true; k.last = p.online ? p.since : t; k.bank = r->rate * 5.0; }   // a few seconds' worth to start with
        const double online = p.online ? std::max(0.0, t - std::max(k.last, p.since)) : 0.0;
        double offline = p.offlineBank;
        if (r->offlineCap > 0.0) offline = std::min(offline, r->offlineCap);
        double allow = k.bank + online * r->rate + offline * r->passive;
        if (r->rate <= 0.0 && r->passive <= 0.0) allow = 1e300;   // only a step limit
        c.allowed = allow * (1.0 + r->tolerance);
        c.ratio = c.allowed > 0.0 ? amount / c.allowed : (amount > 0.0 ? 1e9 : 0.0);
        // The step limit is for what is earned while playing; offline income comes as one claim on return.
        const double stepMax = r->step * (1.0 + r->tolerance) + offline * r->passive;
        if (!(amount >= 0.0) || !std::isfinite(amount) || (r->step > 0.0 && amount > stepMax) || amount > c.allowed) {
            c.refusal = Refusal::ImpossibleProgress;
            if (r->step > 0.0 && amount > stepMax) c.ratio = std::max(c.ratio, amount / std::max(r->step, stepMax));
            ++p.impossible;
            p.worst = std::max(p.worst, c.ratio);
            return c;
        }
        // Spend the allowance: online time first, then the offline bank.
        double left = amount;
        const double fromBank = std::min(left, k.bank);
        k.bank -= fromBank; left -= fromBank;
        const double fromOnline = std::min(left, online * r->rate);
        left -= fromOnline;
        if (left > 0.0 && r->passive > 0.0) p.offlineBank = std::max(0.0, p.offlineBank - left / r->passive);
        k.last = t;
        // Unused online allowance carries over for a minute (a burst after a quiet minute is fine).
        k.bank = std::min(k.bank + std::max(0.0, online * r->rate - fromOnline), r->rate * 60.0);
        return c;
    }
    std::uint64_t Impossible(const std::string& who) const { auto it = players_.find(who); return it == players_.end() ? 0 : it->second.impossible; }
    double Worst(const std::string& who) const { auto it = players_.find(who); return it == players_.end() ? 0.0 : it->second.worst; }

private:
    struct Ctr { bool init = false; double last = 0.0, bank = 0.0; };
    struct P {
        bool online = false;
        double since = 0.0, endedAt = -1.0, offlineBank = 0.0, worst = 0.0;
        std::uint64_t impossible = 0;
        std::unordered_map<std::string, Ctr> ctr;
    };
    std::vector<ProgressRule> rules_;
    std::unordered_map<std::string, P> players_;
};

} // namespace okayac
