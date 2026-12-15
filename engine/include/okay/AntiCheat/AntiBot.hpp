#pragma once
// ---------------------------------------------------------------------------
// AntiBot.hpp : anti-bot protection inside OkayAntiCheat (owner request 2026-12-14; tracker docs/status/anti_bot.md).
//
// One object per game server. It puts together:
//   * the server-side checks of ActionGuard.hpp: registered actions (cooldowns, adaptive rate limits, flows), signed
//     direct requests with replay prevention, transactions with idempotency keys, currency and item books that must
//     balance, and progression limits that allow the game's own passive and offline income;
//   * the behavioural profiles, account links and risk score of BotSignals.hpp;
//   * a ladder of measures, each needing more evidence than the one before:
//       watch (logged only) -> warn (the player is told) -> throttle (slower rate limits) -> challenge (a verification
//       question; actions wait for the answer) -> restrict (listed actions refused for a while; a review case opens) ->
//       ban (a temporary ban through EnforcementPolicy: at most 24 hours, queued for review; permanent bans are people's)
//     Protections no setting can switch off: one weak family of signals never goes past watch; one family, even strong,
//     never past restrict; a ban needs two families with a strong signal, or three families; a declared accessibility
//     tool makes timing, repetition and rate-limit signals count for nothing (bot.assistFactor); client reports are
//     evidence only; the game's developers (enforce.devMode) are only watched; a passed challenge holds the player at
//     throttle for a while unless a strong signal says otherwise.
//   * EnforcementPolicy (Enforcement.hpp) for warnings and bans: each active family is a finding "bot.<family>" from the
//     server, and the level done is the LOWER of the ladder's and the policy's (so a game's enforce.* settings, the
//     devtool cap, repeats, cooldowns and the two-rule ban rule all still apply). The game's own policy can be shared
//     (UsePolicy; the engine's NetworkManager does), else AntiBot keeps one.
//   * ReviewQueue (Enforcement.hpp): restrictions and bans open a case with the full evidence; a reviewer decides, the
//     player can appeal, a dismissed case lifts every measure.
//
// It needs no client-side anti-cheat: everything above is what the server saw. A game made outside OkayEngine uses it
// through the C SDK (okay_anticheat.h) or the JSON contract (HandleJson; docs/online/okay_anticheat.md section 13), which
// any HTTP server can carry.
//
// Time is passed in (seconds; one origin for one AntiBot; the engine uses Unix time). No I/O, no threads (the caller
// serialises calls). Engine-independent. Written for OkayAntiCheat from the design; no outside code.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "ActionGuard.hpp"
#include "BotSignals.hpp"
#include "Enforcement.hpp"

namespace okayac {

enum class BotStep : std::uint8_t { None, Watch, Warn, Throttle, Challenge, Restrict, Ban };
inline const char* BotStepName(BotStep s) {
    static const char* n[] = {"none", "watch", "warn", "throttle", "challenge", "restrict", "ban"};
    return (std::size_t)s < sizeof(n) / sizeof(n[0]) ? n[(int)s] : "none";
}

// Per-game settings: the ".okayac" lines "bot.<key> <value>".
struct AntiBotConfig {
    bool enabled = false;
    std::vector<ActionRule> actions;
    std::vector<AssetRule> assets;
    std::vector<ProgressRule> progress;
    SignalSettings signals;
    RiskWeights weights;
    // The ladder (risk 0..100).
    double watchAt = 20.0, warnAt = 35.0, throttleAt = 50.0, challengeAt = 65.0, restrictAt = 80.0, banAt = 92.0;
    double releaseRatio = 0.6;       // a step is left when risk < its threshold x this
    double throttleFactor = 0.5;     // rate limits refill at this fraction while throttled
    double restrictHours = 2.0;      // how long a restriction lasts
    double assistFactor = 0.0;       // what timing / repeat / rate signals count for with a declared accessibility tool
    double challengeGrace = 600.0;   // after a passed challenge, held at throttle at most for this long (unless strong)
    double evaluateEvery = 30.0;     // seconds between two evaluations of one player
    double maxSkew = 30.0;           // signed requests: allowed clock difference

    bool ParseLine(const std::string& key, const std::string& value, std::string* err) {
        auto fail = [&](const std::string& w) { if (err) *err = "bot." + key + ": " + w; return false; };
        double d = 0;
        if (key == "enabled") {
            if (!bot_detail::Flag(value, enabled)) return fail("true or false");
        } else if (key == "action") {
            ActionRule r;
            if (!ActionRule::Parse(value, r, err)) return false;
            Replace(actions, r, [&](const ActionRule& x) { return x.id == r.id; });
        } else if (key == "asset") {
            AssetRule r;
            if (!AssetRule::Parse(value, r, err)) return false;
            Replace(assets, r, [&](const AssetRule& x) { return x.id == r.id; });
        } else if (key == "progress") {
            ProgressRule r;
            if (!ProgressRule::Parse(value, r, err)) return false;
            Replace(progress, r, [&](const ProgressRule& x) { return x.key == r.key; });
        } else if (key.rfind("weight.", 0) == 0) {
            return weights.ParseLine(key.substr(7), value, err);
        } else if (double* p = Ladder(key)) {
            if (!rules_detail::ParseNumber(value, d, 0.0, 100.0)) return fail("a risk from 0 to 100");
            *p = d;
        } else if (key == "releaseRatio" || key == "throttleFactor" || key == "assistFactor") {
            if (!rules_detail::ParseNumber(value, d, 0.0, 1.0)) return fail("a number from 0 to 1");
            (key == "releaseRatio" ? releaseRatio : key == "throttleFactor" ? throttleFactor : assistFactor) = d;
        } else if (key == "restrictHours") {
            if (!rules_detail::ParseNumber(value, d, 0.0, 24.0 * 30)) return fail("hours from 0 to 720");
            restrictHours = d;
        } else if (key == "challengeGrace" || key == "evaluateEvery" || key == "maxSkew") {
            if (!rules_detail::ParseNumber(value, d, 0.0, 86400.0)) return fail("seconds from 0 to 86400");
            (key == "challengeGrace" ? challengeGrace : key == "evaluateEvery" ? evaluateEvery : maxSkew) = d;
        } else {
            return signals.ParseLine(key, value, err);
        }
        return true;
    }
    // Every "bot.*" line of an .okayac text ("key value" per line, '#' comments; other keys are ignored).
    bool ParseText(const std::string& text, std::string* err) {
        std::size_t pos = 0;
        int line = 0;
        while (pos <= text.size()) {
            std::size_t nl = text.find('\n', pos);
            if (nl == std::string::npos) nl = text.size();
            std::string l = og::Trim(text.substr(pos, nl - pos));
            pos = nl + 1;
            ++line;
            if (l.empty() || l[0] == '#' || l.rfind("bot.", 0) != 0) continue;
            const std::size_t sp = l.find_first_of(" \t");
            const std::string k = l.substr(4, sp == std::string::npos ? std::string::npos : sp - 4);
            const std::string v = sp == std::string::npos ? std::string() : og::Trim(l.substr(sp + 1));
            std::string e;
            if (!ParseLine(k, v, &e)) { if (err) *err = "line " + std::to_string(line) + ": " + e; return false; }
        }
        return true;
    }
    // The lines that differ from the defaults (without the "bot." prefix: "enabled true", "action dig rate=2 burst=4").
    std::vector<std::string> Lines() const {
        std::vector<std::string> o;
        const AntiBotConfig d;
        if (enabled) o.push_back("enabled true");
        for (const auto& a : actions) o.push_back("action " + a.ToText());
        for (const auto& a : assets) o.push_back("asset " + a.ToText());
        for (const auto& p : progress) o.push_back("progress " + p.ToText());
        for (int f = 0; f < kFamilies; ++f)
            if (weights.w[f] != d.weights.w[f]) o.push_back(std::string("weight.") + FamilyName((Family)f) + " " + bot_detail::NumText(weights.w[f]));
        const char* lad[] = {"watchAt", "warnAt", "throttleAt", "challengeAt", "restrictAt", "banAt"};
        for (const char* k : lad)
            if (*LadderC(k) != *d.LadderC(k)) o.push_back(std::string(k) + " " + bot_detail::NumText(*LadderC(k)));
        auto num = [&](const char* k, double v, double dv) { if (v != dv) o.push_back(std::string(k) + " " + bot_detail::NumText(v)); };
        num("releaseRatio", releaseRatio, d.releaseRatio);
        num("throttleFactor", throttleFactor, d.throttleFactor);
        num("restrictHours", restrictHours, d.restrictHours);
        num("assistFactor", assistFactor, d.assistFactor);
        num("challengeGrace", challengeGrace, d.challengeGrace);
        num("evaluateEvery", evaluateEvery, d.evaluateEvery);
        num("maxSkew", maxSkew, d.maxSkew);
        return o;
    }

private:
    double* Ladder(const std::string& k) { return const_cast<double*>(LadderC(k)); }
    const double* LadderC(const std::string& k) const {
        if (k == "watchAt") return &watchAt;
        if (k == "warnAt") return &warnAt;
        if (k == "throttleAt") return &throttleAt;
        if (k == "challengeAt") return &challengeAt;
        if (k == "restrictAt") return &restrictAt;
        if (k == "banAt") return &banAt;
        return nullptr;
    }
    template <class T, class P> static void Replace(std::vector<T>& v, const T& x, P same) {
        for (T& y : v) if (same(y)) { y = x; return; }
        v.push_back(x);
    }
};

// What Act and the other checks answer.
struct BotVerdict {
    Refusal refusal = Refusal::Ok;
    BotStep step = BotStep::None;
    double risk = 0.0;
    bool Allowed() const { return refusal == Refusal::Ok; }
};

// One decision the host carries out (warn the player, ban) and records (the evidence log). AntiBot already applied its
// own measures (throttle, challenge, restriction).
struct BotDecision {
    std::string subject;
    BotStep step = BotStep::None;     // the ladder's step
    Level level = Level::Log;         // what the host does: the lower of the step and the policy's decision
    RuleFinding finding;              // the finding given to the policy ("bot.<family>")
    Decision decision;                // the policy's answer
    double risk = 0.0;
    std::string evidence;             // the JSON evidence record (EvidenceJson)
    std::uint64_t caseId = 0;         // the review case (0 = none)
};

class AntiBot {
public:
    static constexpr std::size_t kMaxPlayers = 50000;

