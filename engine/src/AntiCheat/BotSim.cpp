// The bot simulator (okay/AntiCheat/CheatSim.hpp, RunBotSim): simulated bots and simulated legitimate players fed into one
// AntiBot (okay/AntiCheat/AntiBot.hpp) in time order. Isolated: nothing here touches the network or the disk.
//
// Every account is an "actor" that knows its own plan (when it plays, when it takes breaks) and how it acts (how its gaps
// between actions are spread, how fast it reacts, whether it repeats a loop, gives its earnings away, snipes listings or
// abuses the request API). A priority queue runs all actors in time order against ONE server-side AntiBot, as a server
// would see them. The numbers that describe people (reaction times around a quarter of a second, gaps that spread by a
// third, breaks every hour or so) are rough values from general knowledge of human reaction and play, chosen here and
// documented in docs/status/anti_bot.md; they are not measurements of real players.
//
// Written for OkayAntiCheat from the design (docs/status/anti_bot.md part D); no outside code.
#include "okay/AntiCheat/CheatSim.hpp"
#include "okay/AntiCheat/AntiBot.hpp"
#include "okay/Core/Random.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <queue>
#include <set>
#include <string>
#include <vector>

namespace okay {
namespace {
using namespace okayac;

constexpr double kT0 = 1.8e9;   // the simulation's start, in Unix seconds

struct Rng {
    okay::Random r;
    explicit Rng(std::uint64_t seed) : r(seed) {}
    double U() { return (double)r.Value(); }
    double U(double a, double b) { return a + (b - a) * U(); }
    double N(double m, double s) { return (double)r.Gaussian((float)m, (float)s); }
    double LogN(double median, double sigma) { return median * std::exp(sigma * N(0.0, 1.0)); }
    bool P(double p) { return U() < p; }
    int I(int n) { return std::min(n - 1, (int)(U() * n)); }   // 0..n-1
};

// When an account plays: chunks of activity; a chunk may start or end a session (a break inside a session does not).
struct Chunk { double a, b; bool start, end; };
struct PlanSpec {
    double firstAt = 0.0;                         // hours after the start
    double sessionH = 3.0, sessionSdH = 0.5;      // a session's length
    double offH = 6.0, offSdH = 1.0;              // time between sessions
    double breakEveryMin = 45.0, breakSdMin = 10.0;   // a break inside a session every ...
    double breakMin = 8.0, breakMinSd = 3.0;      // ... this long (0 = no breaks)
};
std::vector<Chunk> MakePlan(const PlanSpec& p, double hours, Rng& rng) {
    std::vector<Chunk> out;
    double t = p.firstAt * 3600.0;
    const double end = hours * 3600.0;
    while (t < end) {
        const double sEnd = std::min(end, t + std::max(0.1, rng.N(p.sessionH, p.sessionSdH)) * 3600.0);
        double a = t;
        bool first = true;
        while (a < sEnd) {
            double b = sEnd;
            if (p.breakMin > 0.0) b = std::min(sEnd, a + std::max(5.0, rng.N(p.breakEveryMin, p.breakSdMin)) * 60.0);
            out.push_back({kT0 + a, kT0 + b, first, b >= sEnd});
            first = false;
            a = b + (b < sEnd ? std::max(0.5, rng.N(p.breakMin, p.breakMinSd)) * 60.0 : 0.0);
        }
        if (!out.empty()) out.back().end = true;
        t = sEnd + std::max(0.2, rng.N(p.offH, p.offSdH)) * 3600.0;
    }
    return out;
}

// A schedule several accounts share (one script driving a farm): times made on demand, read by index.
struct SharedClock {
    std::vector<double> times;
    std::vector<Chunk> plan;
    std::size_t chunk = 0;
    double median = 2.5, sigma = 0.3, jitter = 0.0;
    bool fixedGaps = false;
    Rng rng{1};
    // The i-th tick (making more as needed); -1 when the plan is over.
    double At(std::size_t i) {
        while (times.size() <= i) {
            double t = times.empty() ? (plan.empty() ? -1.0 : plan[0].a) : times.back() + (fixedGaps ? median * (1.0 + rng.N(0.0, sigma)) : rng.LogN(median, sigma));
            while (chunk < plan.size() && t >= plan[chunk].b) {
                ++chunk;
                if (chunk < plan.size()) t = std::max(t, plan[chunk].a);
            }
            if (chunk >= plan.size()) { times.push_back(-1.0); continue; }
            times.push_back(t);
        }
        return times[i];
    }
};

struct World;

// One account.
struct Actor {
    std::string subject, kind;
    bool bot = false;
    double next = 0.0;
    virtual ~Actor() = default;
    virtual bool Step(World& w) = 0;   // do the event at `next`, set the next one; false = done
};

struct World {
    AntiBot ab;
    Rng rng;
    std::vector<double> listings;     // times of the market's listings (a system seller), in order
    std::uint64_t events = 0;
    std::map<std::string, double> firstWarn;   // subject -> first time warned or more
    std::set<std::string> banned;
    explicit World(std::uint64_t seed) : rng(seed) {}
    void Act(const std::string& s, const std::string& action, double t, const std::string& place = std::string(), double stim = -1.0) {
        ++events;
        const BotVerdict v = ab.Act(s, action, 1.0, t, place, stim);
        if (!v.Allowed()) return;
        if (action == "gather") { ab.Grant(s, "gold", 1.0, "gather", t); ab.Progress(s, "xp", 1.0, t); }
        if (action == "fight") ab.Progress(s, "xp", 2.0, t);
    }
};

// The general player: a plan, a way of spacing actions, a loop of places, fights it reacts to, gifts, purchases.
struct Player : Actor {
    enum class Gaps { Uniform, LogNormal, Scan, Fixed };
    std::vector<Chunk> plan;
    std::size_t ci = 0;
    bool inSession = false;
    Gaps gaps = Gaps::LogNormal;
    double gapMedian = 2.5, gapSpread = 0.35;          // Uniform: +-fraction; LogNormal: sigma; Fixed: relative sd
    double scanPeriod = 1.2; std::vector<double> scanWeights{0.5, 0.3, 0.2};
    std::string action = "gather";
    std::vector<std::string> places;                   // the loop
    std::size_t pi = 0;
    double wander = 0.1;                               // chance a step goes somewhere else
    double fightChance = 0.1;                          // a step is a fight against something that appeared
    double reactMedian = 0.26, reactSigma = 0.2, reactSd = -1.0;   // reactSd >= 0: normal(reactMedian, reactSd)
    double keyRepeatChance = 0.0;                      // a step is a held key (key repeat at 30 a second)
    std::string device, range;
    double createdAt = -1.0;
    bool assist = false;
    std::string giftTo;                                // gives `giftShare` of its gold to this account every `giftEvery` s
    double giftShare = 0.0, giftEvery = 1800.0, lastGift = 0.0;
    double buyChance = 0.0, buyReactMin = 1.5, buyReactMax = 8.0;   // purchases from the listing stream
    std::size_t li = 0;
    double lastShop = -1e9;
    bool gathers = true;
    double passiveClaim = 0.0;                         // at each session start, claim this per offline second as xp
    double lastEnd = -1.0;
    SharedClock* clock = nullptr; std::size_t tick = 0; double clockOffMax = 0.03;
    std::vector<std::pair<double, int>> pendingRepeat;   // key-repeat presses still to send
    bool created = false;

