#pragma once
// ---------------------------------------------------------------------------
// Enforcement.hpp : what OkayAntiCheat does about a finding (docs/online/okay_anticheat.md, section 12, round D3).
//
// A finding is a rule id (RulePack.hpp) seen for one player, from the client (the game's own detectors: evidence only) or
// from the server (what the server itself measured). The policy turns it into one level: log, warn, block, disconnect or
// ban, configurable per rule and per game, with these protections that no configuration can switch off:
//
//   1. A client-only finding never bans. It is capped at `clientCap` (default disconnect), and `ban` is always lowered to
//      disconnect for it.
//   2. A rule flagged `devtool` (debuggers, profilers, overlays, accessibility and input tools) is capped at warn. Only when
//      the server ALSO has its own evidence against the player may it go further, and even then never to ban: an installed
//      or running tool is never enough for a ban.
//   3. Repeats and cooldowns: a rule acts only after `repeat` findings within `window` seconds, and after acting it does
//      not act on the same player again for `cooldown` seconds (findings in between are logged).
//   4. Bans are automatic only as TEMPORARY bans of at most 24 hours (owner decision D10), always queued for review, and
//      only when the server has evidence from at least two different server rules, or one rule of severity 5. Permanent
//      bans stay with admins (Decision::permanent is never set here).
//   5. Developer mode: a game's own developers (devMode with their account ids, or devMode alone on a developer build) are
//      only ever logged, so testing a game with a debugger attached never warns, blocks or bans anyone.
//
// Time is passed in (seconds, any origin); nothing here reads a clock or does I/O. Engine-independent.
// Written for OkayAntiCheat from the design document; no outside code.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "RulePack.hpp"

namespace okayac {

enum class Source : std::uint8_t { Client, Server };
inline const char* SourceName(Source s) { return s == Source::Client ? "client" : "server"; }

// Per-game settings (the .okayac "enforce.*" keys, AntiCheatSettings::enforcement; editor Build Settings > Anti-cheat).
struct EnforcementConfig {
    bool enabled = false;                       // off: every finding is only logged
    std::map<std::string, Level> ruleLevel;     // enforce.<rule id> <level>: replaces the rule's own action
    std::map<Category, Level> categoryCap;      // enforce.category.<name> <level>: the most any rule of that category may do
    Level clientCap = Level::Disconnect;        // enforce.clientCap: the most a client-only finding may do (ban is never allowed)
    double autoBanHours = 24.0;                 // enforce.banHours: an automatic ban's length (capped at 24)
    double blockMinutes = 60.0;                 // enforce.blockMinutes: how long "block" refuses joins
    bool devMode = false;                       // enforce.devMode: developers are only logged
    std::set<std::string> devSubjects;          // enforce.devAccount <id> (repeatable): who counts as a developer
    // In devMode with no devSubjects listed, everyone is a developer (a developer build on a desk), unless a release build
    // sets this false: then devMode only covers the listed accounts.
    bool devModeCoversEveryone = true;

