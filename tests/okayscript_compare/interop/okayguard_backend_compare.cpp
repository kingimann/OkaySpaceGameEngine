// OkayGuard's backend calls (engine/include/okay/AntiCheat/AntiCheatBackend.hpp, AntiCheatAdminTools.hpp and
// TicketClient.hpp) against the OkayScript port (okayscript/engine/okayguard/backend.okay through backend_c.okay, compiled
// with `okayscript build --emit obj` and linked here).
// The values (uuids, hardware hashes, free text with control bytes and cut UTF-8, URL paths, UTC times both ways over
// wide ranges and as damaged texts with fractions, offsets and zero bytes, ban lengths, paths in report details), every
// request builder with right and wrong inputs, every answer parser on PostgREST-like rows with fields of every JSON type,
// on damaged and hostile JSON (deep nesting, odd numbers, escapes, surrogates), the ticket service's answers and error
// texts; then the session-ticket client: okay_tickets.cfg texts, the server id for a join, and random sessions of
// Acquire and Decide over a scripted transport, clock, wait and sign-in (both sides get the same script and every call
// each side makes to it is compared, in order). Nothing is sent anywhere. Our own code.
#include "c_abi.hpp"

#include "okay/AntiCheat/AntiCheatAdminTools.hpp"
#include "okay/AntiCheat/TicketClient.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

typedef const uint8_t* (OKAY_C* HookFn)(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len);
#define S_(name) const uint8_t* name, uint64_t n##name

