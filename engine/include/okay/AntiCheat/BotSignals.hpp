#pragma once
// ---------------------------------------------------------------------------
// BotSignals.hpp : OkayAntiCheat's behavioural analysis for anti-bot protection (docs/status/anti_bot.md part B).
//
// Per player a bounded behaviour profile (what the server saw: action times, reaction times to things the game showed,
// the sequence of actions and places, minutes of activity, market reactions, refusals); per server a graph of links
// between accounts (shared devices and address ranges, accounts made together, sessions that start and stop together,
// actions in lock-step, value flowing one way). From these, signals, each in one FAMILY:
//
//   timing      intervals between the same action far too even (coefficient of variation)
//   reaction    reactions to what the game showed far too fast or too even (median, spread)
//   repeat      the same loop of actions and places with near-identical loop times (a grinder repeats too, but its loop
//               times vary; only the combination counts)
//   endurance   active far longer than people play: the longest stretch without a 10-minute break, minutes in 24 hours
//   rate        hitting the game's rate limits and cooldowns again and again
//   api         requests a game client never sends: bad MACs, replays, skipped screens, conflicting transaction ids
//   economy     progress the rules cannot explain, spending what is not there, items that are not held
//   market      buying listings and answering bids faster than a person can see them
//   sync        two or more accounts acting in lock-step (sessions and actions within a fraction of a second)
//   flow        value funnelled one way from several accounts into one
//   link        many accounts on one device or address range, or made together in a burst
//   client      what the player's own game reports (synthetic input, a browser driven by automation): evidence only
//
// Each signal has a score (0..1), the measured value, its threshold, its sample count and whether it is STRONG (close to
// proof on its own: lock-step accounts, replayed requests, reactions under 80 ms over 30 samples ...). The risk score
// (0..100) combines the families with configurable weights: risk = 100 x (1 - prod(1 - weight x score)), using the
// strongest signal of each family, so many weak signals of one kind never add up. The ladder in AntiBot.hpp then needs
// several families or a strong signal before anything is done (see AntiBot.hpp).
//
// What is never a signal on its own: regular timing from an accessibility tool (a switch scanner, key repeat; a player can
// declare one and timing and repetition then count for nothing), repeating the same loop with human timing, playing long
// hours with breaks, passive or offline income (the progress rules allow it), sharing a PC with family.
//
// Time is passed in (seconds, one origin per AntiBot). Bounded memory: fixed-size rings per player, capped maps. Engine-
// independent. Written for OkayAntiCheat from the design (docs/status/anti_bot.md) and general statistics (mean, standard
// deviation, median, the noisy-OR combination of independent evidence); no outside code.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ActionGuard.hpp"

namespace okayac {

enum class Family : std::uint8_t { Timing, Reaction, Repeat, Endurance, Rate, Api, Economy, Market, Sync, Flow, Link, Client, Count };
inline const char* FamilyName(Family f) {
    static const char* n[] = {"timing", "reaction", "repeat", "endurance", "rate", "api", "economy", "market", "sync", "flow", "link", "client"};
    return (std::size_t)f < sizeof(n) / sizeof(n[0]) ? n[(int)f] : "?";
}
inline bool FamilyFromName(const std::string& s, Family& out) {
    for (int i = 0; i < (int)Family::Count; ++i)
        if (s == FamilyName((Family)i)) { out = (Family)i; return true; }
    return false;
}
constexpr int kFamilies = (int)Family::Count;

struct Signal {
    std::string id;          // "bot.<family>.<what>"
    Family family = Family::Timing;
    double score = 0.0;      // 0..1
    bool strong = false;
    double value = 0.0, threshold = 0.0;
    int samples = 0;
    std::string detail;      // plain words for the evidence (no names, no addresses)
};

// Thresholds. ".okayac": "bot.<key> <number>" (e.g. bot.cvHuman 0.12). Defaults are deliberately cautious; docs/status/
// anti_bot.md says how they were chosen (the simulator in CheatSim.hpp).
struct SignalSettings {
    // timing
    int minIntervals = 40;          // intervals of one action before timing says anything
    double minGap = 0.08, maxGap = 30.0;   // gaps outside this say nothing (key repeat is faster; a pause is not a pattern)
    double cvHuman = 0.12, cvBot = 0.03;   // coefficient of variation: at or above human = 0, at or below bot = 1
    double cvStrong = 0.01;         // ... at or below this over strongIntervals intervals spanning 30 minutes: strong
    int strongIntervals = 300;
    double fastGap = 0.25;          // an even run faster than this (mean gap, s) ...
    double fastMinutes = 10.0;      // ... kept up this long is more than a person or an assistive device keeps up (endurance family)
    // reaction
    int minReactions = 15;
    double reactionHuman = 0.16, reactionBot = 0.10;   // median reaction (s): at or above human = 0, at or below bot = 1
    double reactionStrong = 0.08;   // median at or below this over 30 reactions: strong
    double reactionCvBot = 0.06;    // reactions this even (and median under reactionHuman) count as well
    // repeat
    int repeatWindow = 160;         // the last actions compared
    double repeatMatch = 0.9;       // fraction of positions that equal the one a loop earlier
    double cycleCvHuman = 0.07, cycleCvBot = 0.03;
    int minCycles = 8;
    // endurance (hours)
    double breakMinutes = 10.0;     // a pause at least this long ends a stretch
    double stretchHuman = 6.0, stretchBot = 14.0;
    double dayHuman = 14.0, dayBot = 20.0;   // active hours in the last 24
    // rate (refusals a minute)
    double refusalsHuman = 10.0, refusalsBot = 60.0;
    // api
    int apiStrongCount = 3;         // bad MACs / replays / transaction conflicts for a strong signal
    int flowSkipStrong = 10;
    // economy
    double impossibleStrongRatio = 3.0;
    int overdrawBot = 20;
    // market
    double snipeSeconds = 0.3;      // bought or answered within this of appearing
    int minSnipes = 5, strongSnipes = 15;
    // sync
    double syncWindow = 0.15;       // two actions this close count as together
    int syncMinEvents = 40;
    double syncHuman = 0.35, syncBot = 0.75;   // fraction of shared actions together
    double sessionAlign = 5.0;      // sessions starting and ending this close (s) ...
    int sessionAlignMin = 3;        // ... this many times make two accounts candidates for the action check
    // flow
    int funnelGivers = 3;           // distinct accounts giving one way to one account
    double funnelShare = 0.5;       // ... a giver passes on at least this share of what it earned
    // link
    int deviceAccounts = 4;         // accounts seen on one device
    int burstAccounts = 3;          // accounts made from one device or address range within burstWindow
    double burstWindow = 3600.0;