    std::function<void(const BotDecision&)> onDecision;                                   // warn / ban / record
    std::function<void(const std::string& subject, const std::string& text)> onChallenge;   // show this to the player
    std::function<void(const std::string& subject)> onLifted;                             // a review lifted the measures

    AntiBot() { reviews_.onLifted = [this](const ReviewCase& c) { Lift(c.subject); if (onLifted) onLifted(c.subject); }; }
    AntiBot(const AntiBot&) = delete;
    AntiBot& operator=(const AntiBot&) = delete;

    // Apply settings (actions, assets and progress rules are registered; profiles are kept).
    void Configure(const AntiBotConfig& c) {
        config_ = c;
        for (const auto& a : c.actions) gate_.SetRule(a);
        for (const auto& a : c.assets) ledger_.SetRule(a);
        for (const auto& p : c.progress) progress_.SetRule(p);
        requests_.maxSkew = c.maxSkew;
    }
    const AntiBotConfig& Config() const { return config_; }
    // Code can register more at any time (the same as a "bot.action" / "bot.asset" / "bot.progress" line).
    void RegisterAction(const ActionRule& r) { gate_.SetRule(r); Upsert(config_.actions, r, [&](const ActionRule& x) { return x.id == r.id; }); }
    void RegisterAsset(const AssetRule& r) { ledger_.SetRule(r); Upsert(config_.assets, r, [&](const AssetRule& x) { return x.id == r.id; }); }
    void RegisterProgress(const ProgressRule& r) { progress_.SetRule(r); Upsert(config_.progress, r, [&](const ProgressRule& x) { return x.key == r.key; }); }
    void SetEnabled(bool on) { config_.enabled = on; }
    bool Enabled() const { return config_.enabled; }

    // Share the game's enforcement policy (it must outlive this AntiBot); nullptr = AntiBot's own.
    void UsePolicy(EnforcementPolicy* p) { external_ = p; }
    EnforcementPolicy& Policy() { return external_ ? *external_ : own_; }
    ReviewQueue& Reviews() { return reviews_; }
    RequestGuard& Requests() { return requests_; }
    AssetLedger& Ledger() { return ledger_; }
    TxLedger& Transactions() { return tx_; }
    ProgressGuard& Progression() { return progress_; }
    ActionGate& Gate() { return gate_; }

    // ---- who ----
    void SessionStart(const std::string& subject, double t, const std::string& device = std::string(), const std::string& range = std::string()) {
        if (!bot_detail::Subject(subject)) return;
        P(subject, t);
        progress_.SessionStart(subject, t);
        links_.Seen(subject, device, range);
        links_.SessionStart(subject, t, config_.signals.sessionAlign, config_.signals.sessionAlignMin);
        for (const auto& o : links_.SameDevice(subject)) links_.AddCandidate(subject, o);
    }
    void SessionEnd(const std::string& subject, double t) {
        if (!bot_detail::Subject(subject)) return;
        progress_.SessionEnd(subject, t);
        links_.SessionEnd(subject, t, config_.signals.sessionAlign, config_.signals.sessionAlignMin);
    }
    void AccountCreated(const std::string& subject, double t, const std::string& device, const std::string& range) {
        if (!bot_detail::Subject(subject)) return;
        P(subject, t);
        links_.Created(subject, device, range, t, config_.signals.burstWindow);
        const std::set<std::string> burst = links_.BurstOf(subject, config_.signals.burstWindow);
        for (const auto& s : burst) {
            Player& q = P(s, t);
            q.burst = std::max(q.burst, (int)burst.size());
            if (s != subject) links_.AddCandidate(subject, s);
        }
    }
    // The player says it uses an accessibility tool (a switch scanner, key repeat, an input remapper).
    void DeclareAssist(const std::string& subject, bool on) { if (bot_detail::Subject(subject)) P(subject, -1).profile.SetAssist(on); }

    // ---- actions ----
    // May `subject` do `action` now? Records it in the profile either way. `place`: a coarse position cell ("" = none);
    // `stimulusT` >= 0: when the game showed what this answers (an enemy, a listing, a resource).
    BotVerdict Act(const std::string& subject, const std::string& action, double amount, double t,
                   const std::string& place = std::string(), double stimulusT = -1.0) {
        BotVerdict v;
        if (!config_.enabled) return v;
        if (!bot_detail::Subject(subject)) { v.refusal = Refusal::BadRequest; return v; }
        Player& p = P(subject, t);
        const ActionRule* r = gate_.Find(action);
        if (!r) v.refusal = Refusal::UnknownAction;
        else if (r->restrictable && Restricted(p, t)) v.refusal = Refusal::Restricted;
        else if (r->challenge && p.challengePending) v.refusal = Refusal::ChallengePending;
        else v.refusal = gate_.Check(subject, action, amount, t, p.step >= BotStep::Throttle ? config_.throttleFactor : 1.0);
        if (v.refusal == Refusal::Ok) {
            p.profile.NoteAction(action, t, place, stimulusT);
            if (r && r->market && stimulusT >= 0.0) p.profile.NoteMarket(t - stimulusT);
        } else {
            p.profile.NoteRefusal(v.refusal, t);
        }
        MaybeEvaluate(subject, p, t);
        v.step = p.step;
        v.risk = p.risk;
        return v;
    }