extern "C" {
OKAY_C bool okay_guard_backend_is_uuid(S_(t));
OKAY_C bool okay_guard_backend_is_hw_hash(S_(t));
OKAY_C uint64_t okay_guard_backend_clean_text(S_(t), uint64_t cap, bool keep, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_text(S_(t), uint64_t cap, bool keep, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_url_encode(S_(t), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_iso_time(int64_t t, uint8_t* out, uint64_t room);
OKAY_C int64_t okay_guard_backend_parse_time(S_(t));
OKAY_C int64_t okay_guard_backend_days_from_civil(int64_t y, uint32_t m, uint32_t d);
OKAY_C int64_t okay_guard_backend_expiry_for(int32_t choice, int64_t now);
OKAY_C bool okay_guard_backend_valid_status(S_(t));
OKAY_C uint64_t okay_guard_backend_in_list(S_(t), uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_backend_valid_evidence(S_(t));
OKAY_C uint64_t okay_guard_backend_redact(S_(t), uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_backend_is_audience(S_(t));
OKAY_C bool okay_guard_backend_is_binding(S_(t));
OKAY_C uint64_t okay_guard_backend_file_report(S_(a), S_(b), S_(c), S_(d), S_(e), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_server_kick(S_(a), S_(b), S_(c), S_(d), S_(e), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_client_check(S_(a), S_(b), S_(c), S_(d), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_my_bans(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_file_appeal(int64_t id, S_(a), S_(b), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_list_reports(S_(a), int32_t limit, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_set_report_status(int64_t id, S_(a), S_(b), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_ban_player(S_(a), S_(b), S_(c), int64_t until, int64_t report, int64_t now, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_unban(int64_t id, S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_list_bans(bool active, int64_t now, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_list_appeals(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_decide_appeal(int64_t id, bool accept, S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_user_by_name(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_usernames(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_ticket_simple(S_(a), S_(b), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_ticket(S_(a), S_(b), S_(c), S_(d), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_linked(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_ban_devices(S_(a), S_(b), int64_t until, int64_t report, int64_t now, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_report_evidence(int64_t id, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_parse_reports(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_parse_bans(S_(a), int64_t now, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_parse_appeals(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_parse_my_bans(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_parse_usernames(S_(a), uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_backend_banned_reply(int64_t status, S_(a));
OKAY_C uint64_t okay_guard_backend_parse_ticket(int64_t status, S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_error_text(int64_t status, S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_parse_linked(S_(a), uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_backend_parse_ban_count(S_(a), int32_t* n);
OKAY_C uint64_t okay_guard_backend_parse_report_evidence(S_(a), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_tc_new(int32_t maxAttempts, double deadline, double backoff, double backoffMax, int64_t minUseful, int64_t skewWarn);
OKAY_C void okay_guard_backend_tc_free(uint64_t h);
OKAY_C uint64_t okay_guard_backend_tc_acquire(uint64_t h, uint32_t have, HookFn fn, uint64_t user, S_(a), S_(b), S_(c), S_(d), uint8_t* out,
                                               uint64_t room);
OKAY_C void okay_guard_backend_tc_forget(uint64_t h);
OKAY_C uint64_t okay_guard_backend_tc_cached(uint64_t h);
OKAY_C uint64_t okay_guard_backend_parse_config(S_(a), uint8_t* out, uint64_t room);
OKAY_C int32_t okay_guard_backend_parse_mode(S_(a));
OKAY_C uint64_t okay_guard_backend_audience_for(S_(a), S_(b), uint16_t port, bool relayed, S_(c), uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_backend_decide(uint64_t h, uint32_t have, HookFn fn, uint64_t user, S_(a), S_(b), uint16_t port, bool relayed, S_(c),
                                          S_(d), uint8_t* out, uint64_t room);
}
#define A_(s) CBytes(s), (s).size()

namespace {

using namespace okayac;
using namespace okayac::backend;

#define BUF(call) RoomText([&](uint8_t* o_, uint64_t r_) { return call; })

int& compared = TextsCompared();
int& bad = CountedBad();
std::string B(bool b) { return b ? "1" : "0"; }
std::string ReqText(const Request& r) { return r.method + "\n" + r.path + "\n" + r.header + "\n" + r.function + "\n" + r.body; }
std::string Built(bool ok, const Request& r, const std::string& err) { return ok ? "1" + ReqText(r) : "0" + err; }

// ---- inputs

std::string HexText(InputRandom& r, size_t n, bool upperToo = false) {
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t d = r.Below(16);
        const bool up = upperToo && r.Below(4) == 0;
        s += (up ? "0123456789ABCDEF" : "0123456789abcdef")[d];
    }
    return s;
}
std::string Uuid(InputRandom& r) {
    std::string s = HexText(r, 8, true);
    for (size_t part : {4, 4, 4, 12}) {
        s += "-";
        s += HexText(r, part);
    }
    if (r.Below(6) == 0) s = DamagedText(r, s, "-gG0 ", 5, false);
    return s;
}
std::string HwHash(InputRandom& r) {
    const uint32_t k = r.Below(6);
    if (k == 0) return "";
    if (k == 1) return HexText(r, 64, true);
    if (k == 2) return HexText(r, 63);
    return HexText(r, 64);
}
std::string AnyText(InputRandom& r, size_t most) {
    static const char* parts[] = {"hello", " ", "\t", "\n", "\r", "\x01", "\x7f", "\xc3\xa9", "\xe2\x82\xac", "\xf0\x9f\x98\x80", "\"", "\\",
                                  "/", "C:\\Users\\me\\x.dll", "/home/me/a b.so", "~/x", "(\\\\srv\\share\\f)", "'/opt/a'", "\xff", "<>&%",
                                  "a:b", "  ", "ok", "\x80\x80"};
    std::string s;
    const size_t n = r.Below((uint32_t)most + 1);
    for (size_t i = 0; i < n; ++i) s += parts[r.Below(24)];
    return s;
}
std::string TimeText(InputRandom& r) {
    char b[80];
    const int y = r.Below(10) == 0 ? (int)r.Below(20000) - 9000 : 1970 + (int)r.Below(120);
    const int mo = r.Below(15) == 0 ? (int)r.Below(15) : 1 + (int)r.Below(12);
    const int d = r.Below(15) == 0 ? (int)r.Below(35) : 1 + (int)r.Below(28);
    const int h = r.Below(20) == 0 ? (int)r.Below(30) : (int)r.Below(24);
    const int mi = (int)r.Below(61);
    const int se = (int)r.Below(62);
    const char sep = "T T Tx"[r.Below(6)];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d%c%02d:%02d:%02d", y, mo, d, sep, h, mi, se);
    std::string s = b;
    const uint32_t frac = r.Below(3);
    if (frac == 1) s += "." + std::to_string(r.Below(1000000));
    if (frac == 2) s += ".";
    const uint32_t off = r.Below(8);
    if (off == 1) s += "Z";
    if (off == 2) s += "+00:00";
    if (off == 3) {
        const uint32_t oh = r.Below(15);
        s += r.Below(2) ? "+" : "-";
        s += std::to_string(oh) + ":" + std::to_string(r.Below(60));
    }
    if (off == 4) s += "+0530";
    if (off == 5) s += "-";
    if (off == 6) s += "+5:3";
    const uint32_t odd = r.Below(20);
    if (odd == 0) s = DamagedText(r, s, "- :T+.0", 7, true);
    if (odd == 1) s = " " + s;
    if (odd == 2) s.insert(r.Below((uint32_t)s.size() + 1), 1, '\0');
    if (odd == 3) s = "2026-1-5T1:2:3 xxxxxxx";
    if (odd == 4) s = "+2026-01-05T01:02:03Z";
    if (odd == 5) s = s.substr(0, r.Below((uint32_t)s.size() + 1));
    return s;
}

// A random JSON value (the shapes PostgREST sends, and some it never would).
std::string JsonValue(InputRandom& r, int depth);
std::string JsonString(InputRandom& r) {   // dup-allow: random JSON string texts for the reader under test, not an escape
    static const char* parts[] = {"a", "okt1.abc.def", "banned", "machine", "account", "address", "\\n", "\\\"", "\\u00e9", "\\ud83d\\ude00",
                                  "\\ud83d", "\\udc00x", "\\x", "2026-10-25T12:00:00.123+00:00", "open", "reviewing", "does not exist",
                                  "permission denied", "\t", "\\/", "\xc3\xa9"};
    std::string s = "\"";
    const uint32_t n = r.Below(4);
    for (uint32_t i = 0; i < n; ++i) s += parts[r.Below(21)];
    if (r.Below(3) == 0) s += Uuid(r);
    return s + "\"";
}
std::string JsonNumber(InputRandom& r) {
    static const char* odd[] = {"0", "-1", "1e3", "1.5", "-", "--2", "1.2.3", "007", "9999999999999999999", "123456789012345678",
                                "1234567890123456789", "-0", "5e-", "1E+2", "+1", "12abc"};
    if (r.Below(2)) return odd[r.Below(16)];
    return std::to_string(r.Below(100000));
}
std::string JsonValue(InputRandom& r, int depth) {
    const uint32_t k = r.Below(depth > 3 ? 5 : 8);
    switch (k) {
    case 0: return "null";
    case 1: return r.Below(2) ? "true" : "false";
    case 2: return JsonNumber(r);
    case 3: case 4: return JsonString(r);
    case 5: {
        std::string s = "[";
        const uint32_t n = r.Below(4);
        for (uint32_t i = 0; i < n; ++i) s += (i ? "," : "") + JsonValue(r, depth + 1);
        return s + "]";
    }
    default: {
        std::string s = "{";
        const uint32_t n = r.Below(4);
        for (uint32_t i = 0; i < n; ++i) {
            s += i ? "," : "";
            s += JsonString(r) + ":";
            s += JsonValue(r, depth + 1);
        }
        return s + "}";
    }
    }
}
const char* kKeys[] = {"id", "reporter", "reported", "kind", "game", "reason", "details", "hw_hash", "status", "review_note", "created_at",
                       "report_id", "user_id", "until", "lifted", "lifted_at", "lift_reason", "ban_id", "message", "decision_note",
                       "decided_at", "appeal_status", "appeal_note", "appeals_left", "username", "other_user", "shared_machines",
                       "last_seen", "other_banned", "evidence", "ticket", "exp", "iat", "error"};
std::string FieldValue(InputRandom& r, const std::string& key) {
    const uint32_t k = r.Below(10);
    if (k == 0) return JsonValue(r, 2);
    if (key == "id" || key == "report_id" || key == "ban_id" || key == "appeals_left" || key == "shared_machines" || key == "exp" || key == "iat")
        return k < 6 ? std::to_string(r.Below(5000)) : JsonNumber(r);
    if (key.size() > 3 && (key.compare(key.size() - 3, 3, "_at") == 0 || key == "until" || key == "last_seen"))
        return k < 7 ? "\"" + TimeText(r) + "\"" : "null";
    if (key == "lifted" || key == "other_banned") return r.Below(2) ? "true" : "false";
    if (key == "reporter" || key == "reported" || key == "user_id" || key == "other_user") return "\"" + Uuid(r) + "\"";
    if (key == "evidence") return r.Below(2) ? "{\"v\":1,\"events\":[{\"t\":2,\"s\":\"}\\\"{\"}]}" : JsonValue(r, 1);
    if (key == "ticket") return r.Below(4) ? "\"okt1." + HexText(r, 20) + "\"" : JsonString(r);
    if (key == "error") return r.Below(2) ? "\"banned\"" : JsonString(r);
    return JsonString(r);
}
std::string RowsBody(InputRandom& r) {
    const uint32_t k = r.Below(20);
    if (k == 0) return JsonValue(r, 0);
    if (k == 1) return "{\"message\":\"permission denied\"}";
    if (k == 2) return std::string(20, '[') + std::string(20, ']');
    if (k == 3) return std::string(16, '[') + "1" + std::string(16, ']');
    if (k == 4) return std::string(17, '[') + std::string(17, ']');
    if (k == 5) return std::string(16, '[') + "{\"id\":1}" + std::string(16, ']');
    std::string s = r.Below(8) == 0 ? " [ " : "[";
    const uint32_t rows = r.Below(5);
    for (uint32_t i = 0; i < rows; ++i) {
        s += i ? "," : "";
        if (r.Below(10) == 0) { s += JsonValue(r, 1); continue; }
        s += "{";
        if (r.Below(4)) s += "\"id\":" + std::to_string(r.Below(50)) + ",";
        if (r.Below(2)) s += "\"other_user\":\"" + Uuid(r) + "\",";
        const uint32_t fields = r.Below(12);
        for (uint32_t f = 0; f < fields; ++f) {
            const std::string key = kKeys[r.Below(34)];
            s += (f ? "," : "") + std::string("\"") + key + "\":";
            s += FieldValue(r, key);
        }
        s += "}";
    }
    s += "]";
    if (r.Below(12) == 0) s = DamagedText(r, s, "{}[],:\"0e-", 10, true);
    return s;
}

// ---- values and builders

void Values(InputRandom& r) {
    for (int i = 0; i < 20000; ++i) {
        const std::string u = Uuid(r), hw = HwHash(r);
        SameTextCounted(B(IsUuid(u)) + B(IsHwHash(hw)), B(okay_guard_backend_is_uuid(A_(u))) + B(okay_guard_backend_is_hw_hash(A_(hw))), "uuid and hash", i);
        const std::string t = AnyText(r, 12);
        const size_t cap = r.Below(4) == 0 ? r.Below(8) : r.Below(80);
        const bool keep = r.Below(2) == 0;
        SameTextCounted(og::CleanText(t, cap, keep), BUF(okay_guard_backend_clean_text(A_(t), cap, keep, o_, r_)), "clean text", i);
        SameTextCounted(Text(t, cap, keep), BUF(okay_guard_backend_text(A_(t), cap, keep, o_, r_)), "text", i);
        SameTextCounted(og::UrlEncodePath(t), BUF(okay_guard_backend_url_encode(A_(t), o_, r_)), "url path", i);
        SameTextCounted(RedactPaths(t), BUF(okay_guard_backend_redact(A_(t), o_, r_)), "redact", i);
        const std::string tt = TimeText(r);
        SameTextCounted(std::to_string(ParseTime(tt)), std::to_string(okay_guard_backend_parse_time(A_(tt))), "parse time", i);
        const uint32_t range = r.Below(4);
        std::int64_t when = (std::int64_t)(r.Next() % 4000000000ull);
        if (range == 1) when = -when;
        if (range == 2) when = (std::int64_t)(r.Next() % 300000000000000ull) - 100000000000000l;
        if (range == 3) when = 86400l * ((std::int64_t)r.Below(200000) - 100000) + (std::int64_t)r.Below(3) - 1;   // day edges, before 1970 too
        SameTextCounted(IsoTime(when), BUF(okay_guard_backend_iso_time(when, o_, r_)), "iso time", i);
        SameTextCounted(std::to_string(ParseTime(IsoTime(when))), std::to_string(okay_guard_backend_parse_time(A_(IsoTime(when)))), "time back", i);
        const std::int64_t y = (std::int64_t)r.Below(40000) - 20000;
        const unsigned m = 1 + r.Below(12), d = 1 + r.Below(31);
        SameTextCounted(std::to_string(DaysFromCivil(y, m, d)), std::to_string(okay_guard_backend_days_from_civil(y, m, d)), "days from civil", i);
        const int choice = (int)r.Below(7) - 1;
        SameTextCounted(std::to_string(ExpiryFor(choice, when)), std::to_string(okay_guard_backend_expiry_for(choice, when)), "expiry", i);
        const std::string st = PickFrom(r, std::vector<std::string>{"open", "reviewing", "actioned", "dismissed", "Open", "", "closed"});
        SameTextCounted(B(ValidStatus(st)), B(okay_guard_backend_valid_status(A_(st))), "status", i);
        std::string aud = r.Below(2) ? "arena-" + std::to_string(r.Below(9)) : AnyText(r, 3);
        if (r.Below(3) == 0) aud += "!";
        std::string cnf = r.Below(2) ? std::string() : AnyText(r, 2);
        cnf += HexText(r, cnf.empty() ? 43 : 41);
        SameTextCounted(B(IsTicketAudience(aud)) + B(IsKeyBinding(cnf)), B(okay_guard_backend_is_audience(A_(aud))) + B(okay_guard_backend_is_binding(A_(cnf))),
              "audience and binding", i);
        const std::string ev = r.Below(3) == 0 ? std::string(16384, ' ') + "{}" : JsonValue(r, 0);
        SameTextCounted(B(ValidEvidence(ev)), B(okay_guard_backend_valid_evidence(A_(ev))), "valid evidence", i);
    }
    for (int i = 0; i < 2000; ++i) {
        std::vector<std::string> ids;
        std::string lines;
        const uint32_t n = r.Below(6);
        for (uint32_t k = 0; k < n; ++k) { ids.push_back(Uuid(r)); lines += ids.back() + "\n"; }
        SameTextCounted(backend::detail::InList(ids), BUF(okay_guard_backend_in_list(A_(lines), o_, r_)), "in list", i);
        SameTextCounted(ReqText(Usernames(ids)), BUF(okay_guard_backend_usernames(A_(lines), o_, r_)), "usernames request", i);
    }
}

void Builders(InputRandom& r) {
    for (int i = 0; i < 20000; ++i) {
        const std::string uid = r.Below(8) ? Uuid(r) : std::string();
        const std::string game = AnyText(r, 3), reason = AnyText(r, 4), details = AnyText(r, 8), hw = HwHash(r);
        const std::string ev = r.Below(3) ? "{\"v\":1}" : JsonValue(r, 0);
        Request q;
        std::string err;
        bool ok = FileReport(uid, game, reason, details, hw, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_file_report(A_(uid), A_(game), A_(reason), A_(details), A_(hw), o_, r_)), "file report", i);
        q = Request(); err.clear();
        ok = FileServerKick(uid, game, reason, details, q, &err, ev);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_server_kick(A_(uid), A_(game), A_(reason), A_(details), A_(ev), o_, r_)), "server kick", i);
        q = Request();
        ok = FileClientCheck(game, reason, details, hw, q);
        SameTextCounted(Built(ok, q, std::string()), BUF(okay_guard_backend_client_check(A_(game), A_(reason), A_(details), A_(hw), o_, r_)), "client check", i);
        SameTextCounted(ReqText(MyBans(hw)), BUF(okay_guard_backend_my_bans(A_(hw), o_, r_)), "my bans", i);
        const std::int64_t id = (std::int64_t)r.Below(5) - 1;
        q = Request(); err.clear();
        ok = FileAppeal(id, details, hw, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_file_appeal(id, A_(details), A_(hw), o_, r_)), "appeal", i);
        const std::string st = PickFrom(r, std::vector<std::string>{"open", "reviewing", "actioned", "dismissed", "accepted", "rejected", "", "x"});
        const int limit = (int)r.Below(400) - 50;
        SameTextCounted(ReqText(ListReports(st, limit)), BUF(okay_guard_backend_list_reports(A_(st), limit, o_, r_)), "list reports", i);
        q = Request(); err.clear();
        ok = SetReportStatus(id, st, reason, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_set_report_status(id, A_(st), A_(reason), o_, r_)), "report status", i);
        const std::int64_t now = 1700000000l + (std::int64_t)r.Below(100000000);
        const uint32_t u = r.Below(4);
        const std::int64_t until = u == 0 ? 0 : u == 1 ? now - (std::int64_t)r.Below(1000) : now + (std::int64_t)r.Below(10000000);
        const std::int64_t report = (std::int64_t)r.Below(4) - 1;
        q = Request(); err.clear();
        ok = BanPlayer(uid, hw, reason, until, report, now, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_ban_player(A_(uid), A_(hw), A_(reason), until, report, now, o_, r_)), "ban player", i);
        q = Request(); err.clear();
        ok = Unban(id, reason, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_unban(id, A_(reason), o_, r_)), "unban", i);
        const bool active = r.Below(2) == 0;
        SameTextCounted(ReqText(ListBans(active, now)), BUF(okay_guard_backend_list_bans(active, now, o_, r_)), "list bans", i);
        SameTextCounted(ReqText(ListAppeals(st)), BUF(okay_guard_backend_list_appeals(A_(st), o_, r_)), "list appeals", i);
        q = Request(); err.clear();
        ok = DecideAppeal(id, active, reason, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_decide_appeal(id, active, A_(reason), o_, r_)), "decide appeal", i);
        SameTextCounted(ReqText(UserByName(game)), BUF(okay_guard_backend_user_by_name(A_(game), o_, r_)), "user by name", i);
        const std::string server = r.Below(4) ? "arena-" + std::to_string(r.Below(9)) : AnyText(r, 2);
        SameTextCounted(ReqText(SessionTicket(server, hw)), BUF(okay_guard_backend_ticket_simple(A_(server), A_(hw), o_, r_)), "ticket request", i);
        const std::string cnf = r.Below(3) == 0 ? std::string() : r.Below(4) ? HexText(r, 43) : HexText(r, 42);
        const uint32_t dk = r.Below(6);
        const std::string dev = dk == 0 ? std::string() : dk == 1 ? "-.-.x" : dk == 2 ? "m1.-.c2" : dk == 3 ? "a.b" : HexText(r, 8) + "." + "-" + ".c";
        q = Request(); err.clear();
        ok = SessionTicket(server, hw, cnf, dev, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_ticket(A_(server), A_(hw), A_(cnf), A_(dev), o_, r_)), "checked ticket request", i);
        q = Request(); err.clear();
        ok = LinkedAccounts(uid, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_linked(A_(uid), o_, r_)), "linked", i);
        q = Request(); err.clear();
        ok = BanWithDevices(uid, reason, until, report, now, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_ban_devices(A_(uid), A_(reason), until, report, now, o_, r_)), "ban with devices", i);
        q = Request(); err.clear();
        ok = ReportEvidence(id, q, &err);
        SameTextCounted(Built(ok, q, err), BUF(okay_guard_backend_report_evidence(id, o_, r_)), "report evidence request", i);
    }
}

// ---- parsers

std::string F(const std::string& s) { return s + "|"; }
std::string F(std::int64_t v) { return std::to_string(v) + "|"; }
void Parsers(InputRandom& r) {
    int rows = 0, read = 0;
    for (int i = 0; i < 20000; ++i) {
        const std::string body = RowsBody(r);
        const std::int64_t now = 1700000000l + (std::int64_t)r.Below(200000000);
        std::string want;
        std::vector<Report> rep;
        if (ParseReports(body, rep)) {
            ++read;
            for (const Report& x : rep)
                want += F(x.id) + F(x.reporter) + F(x.reported) + F(x.kind) + F(x.game) + F(x.reason) + F(x.details) + F(x.hwHash) + F(x.status) +
                        F(x.reviewNote) + F(x.created) + "\n";
            rows += (int)rep.size();
        } else want = "no";
        SameTextCounted(want, BUF(okay_guard_backend_parse_reports(A_(body), o_, r_)), "reports", i);
        want.clear();
        std::vector<Ban> bans;
        if (ParseBans(body, bans)) {
            for (const Ban& x : bans)
                want += F(x.id) + F(x.reportId) + F(x.userId) + F(x.hwHash) + F(x.reason) + F(x.liftReason) + F(x.until) + F(x.created) +
                        F(x.lifted) + F(x.liftedFlag ? "1" : "0") + F(x.Active(now) ? "active" : "-") + "\n";
            rows += (int)bans.size();
        } else want = "no";
        SameTextCounted(want, BUF(okay_guard_backend_parse_bans(A_(body), now, o_, r_)), "bans", i);
        want.clear();
        std::vector<Appeal> ap;
        if (ParseAppeals(body, ap)) {
            for (const Appeal& x : ap)
                want += F(x.id) + F(x.banId) + F(x.userId) + F(x.message) + F(x.status) + F(x.decisionNote) + F(x.created) + F(x.decided) + "\n";
        } else want = "no";
        SameTextCounted(want, BUF(okay_guard_backend_parse_appeals(A_(body), o_, r_)), "appeals", i);
        want.clear();
        std::vector<MyBan> mb;
        if (ParseMyBans(body, mb)) {
            for (const MyBan& x : mb)
                want += F(x.id) + F(x.until) + F(x.created) + F(x.reason) + F(x.appealStatus) + F(x.appealNote) + F((std::int64_t)x.appealsLeft) +
                        F(x.CanAppeal() ? "can" : "-") + "\n";
        } else want = "no";
        SameTextCounted(want, BUF(okay_guard_backend_parse_my_bans(A_(body), o_, r_)), "my bans rows", i);
        want.clear();
        std::map<std::string, std::string> names;
        if (ParseUsernames(body, names)) {
            for (const auto& kv : names) want += kv.first + "=" + kv.second + "\n";
        } else want = "no";
        SameTextCounted(want, BUF(okay_guard_backend_parse_usernames(A_(body), o_, r_)), "usernames", i);
        want.clear();
        std::vector<LinkedAccount> la;
        if (ParseLinkedAccounts(body, la)) {
            for (const LinkedAccount& x : la) want += F(x.userId) + F((std::int64_t)x.sharedMachines) + F(x.lastSeen) + F(x.banned ? "1" : "0") + LinkedSummary(x) + "\n";
        } else want = "no";
        SameTextCounted(want, BUF(okay_guard_backend_parse_linked(A_(body), o_, r_)), "linked rows", i);
        SameTextCounted(ParseReportEvidence(body), BUF(okay_guard_backend_parse_report_evidence(A_(body), o_, r_)), "report evidence", i);
        const std::string num = r.Below(3) ? JsonNumber(r) : body.substr(0, 70);
        int n1 = -7, n2 = -7;
        const bool c1 = ParseBanCount(num, n1);
        const bool c2 = okay_guard_backend_parse_ban_count(A_(num), &n2);
        SameTextCounted(B(c1) + (c1 ? std::to_string(n1) : ""), B(c2) + (c2 ? std::to_string(n2) : ""), "ban count", i);
        // the ticket service's answers and the error texts
        const std::int64_t status = PickFrom(r, std::vector<std::int64_t>{0, 200, 200, 403, 403, 401, 404, 500, 429, 400});
        std::string tb = body;
        const uint32_t tk = r.Below(4);
        if (tk == 0) {
            const std::int64_t exp = (std::int64_t)r.Below(3000000000u);
            tb = "{\"ticket\":\"okt1." + HexText(r, 10) + "\",\"exp\":" + std::to_string(exp);
            tb += r.Below(2) ? ",\"iat\":17000}" : "}";
        }
        if (tk == 1) {
            const std::string kind = PickFrom(r, std::vector<std::string>{"account", "machine", "address", "", "other"});
            tb = "{\"error\":\"banned\",\"kind\":\"" + kind + "\",\"reason\":" + JsonString(r) + ",\"until\":";
            tb += (r.Below(2) ? "\"" + TimeText(r) + "\"" : std::string("null")) + "}";
        }
        if (tk == 2) tb = "{\"message\":" + JsonString(r) + "}";
        TicketReply tr;
        const bool tok = ParseTicket(status, tb, tr);
        SameTextCounted(std::string(tok ? "1|" : "0|") + F(tr.ticket) + F(tr.exp) + F(tr.iat) + (tr.banned ? "banned" : "-"),
              BUF(okay_guard_backend_parse_ticket(status, A_(tb), o_, r_)), "ticket answer", i);
        SameTextCounted(B(IsBannedReply(status, tb)), B(okay_guard_backend_banned_reply(status, A_(tb))), "banned answer", i);
        SameTextCounted(ErrorText(status, tb), BUF(okay_guard_backend_error_text(status, A_(tb), o_, r_)), "error text", i);
    }
    std::printf("answers: %d of 20000 row lists read, %d rows\n", read, rows);
}

// ---- the ticket client: one script for each side, the same seed; every call logged

struct Script {
    std::map<int, InputRandom> gen;
    uint64_t seed;
    std::string log, text;
    std::int64_t now = 1700000000;
    double mono = 100.0;
    explicit Script(uint64_t s) : seed(s) {}
    InputRandom& R(int k) {
        auto it = gen.find(k);
        if (it == gen.end()) it = gen.emplace(k, InputRandom(seed * 31337ull + (uint64_t)k)).first;
        return it->second;
    }
    ticket::Reply Send(const std::string& req) {
        log += "send " + req + "\n";
        InputRandom& r = R(1);
        ticket::Reply y;
        const uint32_t k = r.Below(16);
        y.reached = k != 0;
        if (k <= 5) {
            y.status = 200;
            const uint32_t iatK = r.Below(4);
            const std::int64_t iat = iatK == 0 ? 0 : now + (iatK == 1 ? (std::int64_t)r.Below(600) - 300 : 0);
            const std::int64_t exp = (iat ? iat : now) + (std::int64_t)r.Below(400) - 20;
            const uint32_t t = r.Below(1000);
            y.body = "{\"ticket\":\"okt1.t" + std::to_string(t) + "\",\"exp\":" + std::to_string(r.Below(20) ? exp : 0) +
                     (iat ? ",\"iat\":" + std::to_string(iat) : std::string()) + "}";
            if (k == 5) y.body = r.Below(2) ? "{\"ticket\":\"x\",\"exp\":5}" : "not json";
        } else if (k == 6) {
            y.status = 403;
            y.body = "{\"error\":\"banned\",\"kind\":\"machine\",\"reason\":\"aimbot\",\"until\":\"2027-01-01T00:00:00Z\"}";
        } else if (k == 7 || k == 8) {
            y.status = 401;
        } else if (k == 9) {
            y.status = 404;
        } else if (k == 10) {
            y.status = 400;
            y.body = "{\"message\":\"bad aud\"}";
        } else {
            y.status = PickFrom(r, std::vector<std::int64_t>{408, 429, 500, 502, 503});
        }
        if (!y.reached) y.status = 0;
        return y;
    }
    std::int64_t Now() {
        log += "now\n";
        InputRandom& r = R(2);
        now += r.Below(4) == 0 ? (std::int64_t)r.Below(500) : 0;
        return now;
    }
    double Mono() {
        log += "mono\n";
        InputRandom& r = R(3);
        mono += 0.05 * r.Below(80);
        return mono;
    }
    void Sleep(double s) {
        char b[40];
        std::snprintf(b, sizeof b, "sleep %.17g\n", s);
        log += b;
        mono += s;
    }
    bool Refresh() { log += "refresh\n"; return R(5).Below(3) != 0; }
    // (the machine's hash and device id are not logged: the C++ asks for them as two arguments of one call, in an order
    // the compiler picks; each has its own sequence, so the order does not change their answers)
    std::string Hw() { return R(6).Below(3) ? std::string(64, 'a') : std::string(); }
    std::string Dev() { return R(7).Below(3) ? std::string("m1.v2.c3") : R(7).Below(2) ? std::string("bad") : std::string(); }
    void Banned() { log += "banned\n"; }
    bool SignedIn() { log += "signedin\n"; return R(9).Below(5) != 0; }
};
std::string DoubleBits(double d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    char b[20];
    std::snprintf(b, sizeof b, "%016llx", (unsigned long long)u);
    return b;
}
double FromBits(const std::string& hex) {
    const uint64_t u = std::stoull(hex, nullptr, 16);
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}
const uint8_t* OKAY_C PortHook(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len) {
    Script& s = *reinterpret_cast<Script*>(user);
    const std::string q(reinterpret_cast<const char*>(in), n);
    switch (kind) {
    case 1: {
        const ticket::Reply y = s.Send(q);
        s.text = std::string(y.reached ? "1 " : "0 ") + std::to_string(y.status) + "\n" + y.body;
        break;
    }
    case 2: s.text = std::to_string(s.Now()); break;
    case 3: s.text = DoubleBits(s.Mono()); break;
    case 4: s.Sleep(FromBits(q)); s.text.clear(); break;
    case 5: s.text = s.Refresh() ? "1" : "0"; break;
    case 6: s.text = s.Hw(); break;
    case 7: s.text = s.Dev(); break;
    case 8: s.Banned(); s.text.clear(); break;
    case 9: s.text = s.SignedIn() ? "1" : "0"; break;
    default: s.text.clear();
    }
    *len = s.text.size();
    return CBytes(s.text);
}
std::string ResultText(const ticket::Result& x) {
    return F((std::int64_t)x.outcome) + F(x.ticket) + F(x.exp) + F(x.expLocal) + F(x.skew) + F((std::int64_t)x.attempts) + F(x.signInRenewed ? "1" : "0") +
           F(x.fromCache ? "1" : "0") + x.message;
}
std::string ConfigText(const ticket::Config& c) {
    std::string s = F((std::int64_t)c.mode) + ticket::ModeName(c.mode) + "|" + F(c.audience) + (c.badLine ? "bad\n" : "-\n");
    for (const auto& kv : c.servers) s += kv.first + "=" + kv.second + "\n";
    return s;
}
std::string ConfigFile(InputRandom& r) {
    static const char* lines[] = {"mode required", "mode optional", "mode off", "mode try", "MODE Yes", "mode maybe", "mode", "mode off extra",
                                  "mode required now please", "audience arena-1", "audience bad!id", "audience a b", "server 203.0.113.7:45000 arena-2",
                                  "server 203.0.113.7:45000 off", "SERVER Host.Example:7777 eu-1", "server relay:ABCD arena-3", "server x",
                                  "server h:1 bad!", "# comment", "", "   ", "\tmode   optional  # trailing", "unknown 1", "audience  arena-9  "};
    std::string s;
    const uint32_t n = r.Below(7);
    for (uint32_t i = 0; i < n; ++i) {
        s += lines[r.Below(24)];
        s += r.Below(8) == 0 ? "\r\n" : "\n";
    }
    if (r.Below(15) == 0) s = DamagedText(r, s, " \t#\n", 4, true);
    return s;
}
ticket::JoinTarget TargetFor(InputRandom& r) {
    ticket::JoinTarget t;
    const uint32_t k = r.Below(5);
    t.host = k == 0 ? "203.0.113.7" : k == 1 ? "host.example" : k == 2 ? "Host.Example" : k == 3 ? "bad host" : "10.0.0.1";
    t.port = (uint16_t)(r.Below(2) ? 45000 : 7777);
    t.relayed = r.Below(5) == 0;
    t.relayCode = r.Below(2) ? "ABCD" : "x y";
    return t;
}

void Tickets(InputRandom& r) {
    for (int i = 0; i < 6000; ++i) {
        const std::string t = ConfigFile(r);
        SameTextCounted(ConfigText(ticket::ParseConfig(t)), BUF(okay_guard_backend_parse_config(A_(t), o_, r_)), "config", i);
        const ticket::JoinTarget jt = TargetFor(r);
        SameTextCounted(jt.Where() + "|" + ticket::AudienceFor(ticket::ParseConfig(t), jt),
              BUF(okay_guard_backend_audience_for(A_(t), A_(jt.host), jt.port, jt.relayed, A_(jt.relayCode), o_, r_)), "audience for", i);
        const std::string m = PickFrom(r, std::vector<std::string>{"off", " Required ", "TRY", "0", "1", "yes", "no", "false", "true", "x", ""});
        ticket::Mode mode = ticket::Mode::Off;
        const bool ok = ticket::ParseMode(m, mode);
        SameTextCounted(ok ? std::to_string((int)mode) : "-1", std::to_string(okay_guard_backend_parse_mode(A_(m))), "mode", i);
    }
    int acquired = 0, ok = 0, decided = 0;
    for (int session = 0; session < 1500; ++session) {
        const uint64_t seed = r.Next();
        Script a(seed), b(seed);
        ticket::Options o;
        if (r.Below(2)) {
            o.maxAttempts = (int)r.Below(6) - 1;
            o.deadlineSeconds = 0.5 * r.Below(30);
            o.backoffSeconds = r.Below(5) == 0 ? 0.0 : 0.1 * r.Below(10);
            o.backoffMaxSeconds = 0.5 * r.Below(8);
            o.minUsefulSeconds = (std::int64_t)r.Below(60);
            o.skewWarnSeconds = (std::int64_t)r.Below(300);
        }
        const uint32_t have = r.Below(512);
        o.now = [&a] { return a.Now(); };
        o.mono = [&a] { return a.Mono(); };
        o.sleep = [&a](double s) { a.Sleep(s); };
        if (have & 16) o.refreshSignIn = [&a] { return a.Refresh(); };
        ticket::Transport tr;
        if (have & 1) tr = [&a](const Request& q) { return a.Send(ReqText(q)); };
        ticket::Client c(tr, o);
        ticket::Hooks hk;
        if (have & 32) hk.hwHash = [&a] { return a.Hw(); };
        if (have & 64) hk.deviceId = [&a] { return a.Dev(); };
        if (have & 128) hk.onBanned = [&a] { a.Banned(); };
        if (have & 256) hk.signedIn = [&a] { return a.SignedIn(); };
        const uint64_t h = okay_guard_backend_tc_new(o.maxAttempts, o.deadlineSeconds, o.backoffSeconds, o.backoffMaxSeconds, o.minUsefulSeconds,
                                                     o.skewWarnSeconds);
        const int calls = 1 + (int)r.Below(12);
        for (int k = 0; k < calls; ++k) {
            const uint32_t what = r.Below(10);
            if (what < 6) {
                const std::string aud = r.Below(8) ? "arena-" + std::to_string(r.Below(3)) : "bad id!";
                const std::string hw = r.Below(3) ? std::string() : HwHash(r);
                const std::string cnf = r.Below(3) ? std::string() : HexText(r, 43);
                const std::string dev = r.Below(3) ? std::string() : r.Below(2) ? "m.v.c" : "nodots";
                const ticket::Result x = c.Acquire(aud, hw, cnf, dev);
                ++acquired;
                ok += x.outcome == ticket::Outcome::Ok;
                SameTextCounted(ResultText(x), BUF(okay_guard_backend_tc_acquire(h, have, PortHook, reinterpret_cast<uint64_t>(&b), A_(aud), A_(hw), A_(cnf), A_(dev), o_, r_)),
                      "acquire", acquired);
            } else if (what < 9) {
                const std::string cfg = ConfigFile(r);
                const ticket::JoinTarget jt = TargetFor(r);
                const std::string cnf = r.Below(3) ? std::string() : HexText(r, 43);
                const ticket::Decision d = ticket::Decide(ticket::ParseConfig(cfg), c, hk, jt, cnf);
                ++decided;
                SameTextCounted(F(d.allow ? "1" : "0") + F(d.useTicket ? "1" : "0") + F(d.ticket) + F((std::int64_t)d.outcome) + d.message,
                      BUF(okay_guard_backend_decide(h, have, PortHook, reinterpret_cast<uint64_t>(&b), A_(cfg), A_(jt.host), jt.port, jt.relayed,
                                                    A_(jt.relayCode), A_(cnf), o_, r_)), "decide", decided);
            } else {
                c.Forget();
                okay_guard_backend_tc_forget(h);
            }
            SameTextCounted(a.log + std::to_string(c.Cached()), b.log + std::to_string(okay_guard_backend_tc_cached(h)), "ticket calls", acquired + decided);
            a.log.clear();
            b.log.clear();
        }
        okay_guard_backend_tc_free(h);
    }
    std::printf("ticket client: %d acquired (%d good), %d join decisions\n", acquired, ok, decided);
}

void Timing(InputRandom& r) {
    std::vector<std::string> bodies;
    for (int i = 0; i < 500; ++i) bodies.push_back(RowsBody(r));
    size_t sink = 0;
    const double c = BestSeconds([&] { for (const auto& b : bodies) { std::vector<Ban> v; sink += ParseBans(b, v); } });
    const double o = BestSeconds([&] { for (const auto& b : bodies) sink += BUF(okay_guard_backend_parse_bans(A_(b), 0, o_, r_)).size(); });
    TimingLine("ban rows", c, o, 500, "body");
    const std::string uid = "0123abcd-0123-4567-89ab-0123456789ab", why = "aimbot seen in replay";
    const double c2 = BestSeconds([&] { for (int i = 0; i < 2000; ++i) { Request q; sink += BanPlayer(uid, "", why, 0, i, 1, q, nullptr); } });
    const double o2 = BestSeconds([&] {
        for (int i = 0; i < 2000; ++i) sink += BUF(okay_guard_backend_ban_player(A_(uid), nullptr, 0, A_(why), 0, i, 1, o_, r_)).size();
    });
    TimingLine("ban request", c2, o2, 2000, "call");
    if (sink == 1) std::fprintf(stderr, "-\n");
}

} // namespace

int main() {
    InputRandom r(0xbac4e9dull);
    Values(r);
    ReportCount("values", compared, bad);
    compared = bad = 0;
    Builders(r);
    ReportCount("requests", compared, bad);
    compared = bad = 0;
    Parsers(r);
    ReportCount("answers", compared, bad);
    compared = bad = 0;
    Tickets(r);
    ReportCount("tickets", compared, bad);
    if (TimingWanted()) Timing(r);
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