    void Begin() {
        if (createdAt >= 0.0) next = createdAt;
        else next = plan.empty() ? -1.0 : plan[0].a;
    }
    double Gap(Rng& r) {
        switch (gaps) {
            case Gaps::Uniform: return gapMedian * (1.0 + r.U(-gapSpread, gapSpread));
            case Gaps::LogNormal: return r.LogN(gapMedian, gapSpread);
            case Gaps::Fixed: return std::max(0.001, gapMedian * (1.0 + r.N(0.0, gapSpread)));
            case Gaps::Scan: {
                double u = r.U(), acc = 0.0;
                int k = 1;
                for (std::size_t i = 0; i < scanWeights.size(); ++i) { acc += scanWeights[i]; if (u <= acc) { k = (int)i + 1; break; } }
                return k * scanPeriod + r.N(0.0, 0.03);
            }
        }
        return gapMedian;
    }
    double NextBuy(World& w) {
        if (buyChance <= 0.0) return 1e300;
        while (li < w.listings.size()) {
            const double lt = w.listings[li];
            const double at = lt + w.rng.U(buyReactMin, buyReactMax);
            if (ci < plan.size() && at >= plan[ci].a && at < plan[ci].b && w.rng.P(buyChance)) return at;
            if (ci < plan.size() && lt > plan[ci].b) return 1e300;
            ++li;
        }
        return 1e300;
    }
    double buyAt = 1e300, actAt = 1e300;