    // ---- signed direct requests ----
    std::string OpenSession(const std::string& subject, const std::string& session, double t) {
        if (!bot_detail::Subject(subject)) return std::string();
        P(subject, t);
        return requests_.OpenSession(subject, session, t);
    }
    Refusal CheckRequest(const SignedRequest& r, double now) {
        const Refusal x = requests_.Check(r, now);
        if (x != Refusal::Ok && bot_detail::Subject(r.subject)) {
            Player& p = P(r.subject, now);
            p.profile.NoteRefusal(x, now);
            MaybeEvaluate(r.subject, p, now);
        }
        return x;
    }

    // ---- the books (each with an optional transaction id: the same id again is answered once) ----
    Refusal Grant(const std::string& to, const std::string& asset, double amount, const std::string& source, double t) {
        const Refusal r = ledger_.Grant(to, asset, amount, source, t);
        if (r == Refusal::Ok) if (const AssetRule* a = ledger_.Find(asset)) P(to, t).earned += amount * a->value;
        return r;
    }
    Refusal Spend(const std::string& from, const std::string& asset, double amount, double t) {
        const Refusal r = ledger_.Spend(from, asset, amount, t);
        Note(from, r, t);
        return r;
    }
    Refusal Transfer(const std::string& from, const std::string& to, const std::string& asset, double amount, double paid,
                     const std::string& txId, double t) {
        const Refusal r = ledger_.Transfer(from, to, asset, amount, paid, txId, t);
        if (r == Refusal::Ok) if (const AssetRule* a = ledger_.Find(asset)) Gift(from, to, amount * a->value, paid, t);
        Note(from, r, t);
        return r;
    }
    Refusal CreateItem(const std::string& to, const std::string& asset, const std::string& item, double t) {
        const Refusal r = ledger_.CreateItem(to, asset, item, t);
        if (r == Refusal::Ok) { if (const AssetRule* a = ledger_.Find(asset)) P(to, t).earned += a->value; }
        else Note(to, r, t);
        return r;
    }
    Refusal MoveItem(const std::string& from, const std::string& to, const std::string& asset, const std::string& item, double paid,
                     const std::string& txId, double t) {
        const Refusal r = ledger_.MoveItem(from, to, asset, item, paid, txId, t);
        if (r == Refusal::Ok) if (const AssetRule* a = ledger_.Find(asset)) Gift(from, to, a->value, paid, t);
        Note(from, r, t);
        return r;
    }
    Refusal DestroyItem(const std::string& from, const std::string& asset, const std::string& item, double t) {
        const Refusal r = ledger_.DestroyItem(from, asset, item);
        Note(from, r, t);
        return r;
    }
    // A client's claim about its own balance; a mismatch is counted (economy, weak).
    bool Reconcile(const std::string& who, const std::string& asset, double claimed, double t) {
        const bool ok = ledger_.Reconcile(who, asset, claimed);
        if (!ok) { Player& p = P(who, t); ++p.mismatch; MaybeEvaluate(who, p, t); }
        return ok;
    }
    // Idempotent transactions: Start before applying, Finish with the answer. DuplicateTx: give back `answer` unchanged.
    TxLedger::Begin StartTx(const std::string& txId, const std::string& subject, const std::string& content, double t) {
        TxLedger::Begin b = tx_.Start(txId, subject, content, t);
        if (b.refusal == Refusal::TxConflict || b.refusal == Refusal::BadRequest) Note(subject, b.refusal, t);
        return b;
    }
    void FinishTx(const std::string& txId, const std::string& answer) { tx_.Finish(txId, answer); }
    void AbortTx(const std::string& txId) { tx_.Abort(txId); }

    // ---- progression ----
    ProgressGuard::Check Progress(const std::string& subject, const std::string& key, double amount, double t) {
        ProgressGuard::Check c = progress_.Gain(subject, key, amount, t);
        if (c.refusal != Refusal::Ok) Note(subject, c.refusal, t);
        return c;
    }

    // ---- market ----
    // A listing appears (an item for sale, a property, an auction lot); a purchase or bid on it measures the reaction.
    void Listing(const std::string& id, double t) {
        listings_[id] = t;
        if (listings_.size() > 100000) listings_.erase(listings_.begin());
    }
    double ListingTime(const std::string& id) const { auto it = listings_.find(id); return it == listings_.end() ? -1.0 : it->second; }
    // A purchase of (or bid on) a listing through a registered market action. Returns what Act answered.
    BotVerdict Purchase(const std::string& subject, const std::string& action, const std::string& listingId, double t) {
        return Act(subject, action, 1.0, t, std::string(), ListingTime(listingId));
    }

    // ---- evidence from elsewhere ----
    // What the player's own game reported (synthetic input, a browser under automation). Evidence only.
    void ClientReport(const std::string& subject, const std::string& what, double t) {
        if (!bot_detail::Subject(subject)) return;
        Player& p = P(subject, t);
        p.profile.NoteClient(og::CleanText(what, 48, false));
        MaybeEvaluate(subject, p, t);
    }
    // A suspicious event the game itself detected (its own rule): a signal in `family` with `score` 0..1. Kept an hour.
    void Report(const std::string& subject, Family family, double score, bool strong, const std::string& detail, double t) {
        if (!bot_detail::Subject(subject) || family == Family::Count) return;
        Player& p = P(subject, t);
        Signal s;
        s.id = std::string("bot.") + FamilyName(family) + ".game";
        s.family = family;
        s.score = bot_detail::Clamp01(score);
        s.strong = strong && family != Family::Client;
        s.value = score;
        s.samples = 1;
        s.detail = "reported by the game: " + og::CleanText(detail, 200, false);
        p.reports.push_back({t, s});
        while (p.reports.size() > 32 || (!p.reports.empty() && p.reports.front().first < t - 3600.0)) p.reports.pop_front();
        MaybeEvaluate(subject, p, t);
    }

    // ---- challenges ----
    // The player's answer to the pending challenge. True = passed (actions go again).
    bool AnswerChallenge(const std::string& subject, const std::string& answer, double t) {
        auto it = players_.find(subject);
        if (it == players_.end() || !it->second.challengePending) return false;
        Player& p = it->second;
        std::string a;
        for (char c : answer) if (c >= '0' && c <= '9') a += c;
        if (!a.empty() && a == p.challengeCode) {
            p.challengePending = false;
            p.challengePassed = t;
            p.challengeCode.clear();
            p.timeline.push_back({t, p.step, p.risk, "challenge passed"});
            return true;
        }
        if (++p.challengeFails >= 3) {   // three wrong answers: a new question (a script guessing gets nowhere)
            p.challengeFails = 0;
            NewChallenge(subject, p, t);
        }
        return false;
    }
    std::string ChallengeText(const std::string& subject) const {
        auto it = players_.find(subject);
        return it == players_.end() || !it->second.challengePending ? std::string() : it->second.challengeText;
    }