    bool ParseLine(const std::string& key, const std::string& value, std::string* err) {
        struct E { const char* k; double* d; int* i; double lo, hi; };
        const E tab[] = {
            {"minIntervals", nullptr, &minIntervals, 5, 100000}, {"minGap", &minGap, nullptr, 0, 10}, {"maxGap", &maxGap, nullptr, 0.1, 3600},
            {"cvHuman", &cvHuman, nullptr, 0, 5}, {"cvBot", &cvBot, nullptr, 0, 5}, {"cvStrong", &cvStrong, nullptr, 0, 5},
            {"strongIntervals", nullptr, &strongIntervals, 10, 1000000},
            {"fastGap", &fastGap, nullptr, 0.01, 10}, {"fastMinutes", &fastMinutes, nullptr, 0.5, 600}, {"minReactions", nullptr, &minReactions, 3, 100000},
            {"reactionHuman", &reactionHuman, nullptr, 0, 10}, {"reactionBot", &reactionBot, nullptr, 0, 10},
            {"reactionStrong", &reactionStrong, nullptr, 0, 10}, {"reactionCvBot", &reactionCvBot, nullptr, 0, 5},
            {"repeatWindow", nullptr, &repeatWindow, 16, 512}, {"repeatMatch", &repeatMatch, nullptr, 0.5, 1},
            {"cycleCvHuman", &cycleCvHuman, nullptr, 0, 5}, {"cycleCvBot", &cycleCvBot, nullptr, 0, 5}, {"minCycles", nullptr, &minCycles, 3, 1000},
            {"breakMinutes", &breakMinutes, nullptr, 1, 600}, {"stretchHuman", &stretchHuman, nullptr, 0.5, 48}, {"stretchBot", &stretchBot, nullptr, 0.5, 48},
            {"dayHuman", &dayHuman, nullptr, 0.5, 24}, {"dayBot", &dayBot, nullptr, 0.5, 24},
            {"refusalsHuman", &refusalsHuman, nullptr, 0, 1e6}, {"refusalsBot", &refusalsBot, nullptr, 0, 1e6},
            {"apiStrongCount", nullptr, &apiStrongCount, 1, 1000000}, {"flowSkipStrong", nullptr, &flowSkipStrong, 1, 1000000},
            {"impossibleStrongRatio", &impossibleStrongRatio, nullptr, 1, 1e6}, {"overdrawBot", nullptr, &overdrawBot, 1, 1000000},
            {"snipeSeconds", &snipeSeconds, nullptr, 0, 60}, {"minSnipes", nullptr, &minSnipes, 1, 1000000}, {"strongSnipes", nullptr, &strongSnipes, 1, 1000000},
            {"syncWindow", &syncWindow, nullptr, 0.001, 60}, {"syncMinEvents", nullptr, &syncMinEvents, 5, 1000000},
            {"syncHuman", &syncHuman, nullptr, 0, 1}, {"syncBot", &syncBot, nullptr, 0, 1}, {"sessionAlign", &sessionAlign, nullptr, 0, 3600},
            {"sessionAlignMin", nullptr, &sessionAlignMin, 1, 1000}, {"funnelGivers", nullptr, &funnelGivers, 2, 100000},
            {"funnelShare", &funnelShare, nullptr, 0, 1}, {"deviceAccounts", nullptr, &deviceAccounts, 2, 100000},
            {"burstAccounts", nullptr, &burstAccounts, 2, 100000}, {"burstWindow", &burstWindow, nullptr, 1, 86400 * 30},
        };
        for (const E& e : tab) {
            if (key != e.k) continue;
            double d = 0;
            if (!rules_detail::ParseNumber(value, d, e.lo, e.hi) || (e.i && d != std::floor(d))) {
                if (err) *err = "bot." + key + ": a " + (e.i ? "whole number" : "number") + " from " + bot_detail::NumText(e.lo) + " to " + bot_detail::NumText(e.hi);
                return false;
            }
            if (e.d) *e.d = d; else *e.i = (int)d;
            return true;
        }
        if (err) *err = "bot." + key + ": unknown key";
        return false;
    }
};

namespace bot_detail {
inline double Clamp01(double x) { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }
// 0 at `human`, 1 at `bot`, linear between (works both ways round).
inline double Ramp(double v, double human, double bot) {
    if (human == bot) return v == bot ? 1.0 : 0.0;
    return Clamp01((v - human) / (bot - human));
}
inline void MeanSd(const std::vector<double>& x, double& mean, double& sd) {
    mean = 0.0; sd = 0.0;
    if (x.empty()) return;
    for (double v : x) mean += v;
    mean /= (double)x.size();
    double s = 0.0;
    for (double v : x) s += (v - mean) * (v - mean);
    sd = x.size() > 1 ? std::sqrt(s / (double)(x.size() - 1)) : 0.0;
}
inline double Median(std::vector<double> x) {
    if (x.empty()) return 0.0;
    const std::size_t m = x.size() / 2;
    std::nth_element(x.begin(), x.begin() + (long)m, x.end());
    double v = x[m];
    if (x.size() % 2 == 0) { std::nth_element(x.begin(), x.begin() + (long)m - 1, x.end()); v = 0.5 * (v + x[m - 1]); }
    return v;
}
// A fixed-capacity ring of values (the oldest drops out).
template <class T> class Ring {
public:
    explicit Ring(std::size_t cap = 256) : cap_(cap) {}
    void Push(const T& v) { if (d_.size() >= cap_) d_.pop_front(); d_.push_back(v); }
    std::size_t Size() const { return d_.size(); }
    const std::deque<T>& Items() const { return d_; }
    void Clear() { d_.clear(); }
private:
    std::size_t cap_;
    std::deque<T> d_;
};
// A cheap token for an action id and a place, compared only inside this process (never stored or sent; not a security hash).
inline std::uint32_t Hash32(const std::string& s) {
    const std::size_t h = std::hash<std::string>{}(s);
    return (std::uint32_t)(h ^ (h >> 16 >> 16));   // (two shifts: defined where size_t is 32 bits)
}
} // namespace bot_detail

// ---- One player's behaviour --------------------------------------------------------------------------------------
class BehaviourProfile {
public:
    static constexpr std::size_t kIntervals = 512, kReactions = 256, kSequence = 512, kSelfEvents = 512, kMinutes = 2 * 24 * 60;