    // ".okayac" keys after "enforce." (e.g. "clientCap", "srv.speed_window", "category.memory"). False + error on a bad one.
    bool ParseLine(const std::string& key, const std::string& value, std::string* error) {
        auto fail = [&](const std::string& w) { if (error) *error = "enforce." + key + ": " + w; return false; };
        Level l{};
        if (key == "enabled") {
            if (value != "true" && value != "false") return fail("true or false");
            enabled = value == "true";
        } else if (key == "devMode") {
            if (value != "true" && value != "false") return fail("true or false");
            devMode = value == "true";
        } else if (key == "devAccount") {
            if (value.empty() || value.size() > 128 || value.find_first_of(" \t") != std::string::npos) return fail("an account id");
            devSubjects.insert(value);
        } else if (key == "clientCap") {
            if (!ParseLevel(value, l)) return fail("log, warn, block or disconnect");
            clientCap = MinLevel(l, Level::Disconnect);
        } else if (key == "banHours") {
            double d = 0;
            if (!rules_detail::ParseNumber(value, d, 0.0, 1e6)) return fail("a number of hours");
            autoBanHours = std::min(d, 24.0);
        } else if (key == "blockMinutes") {
            double d = 0;
            if (!rules_detail::ParseNumber(value, d, 0.0, 1e6)) return fail("a number of minutes");
            blockMinutes = d;
        } else if (key.rfind("category.", 0) == 0) {
            Category c{};
            if (!ParseCategory(key.substr(9), c)) return fail("unknown category");
            if (!ParseLevel(value, l)) return fail("log, warn, block, disconnect or ban");
            categoryCap[c] = l;
        } else if (rules_detail::ValidId(key)) {
            if (!ParseLevel(value, l)) return fail("log, warn, block, disconnect or ban");
            ruleLevel[key] = l;
        } else {
            return fail("unknown key");
        }
        return true;
    }
    std::string ToText() const {
        std::string o;
        if (enabled) o += "enforce.enabled true\n";
        if (devMode) o += "enforce.devMode true\n";
        for (const auto& d : devSubjects) o += "enforce.devAccount " + d + "\n";
        if (clientCap != Level::Disconnect) o += std::string("enforce.clientCap ") + LevelName(clientCap) + "\n";
        if (autoBanHours != 24.0) o += "enforce.banHours " + std::to_string(autoBanHours) + "\n";
        if (blockMinutes != 60.0) o += "enforce.blockMinutes " + std::to_string(blockMinutes) + "\n";
        for (const auto& [c, l] : categoryCap) o += std::string("enforce.category.") + CategoryName(c) + " " + LevelName(l) + "\n";
        for (const auto& [r, l] : ruleLevel) o += "enforce." + r + " " + LevelName(l) + "\n";
        return o;
    }
};

struct RuleFinding {
    std::string subject;    // who: the server's identity of the player (account, else address), or a pseudonym
    std::string rule;       // rule id
    Source source = Source::Server;
    double t = 0.0;
    std::string evidence;   // minimal, already redacted (see ClientDetectors.hpp, IncidentLog.hpp)
    bool serverConfirmed = false;   // the caller knows the server has its own evidence (e.g. the detector's risk >= flag)
};

struct Decision {
    Level level = Level::Log;
    Level wanted = Level::Log;            // what the rule / game asked for, before the protections
    std::string rule;
    Category category = Category::Other;
    int severity = 1;
    bool devtool = false;
    double banHours = 0.0;                // > 0 only for Level::Ban (temporary, at most 24)
    bool reviewQueued = false;            // a ban, and every disconnect from a client finding, is queued for an admin
    bool permanent = false;               // never set automatically: permanent bans are people's (kept for clarity)
    std::vector<std::string> why;         // each protection that lowered the level, in plain words
    std::string WhyText() const {
        std::string s;
        for (const auto& w : why) s += (s.empty() ? "" : "; ") + w;
        return s;
    }
};

class EnforcementPolicy {
public:
    EnforcementConfig config;

    EnforcementPolicy() { pack_ = WithBuiltIns(RulePack{}); }
    void SetRules(const RulePack& merged) { pack_ = merged; }   // pass WithBuiltIns(pack) / RulePackStore::Rules()
    const RulePack& Rules() const { return pack_; }