    // ---- evaluation ----
    // Evaluate every player due for it (MaybeEvaluate does this on each action; call Tick for players who went quiet).
    void Tick(double t) {
        for (auto& [s, p] : players_) if (t >= p.nextEval && p.lastSeen >= p.lastEval) Evaluate(s, p, t);
    }
    // Evaluate one player now and apply the ladder.
    RiskResult EvaluateNow(const std::string& subject, double t) {
        auto it = players_.find(subject);
        if (it == players_.end()) return RiskResult{};
        return Evaluate(subject, it->second, t);
    }
    // The signals of one player now (no ladder applied).
    std::vector<Signal> Signals(const std::string& subject, double t) {
        auto it = players_.find(subject);
        return it == players_.end() ? std::vector<Signal>() : Gather(subject, it->second, t);
    }
    BotStep StepOf(const std::string& subject) const { auto it = players_.find(subject); return it == players_.end() ? BotStep::None : it->second.step; }
    BotStep PeakStepOf(const std::string& subject) const { auto it = players_.find(subject); return it == players_.end() ? BotStep::None : it->second.peak; }
    double RiskOf(const std::string& subject) const { auto it = players_.find(subject); return it == players_.end() ? 0.0 : it->second.risk; }
    bool IsRestricted(const std::string& subject, double t) const { auto it = players_.find(subject); return it != players_.end() && Restricted(it->second, t); }
    std::size_t Players() const { return players_.size(); }
    std::vector<std::string> Subjects() const { std::vector<std::string> v; for (const auto& kv : players_) v.push_back(kv.first); return v; }

    // Lift every measure (a dismissed case, an accepted appeal, an admin's decision). The profile stays.
    void Lift(const std::string& subject) {
        auto it = players_.find(subject);
        if (it == players_.end()) return;
        Player& p = it->second;
        p.timeline.push_back({p.lastSeen, BotStep::None, p.risk, "lifted by review"});
        p.step = BotStep::None;
        p.restrictUntil = 0.0;
        p.challengePending = false;
        p.liftedAt = p.lastSeen;
        p.liftedRisk = p.risk;
    }

    // The evidence record of one player (JSON object, at most ReviewQueue::kMaxEvidence bytes): risk, step, every signal
    // that scored, the protections that applied, links to other accounts, recent value movements, the timeline of steps
    // and the measures in force. For the review case, the evidence log and the admin tools.
    std::string EvidenceJson(const std::string& subject, double t) {
        auto it = players_.find(subject);
        if (it == players_.end()) return "{}";
        Player& p = it->second;
        const std::vector<Signal> sig = Gather(subject, p, t);
        const RiskResult rr = CombineRisk(sig, config_.weights, p.profile.Assist(), config_.assistFactor);
        auto J = [](const std::string& s) { return "\"" + og::json::Escape(s) + "\""; };
        auto N = [](double v) { return BehaviourProfile::Fixed(v, 3); };
        std::string o = "{\"v\":1,\"subject\":" + J(subject) + ",\"t\":" + N(t) + ",\"risk\":" + N(rr.risk) + ",\"step\":" + J(BotStepName(p.step)) +
                        ",\"families\":" + std::to_string(rr.activeFamilies) + ",\"strong\":" + (rr.strong ? "true" : "false") +
                        ",\"assist\":" + (p.profile.Assist() ? "true" : "false") + ",\"actions\":" + std::to_string(p.profile.Actions()) + ",\"signals\":[";
        bool first = true;
        for (int f = 0; f < kFamilies; ++f) {
            const Signal& s = rr.best[f];
            if (s.score <= 0.0) continue;
            o += std::string(first ? "" : ",") + "{\"id\":" + J(s.id) + ",\"family\":" + J(FamilyName(s.family)) + ",\"score\":" + N(s.score) +
                 ",\"strong\":" + (s.strong ? "true" : "false") + ",\"value\":" + N(s.value) + ",\"threshold\":" + N(s.threshold) +
                 ",\"samples\":" + std::to_string(s.samples) + ",\"detail\":" + J(s.detail) + "}";
            first = false;
        }
        o += "],\"notes\":[";
        std::vector<std::string> notes = rr.notes;
        for (const auto& n : p.notes) notes.push_back(n);
        for (std::size_t i = 0; i < notes.size() && i < 12; ++i) o += (i ? "," : "") + J(notes[i]);
        o += "],\"links\":{\"device\":" + List(links_.SameDevice(subject)) + ",\"range\":" + List(links_.SameRange(subject)) +
             ",\"burst\":" + std::to_string(p.burst) + ",\"sync\":[";
        first = true;
        for (const auto& [other, fr] : p.syncWith) {
            o += std::string(first ? "" : ",") + "{\"with\":" + J(other) + ",\"fraction\":" + N(fr.first) + ",\"compared\":" + std::to_string(fr.second) + "}";
            first = false;
        }
        o += "],\"feeders\":[";
        first = true;
        for (const auto& [giver, v] : p.giftsIn) {
            o += std::string(first ? "" : ",") + "{\"from\":" + J(giver) + ",\"value\":" + N(v) + "}";
            first = false;
        }
        o += "]},\"transactions\":[";
        int shown = 0;
        const auto& fl = ledger_.Flows();
        for (auto f = fl.rbegin(); f != fl.rend() && shown < 10; ++f) {
            if (f->from != subject && f->to != subject) continue;
            o += std::string(shown ? "," : "") + "{\"t\":" + N(f->t) + ",\"from\":" + J(f->from) + ",\"to\":" + J(f->to) + ",\"asset\":" + J(f->asset) +
                 (f->item.empty() ? std::string() : ",\"item\":" + J(f->item)) + ",\"amount\":" + N(f->amount) + ",\"value\":" + N(f->value) +
                 ",\"paid\":" + N(f->paid) + ",\"tx\":" + J(f->txId) + "}";
            ++shown;
        }
        o += "],\"timeline\":[";
        const std::size_t from = p.timeline.size() > 20 ? p.timeline.size() - 20 : 0;
        for (std::size_t i = from; i < p.timeline.size(); ++i) {
            const Step& s = p.timeline[i];
            o += std::string(i > from ? "," : "") + "{\"t\":" + N(s.t) + ",\"step\":" + J(BotStepName(s.step)) + ",\"risk\":" + N(s.risk) + ",\"what\":" + J(s.what) + "}";
        }
        o += "],\"measures\":{\"throttled\":" + std::string(p.step >= BotStep::Throttle ? "true" : "false") +
             ",\"challenge\":" + (p.challengePending ? "true" : "false") + ",\"restricted_until\":" + N(Restricted(p, t) ? p.restrictUntil : 0.0) + "}}";
        if (o.size() > ReviewQueue::kMaxEvidence) o = "{\"v\":1,\"subject\":" + J(subject) + ",\"risk\":" + N(rr.risk) + ",\"truncated\":true}";
        return o;
    }

    // ---- the JSON contract (docs/online/okay_anticheat.md section 13) ----
    // One request object in, one answer object out. Every answer has "ok"; a refusal has "refusal" (RefusalName), an error
    // "error". `now` is the server's clock; a request may not set its own time. Hostile input is bounded (the reader caps
    // nesting at 16 and the request at kMaxRequest bytes).
    static constexpr std::size_t kMaxRequest = 64 * 1024;
    std::string HandleJson(const std::string& request, double now);