    // An action the server accepted (or refused: the profile records what was ASKED). `place` is a coarse position cell the
    // game gives ("" = none). `stimulusT` >= 0: the time the game showed what this answers (a spawn, a listing, an enemy).
    void NoteAction(const std::string& action, double t, const std::string& place, double stimulusT) {
        ++actions_;
        lastT_ = std::max(lastT_, t);
        if (firstT_ < 0.0) firstT_ = t;
        auto& a = perAction_[action];
        if (a.lastT >= 0.0) {
            const double gap = t - a.lastT;
            a.gaps.Push(gap);
            a.gapTimes.Push(t);
            NoteRun(a, gap, t);
        }
        a.lastT = t;
        if (stimulusT >= 0.0 && t >= stimulusT) reactions_.Push(t - stimulusT);
        else selfEvents_.Push({t, bot_detail::Hash32(action)});
        seq_.Push({bot_detail::Hash32(action + "\n" + place), t});
        const std::int64_t minute = (std::int64_t)std::floor(t / 60.0);
        if (minutes_.empty() || minutes_.back() != minute) {
            minutes_.push_back(minute);
            while (!minutes_.empty() && minutes_.front() < minute - (std::int64_t)kMinutes) minutes_.pop_front();
        }
    }
    void NoteMarket(double reaction) { ++marketBuys_; if (reaction >= 0.0) marketReactions_.Push(reaction); }
    void NoteRefusal(Refusal r, double t) {
        refusalTimes_.push_back(t);
        while (refusalTimes_.size() > 4096) refusalTimes_.pop_front();
        ++refusals_[(int)r];
    }
    void NoteClient(const std::string& what) { if (clientReports_.size() < 32) clientReports_.insert(what.substr(0, 48)); ++clientCount_; }
    void SetAssist(bool on) { assist_ = on; }
    bool Assist() const { return assist_; }

