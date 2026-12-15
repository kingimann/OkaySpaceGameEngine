#pragma once
// Admin > Anti-cheat: the two device-based helpers of docs/sql/anticheat.sql, and the anti-bot review cases of
// docs/sql/anticheat_bots.sql.
//   ac_linked_accounts(p_user)             other accounts that used a machine this account used
//   ac_ban_with_devices(p_user, ...)       ban an account and every machine it used, in one step
//   ac_bot_cases / ac_bot_case_decide      what game servers' anti-bot flagged, with the evidence; an admin's decision
// Requests are built and answers parsed here, as plain functions, so they are unit
// tested (tests/test_anticheat_admin_tools.cpp) without a server. The launcher only
// sends them (acb::Send). Who may call them is decided by the server (admins only).
#include "AntiCheatBackend.hpp"
#include "Enforcement.hpp"   // ReviewCase

#include <functional>
#include <set>

namespace okayac {
namespace backend {

// Another account that shared a machine with the one looked up. A lead, not proof:
// machines can be shared (family PCs, internet cafes).
struct LinkedAccount {
    std::string userId;
    int sharedMachines = 0;
    std::int64_t lastSeen = 0;
    bool banned = false;   // has an active ban of its own
};

inline bool LinkedAccounts(const std::string& uid, Request& out, std::string* err = nullptr) {
    if (!IsUuid(uid)) return detail::Fail(err, "Pick an account to look up.");
    out = Request{};
    out.method = "POST";
    out.path = "/rest/v1/rpc/ac_linked_accounts";
    out.body = "{\"p_user\":" + JStr(uid) + "}";
    return true;
}

// The rows of ac_linked_accounts. False for anything that isn't a row list (an error object).
inline bool ParseLinkedAccounts(const std::string& body, std::vector<LinkedAccount>& out) {
    detail::Value root;
    if (!detail::Rows(body, root)) return false;
    std::vector<LinkedAccount> v;
    for (const auto& o : root.arr) {
        if (o.kind != detail::Value::Object) continue;
        LinkedAccount a;
        a.userId = detail::S(o, "other_user");
        if (!IsUuid(a.userId)) continue;
        a.sharedMachines = (int)detail::N(o, "shared_machines");
        a.lastSeen = ParseTime(detail::S(o, "last_seen"));
        a.banned = detail::B(o, "other_banned");
        v.push_back(std::move(a));
    }
    out = std::move(v);
    return true;
}

// "2 shared machines, last seen ..., banned" for the list line (the launcher adds the time).
inline std::string LinkedSummary(const LinkedAccount& a) {
    return std::to_string(a.sharedMachines) + (a.sharedMachines == 1 ? " shared machine" : " shared machines") +
           (a.banned ? ", already banned" : "");
}

// Ban the account and every machine it used. `until` 0 = permanent; `reportId` 0 = none.
inline bool BanWithDevices(const std::string& uid, const std::string& reason, std::int64_t until, std::int64_t reportId, std::int64_t now,
                           Request& out, std::string* err = nullptr) {
    const std::string why = Text(reason, 300);
    if (!IsUuid(uid)) return detail::Fail(err, "That isn't a player id.");
    if (why.empty()) return detail::Fail(err, "Give a reason: the player sees it.");
    if (until != 0 && until <= now) return detail::Fail(err, "The ban would already be over.");
    out = Request{};
    out.method = "POST";
    out.path = "/rest/v1/rpc/ac_ban_with_devices";
    out.body = "{\"p_user\":" + JStr(uid) + ",\"p_reason\":" + JStr(why) +
               ",\"p_until\":" + (until ? JStr(IsoTime(until)) : std::string("null")) +
               ",\"p_report\":" + (reportId > 0 ? std::to_string(reportId) : std::string("null")) + "}";
    return true;
}

// ac_ban_with_devices answers with a bare number: how many ban rows it made (the account's, plus one per machine).
inline bool ParseBanCount(const std::string& body, int& out) {
    detail::Value root;
    if (body.size() > 64 || !og::json::Reader(body).Parse(root) || root.kind != detail::Value::Number) return false;
    const std::int64_t n = detail::Atol(root.str);
    if (n < 0 || n > 1000) return false;
    out = (int)n;
    return true;
}

// Evidence bundle of one report (admins only; the list request leaves it out to stay small).
inline bool ReportEvidence(std::int64_t reportId, Request& out, std::string* err = nullptr) {
    if (reportId <= 0) return detail::Fail(err, "No report picked.");
    out = Request{};
    out.path = "/rest/v1/ac_reports?select=evidence&id=eq." + std::to_string(reportId) + "&limit=1";
    return true;
}
// The bundle's JSON text out of that answer ("" = none attached, or not an array / not an object).
inline std::string ParseReportEvidence(const std::string& body) {
    detail::Value root;
    if (!detail::Rows(body, root) || root.arr.empty() || root.arr[0].kind != detail::Value::Object) return {};
    const detail::Value* ev = root.arr[0].get("evidence");
    if (!ev || ev->kind != detail::Value::Object) return {};
    // The row came back through PostgREST; the bundle is re-read from the raw text so it is shown as the server stored it.
    const std::size_t at = body.find("\"evidence\"");
    if (at == std::string::npos) return {};
    const std::size_t brace = body.find('{', at);
    if (brace == std::string::npos) return {};
    int depth = 0; bool inStr = false;
    for (std::size_t i = brace; i < body.size(); ++i) {
        const char c = body[i];
        if (inStr) { if (c == '\\') ++i; else if (c == '"') inStr = false; continue; }
        if (c == '"') inStr = true;
        else if (c == '{') ++depth;
        else if (c == '}' && --depth == 0) return body.substr(brace, i - brace + 1);
    }
    return {};
}

// ---- Anti-bot review cases (docs/sql/anticheat_bots.sql; okay/AntiCheat/AntiBot.hpp) ---------------------------------
namespace detail {
inline double Dbl(const Value& o, const char* k) {
    const Value* v = o.get(k);
    double d = 0.0;
    if (!v || v->kind != Value::Number || v->str.size() > 40) return 0.0;
    okay::numparse::ReadDouble(v->str, d);
    return d;
}
} // namespace detail

// A game server files (or updates) one of its anti-bot review cases. `tag` turns a subject (account id or address) into
// the server's salted tag; every subject in the evidence is replaced with its tag before it leaves the server, so the
// backend never sees an account id or an address. Upsert on (server, server_id, case_id): the admin's columns stay.
inline bool FileBotCase(const okayac::ReviewCase& c, const std::string& game, const std::string& serverId,
                        const std::function<std::string(const std::string&)>& tag, Request& out, std::string* err = nullptr) {
    if (c.id == 0) return detail::Fail(err, "No case.");
    const std::string subjectTag = tag(c.subject);
    if (subjectTag.empty() || subjectTag.size() > 64 || subjectTag.find_first_not_of("0123456789abcdef") != std::string::npos)
        return detail::Fail(err, "The subject's tag must be 1-64 lowercase hex characters.");
    // Every subject the evidence names: rewrite "<subject>" strings to "<tag>".
    std::string ev = c.evidence;
    detail::Value root;
    if (!ev.empty() && og::json::Reader(ev).Parse(root) && root.kind == detail::Value::Object) {
        std::set<std::string> names;
        auto add = [&](const detail::Value* v) { if (v && v->kind == detail::Value::String && !v->str.empty()) names.insert(v->str); };
        add(root.get("subject"));
        if (const detail::Value* l = root.get("links")) {
            for (const char* k : {"device", "range"})
                if (const detail::Value* a = l->get(k)) for (const auto& x : a->arr) add(&x);
            for (const char* k : {"sync", "feeders"})
                if (const detail::Value* a = l->get(k)) for (const auto& x : a->arr) { add(x.get("with")); add(x.get("from")); }
        }
        if (const detail::Value* a = root.get("transactions"))
            for (const auto& x : a->arr) { add(x.get("from")); add(x.get("to")); }
        names.erase("");
        for (const std::string& n : names) {
            const std::string from = "\"" + og::json::Escape(n) + "\"", to = "\"" + og::json::Escape(tag(n)) + "\"";
            for (std::size_t at = ev.find(from); at != std::string::npos; at = ev.find(from, at + to.size())) ev.replace(at, from.size(), to);
        }
        // Transaction ids can carry names too: drop them.
        for (std::size_t at = ev.find(",\"tx\":\""); at != std::string::npos; at = ev.find(",\"tx\":\"", at + 1)) {
            const std::size_t end = ev.find('"', at + 7);
            if (end == std::string::npos) break;
            ev.erase(at, end + 1 - at);
        }
    } else {
        ev = "{}";
    }
    if (ev.size() > okayac::ReviewQueue::kMaxEvidence) ev = "{\"truncated\":true}";
    std::string step = c.level;
    static const char* kSteps[] = {"none", "watch", "warn", "throttle", "challenge", "restrict", "ban"};
    bool known = false;
    for (const char* k : kSteps) known = known || step == k;
    if (!known) step = "watch";
    char risk[32];
    std::snprintf(risk, sizeof risk, "%.2f", std::max(0.0, std::min(100.0, c.risk)));
    out = Request{};
    out.method = "POST";
    out.path = "/rest/v1/ac_bot_cases?on_conflict=server_user,server_id,case_id";
    out.header = "Prefer: resolution=merge-duplicates,return=minimal";
    out.body = "{\"game\":" + JStr(Text(game, 64)) + ",\"server_id\":" + JStr(Text(serverId, 64)) + ",\"case_id\":" + std::to_string(c.id) +
               ",\"subject\":" + JStr(subjectTag) + ",\"rule\":" + JStr(c.rule) + ",\"step\":" + JStr(step) + ",\"risk\":" + risk +
               ",\"findings\":" + std::to_string(std::max(1, c.findings)) + ",\"evidence\":" + JStr(ev) +
               ",\"appeal_text\":" + JStr(Text(c.appealText, 2000)) + ",\"appeal_status\":" + JStr(c.hasAppeal ? c.appealStatus : std::string()) + "}";
    return true;
}

struct BotCase {
    std::int64_t id = 0, caseId = 0, created = 0, updated = 0, decided = 0;
    std::string game, serverId, subject, rule, step, status, reviewer, note, appealText, appealStatus;
    double risk = 0.0;
    int findings = 1;
    bool permanent = false;
};
// The case list (no evidence: it is fetched for the one case opened). status "" = all.
inline Request ListBotCases(const std::string& status, int limit = 100) {
    Request r;
    r.path = "/rest/v1/ac_bot_cases?select=id,case_id,created_at,updated_at,decided_at,game,server_id,subject,rule,step,risk,findings,"
             "status,reviewer,review_note,permanent,appeal_text,appeal_status&order=updated_at.desc&limit=" + std::to_string(std::max(1, std::min(limit, 500)));
    if (status == "open" || status == "reviewing" || status == "actioned" || status == "dismissed") r.path += "&status=eq." + status;
    return r;
}
inline bool ParseBotCases(const std::string& body, std::vector<BotCase>& out) {
    detail::Value root;
    if (!detail::Rows(body, root)) return false;
    std::vector<BotCase> v;
    for (const auto& o : root.arr) {
        if (o.kind != detail::Value::Object) continue;
        BotCase c;
        c.id = detail::N(o, "id");
        if (c.id <= 0) continue;
        c.caseId = detail::N(o, "case_id");
        c.created = ParseTime(detail::S(o, "created_at"));
        c.updated = ParseTime(detail::S(o, "updated_at"));
        c.decided = ParseTime(detail::S(o, "decided_at"));
        c.game = detail::S(o, "game");
        c.serverId = detail::S(o, "server_id");
        c.subject = detail::S(o, "subject");
        c.rule = detail::S(o, "rule");
        c.step = detail::S(o, "step");
        c.risk = detail::Dbl(o, "risk");
        if (c.risk == 0.0) c.risk = okay::numparse::Atof(detail::S(o, "risk"));   // PostgREST may send numerics as text
        c.findings = (int)detail::N(o, "findings");
        c.status = detail::S(o, "status");
        c.reviewer = detail::S(o, "reviewer");
        c.note = detail::S(o, "review_note");
        c.permanent = detail::B(o, "permanent");
        c.appealText = detail::S(o, "appeal_text");
        c.appealStatus = detail::S(o, "appeal_status");
        v.push_back(std::move(c));
    }
    out = std::move(v);
    return true;
}
inline bool BotCaseEvidence(std::int64_t id, Request& out, std::string* err = nullptr) {
    if (id <= 0) return detail::Fail(err, "No case picked.");
    out = Request{};
    out.path = "/rest/v1/ac_bot_cases?select=evidence&id=eq." + std::to_string(id) + "&limit=1";
    return true;
}
// The evidence text of that answer ("" = none). Stored as text, so it comes back as a JSON string.
inline std::string ParseBotCaseEvidence(const std::string& body) {
    detail::Value root;
    if (!detail::Rows(body, root) || root.arr.empty() || root.arr[0].kind != detail::Value::Object) return {};
    return detail::S(root.arr[0], "evidence");
}
// An admin's decision: reviewing, actioned (confirmed; `permanent` only then) or dismissed (the measures are lifted on
// the game server that filed it when it next asks; an open appeal is answered with the decision).
inline bool DecideBotCase(std::int64_t id, const std::string& status, const std::string& note, bool permanent, Request& out,
                          std::string* err = nullptr) {
    if (id <= 0) return detail::Fail(err, "No case picked.");
    if (status != "reviewing" && status != "actioned" && status != "dismissed") return detail::Fail(err, "Unknown status.");
    if (permanent && status != "actioned") return detail::Fail(err, "Only a confirmed case can be made permanent.");
    out = Request{};
    out.method = "POST";
    out.path = "/rest/v1/rpc/ac_bot_case_decide";
    out.body = "{\"p_id\":" + std::to_string(id) + ",\"p_status\":" + JStr(status) + ",\"p_note\":" + JStr(Text(note, 1000)) +
               ",\"p_permanent\":" + (permanent ? "true" : "false") + "}";
    return true;
}

// The evidence record (AntiBot::EvidenceJson) read back for the admin view.
struct BotEvidence {
    struct Sig { std::string id, family, detail; double score = 0.0, value = 0.0, threshold = 0.0; int samples = 0; bool strong = false; };
    struct Step { double t = 0.0, risk = 0.0; std::string step, what; };
    struct Flow { double t = 0.0, amount = 0.0, value = 0.0, paid = 0.0; std::string from, to, asset, item; };
    struct Sync { std::string with; double fraction = 0.0; int compared = 0; };
    double risk = 0.0;
    std::string step;
    int families = 0, actions = 0, burst = 0;
    bool strong = false, assist = false, throttled = false, challenge = false, truncated = false;
    double restrictedUntil = 0.0;
    std::vector<Sig> signals;
    std::vector<std::string> notes, sameDevice, sameRange;
    std::vector<Sync> sync;
    std::vector<std::pair<std::string, double>> feeders;
    std::vector<Flow> transactions;
    std::vector<Step> timeline;
};
inline bool ParseBotEvidence(const std::string& json, BotEvidence& out) {
    detail::Value r;
    if (json.size() > okayac::ReviewQueue::kMaxEvidence || !og::json::Reader(json).Parse(r) || r.kind != detail::Value::Object) return false;
    BotEvidence e;
    e.risk = detail::Dbl(r, "risk");
    e.step = detail::S(r, "step");
    e.families = (int)detail::N(r, "families");
    e.actions = (int)detail::N(r, "actions");
    e.strong = detail::B(r, "strong");
    e.assist = detail::B(r, "assist");
    e.truncated = detail::B(r, "truncated");
    if (const detail::Value* a = r.get("signals"))
        for (const auto& x : a->arr) {
            BotEvidence::Sig s;
            s.id = detail::S(x, "id"); s.family = detail::S(x, "family"); s.detail = detail::S(x, "detail");
            s.score = detail::Dbl(x, "score"); s.value = detail::Dbl(x, "value"); s.threshold = detail::Dbl(x, "threshold");
            s.samples = (int)detail::N(x, "samples"); s.strong = detail::B(x, "strong");
            e.signals.push_back(std::move(s));
        }
    if (const detail::Value* a = r.get("notes"))
        for (const auto& x : a->arr) if (x.kind == detail::Value::String) e.notes.push_back(x.str);
    if (const detail::Value* l = r.get("links")) {
        if (const detail::Value* a = l->get("device")) for (const auto& x : a->arr) if (x.kind == detail::Value::String) e.sameDevice.push_back(x.str);
        if (const detail::Value* a = l->get("range")) for (const auto& x : a->arr) if (x.kind == detail::Value::String) e.sameRange.push_back(x.str);
        e.burst = (int)detail::N(*l, "burst");
        if (const detail::Value* a = l->get("sync"))
            for (const auto& x : a->arr) e.sync.push_back({detail::S(x, "with"), detail::Dbl(x, "fraction"), (int)detail::N(x, "compared")});
        if (const detail::Value* a = l->get("feeders"))
            for (const auto& x : a->arr) e.feeders.push_back({detail::S(x, "from"), detail::Dbl(x, "value")});
    }
    if (const detail::Value* a = r.get("transactions"))
        for (const auto& x : a->arr) {
            BotEvidence::Flow f;
            f.t = detail::Dbl(x, "t"); f.amount = detail::Dbl(x, "amount"); f.value = detail::Dbl(x, "value"); f.paid = detail::Dbl(x, "paid");
            f.from = detail::S(x, "from"); f.to = detail::S(x, "to"); f.asset = detail::S(x, "asset"); f.item = detail::S(x, "item");
            e.transactions.push_back(std::move(f));
        }
    if (const detail::Value* a = r.get("timeline"))
        for (const auto& x : a->arr) e.timeline.push_back({detail::Dbl(x, "t"), detail::Dbl(x, "risk"), detail::S(x, "step"), detail::S(x, "what")});
    if (const detail::Value* m = r.get("measures")) {
        e.throttled = detail::B(*m, "throttled");
        e.challenge = detail::B(*m, "challenge");
        e.restrictedUntil = detail::Dbl(*m, "restricted_until");
    }
    out = std::move(e);
    return true;
}

} // namespace backend
} // namespace okayac