    Decision Decide(const RuleFinding& f) {
        Decision d;
        d.rule = f.rule;
        Rule unknown;
        const Rule* r = pack_.Find(f.rule);
        if (!r) {
            unknown.id = f.rule;
            r = &unknown;
            d.why.push_back("rule '" + f.rule + "' is not in the rule pack: logged only");
        }
        d.category = r->category;
        d.severity = r->severity;
        d.devtool = r->devtool;
        Level l = r->action;
        if (auto it = config.ruleLevel.find(r->id); it != config.ruleLevel.end()) l = it->second;
        d.wanted = l;
        auto lower = [&](Level cap, const std::string& why) {
            if ((int)l > (int)cap) { l = cap; d.why.push_back(why); }
        };

        Subject& s = subjects_[f.subject];
        s.lastSeen = f.t;
        Track& tr = s.rules[r->id];
        tr.times.push_back(f.t);
        while (!tr.times.empty() && tr.times.front() < f.t - r->window) tr.times.pop_front();
        while (tr.times.size() > 64) tr.times.pop_front();
        if (f.source == Source::Server) {
            s.serverRules[r->id] = f.t;
            if (r->severity >= 3) s.lastServerEvidence = f.t;
        }
        Evict(f.t);

        if (!config.enabled) lower(Level::Log, "enforcement is off for this game: logged only");
        if (auto it = config.categoryCap.find(r->category); it != config.categoryCap.end())
            lower(it->second, std::string("this game caps ") + CategoryName(r->category) + " rules at " + LevelName(it->second));
        if ((int)tr.times.size() < r->repeat)
            lower(Level::Log, "seen " + std::to_string(tr.times.size()) + " of " + std::to_string(r->repeat) + " times needed within " +
                                  std::to_string((int)r->window) + " s");
        if (tr.lastActed >= 0.0 && f.t < tr.lastActed + r->cooldown && l != Level::Log)
            lower(Level::Log, "already acted on this rule " + std::to_string((int)(f.t - tr.lastActed)) + " s ago (cooldown " +
                                  std::to_string((int)r->cooldown) + " s)");

        const bool serverHas = f.serverConfirmed || (s.lastServerEvidence >= 0.0 && f.t - s.lastServerEvidence <= 600.0);
        if (r->devtool) {
            if (!serverHas) lower(Level::Warn, "a developer, debugging, overlay or input tool: at most a warning unless the server also sees cheating");
            else lower(Level::Disconnect, "a developer tool is never a reason to ban, even with server evidence");
        }
        if (f.source == Source::Client) {
            lower(MinLevel(config.clientCap, Level::Disconnect), std::string("a client-only finding: capped at ") +
                                                                   LevelName(MinLevel(config.clientCap, Level::Disconnect)));
        }
        if (l == Level::Ban) {
            int distinct = 0;
            for (const auto& [id, at] : s.serverRules) if (f.t - at <= 600.0) ++distinct;
            if (f.source != Source::Server || (distinct < 2 && r->severity < 5))
                lower(Level::Disconnect, "a ban needs server evidence from two different rules (or one of severity 5): disconnected instead");
        }
        if (config.devMode && (config.devSubjects.count(f.subject) || (config.devSubjects.empty() && config.devModeCoversEveryone)))
            lower(Level::Log, "developer mode: developers are only logged");

        d.level = l;
        if (l == Level::Ban) {
            d.banHours = std::max(0.0, std::min(config.autoBanHours, 24.0));
            if (d.banHours <= 0.0) d.banHours = 24.0;
            d.reviewQueued = true;
        }
        if (l == Level::Disconnect && f.source == Source::Client) d.reviewQueued = true;
        if (l != Level::Log) tr.lastActed = f.t;
        return d;
    }

    // Forget a player (left long ago, or an admin cleared them).
    void Forget(const std::string& subject) { subjects_.erase(subject); }
    std::size_t Subjects() const { return subjects_.size(); }
    static constexpr std::size_t kMaxSubjects = 4096;

private:
    struct Track { std::deque<double> times; double lastActed = -1.0; };
    struct Subject {
        double lastSeen = 0.0, lastServerEvidence = -1.0;
        std::unordered_map<std::string, Track> rules;
        std::map<std::string, double> serverRules;
    };
    void Evict(double now) {
        if (subjects_.size() <= kMaxSubjects) return;
        // Drop players quiet for an hour first; if that is not enough, the quietest.
        for (auto it = subjects_.begin(); it != subjects_.end();)
            it = now - it->second.lastSeen > 3600.0 ? subjects_.erase(it) : std::next(it);
        while (subjects_.size() > kMaxSubjects) {
            auto q = std::min_element(subjects_.begin(), subjects_.end(),
                                      [](const auto& a, const auto& b) { return a.second.lastSeen < b.second.lastSeen; });
            subjects_.erase(q);
        }
    }
    RulePack pack_;
    std::unordered_map<std::string, Subject> subjects_;
};

// ---- Manual review and appeals (anti-bot, docs/status/anti_bot.md part C) --------------------------------------------
// Every decision that queues a review (Decision::reviewQueued, and every anti-bot restriction) becomes a case here: who,
// which rule, what was done, the risk and the full evidence (JSON). A person moves it through the same statuses as the
// backend's ac_reports (open, reviewing, actioned, dismissed). Only a person may make a ban permanent (Decide with
// `permanent` and a reviewer's name). The player may appeal a case once; accepting the appeal dismisses the case and
// `onLifted` tells the game to lift what was done (restrictions, the temporary ban). For servers with OkayBackend the same
// cases go to ac_bot_cases (docs/sql/anticheat_bots.sql); this queue is the server's own copy (and the only one for games
// without the backend). Bounded: kMaxCases, closed cases are dropped first.
struct ReviewCase {
    std::uint64_t id = 0;
    std::string subject, rule, level;   // level: what was done (an anti-bot step or an enforcement level)
    double risk = 0.0;
    std::string evidence;               // JSON object (AntiBot's evidence record), at most kMaxEvidence bytes
    double opened = 0.0, updated = 0.0;
    int findings = 1;                   // decisions merged into this open case
    std::string status = "open";        // open | reviewing | actioned | dismissed
    std::string reviewer, note;
    bool permanent = false;             // set only by a person (Decide)
    bool hasAppeal = false;
    std::string appealText, appealStatus, appealReviewer, appealNote;   // appealStatus: open | accepted | rejected
    double appealFiled = 0.0, appealDecided = 0.0;
};

class ReviewQueue {
public:
    static constexpr std::size_t kMaxCases = 10000, kMaxEvidence = 16 * 1024;
    std::function<void(const ReviewCase&)> onLifted;   // a case was dismissed or its appeal accepted
    std::function<void(const ReviewCase&)> onChanged;  // a case was opened or changed (to send it on, e.g. FileBotCase)