    std::uint64_t Refusals(Refusal r) const { return refusals_[(int)r]; }
    double LastT() const { return lastT_; }
    std::uint64_t Actions() const { return actions_; }
    // Refusals a minute, the highest seen over any 60 s window ending at a refusal (kept as the peak).
    double PeakRefusalsPerMinute() {
        // Slide a 60 s window over the kept times.
        std::size_t j = 0;
        for (std::size_t i = 0; i < refusalTimes_.size(); ++i) {
            while (refusalTimes_[i] - refusalTimes_[j] > 60.0) ++j;
            peakRefusals_ = std::max(peakRefusals_, (double)(i - j + 1));
        }
        return peakRefusals_;
    }

    // ---- signals from this profile alone ----
    Signal Timing(const SignalSettings& s) const {
        Signal best{"bot.timing.regular", Family::Timing};
        best.threshold = s.cvBot;
        for (const auto& [name, a] : perAction_) {
            std::vector<double> g;
            const auto& gaps = a.gaps.Items();
            const auto& times = a.gapTimes.Items();
            double spanStart = -1.0, spanEnd = -1.0;
            for (std::size_t i = 0; i < gaps.size(); ++i) {
                if (gaps[i] < s.minGap || gaps[i] > s.maxGap) { g.clear(); spanStart = -1.0; continue; }   // runs only: a pause restarts
                if (spanStart < 0.0) spanStart = times[i] - gaps[i];
                spanEnd = times[i];
                g.push_back(gaps[i]);
            }
            if ((int)g.size() < s.minIntervals) continue;
            double mean = 0, sd = 0;
            bot_detail::MeanSd(g, mean, sd);
            const double cv = mean > 0 ? sd / mean : 1.0;
            const double sc = bot_detail::Ramp(cv, s.cvHuman, s.cvBot);
            const bool strong = cv <= s.cvStrong && (int)g.size() >= s.strongIntervals && spanEnd - spanStart >= 1800.0;
            if (sc > best.score || (strong && !best.strong)) {
                best.score = sc; best.strong = strong; best.value = cv; best.samples = (int)g.size();
                best.detail = "action '" + name + "': " + std::to_string(g.size()) + " gaps in a row, mean " + Fixed(mean, 3) +
                              " s, spread " + Fixed(cv * 100.0, 2) + "% (people: above " + Fixed(s.cvHuman * 100.0, 0) + "%)";
            }
        }
        return best;
    }
    // An even run of one action, faster than fastGap on average, kept up for fastMinutes: an autoclicker. Switch scanners
    // step about once a second or slower and key repeat lasts seconds, so neither makes one. Endurance family: it says "kept
    // up longer than a person can", which evenness, repetition and refused requests (which assistive tools make too) do not.
    Signal Sustained(const SignalSettings& s) const {
        Signal best{"bot.endurance.sustained", Family::Endurance};
        best.threshold = s.fastMinutes;
        for (const auto& [name, a] : perAction_) {
            const Run& r = a.best;
            if (r.start < 0.0 || r.n < 2 || r.mean >= s.fastGap || r.Cv() > s.cvHuman) continue;
            const double minutes = r.Minutes();
            const double sc = bot_detail::Ramp(minutes, s.fastMinutes * 0.5, s.fastMinutes);
            if (sc > best.score) {
                best.score = sc; best.value = minutes; best.samples = (int)r.n;
                best.detail = "action '" + name + "': " + Fixed(1.0 / r.mean, 1) + " a second, spread " + Fixed(r.Cv() * 100.0, 1) +
                              "%, kept up for " + Fixed(minutes, 1) + " minutes without a pause";
            }
        }
        return best;
    }
    Signal Reaction(const SignalSettings& s) const {
        Signal sg{"bot.reaction.fast", Family::Reaction};
        sg.threshold = s.reactionBot;
        const auto& r = reactions_.Items();
        if ((int)r.size() < s.minReactions) return sg;
        std::vector<double> v(r.begin(), r.end());
        const double med = bot_detail::Median(v);
        double mean = 0, sd = 0;
        bot_detail::MeanSd(v, mean, sd);
        const double cv = mean > 0 ? sd / mean : 1.0;
        double sc = bot_detail::Ramp(med, s.reactionHuman, s.reactionBot);
        if (med < s.reactionHuman) sc = std::max(sc, 0.8 * bot_detail::Ramp(cv, 0.15, s.reactionCvBot));
        sg.score = sc;
        sg.value = med;
        sg.samples = (int)v.size();
        sg.strong = med <= s.reactionStrong && v.size() >= 30;
        sg.detail = std::to_string(v.size()) + " reactions, median " + Fixed(med * 1000.0, 0) + " ms, spread " + Fixed(cv * 100.0, 1) +
                    "% (people: median above " + Fixed(s.reactionHuman * 1000.0, 0) + " ms)";
        return sg;
    }
    Signal Repeat(const SignalSettings& s) const {
        Signal sg{"bot.repeat.loop", Family::Repeat};
        sg.threshold = s.cycleCvBot;
        const auto& q = seq_.Items();
        const int n = (int)std::min<std::size_t>(q.size(), (std::size_t)s.repeatWindow);
        if (n < 32) return sg;
        const int off = (int)q.size() - n;
        int bestP = 0;
        double bestMatch = 0.0;
        for (int p = 2; p <= std::min(40, n / 4); ++p) {
            int m = 0, tot = 0;
            for (int i = off + p; i < (int)q.size(); ++i) { ++tot; m += q[(std::size_t)i].tok == q[(std::size_t)(i - p)].tok; }
            const double f = tot ? (double)m / tot : 0.0;
            if (f > bestMatch + 1e-9) { bestMatch = f; bestP = p; }
            if (f >= 0.999) break;   // the shortest exact loop
        }
        if (bestMatch < s.repeatMatch || bestP == 0) { sg.value = bestMatch; sg.detail = "no repeated loop"; return sg; }
        // Loop times: the time of every bestP actions, over loops with no long pause inside.
        std::vector<double> cyc;
        for (int i = (int)q.size() - 1; i - bestP >= off; i -= bestP) {
            const double d = q[(std::size_t)i].t - q[(std::size_t)(i - bestP)].t;
            cyc.push_back(d);
        }
        if ((int)cyc.size() < s.minCycles) return sg;
        const double med = bot_detail::Median(cyc);
        std::vector<double> kept;
        for (double d : cyc) if (d <= med * 2.0 && d >= med * 0.5) kept.push_back(d);
        if ((int)kept.size() < s.minCycles) return sg;
        double mean = 0, sd = 0;
        bot_detail::MeanSd(kept, mean, sd);
        const double cv = mean > 0 ? sd / mean : 1.0;
        sg.score = bot_detail::Clamp01(bot_detail::Ramp(cv, s.cycleCvHuman, s.cycleCvBot) * bot_detail::Clamp01((bestMatch - 0.8) / 0.15));
        sg.value = cv;
        sg.samples = (int)kept.size();
        sg.detail = "a loop of " + std::to_string(bestP) + " actions repeated (" + Fixed(bestMatch * 100.0, 0) + "% the same), loop time " +
                    Fixed(mean, 2) + " s, spread " + Fixed(cv * 100.0, 1) + "% (people: above " + Fixed(s.cycleCvHuman * 100.0, 0) + "%)";
        return sg;
    }
    Signal Endurance(const SignalSettings& s) const {
        Signal sg{"bot.endurance.hours", Family::Endurance};
        if (minutes_.empty()) return sg;
        const std::int64_t last = minutes_.back();
        int active24 = 0;
        double longest = 0.0, cur = 0.0;
        std::int64_t prev = std::numeric_limits<std::int64_t>::min();
        const std::int64_t brk = (std::int64_t)std::ceil(s.breakMinutes);
        for (std::int64_t m : minutes_) {
            if (m > last - 24 * 60) ++active24;
            if (prev != std::numeric_limits<std::int64_t>::min() && m - prev < brk) cur += (double)(m - prev);
            else cur = 1.0;
            longest = std::max(longest, cur);
            prev = m;
        }
        const double stretchH = longest / 60.0, dayH = active24 / 60.0;
        const double a = bot_detail::Ramp(stretchH, s.stretchHuman, s.stretchBot), b = bot_detail::Ramp(dayH, s.dayHuman, s.dayBot);
        sg.score = std::max(a, b);
        sg.value = std::max(stretchH, dayH);
        sg.threshold = s.stretchBot;
        sg.samples = (int)minutes_.size();
        sg.detail = "longest stretch without a " + Fixed(s.breakMinutes, 0) + "-minute break: " + Fixed(stretchH, 1) + " h; active " +
                    Fixed(dayH, 1) + " h of the last 24";
        return sg;
    }
    Signal Rate(const SignalSettings& s) {
        Signal sg{"bot.rate.limits", Family::Rate};
        const double peak = PeakRefusalsPerMinute();
        sg.score = bot_detail::Ramp(peak, s.refusalsHuman, s.refusalsBot);
        sg.value = peak;
        sg.threshold = s.refusalsBot;
        sg.samples = (int)refusalTimes_.size();
        sg.detail = "up to " + Fixed(peak, 0) + " refused requests a minute (rate limits, cooldowns)";
        return sg;
    }
    Signal Market(const SignalSettings& s) const {
        Signal sg{"bot.market.snipe", Family::Market};
        int fast = 0;
        for (double r : marketReactions_.Items()) fast += r <= s.snipeSeconds;
        const int n = (int)marketReactions_.Size();
        sg.samples = n;
        sg.value = fast;
        sg.threshold = s.minSnipes;
        if (fast < s.minSnipes || n == 0) { sg.detail = std::to_string(fast) + " purchases or bids within " + Fixed(s.snipeSeconds, 2) + " s"; return sg; }
        const double share = (double)fast / n;
        sg.score = bot_detail::Clamp01(share * 1.5) * bot_detail::Ramp((double)fast, s.minSnipes - 1, s.minSnipes + 4);
        sg.strong = fast >= s.strongSnipes && share >= 0.5;
        sg.detail = std::to_string(fast) + " of " + std::to_string(n) + " purchases or bids within " + Fixed(s.snipeSeconds, 2) +
                    " s of appearing (people need about a second to see one)";
        return sg;
    }
    Signal Client() const {
        Signal sg{"bot.client.report", Family::Client};
        if (clientCount_ == 0) return sg;
        sg.score = std::min(0.5, 0.1 * (double)clientCount_);   // evidence only: never more than half
        sg.samples = (int)clientCount_;
        std::string w;
        for (const auto& r : clientReports_) w += (w.empty() ? "" : ", ") + r;
        sg.detail = "the player's game reported: " + w;
        return sg;
    }