    // Decisions made since the last call (for hosts that poll instead of setting onDecision; at most 1,000 kept).
    std::vector<BotDecision> TakeDecisions() { std::vector<BotDecision> v; v.swap(pending_); return v; }

private:
    struct Step { double t; BotStep step; double risk; std::string what; };
    struct Player {
        BehaviourProfile profile;
        BotStep step = BotStep::None, peak = BotStep::None;
        double risk = 0.0, lastSeen = 0.0, lastEval = -1.0, nextEval = 0.0;
        double restrictUntil = 0.0, challengePassed = -1e18, liftedAt = -1e18, liftedRisk = 0.0;
        bool challengePending = false;
        std::string challengeCode, challengeText;
        int challengeFails = 0, burst = 0;
        std::uint64_t mismatch = 0;
        double earned = 0.0, giftedOut = 0.0;
        std::map<std::string, double> giftsIn, giftsOut;              // one-way value by the other account
        std::map<std::string, std::pair<double, int>> syncWith;       // the last sync check: fraction, compared
        std::deque<std::pair<double, Signal>> reports;                // the game's own suspicious events
        std::deque<Step> timeline;
        std::vector<std::string> notes;
    };

    template <class T, class F> static void Upsert(std::vector<T>& v, const T& x, F same) {
        for (T& y : v) if (same(y)) { y = x; return; }
        v.push_back(x);
    }
    static std::string List(const std::set<std::string>& s) {
        std::string o = "[";
        int n = 0;
        for (const auto& x : s) { if (n == 20) break; o += (n++ ? "," : "") + std::string("\"") + og::json::Escape(x) + "\""; }
        return o + "]";
    }
    Player& P(const std::string& subject, double t) {
        auto it = players_.find(subject);
        if (it == players_.end()) {
            if (players_.size() >= kMaxPlayers) Evict();
            it = players_.emplace(subject, Player()).first;
            it->second.nextEval = t + config_.evaluateEvery;
        }
        if (t >= 0.0) it->second.lastSeen = std::max(it->second.lastSeen, t);
        return it->second;
    }
    void Evict() {
        // The quietest player with no measure in force goes first.
        auto q = players_.end();
        for (auto it = players_.begin(); it != players_.end(); ++it) {
            if (it->second.step >= BotStep::Throttle || it->second.challengePending) continue;
            if (q == players_.end() || it->second.lastSeen < q->second.lastSeen) q = it;
        }
        if (q == players_.end()) q = players_.begin();
        players_.erase(q);
    }
    void Note(const std::string& subject, Refusal r, double t) {
        if (r == Refusal::Ok || !bot_detail::Subject(subject)) return;
        Player& p = P(subject, t);
        p.profile.NoteRefusal(r, t);
        MaybeEvaluate(subject, p, t);
    }
    void Gift(const std::string& from, const std::string& to, double value, double paid, double t) {
        const double gift = value - paid;
        if (!(gift > 0.25 * value) || value <= 0.0) return;   // a fair trade is not a gift
        Player& a = P(from, t);
        Player& b = P(to, t);
        a.giftsOut[to] += gift;
        a.giftedOut += gift;
        b.giftsIn[from] += gift;
        if (b.giftsIn.size() > 512) b.giftsIn.erase(b.giftsIn.begin());
        if (a.giftsOut.size() > 512) a.giftsOut.erase(a.giftsOut.begin());
    }
    static bool Restricted(const Player& p, double t) { return p.step >= BotStep::Restrict || t < p.restrictUntil; }
    void MaybeEvaluate(const std::string& subject, Player& p, double t) { if (t >= p.nextEval) Evaluate(subject, p, t); }

    std::vector<Signal> Gather(const std::string& subject, Player& p, double t) {
        const SignalSettings& s = config_.signals;
        std::vector<Signal> v;
        BehaviourProfile& pr = p.profile;
        v.push_back(pr.Timing(s));
        v.push_back(pr.Reaction(s));
        v.push_back(pr.Repeat(s));
        v.push_back(pr.Endurance(s));
        v.push_back(pr.Rate(s));
        v.push_back(pr.Sustained(s));
        v.push_back(pr.Market(s));
        v.push_back(pr.Client());
        // api
        {
            Signal a{"bot.api.requests", Family::Api};
            const std::uint64_t hard = pr.Refusals(Refusal::BadMac) + pr.Refusals(Refusal::Replay) + pr.Refusals(Refusal::TxConflict);
            const std::uint64_t skips = pr.Refusals(Refusal::FlowSkipped), stale = pr.Refusals(Refusal::Stale);
            const std::uint64_t odd = pr.Refusals(Refusal::UnknownAction) + pr.Refusals(Refusal::BadRequest) + pr.Refusals(Refusal::NoSession);
            if (hard >= (std::uint64_t)s.apiStrongCount) { a.score = 1.0; a.strong = true; }
            else if (hard > 0) a.score = 0.6;
            if (skips >= (std::uint64_t)s.flowSkipStrong) { a.score = 1.0; a.strong = true; }
            else if (skips >= 3) a.score = std::max(a.score, 0.5);
            if (stale >= 5) a.score = std::max(a.score, 0.4);
            if (odd >= 10) a.score = std::max(a.score, 0.5);
            a.value = (double)(hard + skips);
            a.threshold = s.apiStrongCount;
            a.samples = (int)(hard + skips + stale + odd);
            a.detail = std::to_string(pr.Refusals(Refusal::BadMac)) + " bad signatures, " + std::to_string(pr.Refusals(Refusal::Replay)) +
                       " replays, " + std::to_string(pr.Refusals(Refusal::TxConflict)) + " reused transaction ids, " + std::to_string(skips) +
                       " skipped screens, " + std::to_string(stale) + " stale, " + std::to_string(odd) + " unknown or malformed";
            v.push_back(a);
        }
        // economy
        {
            Signal e{"bot.economy.rules", Family::Economy};
            const std::uint64_t imp = pr.Refusals(Refusal::ImpossibleProgress);
            const double worst = progress_.Worst(subject);
            const std::uint64_t items = pr.Refusals(Refusal::ItemHeld) + pr.Refusals(Refusal::ItemMissing);
            const std::uint64_t over = pr.Refusals(Refusal::Overdraw);
            if (imp > 0) { e.score = 0.6; if (imp >= 3 || worst >= s.impossibleStrongRatio) { e.score = 1.0; e.strong = true; } }
            if (items >= 2) { e.score = 1.0; e.strong = true; }
            if (over >= (std::uint64_t)s.overdrawBot) e.score = std::max(e.score, 0.6);
            if (p.mismatch >= 3) e.score = std::max(e.score, 0.5);
            e.value = worst;
            e.threshold = s.impossibleStrongRatio;
            e.samples = (int)(imp + items + over + p.mismatch);
            e.detail = std::to_string(imp) + " impossible progress (worst " + BehaviourProfile::Fixed(worst, 1) + "x the allowance), " +
                       std::to_string(items) + " items not held or already held, " + std::to_string(over) + " overdrawn, " +
                       std::to_string(p.mismatch) + " balance claims that did not match";
            v.push_back(e);
        }
        // sync
        {
            Signal y{"bot.sync.lockstep", Family::Sync};
            y.threshold = s.syncBot;
            int lock = 0, bestN = 0;
            double best = 0.0;
            p.syncWith.clear();
            for (const auto& other : links_.CandidatesOf(subject)) {
                auto ot = players_.find(other);
                if (ot == players_.end()) continue;
                int n = 0;
                const double f = AccountLinks::SyncFraction(p.profile, ot->second.profile, s.syncWindow, n);
                if (n < s.syncMinEvents) continue;
                if (p.syncWith.size() < 16) p.syncWith[other] = {f, n};
                if (f >= s.syncBot) ++lock;
                if (f > best) { best = f; bestN = n; }
            }
            y.score = bot_detail::Ramp(best, s.syncHuman, s.syncBot);
            y.strong = best >= s.syncBot && bestN >= 2 * s.syncMinEvents;
            y.value = best;
            y.samples = bestN;
            y.detail = std::to_string(lock) + " other accounts acting within " + BehaviourProfile::Fixed(s.syncWindow * 1000.0, 0) +
                       " ms of this one; best " + BehaviourProfile::Fixed(best * 100.0, 0) + "% of " + std::to_string(bestN) + " actions";
            v.push_back(y);
        }
        // flow
        {
            Signal f{"bot.flow.funnel", Family::Flow};
            int feeders = 0;
            for (const auto& [giver, val] : p.giftsIn) {
                auto g = players_.find(giver);
                if (g == players_.end()) continue;
                const double earned = std::max(g->second.earned, 1e-9);
                if (val >= s.funnelShare * earned) ++feeders;
            }
            double fedShare = 0.0;
            std::string fedTo;
            for (const auto& [to, val] : p.giftsOut)
                if (p.earned > 0.0 && val / p.earned > fedShare) { fedShare = val / p.earned; fedTo = to; }
            int fedFeeders = 0;
            if (!fedTo.empty()) {
                auto r = players_.find(fedTo);
                if (r != players_.end())
                    for (const auto& [giver, val] : r->second.giftsIn) {
                        auto g = players_.find(giver);
                        if (g != players_.end() && val >= s.funnelShare * std::max(g->second.earned, 1e-9)) ++fedFeeders;
                    }
            }
            // Feeders that this server itself restricted or banned for automation: value taken from a detected bot farm.
            int botFeeders = 0;
            for (const auto& [giver, val] : p.giftsIn) {
                auto g = players_.find(giver);
                if (g != players_.end() && g->second.peak >= BotStep::Restrict && val >= s.funnelShare * std::max(g->second.earned, 1e-9)) ++botFeeders;
            }
            if (botFeeders >= s.funnelGivers) {
                Signal e{"bot.economy.farm_income", Family::Economy};
                e.score = 1.0;
                e.strong = true;
                e.value = botFeeders;
                e.threshold = s.funnelGivers;
                e.samples = botFeeders;
                e.detail = std::to_string(botFeeders) + " accounts restricted or banned for automation passed on most of what they earned to this one";
                v.push_back(e);
            }
            const double asReceiver = bot_detail::Ramp((double)feeders, s.funnelGivers - 1, s.funnelGivers + 1);
            const double asFeeder = fedShare >= s.funnelShare && fedFeeders >= s.funnelGivers ? 0.8 : 0.0;
            f.score = std::max(asReceiver, asFeeder);
            f.value = std::max((double)feeders, (double)fedFeeders);
            f.threshold = s.funnelGivers;
            f.samples = (int)(p.giftsIn.size() + p.giftsOut.size());
            f.detail = std::to_string(feeders) + " accounts passed on most of what they earned to this one; this one passed on " +
                       BehaviourProfile::Fixed(fedShare * 100.0, 0) + "% of its earnings to an account fed by " + std::to_string(fedFeeders);
            v.push_back(f);
        }
        // link
        {
            Signal l{"bot.link.accounts", Family::Link};
            const std::size_t dev = links_.SameDevice(subject).size() + 1;
            const double a = dev >= (std::size_t)s.deviceAccounts ? 0.5 : 0.0;
            const double b = bot_detail::Ramp((double)p.burst, s.burstAccounts - 1, 2.0 * s.burstAccounts);
            l.score = std::max(a, b);
            l.value = std::max((double)dev, (double)p.burst);
            l.threshold = s.burstAccounts;
            l.samples = (int)dev;
            l.detail = std::to_string(dev) + " accounts on this device; made in a burst of " + std::to_string(p.burst);
            v.push_back(l);
        }
        for (const auto& r : p.reports) if (r.first >= t - 3600.0) v.push_back(r.second);
        return v;
    }