    // Open a case, or add to the subject's open one (same subject, not closed): the newest evidence replaces the older,
    // the strongest level and risk are kept, and `findings` counts. Returns the case id.
    std::uint64_t Add(const std::string& subject, const std::string& rule, const std::string& level, double risk,
                      const std::string& evidence, double t) {
        for (auto it = cases_.rbegin(); it != cases_.rend(); ++it) {
            ReviewCase& c = *it;
            if (c.subject != subject || (c.status != "open" && c.status != "reviewing")) continue;
            if (LevelRank(level) >= LevelRank(c.level)) { c.level = level; c.rule = rule; }
            c.risk = std::max(c.risk, risk);
            if (!evidence.empty()) c.evidence = evidence.substr(0, kMaxEvidence);
            c.updated = t;
            ++c.findings;
            if (onChanged) onChanged(c);
            return c.id;
        }
        ReviewCase c;
        c.id = ++next_;
        c.subject = subject; c.rule = rule; c.level = level; c.risk = risk;
        c.evidence = evidence.substr(0, kMaxEvidence);
        c.opened = c.updated = t;
        cases_.push_back(std::move(c));
        DropOldest();
        if (onChanged) onChanged(cases_.back());
        return cases_.back().id;
    }
    const ReviewCase* Get(std::uint64_t id) const {
        for (const ReviewCase& c : cases_) if (c.id == id) return &c;
        return nullptr;
    }
    const std::deque<ReviewCase>& Cases() const { return cases_; }
    std::vector<const ReviewCase*> CasesOf(const std::string& subject) const {
        std::vector<const ReviewCase*> v;
        for (const ReviewCase& c : cases_) if (c.subject == subject) v.push_back(&c);
        return v;
    }
    std::size_t OpenCount() const {
        std::size_t n = 0;
        for (const ReviewCase& c : cases_) n += c.status == "open" || c.status == "reviewing";
        return n;
    }

    // A person's decision. `status`: reviewing, actioned (what was done stands) or dismissed (a mistake: it is lifted).
    // `permanent` only with actioned, and only with a reviewer's name: no code path makes a ban permanent on its own.
    bool Decide(std::uint64_t id, const std::string& status, const std::string& reviewer, const std::string& note, double t,
                bool permanent = false, std::string* err = nullptr) {
        auto fail = [&](const char* w) { if (err) *err = w; return false; };
        ReviewCase* c = Mut(id);
        if (!c) return fail("no such case");
        if (status != "reviewing" && status != "actioned" && status != "dismissed") return fail("status is reviewing, actioned or dismissed");
        if (reviewer.empty() || reviewer.size() > 128) return fail("a reviewer's name is needed");
        if (permanent && status != "actioned") return fail("only an actioned case can be made permanent");
        const bool lift = status == "dismissed" && c->status != "dismissed";
        c->status = status;
        c->reviewer = reviewer;
        c->note = Clean(note, 1000);
        c->permanent = permanent;
        c->updated = t;
        if (lift && onLifted) onLifted(*c);
        if (onChanged) onChanged(*c);
        return true;
    }
    // The player's appeal (once per case). `subject` must be the case's own.
    bool FileAppeal(std::uint64_t id, const std::string& subject, const std::string& text, double t, std::string* err = nullptr) {
        auto fail = [&](const char* w) { if (err) *err = w; return false; };
        ReviewCase* c = Mut(id);
        if (!c || c->subject != subject) return fail("no such case for this player");
        if (c->hasAppeal) return fail("this case was already appealed");
        if (c->status == "dismissed") return fail("this case was already dismissed");
        const std::string msg = Clean(text, 1000);
        if (msg.empty()) return fail("say why it was a mistake");
        c->hasAppeal = true;
        c->appealText = msg;
        c->appealStatus = "open";
        c->appealFiled = t;
        c->updated = t;
        if (onChanged) onChanged(*c);
        return true;
    }
    bool DecideAppeal(std::uint64_t id, bool accept, const std::string& reviewer, const std::string& note, double t, std::string* err = nullptr) {
        auto fail = [&](const char* w) { if (err) *err = w; return false; };
        ReviewCase* c = Mut(id);
        if (!c || !c->hasAppeal) return fail("no appeal on this case");
        if (c->appealStatus != "open") return fail("the appeal was already decided");
        if (reviewer.empty() || reviewer.size() > 128) return fail("a reviewer's name is needed");
        c->appealStatus = accept ? "accepted" : "rejected";
        c->appealReviewer = reviewer;
        c->appealNote = Clean(note, 1000);
        c->appealDecided = t;
        c->updated = t;
        if (accept) {
            c->status = "dismissed";
            c->permanent = false;
            if (onLifted) onLifted(*c);
        }
        if (onChanged) onChanged(*c);
        return true;
    }