    // For the sync check: this player's own (not reacting) actions, as (time, action token).
    struct SelfEvent { double t; std::uint32_t tok; };
    const std::deque<SelfEvent>& SelfEvents() const { return selfEvents_.Items(); }

    // A short timeline for the evidence and the admin tools: the last `n` actions, newest last.
    std::vector<std::pair<double, std::uint32_t>> Recent(std::size_t n) const {
        std::vector<std::pair<double, std::uint32_t>> v;
        const auto& q = seq_.Items();
        for (std::size_t i = q.size() > n ? q.size() - n : 0; i < q.size(); ++i) v.push_back({q[i].t, q[i].tok});
        return v;
    }

    static std::string Fixed(double v, int places) {
        char b[48];
        std::snprintf(b, sizeof b, "%.*f", places, std::isfinite(v) ? v : 0.0);
        return b;
    }

private:
    // A fast even run (for Sustained): gaps of 0.05-0.5 s, each within 25% of the run's mean so far. Counted as it goes, so
    // a run of hours is measured whole (the gap ring keeps only the last kIntervals).
    struct Run {
        double start = -1.0, n = 0, mean = 0, m2 = 0, end = 0;
        double Minutes() const { return (end - start) / 60.0; }
        double Cv() const { return n > 1 && mean > 0 ? std::sqrt(m2 / (n - 1)) / mean : 1.0; }
    };
    struct PerAction { double lastT = -1.0; bot_detail::Ring<double> gaps{kIntervals}, gapTimes{kIntervals}; Run run, best; };
    static void NoteRun(PerAction& a, double gap, double t) {
        Run& r = a.run;
        const bool fits = gap >= 0.05 && gap <= 0.5 && (r.n < 1 || std::fabs(gap - r.mean) <= 0.25 * r.mean);
        if (!fits) {
            r = Run{};
            if (gap < 0.05 || gap > 0.5) return;
        }
        if (r.start < 0.0) r.start = t - gap;
        r.n += 1;
        const double d = gap - r.mean;
        r.mean += d / r.n;
        r.m2 += d * (gap - r.mean);
        r.end = t;
        if (r.Minutes() > a.best.Minutes() || a.best.start < 0.0) a.best = r;
    }
    struct Tok { std::uint32_t tok; double t; };
    std::unordered_map<std::string, PerAction> perAction_;
    bot_detail::Ring<double> reactions_{kReactions}, marketReactions_{kReactions};
    bot_detail::Ring<Tok> seq_{kSequence};
    bot_detail::Ring<SelfEvent> selfEvents_{kSelfEvents};
    std::deque<std::int64_t> minutes_;
    std::deque<double> refusalTimes_;
    double peakRefusals_ = 0.0;
    std::uint64_t refusals_[(int)Refusal::Count] = {};
    std::set<std::string> clientReports_;
    std::uint64_t clientCount_ = 0, actions_ = 0, marketBuys_ = 0;
    double lastT_ = -1.0, firstT_ = -1.0;
    bool assist_ = false;
};

// ---- Links between accounts ---------------------------------------------------------------------------------------
// What ties accounts together: devices (the salted device id the anti-cheat already has, BanMatch.hpp / DeviceId), address
// ranges (an IPv4 /24 or IPv6 /48 prefix the caller passes, never stored beyond that), accounts made together, sessions that
// start and stop together, actions in lock-step and one-way value. A lead for admins, never proof on its own.
class AccountLinks {
public:
    static constexpr std::size_t kMaxKeys = 200000, kMaxPerKey = 256, kMaxCandidates = 100000;