    RiskResult Evaluate(const std::string& subject, Player& p, double t) {
        p.lastEval = t;
        p.nextEval = t + config_.evaluateEvery;
        if (!config_.enabled) return RiskResult{};
        const std::vector<Signal> sig = Gather(subject, p, t);
        RiskResult rr = CombineRisk(sig, config_.weights, p.profile.Assist(), config_.assistFactor);
        // After a review lifted the measures, only NEW evidence counts: the risk must rise clearly above what it was.
        if (p.liftedAt > -1e17 && rr.risk <= p.liftedRisk + 10.0) {
            rr.notes.push_back("a reviewer lifted the measures; waiting for new evidence");
            rr.risk = std::min(rr.risk, config_.watchAt);
        }
        p.risk = rr.risk;
        BotStep want = BotStep::None;
        const double th[] = {config_.watchAt, config_.warnAt, config_.throttleAt, config_.challengeAt, config_.restrictAt, config_.banAt};
        for (int i = 0; i < 6; ++i) if (rr.risk >= th[i]) want = (BotStep)(i + 1);
        auto cap = [&](BotStep c, const std::string& why) { if (want > c) { want = c; rr.notes.push_back(why); } };
        if (rr.activeFamilies <= 1 && !rr.strong) cap(BotStep::Watch, "one kind of weak evidence only: watched, nothing done");
        if (rr.activeFamilies <= 1) cap(BotStep::Restrict, "one kind of evidence only: no ban");
        if (!((rr.activeFamilies >= 2 && rr.strong) || rr.activeFamilies >= 3))
            cap(BotStep::Restrict, "a ban needs two kinds of evidence with a strong one, or three kinds");
        if (t - p.challengePassed < config_.challengeGrace && !rr.strong) cap(BotStep::Throttle, "the player passed a challenge recently");
        const EnforcementConfig& ec = Policy().config;
        if (ec.devMode && (ec.devSubjects.count(subject) || (ec.devSubjects.empty() && ec.devModeCoversEveryone)))
            cap(BotStep::Watch, "developer mode: developers are only watched");
        // Hysteresis: a step is only left when the risk is clearly below it.
        if (want < p.step && p.step > BotStep::None) {
            const double hold = th[(int)p.step - 1] * config_.releaseRatio;
            if (rr.risk >= hold && p.step != BotStep::Ban) want = p.step;
        }
        if (p.step == BotStep::Ban && want < BotStep::Ban) want = BotStep::Restrict;   // the ban itself runs out on the ban list
        p.notes = rr.notes;
        const BotStep before = p.step;
        p.step = want;
        if (want > p.peak) p.peak = want;
        if (want != before) {
            p.timeline.push_back({t, want, rr.risk, want > before ? "raised" : "lowered"});
            while (p.timeline.size() > 64) p.timeline.pop_front();
        }
        if (want > before) Apply(subject, p, rr, before, t);
        return rr;
    }

    void NewChallenge(const std::string& subject, Player& p, double t) {
        std::uint8_t r[4];
        mac::Random(r, sizeof r);
        const unsigned n = 1000u + (unsigned)(((std::uint32_t)r[0] << 24 | (std::uint32_t)r[1] << 16 | (std::uint32_t)r[2] << 8 | r[3]) % 9000u);
        p.challengeCode = std::to_string(n);
        // Plain text a screen reader can read; the game may show its own (accessible) question and pass the answer.
        p.challengeText = "Please confirm you are playing: type the number " + p.challengeCode + ".";
        p.challengePending = true;
        p.timeline.push_back({t, p.step, p.risk, "challenge sent"});
        if (onChallenge) onChallenge(subject, p.challengeText);
    }