    // One case as JSON (the admin tools and the JSON contract).
    static std::string CaseJson(const ReviewCase& c) {
        auto J = [](const std::string& s) { return "\"" + og::json::Escape(s) + "\""; };
        auto N = [](double v) { char b[40]; std::snprintf(b, sizeof b, "%.3f", std::isfinite(v) ? v : 0.0); return std::string(b); };
        std::string o = "{\"id\":" + std::to_string(c.id) + ",\"subject\":" + J(c.subject) + ",\"rule\":" + J(c.rule) +
                        ",\"level\":" + J(c.level) + ",\"risk\":" + N(c.risk) + ",\"opened\":" + N(c.opened) + ",\"updated\":" + N(c.updated) +
                        ",\"findings\":" + std::to_string(c.findings) + ",\"status\":" + J(c.status) + ",\"reviewer\":" + J(c.reviewer) +
                        ",\"note\":" + J(c.note) + ",\"permanent\":" + (c.permanent ? "true" : "false");
        if (c.hasAppeal)
            o += ",\"appeal\":{\"text\":" + J(c.appealText) + ",\"status\":" + J(c.appealStatus) + ",\"reviewer\":" + J(c.appealReviewer) +
                 ",\"note\":" + J(c.appealNote) + ",\"filed\":" + N(c.appealFiled) + ",\"decided\":" + N(c.appealDecided) + "}";
        o += ",\"evidence\":" + (c.evidence.empty() ? std::string("null") : c.evidence) + "}";
        return o;
    }

private:
    static int LevelRank(const std::string& l) {
        static const char* order[] = {"log", "watch", "warn", "throttle", "challenge", "block", "restrict", "disconnect", "ban"};
        for (int i = 0; i < 9; ++i) if (l == order[i]) return i;
        return 0;
    }
    static std::string Clean(const std::string& s, std::size_t cap) {
        std::string o;
        for (char ch : s) {
            if (o.size() >= cap) break;
            o += ((unsigned char)ch < 0x20 && ch != '\n') ? ' ' : ch;
        }
        while (!o.empty() && (o.back() == ' ' || o.back() == '\n')) o.pop_back();
        std::size_t a = 0;
        while (a < o.size() && (o[a] == ' ' || o[a] == '\n')) ++a;
        return o.substr(a);
    }
    ReviewCase* Mut(std::uint64_t id) {
        for (ReviewCase& c : cases_) if (c.id == id) return &c;
        return nullptr;
    }
    void DropOldest() {   // over kMaxCases: the oldest closed case goes first
        while (cases_.size() > kMaxCases) {
            auto closed = std::find_if(cases_.begin(), cases_.end(), [](const ReviewCase& c) { return c.status == "actioned" || c.status == "dismissed"; });
            cases_.erase(closed != cases_.end() ? closed : cases_.begin());
        }
    }
    std::deque<ReviewCase> cases_;
    std::uint64_t next_ = 0;
};

} // namespace okayac