    void Seen(const std::string& subject, const std::string& device, const std::string& range) {
        if (!device.empty()) Add(devices_, device, subject);
        if (!range.empty()) Add(ranges_, range, subject);
    }
    void Created(const std::string& subject, const std::string& device, const std::string& range, double t, double window) {
        Seen(subject, device, range);
        created_.push_back({t, subject, device, range});
        while (!created_.empty() && (created_.front().t < t - window * 4 || created_.size() > 100000)) created_.pop_front();
    }
    // Accounts made within `window` of this one from the same device or address range (itself included).
    std::set<std::string> BurstOf(const std::string& subject, double window) const {
        const Made* me = nullptr;
        for (const Made& m : created_) if (m.subject == subject) { me = &m; break; }
        std::set<std::string> out;
        if (!me) return out;
        for (const Made& m : created_)
            if (std::fabs(m.t - me->t) <= window && ((!me->device.empty() && m.device == me->device) || (!me->range.empty() && m.range == me->range)))
                out.insert(m.subject);
        return out;
    }
    std::set<std::string> SameDevice(const std::string& subject) const { return Others(devices_, subject); }
    std::set<std::string> SameRange(const std::string& subject) const { return Others(ranges_, subject); }

    // Sessions: start and end times, for the lock-step candidates.
    void SessionStart(const std::string& subject, double t, double align, int alignMin) { SessionMark(subject, t, true, align, alignMin); }
    void SessionEnd(const std::string& subject, double t, double align, int alignMin) { SessionMark(subject, t, false, align, alignMin); }
    void AddCandidate(const std::string& a, const std::string& b) {
        if (a == b || candidates_.size() >= kMaxCandidates) return;
        candidates_.insert(a < b ? a + "\n" + b : b + "\n" + a);
    }
    std::vector<std::string> CandidatesOf(const std::string& subject) const {
        std::vector<std::string> out;
        for (const std::string& c : candidates_) {
            const std::size_t nl = c.find('\n');
            if (c.compare(0, nl, subject) == 0 && nl == subject.size()) out.push_back(c.substr(nl + 1));
            else if (c.compare(nl + 1, std::string::npos, subject) == 0) out.push_back(c.substr(0, nl));
        }
        return out;
    }
    // The fraction of `a`'s own actions that `b` did too within `window` seconds (same action), and how many were compared.
    static double SyncFraction(const BehaviourProfile& a, const BehaviourProfile& b, double window, int& compared) {
        const auto& ea = a.SelfEvents();
        const auto& eb = b.SelfEvents();
        compared = 0;
        if (ea.empty() || eb.empty()) return 0.0;
        // Only the time both were active.
        const double from = std::max(ea.front().t, eb.front().t), to = std::min(ea.back().t, eb.back().t);
        int together = 0;
        std::size_t j = 0;
        for (const auto& e : ea) {
            if (e.t < from || e.t > to) continue;
            ++compared;
            while (j < eb.size() && eb[j].t < e.t - window) ++j;
            for (std::size_t k = j; k < eb.size() && eb[k].t <= e.t + window; ++k)
                if (eb[k].tok == e.tok) { ++together; break; }
        }
        return compared ? (double)together / compared : 0.0;
    }

private:
    struct Made { double t; std::string subject, device, range; };
    struct Sess { std::deque<double> starts, ends; };
    static void Add(std::unordered_map<std::string, std::set<std::string>>& m, const std::string& key, const std::string& subject) {
        if (m.size() >= kMaxKeys && !m.count(key)) return;
        auto& s = m[key];
        if (s.size() < kMaxPerKey) s.insert(subject);
    }
    std::set<std::string> Others(const std::unordered_map<std::string, std::set<std::string>>& m, const std::string& subject) const {
        std::set<std::string> out;
        for (const auto& [k, s] : m)
            if (s.count(subject)) for (const auto& x : s) if (x != subject) out.insert(x);
        return out;
    }
    void SessionMark(const std::string& subject, double t, bool start, double align, int alignMin) {
        // Recent marks of everyone, by time: a mark within `align` of another account's mark of the same kind counts once
        // for that pair; `alignMin` counts make the pair a candidate.
        auto& recent = start ? recentStarts_ : recentEnds_;
        while (!recent.empty() && recent.front().first < t - align) recent.pop_front();
        for (const auto& [rt, who] : recent) {
            if (who == subject) continue;
            const std::string key = subject < who ? subject + "\n" + who : who + "\n" + subject;
            int& n = aligned_[key];
            if (++n >= alignMin) AddCandidate(subject, who);
        }
        recent.push_back({t, subject});
        if (aligned_.size() > kMaxCandidates * 4) aligned_.clear();
    }
    std::unordered_map<std::string, std::set<std::string>> devices_, ranges_;
    std::deque<Made> created_;
    std::deque<std::pair<double, std::string>> recentStarts_, recentEnds_;
    std::unordered_map<std::string, int> aligned_;
    std::set<std::string> candidates_;
};

// ---- Risk ------------------------------------------------------------------------------------------------------
struct RiskWeights {
    double w[kFamilies] = {0.5, 0.7, 0.5, 0.5, 0.3, 0.8, 0.8, 0.7, 0.8, 0.6, 0.4, 0.3};
    // "bot.weight.<family> <0..1>"
    bool ParseLine(const std::string& family, const std::string& value, std::string* err) {
        Family f{};
        double d = 0;
        if (!FamilyFromName(family, f)) { if (err) *err = "bot.weight." + family + ": unknown family"; return false; }
        if (!rules_detail::ParseNumber(value, d, 0.0, 1.0)) { if (err) *err = "bot.weight." + family + ": a number from 0 to 1"; return false; }
        w[(int)f] = d;
        return true;
    }
};

struct RiskResult {
    double risk = 0.0;                 // 0..100
    Signal best[kFamilies];            // the strongest signal of each family
    int activeFamilies = 0;            // families scoring at least 0.5 (the client family never counts; timing, repeat
                                       // and rate together count once)
    bool strong = false;               // a strong signal in an active family
    std::vector<std::string> notes;    // what the protections changed, in plain words
};

// Families whose strong signals are strong evidence of automation: reaction times no person makes, signed-request abuse,
// economy manipulation, market sniping and accounts moving in lockstep. Evenness, repetition, long hours and refused
// requests are only ever supporting evidence (people and assistive tools make them too).
inline bool StrongFamily(Family f) {
    return f == Family::Reaction || f == Family::Api || f == Family::Economy || f == Family::Market || f == Family::Sync;
}

// Combine one signal per family. `assist`: the player declared an accessibility tool: timing, repetition and rate count
// for `assistFactor` of their weight (0 by default: nothing).
inline RiskResult CombineRisk(const std::vector<Signal>& signals, const RiskWeights& w, bool assist, double assistFactor) {
    RiskResult r;
    for (int f = 0; f < kFamilies; ++f) { r.best[f].family = (Family)f; r.best[f].id = std::string("bot.") + FamilyName((Family)f); }
    for (const Signal& s : signals) {
        Signal& b = r.best[(int)s.family];
        if (s.score > b.score || (s.strong && !b.strong && s.score >= 0.5)) b = s;
    }
    double keep = 1.0;
    bool rhythm = false;
    for (int f = 0; f < kFamilies; ++f) {
        Signal& b = r.best[f];
        double weight = w.w[f];
        const bool assisted = assist && (f == (int)Family::Timing || f == (int)Family::Repeat || f == (int)Family::Rate);
        if (assisted && b.score > 0.0) {
            weight *= assistFactor;
            r.notes.push_back(std::string("declared accessibility tool: ") + FamilyName((Family)f) + " counts for " +
                              BehaviourProfile::Fixed(assistFactor * 100.0, 0) + "%");
        }
        if (f == (int)Family::Client) b.score = std::min(b.score, 0.5), b.strong = false;   // evidence only
        keep *= 1.0 - bot_detail::Clamp01(weight * b.score);
        const bool counts = f != (int)Family::Client && b.score >= 0.5 && !(assisted && assistFactor < 0.5);
        if (!counts) continue;
        // Evenness (timing), repetition and refused requests (rate) are what assistive tools (a switch scanner, a held
        // key) make too, and mostly the same evidence seen three ways: together they count as ONE family, and never as
        // strong evidence.
        const bool rhythmFamily = f == (int)Family::Timing || f == (int)Family::Repeat || f == (int)Family::Rate;
        if (rhythmFamily && rhythm) continue;
        if (rhythmFamily) rhythm = true;
        ++r.activeFamilies;
        if (b.strong && StrongFamily((Family)f)) r.strong = true;
    }
    r.risk = 100.0 * (1.0 - keep);
    return r;
}

} // namespace okayac