    void Apply(const std::string& subject, Player& p, const RiskResult& rr, BotStep before, double t) {
        if (p.step >= BotStep::Challenge && before < BotStep::Challenge && p.step < BotStep::Ban) NewChallenge(subject, p, t);
        if (p.step >= BotStep::Restrict && before < BotStep::Restrict) p.restrictUntil = std::max(p.restrictUntil, t + config_.restrictHours * 3600.0);
        if (p.step < BotStep::Warn) return;
        const std::string evidence = EvidenceJson(subject, t);
        const Level wanted = p.step >= BotStep::Ban ? Level::Ban : Level::Warn;
        std::uint64_t caseId = 0;
        bool review = p.step >= BotStep::Restrict;
        std::vector<BotDecision> out;
        for (int f = 0; f < kFamilies; ++f) {
            const Signal& s = rr.best[f];
            if (s.score < 0.5) continue;
            RuleFinding fd;
            fd.subject = subject;
            fd.rule = std::string("bot.") + FamilyName((Family)f);
            fd.source = f == (int)Family::Client ? Source::Client : Source::Server;
            fd.t = t;
            fd.serverConfirmed = fd.source == Source::Server;
            fd.evidence = s.id + " score " + BehaviourProfile::Fixed(s.score, 2) + (s.strong ? " strong" : "") + ": " + s.detail;
            BotDecision d;
            d.subject = subject;
            d.step = p.step;
            d.finding = fd;
            d.decision = Policy().Decide(fd);
            d.level = MinLevel(d.decision.level, wanted);
            d.risk = rr.risk;
            d.evidence = evidence;
            if (d.decision.reviewQueued) review = true;
            out.push_back(std::move(d));
        }
        if (review) {
            Level done = Level::Log;
            for (const auto& d : out) if ((int)d.level > (int)done) done = d.level;
            const std::string what = done == Level::Ban ? "ban" : BotStepName(p.step);
            caseId = reviews_.Add(subject, out.empty() ? std::string("bot.risk") : out.front().finding.rule, what, rr.risk, evidence, t);
        }
        for (auto& d : out) {
            d.caseId = caseId;
            if (onDecision) onDecision(d);
            if (pending_.size() < 1000) pending_.push_back(d);
        }
    }