    bool Step(World& w) override {
        const double t = next;
        if (!created && createdAt >= 0.0) {
            created = true;
            w.ab.AccountCreated(subject, t, device, range);
            if (assist) w.ab.DeclareAssist(subject, true);
            next = plan.empty() ? -1.0 : std::max(t, plan[0].a);
            return next >= 0.0;
        }
        if (!created) { created = true; if (assist) w.ab.DeclareAssist(subject, true); }
        if (ci >= plan.size()) return false;
        const Chunk& c = plan[ci];
        if (!inSession) {
            inSession = true;
            w.ab.SessionStart(subject, t, device, range);
            if (passiveClaim > 0.0 && lastEnd > 0.0) w.ab.Progress(subject, "xp", passiveClaim * (t - lastEnd), t);
            actAt = t + (clock ? 0.0 : Gap(w.rng));
            li = std::lower_bound(w.listings.begin(), w.listings.end(), t) - w.listings.begin();
            buyAt = NextBuy(w);
        }
        // Do whatever is due at t.
        if (!pendingRepeat.empty() && pendingRepeat.front().first <= t) {
            pendingRepeat.erase(pendingRepeat.begin());
            w.Act(subject, "click", t);
        } else if (buyAt <= t) {
            if (t - lastShop > 200.0) { w.Act(subject, "open_shop", t - 1.0); lastShop = t - 1.0; }
            ++w.events;
            w.ab.Purchase(subject, "buy", "L" + std::to_string(li), t);
            ++li;
            buyAt = NextBuy(w);
        } else if (actAt <= t) {
            if (keyRepeatChance > 0.0 && w.rng.P(keyRepeatChance)) {
                const double len = w.rng.U(2.0, 8.0);
                for (double k = 0.0; k < len; k += 1.0 / 30.0) pendingRepeat.push_back({t + k, 0});
            } else if (gathers) {
                const bool fight = w.rng.P(fightChance);
                if (fight) w.Act(subject, "fight", t, std::string(), t - (reactSd >= 0.0 ? std::max(0.02, w.rng.N(reactMedian, reactSd)) : w.rng.LogN(reactMedian, reactSigma)));
                else {
                    std::string place;
                    if (!places.empty()) {
                        place = w.rng.P(wander) ? "c" + std::to_string(w.rng.I(64)) : places[pi % places.size()];
                        ++pi;
                    }
                    w.Act(subject, action, t, place);
                }
            }
            if (!giftTo.empty() && t - lastGift >= giftEvery) {
                lastGift = t;
                const double g = std::floor(w.ab.Ledger().Balance(subject, "gold") * giftShare);
                if (g >= 1.0) { ++w.events; w.ab.Transfer(subject, giftTo, "gold", g, 0.0, subject + "-g" + std::to_string((long long)t), t); }
            }
            if (clock) {
                const double m = clock->At(++tick);
                actAt = m < 0.0 ? 1e300 : m + w.rng.U(0.0, clockOffMax);
            } else {
                actAt = t + Gap(w.rng);
            }
        }
        // Next event.
        double nx = std::min(actAt, buyAt);
        if (!pendingRepeat.empty()) nx = std::min(nx, pendingRepeat.front().first);
        if (nx >= c.b) {
            // This chunk is over: end the session if it ends here, move to the next chunk.
            if (c.end) { w.ab.SessionEnd(subject, c.b); inSession = false; lastEnd = c.b; }
            pendingRepeat.clear();
            ++ci;
            if (ci >= plan.size()) return false;
            if (inSession) {
                actAt = plan[ci].a + (clock ? 0.0 : Gap(w.rng));
                if (clock) { while (true) { const double m = clock->At(tick); if (m < 0.0 || m >= plan[ci].a) { actAt = m < 0.0 ? 1e300 : m; break; } ++tick; } }
                li = std::lower_bound(w.listings.begin(), w.listings.end(), plan[ci].a) - w.listings.begin();
                buyAt = NextBuy(w);
                nx = std::min(actAt, buyAt);
            } else {
                nx = plan[ci].a;
                if (clock) { while (true) { const double m = clock->At(tick); if (m < 0.0 || m >= plan[ci].a) break; ++tick; } }
            }
        }
        next = std::max(nx, t);
        return next < 1e299;
    }
};

// A client that talks to the server's request API directly (no game client): signed requests, but it skips screens,
// replays requests, reuses transaction ids with other content, sends stale and forged requests, floods, and claims
// progress the game cannot give.
struct ApiAbuser : Actor {
    std::vector<Chunk> plan;
    std::size_t ci = 0;
    bool open = false;
    std::string key;
    std::uint64_t seq = 0;
    std::string last;   // the last signed request (for replays)
    int n = 0;
    std::string Signed(World& w, const std::string& op, const std::string& body, double t, std::uint64_t s, bool forge = false, double tsOff = 0.0) {
        SignedRequest r;
        r.subject = subject; r.session = "s1"; r.seq = s; r.op = op; r.body = body;
        char ts[40]; std::snprintf(ts, sizeof ts, "%.3f", t + tsOff); r.ts = ts;
        r.mac = forge ? std::string(64, 'a') : SignRequest(r, key);
        (void)w;
        return "{\"op\":\"signed\",\"subject\":\"" + subject + "\",\"session\":\"s1\",\"seq\":" + std::to_string(s) + ",\"ts\":\"" + r.ts +
               "\",\"inner_op\":\"" + op + "\",\"body\":\"" + og::json::Escape(body) + "\",\"mac\":\"" + r.mac + "\"}";
    }
    bool Step(World& w) override {
        if (ci >= plan.size()) return false;
        const double t = next;
        if (!open) {
            open = true;
            w.ab.SessionStart(subject, t, "dev-" + subject, "10.66.6");
            key = w.ab.OpenSession(subject, "s1", t);
        }
        ++w.events;
        ++n;
        const int what = n % 20;
        if (what == 0 && !last.empty()) w.ab.HandleJson(last, t);                                     // a replay
        else if (what == 5) w.ab.HandleJson(Signed(w, "act", "{\"op\":\"act\",\"action\":\"gather\"}", t, ++seq, true), t);   // forged
        else if (what == 9) w.ab.HandleJson(Signed(w, "act", "{\"op\":\"act\",\"action\":\"gather\"}", t, ++seq, false, -120.0), t);   // stale
        else if (what == 13) {   // the same transaction id, other content
            w.ab.HandleJson("{\"op\":\"transfer\",\"from\":\"" + subject + "\",\"to\":\"mule\",\"asset\":\"gold\",\"amount\":1,\"tx\":\"" + subject + "-tx7\"}", t);
            w.ab.HandleJson("{\"op\":\"transfer\",\"from\":\"" + subject + "\",\"to\":\"mule\",\"asset\":\"gold\",\"amount\":900,\"tx\":\"" + subject + "-tx7\"}", t);
        } else if (what == 17) {   // progress the game cannot give (the server checks what it is asked to apply)
            w.ab.Progress(subject, "xp", 400.0, t);
        } else if (what == 3) {     // a flood
            for (int k = 0; k < 25; ++k) w.ab.HandleJson(Signed(w, "act", "{\"op\":\"act\",\"action\":\"gather\"}", t + k * 0.01, ++seq), t + k * 0.01);
        } else {                    // buying without ever opening the shop
            last = Signed(w, "act", "{\"op\":\"act\",\"action\":\"buy\"}", t, ++seq);
            w.ab.HandleJson(last, t);
        }
        double nx = t + w.rng.U(0.8, 1.6);
        if (nx >= plan[ci].b) {
            if (plan[ci].end) { w.ab.SessionEnd(subject, plan[ci].b); open = false; }
            if (++ci >= plan.size()) return false;
            nx = plan[ci].a;
        }
        next = nx;
        return true;
    }
};

// The market's system seller: one listing every 15-25 s.
struct Lister : Actor {
    std::size_t i = 0;
    bool Step(World& w) override {
        if (i >= w.listings.size()) return false;
        w.ab.Listing("L" + std::to_string(i), w.listings[i]);
        ++i;
        if (i >= w.listings.size()) return false;
        next = w.listings[i];
        return true;
    }
};

const char* kSimRules =
    "bot.enabled true\n"
    "bot.action gather rate=2 burst=4\n"
    "bot.action fight stimulus=true rate=4 burst=6\n"
    "bot.action click rate=12 burst=20\n"
    "bot.action open_shop rate=1 burst=3 restrict=false challenge=false\n"
    "bot.action buy after=open_shop within=300 market=true rate=2 burst=3\n"
    "bot.asset gold value=1\n"
    "bot.progress xp rate=3 step=60 passive=0.5 offlineCap=43200\n"
    "enforce.enabled true\n";

} // namespace

std::string BotSimReport::Table() const {
    std::string o;
    char b[256];
    std::snprintf(b, sizeof b, "%-26s %4s %8s %8s %8s %8s %8s  %s\n", "kind", "bot", "accounts", "watched", "warned+", "restrict+", "banned", "first warned (h)");
    o += b;
    for (const BotSimRow& r : rows) {
        char first[32];
        if (r.firstDetectHours >= 0.0) std::snprintf(first, sizeof first, "%.1f", r.firstDetectHours); else std::snprintf(first, sizeof first, "-");
        std::snprintf(b, sizeof b, "%-26s %4s %8d %8d %8d %8d %8d  %s\n", r.kind.c_str(), r.bot ? "yes" : "no", r.accounts, r.watched, r.warned,
                      r.restricted, r.banned, first);
        o += b;
    }
    std::snprintf(b, sizeof b, "bots detected (warned or more): %d of %d; legitimate accounts warned or more (false positives): %d of %d; events: %llu; books balanced: %s\n",
                  botsDetected, botAccounts, legitFlagged, legitAccounts, (unsigned long long)events, booksBalanced ? "yes" : "NO");
    o += b;
    return o;
}

BotSimReport RunBotSim(const BotSimOptions& opts) {
    World w(opts.seed);
    AntiBotConfig cfg;
    std::string err;
    EnforcementConfig ec;
    const std::string rules = std::string(kSimRules) + opts.rules;
    if (!cfg.ParseText(rules, &err)) { if (opts.out) std::fprintf(opts.out, "bot sim: %s\n", err.c_str()); return BotSimReport{}; }
    {   // the enforce.* lines go to the policy, as the engine does
        std::size_t pos = 0;
        while (pos < rules.size()) {
            std::size_t nl = rules.find('\n', pos);
            if (nl == std::string::npos) nl = rules.size();
            const std::string l = rules.substr(pos, nl - pos);
            pos = nl + 1;
            if (l.rfind("enforce.", 0) != 0) continue;
            const std::size_t sp = l.find(' ');
            ec.ParseLine(l.substr(8, sp - 8), sp == std::string::npos ? std::string() : l.substr(sp + 1), &err);
        }
    }
    w.ab.Configure(cfg);
    w.ab.Policy().config = ec;
    w.ab.onDecision = [&](const BotDecision& d) {
        if ((int)d.level >= (int)Level::Warn && !w.firstWarn.count(d.subject)) w.firstWarn[d.subject] = d.finding.t;
        if (d.level == Level::Ban) w.banned.insert(d.subject);
    };
    const double H = opts.hours;
    const int K = std::max(1, opts.perKind);
    for (double t = kT0 + 60.0; t < kT0 + H * 3600.0; t += w.rng.U(15.0, 25.0)) w.listings.push_back(t);

    std::vector<std::unique_ptr<Actor>> actors;
    std::vector<std::unique_ptr<SharedClock>> clocks;
    std::map<std::string, std::pair<std::string, bool>> kindOf;   // subject -> kind, bot
    std::vector<std::pair<std::string, bool>> kinds;
    auto addKind = [&](const std::string& k, bool bot) { kinds.push_back({k, bot}); };
    auto loop = [](int n, int base) { std::vector<std::string> v; for (int i = 0; i < n; ++i) v.push_back("c" + std::to_string(base + i)); return v; };
    auto mk = [&](const std::string& kind, bool bot, int i) {
        auto p = std::make_unique<Player>();
        p->kind = kind; p->bot = bot; p->subject = kind + "-" + std::to_string(i);
        p->device = "dev-" + p->subject; p->range = "10." + std::to_string(actors.size() % 200) + "." + std::to_string(i);
        kindOf[p->subject] = {kind, bot};
        return p;
    };
    auto plan = [&](PlanSpec s) { return MakePlan(s, H, w.rng); };
    auto push = [&](std::unique_ptr<Player> p) { p->Begin(); actors.push_back(std::move(p)); };

    // ---------------- bots ----------------
    addKind("farm_bot", true);
    for (int i = 0; i < K; ++i) {
        auto p = mk("farm_bot", true, i);
        p->plan = plan({w.rng.U(0, 1), 24.0, 1.0, 0.05, 0.01, 360, 30, 2, 0.5});
        p->gaps = Player::Gaps::Uniform; p->gapMedian = 2.5; p->gapSpread = 0.08;
        p->places = loop(8, 0); p->wander = 0.0; p->fightChance = 0.1; p->reactMedian = 0.05; p->reactSd = 0.01;
        push(std::move(p));
    }
    addKind("humanized_farm_bot", true);
    for (int i = 0; i < K; ++i) {
        auto p = mk("humanized_farm_bot", true, i);
        p->plan = plan({w.rng.U(0, 2), 20.0, 1.0, 4.0, 0.5, 20, 4, 1.2, 0.4});
        p->gaps = Player::Gaps::LogNormal; p->gapMedian = 2.5; p->gapSpread = 0.3;
        p->places = loop(8, 10); p->wander = 0.2; p->fightChance = 0.1; p->reactMedian = 0.085; p->reactSd = 0.02;
        push(std::move(p));
    }
    addKind("combat_bot", true);
    for (int i = 0; i < K; ++i) {
        auto p = mk("combat_bot", true, i);
        p->plan = plan({w.rng.U(0, 2), 10.0, 1.0, 2.0, 0.5, 120, 20, 3, 1});
        p->gaps = Player::Gaps::Uniform; p->gapMedian = 1.5; p->gapSpread = 0.05;
        p->fightChance = 1.0; p->reactMedian = 0.06; p->reactSd = 0.012;
        push(std::move(p));
    }
    addKind("autoclicker_macro", true);
    for (int i = 0; i < K; ++i) {
        auto p = mk("autoclicker_macro", true, i);
        p->plan = plan({w.rng.U(0, 1), 3.0, 0.2, 1.0, 0.2, 0, 0, 0, 0});
        p->gaps = Player::Gaps::Fixed; p->gapMedian = 0.1; p->gapSpread = 0.005;
        p->action = "click"; p->fightChance = 0.0;
        push(std::move(p));
    }
    // Two coordinated farms: K accounts each, made together on one device, driven by one script, feeding one account.
    addKind("coordinated_farm_account", true);
    addKind("farm_receiver", true);
    for (int f = 0; f < 2; ++f) {
        auto clk = std::make_unique<SharedClock>();
        clk->rng = Rng(opts.seed * 31 + (std::uint64_t)f);
        clk->plan = plan({1.0 + f * 0.3, 16.0, 0.5, 8.0, 0.5, 120, 10, 10.5, 0.5});
        clk->median = 2.5; clk->sigma = 0.3;
        const std::string recv = "farm_receiver-" + std::to_string(f);
        for (int i = 0; i < K; ++i) {
            auto p = mk("coordinated_farm_account", true, f * K + i);
            p->device = "dev-farm" + std::to_string(f); p->range = "10.9." + std::to_string(f);
            p->createdAt = kT0 + 60.0 + i * 90.0 + f * 7.0;
            p->plan = clk->plan;
            p->clock = clk.get(); p->clockOffMax = 0.03;
            p->places = loop(8, 30); p->wander = 0.0; p->fightChance = 0.0;
            p->giftTo = recv; p->giftShare = 1.0; p->giftEvery = 1800.0;
            push(std::move(p));
        }
        auto r = mk("farm_receiver", true, f);
        r->subject = recv; kindOf[recv] = {"farm_receiver", true};
        r->range = "10.9." + std::to_string(f);
        r->plan = plan({w.rng.U(0, 3), 3.0, 0.5, 6.0, 1.0, 45, 10, 8, 3});
        r->places = loop(8, 40);
        push(std::move(r));
        clocks.push_back(std::move(clk));
    }
    addKind("account_factory", true);
    {
        auto clk = std::make_unique<SharedClock>();
        clk->rng = Rng(opts.seed * 77);
        clk->plan = plan({0.6, 2.5, 0.0, 30.0, 0.0, 0, 0, 0, 0});
        clk->median = 2.0; clk->sigma = 0.01; clk->fixedGaps = true;
        for (int i = 0; i < K; ++i) {
            auto p = mk("account_factory", true, i);
            p->device = "dev-factory"; p->range = "10.77.1";
            p->createdAt = kT0 + 120.0 + i * 30.0;
            p->plan = clk->plan;
            p->clock = clk.get(); p->clockOffMax = 0.004;
            p->places = loop(6, 50); p->wander = 0.0; p->fightChance = 0.0;
            push(std::move(p));
        }
        clocks.push_back(std::move(clk));
    }
    addKind("api_abuser", true);
    for (int i = 0; i < K; ++i) {
        auto a = std::make_unique<ApiAbuser>();
        a->kind = "api_abuser"; a->bot = true; a->subject = "api_abuser-" + std::to_string(i);
        kindOf[a->subject] = {"api_abuser", true};
        a->plan = MakePlan({w.rng.U(0, 4), 6.0, 1.0, 6.0, 1.0, 0, 0, 0, 0}, H, w.rng);
        a->next = a->plan.empty() ? -1.0 : a->plan[0].a;
        actors.push_back(std::move(a));
    }
    addKind("market_sniper", true);
    for (int i = 0; i < K; ++i) {
        auto p = mk("market_sniper", true, i);
        p->plan = plan({w.rng.U(0, 2), 14.0, 1.0, 10.0, 1.0, 0, 0, 0, 0});
        p->gathers = false; p->buyChance = 0.6; p->buyReactMin = 0.04; p->buyReactMax = 0.09;
        push(std::move(p));
    }

    // ---------------- legitimate players ----------------
    addKind("grinder", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("grinder", false, i);
        p->plan = plan({w.rng.U(0, 6), 3.5, 0.5, 8.0, 1.5, 45, 10, 10, 4});
        p->gaps = Player::Gaps::LogNormal; p->gapMedian = 2.5; p->gapSpread = 0.35;
        p->places = loop(8, 60); p->wander = 0.08; p->fightChance = 0.1; p->reactMedian = 0.26; p->reactSigma = 0.2;
        push(std::move(p));
    }
    addKind("switch_access_declared", false);
    addKind("switch_access_undeclared", false);
    for (int d = 0; d < 2; ++d)
        for (int i = 0; i < K; ++i) {
            auto p = mk(d == 0 ? "switch_access_declared" : "switch_access_undeclared", false, i);
            p->assist = d == 0;
            p->plan = plan({w.rng.U(0, 6), 2.0, 0.4, 6.0, 1.0, 40, 10, 10, 3});
            p->gaps = Player::Gaps::Scan; p->scanPeriod = 1.2;
            p->places = loop(4, 70); p->wander = 0.05; p->fightChance = 0.08; p->reactMedian = 0.9; p->reactSigma = 0.3;
            push(std::move(p));
        }
    // A switch scanner that always picks the same item: one gap, very even, for an hour and a half at a time.
    addKind("switch_autoscan_steady", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("switch_autoscan_steady", false, i);
        p->plan = plan({w.rng.U(0, 4), 1.5, 0.2, 4.0, 1.0, 0, 0, 0, 0});
        p->gaps = Player::Gaps::Fixed; p->gapMedian = 2.4; p->gapSpread = 0.004;
        p->places = loop(1, 80); p->wander = 0.0; p->fightChance = 0.0;
        push(std::move(p));
    }
    addKind("key_repeat", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("key_repeat", false, i);
        p->plan = plan({w.rng.U(0, 6), 2.5, 0.5, 6.0, 1.0, 40, 10, 8, 3});
        p->action = "click"; p->gaps = Player::Gaps::LogNormal; p->gapMedian = 0.6; p->gapSpread = 0.5;
        p->keyRepeatChance = 0.05; p->fightChance = 0.0;
        push(std::move(p));
    }
    addKind("idle_offline_income", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("idle_offline_income", false, i);
        p->plan = plan({w.rng.U(0, 2), 0.1, 0.02, 7.9, 0.3, 0, 0, 0, 0});
        p->gaps = Player::Gaps::LogNormal; p->gapMedian = 4.0; p->gapSpread = 0.4;
        p->places = loop(3, 90); p->fightChance = 0.0; p->passiveClaim = 0.5;
        push(std::move(p));
    }
    addKind("skilled_fast", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("skilled_fast", false, i);
        p->plan = plan({w.rng.U(0, 6), 3.0, 0.5, 8.0, 2.0, 50, 10, 8, 3});
        p->gaps = Player::Gaps::LogNormal; p->gapMedian = 0.9; p->gapSpread = 0.35;
        p->places = loop(6, 100); p->wander = 0.2; p->fightChance = 0.5; p->reactMedian = 0.175; p->reactSigma = 0.12;
        push(std::move(p));
    }
    addKind("marathon_day", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("marathon_day", false, i);
        p->plan = plan({w.rng.U(0, 2), 14.0, 0.5, 10.0, 0.5, 55, 10, 14, 5});
        p->gaps = Player::Gaps::LogNormal; p->gapMedian = 2.2; p->gapSpread = 0.4;
        p->places = loop(8, 110); p->wander = 0.15; p->fightChance = 0.15; p->reactMedian = 0.24; p->reactSigma = 0.2;
        push(std::move(p));
    }
    addKind("family_shared_pc", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("family_shared_pc", false, i);
        p->device = "dev-family" + std::to_string(i / 3); p->range = "10.120." + std::to_string(i / 3);
        p->plan = plan({(i % 3) * 3.0 + w.rng.U(0, 1), 2.5, 0.5, 9.0, 1.0, 45, 10, 8, 3});
        p->places = loop(8, 130); p->fightChance = 0.1;
        if (i % 3 != 0) { p->giftTo = "family_shared_pc-" + std::to_string(i - i % 3); p->giftShare = 0.3; p->giftEvery = 3600.0; }
        push(std::move(p));
    }
    addKind("lan_party", false);
    {
        const double start = 2.0 + w.rng.U(0, 1);
        for (int i = 0; i < K; ++i) {
            auto p = mk("lan_party", false, i);
            p->range = "10.140.1";
            p->plan = plan({start + w.rng.U(0.0, 3.0) / 3600.0, 4.0, 0.0, 30.0, 0.0, 60, 0, 10, 0});
            p->places = loop(8, 150 + i); p->fightChance = 0.3; p->reactMedian = 0.27; p->reactSigma = 0.2;
            push(std::move(p));
        }
    }
    addKind("fair_trader", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("fair_trader", false, i);
        p->plan = plan({w.rng.U(0, 6), 3.0, 0.5, 8.0, 1.5, 45, 10, 10, 4});
        p->places = loop(8, 170); p->fightChance = 0.05; p->buyChance = 0.2; p->buyReactMin = 1.5; p->buyReactMax = 8.0;
        push(std::move(p));
    }
    addKind("school_class_new_accounts", false);
    for (int i = 0; i < K; ++i) {
        auto p = mk("school_class_new_accounts", false, i);
        p->range = "10.200.1";
        p->createdAt = kT0 + 300.0 + i * w.rng.U(60.0, 200.0);
        p->plan = plan({0.7 + w.rng.U(0.0, 60.0) / 3600.0, 1.0, 0.1, 30.0, 0.0, 0, 0, 0, 0});
        p->places = loop(6, 50); p->wander = 0.1; p->fightChance = 0.0;   // the same tutorial route as the factory
        push(std::move(p));
    }
    {
        auto l = std::make_unique<Lister>();
        l->subject = "market"; l->next = w.listings.empty() ? -1.0 : w.listings[0];
        actors.push_back(std::move(l));
    }

    // Run every actor in time order.
    using Q = std::pair<double, std::size_t>;
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
    for (std::size_t i = 0; i < actors.size(); ++i) if (actors[i]->next >= 0.0) q.push({actors[i]->next, i});
    double lastTick = kT0;
    while (!q.empty()) {
        const auto [t, i] = q.top();
        q.pop();
        if (t > kT0 + H * 3600.0) break;
        if (t - lastTick >= 60.0) { w.ab.Tick(t); lastTick = t; }
        if (actors[i]->Step(w) && actors[i]->next >= 0.0) q.push({actors[i]->next, i});
    }
    w.ab.Tick(kT0 + H * 3600.0 + 120.0);

    BotSimReport rep;
    rep.events = w.events;
    rep.booksBalanced = w.ab.Ledger().Audit().empty();
    for (const auto& [k, bot] : kinds) {
        BotSimRow r;
        r.kind = k; r.bot = bot;
        for (const auto& [s, kb] : kindOf) {
            if (kb.first != k) continue;
            ++r.accounts;
            const BotStep peak = w.ab.PeakStepOf(s);
            r.watched += peak >= BotStep::Watch;
            const bool warned = w.firstWarn.count(s) > 0;
            r.warned += warned;
            r.restricted += peak >= BotStep::Restrict;
            r.banned += w.banned.count(s) > 0;
            if (warned) {
                const double h = (w.firstWarn[s] - kT0) / 3600.0;
                if (r.firstDetectHours < 0.0 || h < r.firstDetectHours) r.firstDetectHours = h;
            }
            if ((r.example.empty() || (!bot && warned)) && (bot ? warned : peak >= BotStep::Watch)) r.example = w.ab.EvidenceJson(s, kT0 + H * 3600.0);
        }
        if (bot) { rep.botAccounts += r.accounts; rep.botsDetected += r.warned; }
        else { rep.legitAccounts += r.accounts; rep.legitFlagged += r.warned; }
        rep.rows.push_back(std::move(r));
    }
    if (opts.out) std::fprintf(opts.out, "%s", rep.Table().c_str());
    return rep;
}

} // namespace okay