    AntiBotConfig config_;
    ActionGate gate_;
    RequestGuard requests_;
    TxLedger tx_;
    AssetLedger ledger_;
    ProgressGuard progress_;
    AccountLinks links_;
    EnforcementPolicy own_;
    EnforcementPolicy* external_ = nullptr;
    ReviewQueue reviews_;
    std::unordered_map<std::string, Player> players_;
    std::map<std::string, double> listings_;
    std::vector<BotDecision> pending_;
};

// ---- The JSON contract ------------------------------------------------------------------------------------------------
namespace bot_json {
using V = og::json::Value;
inline std::string S(const V& o, const char* k) { const V* v = o.get(k); return v && v->kind == V::String ? v->str : std::string(); }
inline bool Has(const V& o, const char* k) { return o.get(k) != nullptr; }
inline double D(const V& o, const char* k, double dflt) {
    const V* v = o.get(k);
    double d = 0;
    if (!v || v->kind != V::Number || !rules_detail::ParseNumber(v->str, d, -1e15, 1e15)) return dflt;
    return d;
}
inline bool B(const V& o, const char* k, bool dflt) { const V* v = o.get(k); return v && v->kind == V::Bool ? v->b : dflt; }
inline std::string J(const std::string& s) { return "\"" + og::json::Escape(s) + "\""; }
inline std::string N(double v) { return BehaviourProfile::Fixed(v, 3); }
inline std::string Err(const std::string& w) { return "{\"ok\":false,\"error\":" + J(w) + "}"; }
inline std::string Ref(Refusal r, const std::string& extra = std::string()) {
    return r == Refusal::Ok ? "{\"ok\":true" + extra + "}" : "{\"ok\":false,\"refusal\":" + J(RefusalName(r)) + extra + "}";
}
} // namespace bot_json

inline std::string AntiBot::HandleJson(const std::string& request, double now) {
    using namespace bot_json;
    if (request.size() > kMaxRequest) return Err("the request is larger than 64 KiB");
    V o;
    if (!og::json::Reader(request).Parse(o) || o.kind != V::Object) return Err("the request is not a JSON object");
    const std::string op = S(o, "op");
    const std::string subject = S(o, "subject");
    auto needSubject = [&](const std::string& who) { return bot_detail::Subject(who); };
    // Ledger operations with an optional "tx": the same id and content again returns the first answer.
    auto withTx = [&](const std::string& actor, const std::string& content, const std::function<std::string()>& run) -> std::string {
        const std::string tx = S(o, "tx");
        if (tx.empty()) return run();
        const TxLedger::Begin b = StartTx(tx, actor, op + "\n" + content, now);
        if (b.refusal == Refusal::DuplicateTx) {
            std::string a = b.answer.empty() ? std::string("{\"ok\":true}") : b.answer;
            return a.substr(0, a.size() - 1) + ",\"duplicate\":true}";
        }
        if (b.refusal != Refusal::Ok) return Ref(b.refusal);
        const std::string answer = run();
        if (answer.rfind("{\"ok\":true", 0) == 0) FinishTx(tx, answer);
        else AbortTx(tx);
        return answer;
    };
    auto amountText = [&](const char* k) { return N(D(o, k, 0.0)); };

    if (op == "session_start" || op == "session_end" || op == "account_created" || op == "assist") {
        if (!needSubject(subject)) return Err("subject: an id of 1-128 printable characters, no spaces");
        if (op == "session_start") SessionStart(subject, now, S(o, "device"), S(o, "range"));
        else if (op == "session_end") SessionEnd(subject, now);
        else if (op == "account_created") AccountCreated(subject, now, S(o, "device"), S(o, "range"));
        else DeclareAssist(subject, B(o, "on", true));
        return "{\"ok\":true}";
    }
    if (op == "open_session") {
        const std::string key = OpenSession(subject, S(o, "session"), now);
        return key.empty() ? Err("subject and session: ids of 1-128 printable characters, no spaces") : "{\"ok\":true,\"key\":" + J(key) + "}";
    }
    if (op == "signed") {
        // {"op":"signed","subject","session","seq","ts","inner_op","body","mac"}: body is the inner request's JSON text; its
        // "subject" (if any) must be the signer's. Checked, then answered as if sent directly.
        SignedRequest r;
        r.subject = subject;
        r.session = S(o, "session");
        r.op = S(o, "inner_op");
        r.body = S(o, "body");
        r.ts = S(o, "ts");
        r.mac = S(o, "mac");
        const double seq = D(o, "seq", -1.0);
        if (seq < 0 || seq != std::floor(seq) || seq > 9e15) return Ref(Refusal::BadRequest);
        r.seq = (std::uint64_t)seq;
        const Refusal x = CheckRequest(r, now);
        if (x != Refusal::Ok) return Ref(x);
        V inner;
        if (!og::json::Reader(r.body).Parse(inner) || inner.kind != V::Object || S(inner, "op") != r.op ||
            (Has(inner, "subject") && S(inner, "subject") != r.subject))
            return Ref(Refusal::BadRequest);
        // A player may only ask for what a player may do: never a grant, an item made from nothing, progress, a review.
        static const char* kPlayerOps[] = {"act", "answer", "purchase", "transfer", "item_move", "reconcile", "appeal"};
        bool allowed = false;
        for (const char* k : kPlayerOps) allowed = allowed || r.op == k;
        if (!allowed) return Ref(Refusal::BadRequest);
        // Every party named in the inner request that acts must be the signer (a client signs only for itself).
        for (const char* k : {"from", "buyer", "who"}) if (Has(inner, k) && S(inner, k) != r.subject) return Ref(Refusal::BadRequest);
        std::string body = r.body;
        if (!Has(inner, "subject")) body = "{\"subject\":" + J(r.subject) + "," + r.body.substr(r.body.find('{') + 1);
        return HandleJson(body, now);
    }
    if (op == "act") {
        if (!Enabled()) return "{\"ok\":true,\"step\":\"none\",\"risk\":0}";
        const double stim = Has(o, "stimulus_age") ? now - std::max(0.0, D(o, "stimulus_age", 0.0)) : -1.0;
        const BotVerdict v = Act(subject, S(o, "action"), D(o, "amount", 1.0), now, S(o, "place"), stim);
        std::string extra = ",\"step\":" + J(BotStepName(v.step)) + ",\"risk\":" + N(v.risk);
        const std::string ch = ChallengeText(subject);
        if (!ch.empty()) extra += ",\"challenge\":" + J(ch);
        return Ref(v.refusal, extra);
    }
    if (op == "answer") return AnswerChallenge(subject, S(o, "answer"), now) ? "{\"ok\":true}" : Ref(Refusal::ChallengePending);
    if (op == "grant") return withTx(S(o, "to"), S(o, "to") + "\n" + S(o, "asset") + "\n" + amountText("amount"),
                                     [&] { return Ref(Grant(S(o, "to"), S(o, "asset"), D(o, "amount", 0.0), S(o, "source"), now)); });
    if (op == "spend") return withTx(S(o, "from"), S(o, "from") + "\n" + S(o, "asset") + "\n" + amountText("amount"),
                                     [&] { return Ref(Spend(S(o, "from"), S(o, "asset"), D(o, "amount", 0.0), now)); });
    if (op == "transfer")
        return withTx(S(o, "from"), S(o, "from") + "\n" + S(o, "to") + "\n" + S(o, "asset") + "\n" + amountText("amount") + "\n" + amountText("paid"),
                      [&] { return Ref(Transfer(S(o, "from"), S(o, "to"), S(o, "asset"), D(o, "amount", 0.0), D(o, "paid", 0.0), S(o, "tx"), now)); });
    if (op == "item_create") return withTx(S(o, "to"), S(o, "to") + "\n" + S(o, "asset") + "\n" + S(o, "item"),
                                           [&] { return Ref(CreateItem(S(o, "to"), S(o, "asset"), S(o, "item"), now)); });
    if (op == "item_move")
        return withTx(S(o, "from"), S(o, "from") + "\n" + S(o, "to") + "\n" + S(o, "asset") + "\n" + S(o, "item") + "\n" + amountText("paid"),
                      [&] { return Ref(MoveItem(S(o, "from"), S(o, "to"), S(o, "asset"), S(o, "item"), D(o, "paid", 0.0), S(o, "tx"), now)); });
    if (op == "item_destroy") return withTx(S(o, "from"), S(o, "from") + "\n" + S(o, "asset") + "\n" + S(o, "item"),
                                            [&] { return Ref(DestroyItem(S(o, "from"), S(o, "asset"), S(o, "item"), now)); });
    if (op == "balance") return "{\"ok\":true,\"balance\":" + N(ledger_.Balance(S(o, "who"), S(o, "asset"))) + "}";
    if (op == "reconcile") return Reconcile(S(o, "who"), S(o, "asset"), D(o, "claimed", 0.0), now) ? "{\"ok\":true}" : "{\"ok\":false,\"refusal\":\"mismatch\"}";
    if (op == "audit") {
        std::string bad = "[";
        const auto v = ledger_.Audit();
        for (std::size_t i = 0; i < v.size(); ++i) bad += (i ? "," : "") + J(v[i]);
        return std::string("{\"ok\":") + (v.empty() ? "true" : "false") + ",\"unbalanced\":" + bad + "]}";
    }
    if (op == "progress") {
        if (!needSubject(subject)) return Err("subject: an id of 1-128 printable characters, no spaces");
        const ProgressGuard::Check c = Progress(subject, S(o, "key"), D(o, "amount", 0.0), now);
        return Ref(c.refusal, ",\"allowed\":" + N(c.allowed));
    }
    if (op == "listing") { if (S(o, "id").empty()) return Err("id: the listing"); Listing(S(o, "id"), now); return "{\"ok\":true}"; }
    if (op == "purchase") {
        const BotVerdict v = Purchase(S(o, "buyer").empty() ? subject : S(o, "buyer"), S(o, "action"), S(o, "id"), now);
        return Ref(v.refusal, ",\"step\":" + J(BotStepName(v.step)));
    }
    if (op == "client_report") { ClientReport(subject, S(o, "what"), now); return "{\"ok\":true}"; }
    if (op == "event") {
        Family f{};
        if (!FamilyFromName(S(o, "family"), f)) return Err("family: one of timing reaction repeat endurance rate api economy market sync flow link client");
        Report(subject, f, D(o, "score", 0.5), B(o, "strong", false), S(o, "detail"), now);
        return "{\"ok\":true}";
    }
    if (op == "tick") {
        Tick(now);
        std::string d = "[";
        const auto v = TakeDecisions();
        for (std::size_t i = 0; i < v.size(); ++i)
            d += (i ? "," : "") + std::string("{\"subject\":") + J(v[i].subject) + ",\"step\":" + J(BotStepName(v[i].step)) + ",\"level\":" +
                 J(LevelName(v[i].level)) + ",\"rule\":" + J(v[i].finding.rule) + ",\"risk\":" + N(v[i].risk) + ",\"case\":" + std::to_string(v[i].caseId) +
                 ",\"why\":" + J(v[i].decision.WhyText()) + "}";
        return "{\"ok\":true,\"decisions\":" + d + "]}";
    }
    if (op == "risk") {
        if (!needSubject(subject)) return Err("subject: an id of 1-128 printable characters, no spaces");
        return "{\"ok\":true,\"step\":" + J(BotStepName(StepOf(subject))) + ",\"risk\":" + N(RiskOf(subject)) + ",\"evidence\":" + EvidenceJson(subject, now) + "}";
    }
    if (op == "cases") {
        const std::string st = S(o, "status");
        std::string l = "[";
        int n = 0;
        for (auto it = reviews_.Cases().rbegin(); it != reviews_.Cases().rend() && n < 200; ++it) {
            if (!st.empty() && it->status != st) continue;
            if (!subject.empty() && it->subject != subject) continue;
            l += (n++ ? "," : "") + ReviewQueue::CaseJson(*it);
        }
        return "{\"ok\":true,\"cases\":" + l + "]}";
    }
    if (op == "decide") {
        std::string e;
        const double id = D(o, "id", 0.0);
        if (!reviews_.Decide((std::uint64_t)std::max(0.0, id), S(o, "status"), S(o, "reviewer"), S(o, "note"), now, B(o, "permanent", false), &e)) return Err(e);
        return "{\"ok\":true}";
    }
    if (op == "appeal") {
        std::string e;
        if (!reviews_.FileAppeal((std::uint64_t)std::max(0.0, D(o, "id", 0.0)), subject, S(o, "text"), now, &e)) return Err(e);
        return "{\"ok\":true}";
    }
    if (op == "decide_appeal") {
        std::string e;
        if (!reviews_.DecideAppeal((std::uint64_t)std::max(0.0, D(o, "id", 0.0)), B(o, "accept", false), S(o, "reviewer"), S(o, "note"), now, &e)) return Err(e);
        return "{\"ok\":true}";
    }
    return Err("unknown op '" + og::CleanText(op, 32, false) + "'");
}

} // namespace okayac
