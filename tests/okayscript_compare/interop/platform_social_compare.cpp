// The community features' pure text and JSON parts (engine/include/okay/Platform/Account/AccountDetail.hpp's text helpers,
// Privacy.hpp, the row helpers and the request builders and answer readers of Friends.hpp, Admin.hpp, Forums.hpp,
// Messages.hpp, Parties.hpp, Profiles.hpp, Servers.hpp, Workshop.hpp and Invites.hpp, and engine/include/okay/Net/JoinLink.hpp)
// against the OkayScript port (okayscript/engine/platform/account_text.okay, social_rows.okay, privacy.okay, social.okay,
// okayscript/engine/net/join_link.okay, through social_c.okay's call-by-number interface, compiled with `okayscript build
// --emit obj` and linked here). Inputs: PostgREST answers built from rows of every field the headers read (strings with
// every escape, numbers, null, true and false, nested objects and arrays, braces inside strings) and damaged; names and
// emails; server times good and bad; network reasons; join links from parts and damaged; invites of every kind and status
// at random times; block-list sessions. Each header's own copy of SplitObjects, Field and JStr is compared with the
// port's kind for it. Every answer: the same fields, byte for byte. Our own code.
#include "c_abi.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Admin, Parties and Profiles keep their row helpers private; the test calls them in place.
#define private public
#include "okay/Platform/Admin.hpp"
#include "okay/Platform/Forums.hpp"
#include "okay/Platform/Friends.hpp"
#include "okay/Platform/Invites.hpp"
#include "okay/Platform/Messages.hpp"
#include "okay/Platform/Parties.hpp"
#include "okay/Platform/Privacy.hpp"
#include "okay/Platform/Profiles.hpp"
#include "okay/Platform/Servers.hpp"
#include "okay/Platform/Workshop.hpp"
#undef private

#include "compare_util.hpp"

extern "C" {
OKAY_C uint64_t okay_platform_social_call(int32_t op, const uint8_t* in, uint64_t n, uint8_t* out, uint64_t room);
}

namespace {

namespace ad = okay::account::detail;
namespace pv = okay::privacy;

// ---- the field framing (engine.platform.c_fields)
std::string P(const std::string& s) { return std::to_string(s.size()) + ":" + s; }
std::string PI(long long v) { return P(std::to_string(v)); }
std::string PU(unsigned long long v) { return P(std::to_string(v)); }
std::string PB(bool b) { return P(b ? "1" : "0"); }
std::string PL(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += P(x);
    return P(s);
}
std::string Ok(int op, const std::string& in) {
    return RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_social_call(op, CBytes(in), in.size(), o, room); });
}

int g_n = 0, g_bad = 0;
long g_found = 0;   // how many answers had something in them (that the inputs reach the readers' paths)
void Same(const std::string& want, int op, const std::string& in, const char* what) {
    ++g_n;
    if (!SameTextShown(want, Ok(op, in), what, g_n)) ++g_bad;
}
void Report(const char* name) {
    ReportCount(name, g_n, g_bad);
    g_n = g_bad = 0;
}

// ---- inputs

const char* const kKeys[] = {"id", "body", "sender", "recipient", "created_at", "edited", "reply_to", "title", "author", "author_name",
                             "description", "kind", "storage_path", "downloads", "status", "review_note", "reviews_locked", "featured",
                             "platforms", "package_kind", "sender_name", "link", "game_version", "target", "expires_at", "dm_from",
                             "calls_from", "friend_requests", "profile_visibility", "online_visibility", "k", "ids", "", "a b",
                             "showcase", "username"};
constexpr uint32_t kKeyN = sizeof(kKeys) / sizeof(kKeys[0]);
std::string Key(InputRandom& r) { return kKeys[r.Below(kKeyN)]; }

std::string IsoText(InputRandom& r) {
    static const char* const kTimes[] = {"2023-11-14T22:13:20", "2023-11-14T22:13:20.123456+00:00", "2024-02-29T00:00:00Z",
                                         "1970-01-01T00:00:00", "1969-12-31T23:59:59", "2023-02-30T10:00:60", "2099-12-31 23:59:59",
                                         "2023-1-14T22:13:20", "2023-13-01T00:00:00", "+023-11-14T22:13:20", "2023-11-14", "",
                                         "2026-12-08T01:02:03+02:00", "9999-12-31T23:59:59", "2023-11-14t22:13:20", "abcd-ef-ghTij:kl:mn"};
    if (r.Below(3) == 0) {
        char b[48];
        const uint32_t y = 1960 + r.Below(150);
        const uint32_t mo = r.Below(14);
        const uint32_t d = r.Below(33);
        const uint32_t h = r.Below(26);
        const uint32_t mi = r.Below(62);
        const uint32_t se = r.Below(62);
        std::snprintf(b, sizeof b, "%04u-%02u-%02uT%02u:%02u:%02u", y, mo, d, h, mi, se);
        return b;
    }
    return kTimes[r.Below(sizeof(kTimes) / sizeof(kTimes[0]))];
}
std::string Uuid(InputRandom& r) {
    static const char* hex = "0123456789abcdefABCDEF";
    std::string s;
    for (int i = 0; i < 36; ++i) s += (i == 8 || i == 13 || i == 18 || i == 23) ? '-' : hex[r.Below(r.Below(5) == 0 ? 22 : 16)];
    if (r.Below(8) == 0) s = DamagedText(r, s, "-gx0", 4, false);
    return s;
}
std::string Name(InputRandom& r) {
    static const char* const kNames[] = {"maya", "alex.doe@x.com", " @x.com", "@", "  bob  @mail", "Zoë", "a@b@c", "", "x y",
                                         "\t@", "kim\n@x", "Player"};
    return kNames[r.Below(sizeof(kNames) / sizeof(kNames[0]))];
}
// A piece of a JSON string's inside (escapes good and bad).
std::string StrPiece(InputRandom& r) {
    static const char* const kPieces[] = {"abc", "\\\"", "\\\\", "\\n", "\\t", "\\r", "\\/", "\\b", "\\f", "\\u0041", "\\u00e9",
                                          "\\u20ac", "\\ud83c\\udfae", "\\ud83c", "\\udfae", "\\u12", "\\uZZZZ", "\\x", "{", "}", "[",
                                          "]", ",", ":", " ", "\xc3\xa9", "null", "true", "\"id\"", ".exe", "https://", "\\"};
    return kPieces[r.Below(sizeof(kPieces) / sizeof(kPieces[0]))];
}
std::string JsonStr(InputRandom& r) {
    switch (r.Below(8)) {
    case 0: return "\"" + IsoText(r) + "\"";
    case 1: return "\"" + Uuid(r) + "\"";
    case 2: return "\"" + Name(r) + "\"";
    default: break;
    }
    std::string s = "\"";
    const uint32_t n = r.Below(6);
    for (uint32_t i = 0; i < n; ++i) s += StrPiece(r);
    return s + "\"";
}
std::string Ws(InputRandom& r) {
    static const char* const kWs[] = {"", "", "", " ", "  ", "\t", "\n", " \r\n "};
    return kWs[r.Below(8)];
}
std::string Number(InputRandom& r) {
    static const char* const kNums[] = {"0", "-1", "42", "3.5", "-0.25", "1e20", "1E-3", "9223372036854775807", "9223372036854775808",
                                        "-9223372036854775808", "99999999999999999999", "2147483648", "12", "007", "1.0", "123456789"};
    return kNums[r.Below(sizeof(kNums) / sizeof(kNums[0]))];
}
std::string Value(InputRandom& r, int depth);
std::string Obj(InputRandom& r, int depth) {
    std::string s = "{" + Ws(r);
    const uint32_t n = r.Below(7);
    for (uint32_t i = 0; i < n; ++i) {   // one draw per statement: the order of draws inside an expression is not fixed
        if (i) s += "," + Ws(r);
        s += "\"" + Key(r) + "\"";
        s += Ws(r) + ":";
        s += Ws(r);
        s += Value(r, depth + 1);
    }
    s += Ws(r);
    return s + "}";
}
std::string Value(InputRandom& r, int depth) {
    switch (r.Below(12)) {
    case 0: case 1: case 2: case 3: return JsonStr(r);
    case 4: case 5: return Number(r);
    case 6: return r.Below(2) ? "true" : "false";
    case 7: return "null";
    case 8:
        if (depth < 3) return Obj(r, depth);
        return JsonStr(r);
    case 9: {
        if (depth >= 3) return "[]";
        std::string s = "[";
        const uint32_t n = r.Below(5);
        static const char* const kPlat[] = {"\"windows\"", "\"android\"", "\"ios\"", "\"web\"", "\"mac\"", "1", "null"};
        for (uint32_t i = 0; i < n; ++i) {
            if (i) s += "," + Ws(r);
            s += r.Below(2) ? std::string(kPlat[r.Below(7)]) : Value(r, depth + 1);
        }
        return s + "]";
    }
    default: return JsonStr(r);
    }
}
std::string Answer(InputRandom& r) {
    std::string s;
    switch (r.Below(5)) {
    case 0: s = Obj(r, 0); break;
    case 1: {
        s = "[";
        const uint32_t n = r.Below(5);
        for (uint32_t i = 0; i < n; ++i) {
            if (i) s += "," + Ws(r);
            s += Obj(r, 0);
        }
        s += "]";
        break;
    }
    case 2: {
        s = "[" + Ws(r);
        const uint32_t n = 1 + r.Below(3);
        for (uint32_t i = 0; i < n; ++i) s += (i ? "," : "") + Obj(r, 0);
        s += Ws(r) + "]";
        break;
    }
    default: {
        // a row of the fields the readers look at, well formed
        s = "[{";
        const uint32_t n = 3 + r.Below(10);
        for (uint32_t i = 0; i < n; ++i) {
            s += (i ? ",\"" : "\"") + std::string(kKeys[r.Below(26)]) + "\":";
            s += Value(r, 1);
        }
        s += "}]";
    }
    }
    if (r.Below(4) == 0) s = DamagedText(r, s, "{}[]\":,\\ n", 10, true);
    return s;
}
std::string PickKey(InputRandom& r, const std::string& json) {
    // usually a key that is in the text
    if (r.Below(4) != 0) {
        const size_t q = json.empty() ? std::string::npos : json.find('"', r.Below(uint32_t(json.size())));
        if (q != std::string::npos) {
            const size_t e = json.find('"', q + 1);
            if (e != std::string::npos && e - q < 30) return json.substr(q + 1, e - q - 1);
        }
    }
    return Key(r);
}

std::string NetReason(InputRandom& r) {
    static const char* const kParts[] = {"connect: cannot resolve host: api.x", "connect: connect timed out", "connect: refused",
                                         "tls: certificate not verified", "io: reset", "proxy: 407", "winhttp error 12029",
                                         "winhttp error 12152", "winhttp error 12038", "winhttp error 12180", "winhttp error 99999999",
                                         "winhttp error ", "timeout", "proxy-auth", "bad-url", "?q=1&k=secret", "?", " ", "\r\n", "\t",
                                         "abc", "12030", "connect: ", "tls:", "https://x/y?token=1 z"};
    std::string s;
    const uint32_t n = r.Below(5);
    for (uint32_t i = 0; i < n; ++i) s += kParts[r.Below(sizeof(kParts) / sizeof(kParts[0]))];
    if (r.Below(10) == 0) s += std::string(150 + r.Below(40), 'x');
    if (r.Below(5) == 0) s = DamagedText(r, s, "? \r\n0", 5, true);
    return s;
}

std::string LinkText(InputRandom& r) {
    static const char* const kParams[] = {"game=Arena", "game=Star%20Arena", "game=a+b", "addr=203.0.113.7:45000", "addr=", "relay=relay.x:45100",
                                          "code=K7Q-29X", "code=", "room=match-2", "name=EU%201", "host=maya", "pass=s3cret", "pass=",
                                          "pw=1", "pw=0", "ver=1.2.3", "ver=0123456789012345678901234567890123456789012345", "eng=0.9",
                                          "kind=exported", "kind=project", "kind=dedicated", "kind=other", "p=3", "p=0", "p=100001",
                                          "max=8", "max=8x", "max=99999999999999", "inv=12", "inv=2147483648", "inv=-1", "x=1", "=",
                                          "game", "%zz", "%4", "%41%42", "game=%C3%A9"};
    std::string s = r.Below(8) == 0 ? "okay://JOIN?" : "okay://join?";
    if (r.Below(12) == 0) s = "host:1234";
    if (r.Below(2)) s += r.Below(2) ? "game=Arena&addr=203.0.113.7:45000&" : "relay=r.x:1&code=K7Q&";   // a usable link half the time
    const uint32_t n = r.Below(8);
    for (uint32_t i = 0; i < n; ++i) s += (i ? "&" : "") + std::string(kParams[r.Below(sizeof(kParams) / sizeof(kParams[0]))]);
    if (r.Below(4) == 0) s += r.Below(2) ? " \r\n" : "\n";
    if (r.Below(5) == 0) s = DamagedText(r, s, "&=%+ ", 5, true);
    return s;
}

okay::GameInvite Invite(InputRandom& r, long now) {
    static const char* const kKinds[] = {"game", "party", "server", "room", "", "other"};
    static const char* const kStatus[] = {"pending", "accepted", "declined", "cancelled", "expired", "x"};
    static const char* const kTitles[] = {"Star Arena", "", "a", "My \"Game\"", "Zoë"};
    okay::GameInvite g;
    g.id = r.Below(6) == 0 ? -long(r.Below(5)) : long(r.Below(400));
    g.senderId = Uuid(r);
    g.recipientId = Uuid(r);
    g.senderName = r.Below(4) == 0 ? std::string() : Name(r);
    g.kind = kKinds[r.Below(6)];
    g.title = kTitles[r.Below(5)];
    if (r.Below(10) == 0) g.title = std::string(130, 't');
    g.link = LinkText(r);
    g.gameVersion = r.Below(5) == 0 ? std::string(50, 'v') : "1.0";
    g.target = r.Below(2) ? "exported" : "";
    g.status = kStatus[r.Below(6)];
    g.created = r.Below(4) == 0 ? 0 : now - long(r.Below(40000));
    const uint32_t e = r.Below(4);
    g.expires = e == 0 ? 0 : now - 20000 + long(r.Below(60000));
    return g;
}
std::string InviteFields(const okay::GameInvite& g) {
    return P(PI(g.id) + P(g.senderId) + P(g.recipientId) + P(g.senderName) + P(g.kind) + P(g.title) + P(g.link) + P(g.gameVersion) +
             P(g.target) + P(g.status) + PI(g.created) + PI(g.expires));
}
std::string ViewOut(const okay::InviteView& v) { return PI(int(v.state)) + PB(v.canAccept) + P(v.text) + P(v.sub); }
std::string EventsOut(const std::vector<okay::chat::Event>& evs) {
    std::string all;
    for (const auto& e : evs)
        all += P(PI(int(e.kind)) + P(e.fromUid) + P(e.fromName) + P(e.text) + P(e.peerUid) + PI(e.groupId) + PI(e.messageId) + PI(e.inviteId));
    return P(all);
}
std::string LinkOut(const okay::JoinLink& l) {
    return P(l.game) + P(l.addr) + P(l.relay) + P(l.code) + P(l.room) + P(l.name) + P(l.password) + PB(l.needsPassword) + P(l.host) +
           P(l.version) + P(l.engine) + P(l.target) + PI(l.players) + PI(l.maxPlayers) + PI(l.inviteId);
}

std::string Text(InputRandom& r) {
    std::string s;
    const uint32_t n = r.Below(6);
    for (uint32_t i = 0; i < n; ++i) s += StrPiece(r);
    if (r.Below(3) == 0) s += char(r.Next() >> 56);
    if (r.Below(4) == 0) s = DamagedText(r, s, "\"\\\r\n\t ", 6, true);
    return s;
}

}  // namespace

int main() {
    InputRandom r(0x50c1a1f00dULL);
    const long now = 1765000000L;

    // ---- AccountDetail: names, JSON readers, times, percent-encoding, reasons, server address
    for (int i = 0; i < 20000; ++i) {
        std::string name = Name(r);
        if (r.Below(3) == 0) {
            name = Text(r) + "@";
            name += Text(r);
        }
        const std::string uid = r.Below(4) == 0 ? Text(r) : Uuid(r);
        Same(P(okay::account::PublicName(name, uid)), 1, P(name) + P(uid), "PublicName");
        const std::string t = Text(r);
        Same(P(ad::JsonEscape(t)), 2, P(t), "JsonEscape");
        Same(P(okay::Friends::JStr(t)), 22, P(t) + PI(0), "Friends::JStr");
    }
    Report("account names and escapes");
    for (int i = 0; i < 30000; ++i) {
        const std::string json = Answer(r);
        const std::string key = PickKey(r, json);
        const size_t q = json.empty() ? 0 : r.Below(uint32_t(json.size() + 2));
        std::string out;
        const size_t end = ad::JsonReadString(json, q, out);
        Same(PU(end) + P(out), 3, P(json) + PU(q), "JsonReadString");
        const std::string field = ad::JsonField(json, key);
        g_found += !field.empty();
        Same(P(field), 4, P(json) + P(key), "JsonField");
        Same(PL(ad::JsonStringArray(json, key)), 5, P(json) + P(key), "JsonStringArray");
        Same(PL(ad::JsonFieldValues(json, key)), 6, P(json) + P(key), "JsonFieldValues");
        std::vector<std::string> nums;
        for (long v : ad::JsonNumberValues(json, key)) nums.push_back(std::to_string(v));
        Same(PL(nums), 7, P(json) + P(key), "JsonNumberValues");
    }
    Report("account JSON readers");
    std::printf("fields found: %ld\n", g_found);
    g_found = 0;
    for (int i = 0; i < 40000; ++i) {
        const std::string t = r.Below(5) == 0 ? DamagedText(r, IsoText(r), "0123456789-T: ", 14, true) : IsoText(r);
        Same(PI(ad::ParseIsoUtc(t)), 8, P(t), "ParseIsoUtc");
        const std::string s = Text(r);
        Same(P(ad::PercentEncode(s)), 9, P(s), "PercentEncode");
        Same(P(okay::Admin::Url(s)), 23, P(s), "Admin::Url");
        Same(P(okay::Workshop::Url(s)), 23, P(s), "Workshop::Url");
        const std::string why = NetReason(r);
        Same(P(ad::PlainNetReason(why)), 10, P(why), "PlainNetReason");
        Same(P(ad::NotReachedMessage("Couldn't reach the server.", why)), 11, P("Couldn't reach the server.") + P(why), "NotReachedMessage");
        static const char* const kCfg[] = {" https://x.y/ \r\n", "http", "ftp://a", "", "  http://a", "\rhttp://b", "https://ok",
                                           "HTTP://up", " \n", "http\r\n "};
        const std::string cfg = r.Below(4) == 0 ? Text(r) : kCfg[r.Below(10)];
        Same(P(ad::ChooseServerUrl(cfg, "https://built.in")), 12, P(cfg) + P("https://built.in"), "ChooseServerUrl");
    }
    Report("times, encoding, reasons");

    // ---- each header's own SplitObjects, Field and JStr
    for (int i = 0; i < 30000; ++i) {
        const std::string json = Answer(r);
        Same(PL(okay::Admin::SplitObjects(json)), 20, P(json) + PI(1), "Admin::SplitObjects");
        const std::string guarded = PL(okay::Forums::SplitObjects(json));
        Same(guarded, 20, P(json) + PI(0), "Forums::SplitObjects");
        for (const auto& other : {PL(okay::Friends::SplitObjects(json)), PL(okay::Messages::SplitObjects(json)),
                                  PL(okay::Parties::SplitObjects(json)), PL(okay::Profiles::SplitObjects(json)),
                                  PL(okay::Servers::SplitObjects(json)), PL(okay::Workshop::SplitObjects(json))}) {
            ++g_n;
            if (!SameTextShown(guarded, other, "SplitObjects copies", g_n)) ++g_bad;
        }
        const std::vector<std::string> objs = okay::Forums::SplitObjects(json);
        const std::string obj = objs.empty() || r.Below(5) == 0 ? json : objs[r.Below(uint32_t(objs.size()))];
        const std::string key = PickKey(r, obj);
        const std::string in = P(obj) + P(key);
        Same(P(okay::Admin::Field(obj, key)), 21, in + PI(0), "Admin::Field");
        Same(P(okay::Forums::Field(obj, key)), 21, in + PI(0), "Forums::Field");
        Same(P(okay::Messages::Field(obj, key)), 21, in + PI(0), "Messages::Field");
        Same(P(okay::Servers::Field(obj, key)), 21, in + PI(0), "Servers::Field");
        Same(P(okay::Friends::Field(obj, key)), 21, in + PI(1), "Friends::Field");
        Same(P(okay::Parties::Field(obj, key)), 21, in + PI(2), "Parties::Field");
        Same(P(okay::Profiles::Field(obj, key)), 21, in + PI(3), "Profiles::Field");
        Same(P(okay::Workshop::Field(obj, key)), 21, in + PI(4), "Workshop::Field");
        Same(P(okay::Profiles::RawField(obj, key)), 24, in, "Profiles::RawField");
        std::string flat;
        for (const auto& kv : okay::Profiles::FlatObject(obj)) flat += P(kv.first) + P(kv.second);
        Same(P(flat), 25, P(obj), "Profiles::FlatObject");
        Same(PL(okay::Profiles::Array(obj, key)), 26, in, "Profiles::Array");
        const std::string t = Text(r) + (r.Below(2) ? "\r\t\n" : "");
        Same(P(okay::Admin::JStr(t)), 22, P(t) + PI(1), "Admin::JStr");
        for (const auto& other : {okay::Forums::JStr(t), okay::Messages::JStr(t), okay::Profiles::JStr(t), okay::Servers::JStr(t),
                                  okay::Workshop::JStr(t)})
            Same(P(other), 22, P(t) + PI(1), "JStr copies");
        Same(P(okay::Parties::JStr(t)), 22, P(t) + PI(2), "Parties::JStr");
        Same(P(okay::Friends::Trim(t)), 27, P(t), "Friends::Trim");
        Same(P(okay::Profiles::Trim(t)), 27, P(t), "Profiles::Trim");
        Same(P(okay::Friends::Upper(t)), 28, P(t), "Friends::Upper");
        Same(PI(okay::Friends::ParseIso(t)), 8, P(t), "Friends::ParseIso");
    }
    Report("row helpers of every header");

    // ---- Privacy
    for (int i = 0; i < 40000; ++i) {
        static const char* const kBodies[] = {"PGRST205", "42P01", "relation \"x\" does not exist", "okay_rule:you_blocked",
                                              "{\"message\":\"okay_rule:dm_friends\"}", "okay_rule:dm_nobody_x", "okay_rule:too_long",
                                              "okay_rule:", "okay_rule:rate_limited.", "okay_rule:invite_friends2", "okay_rule:calls_nobody",
                                              "okay_rule:calls_friends", "okay_rule:friend_requests_off", "nothing", ""};
        std::string body;
        const uint32_t n = r.Below(3);
        for (uint32_t k = 0; k < n; ++k) body += kBodies[r.Below(15)];
        if (r.Below(4) == 0) body = DamagedText(r, body, "_ok:", 4, true);
        static const long kStatus[] = {0, 200, 400, 401, 403, 404, 500, 409};
        const long st = kStatus[r.Below(8)];
        Same(PB(pv::IsMissingTable(st, body)), 30, PI(st) + P(body), "IsMissingTable");
        const pv::Rule rule = pv::ParseRule(body);
        Same(PI(int(rule)), 31, P(body), "ParseRule");
        const int rn = int(r.Below(13)) - 1;
        Same(P(pv::RuleText(pv::Rule(rn))), 32, PI(rn), "RuleText");
        const std::string maybe = r.Below(2) ? std::string(pv::RuleText(pv::Rule(r.Below(11)))) : body;
        Same(PB(pv::IsRuleText(maybe)), 33, P(maybe), "IsRuleText");
        okay::account::ApiResponse resp;
        resp.reached = r.Below(2) == 0;
        resp.body = body;
        const std::string fb = r.Below(2) ? "" : "Try again.";
        Same(P(pv::FailureText(resp, fb)), 34, PB(resp.reached) + P(body) + P(fb), "FailureText");
        const int v = int(r.Below(5)) - 1;
        Same(P(pv::ReachWord(v)), 35, PI(v), "ReachWord");
        static const char* const kWords[] = {"everyone", "friends", "nobody", "Friends", "", "x"};
        const std::string w = kWords[r.Below(6)];
        Same(PI(pv::ReachFromWord(w, 7)), 36, P(w) + PI(7), "ReachFromWord");
        pv::Settings s;
        s.dmFrom = int(r.Below(4)); s.profileVis = int(r.Below(4)); s.onlineVis = int(r.Below(4));
        s.friendRequests = int(r.Below(4)); s.callsFrom = int(r.Below(4));
        const std::string js = pv::SettingsJson(s);
        Same(P(js), 37, PI(s.dmFrom) + PI(s.profileVis) + PI(s.onlineVis) + PI(s.friendRequests) + PI(s.callsFrom), "SettingsJson");
        const std::string sb = r.Below(3) == 0 ? DamagedText(r, "[" + js + "]", "\":,x", 4, true) : (r.Below(2) ? "[" + js + "]" : Answer(r));
        pv::Settings got;
        got.dmFrom = 9;
        const bool ok = pv::SettingsFromBody(sb, got);
        Same(PB(ok) + PI(got.dmFrom) + PI(got.profileVis) + PI(got.onlineVis) + PI(got.friendRequests) + PI(got.callsFrom), 38, P(sb),
             "SettingsFromBody");
        static const char* const kOps[] = {"+u1|maya", "-u2|", "+u3", "-", "+", "x|y", "+|n", "-u4|a|b", "", "+u5|"};
        const std::string os = r.Below(3) == 0 ? Text(r) : kOps[r.Below(10)];
        pv::PendingOp po;
        po.uid = "?"; po.name = "?"; po.block = false;
        const bool dok = pv::DecodeOp(os, po);
        Same(PB(dok) + P(po.uid) + P(po.name) + PB(po.block), 40, P(os), "DecodeOp");
        static const char* const kMarks[] = {"", "maya", "bob"};
        const std::string m = kMarks[r.Below(3)], u = kMarks[r.Below(3)];
        Same(PI(int(pv::ClassifyLocalList(m, u))), 41, P(m) + P(u), "ClassifyLocalList");
    }
    for (int i = 0; i < 6000; ++i) {
        static const char* const kUids[] = {"a", "b", "c", "aa", "B", "\xc3\xa9", ""};
        std::set<std::string> server;
        std::vector<std::string> serverList;
        const uint32_t ns = r.Below(5);
        for (uint32_t k = 0; k < ns; ++k) { const std::string u = kUids[r.Below(7)]; server.insert(u); serverList.push_back(u); }
        std::vector<pv::PendingOp> ops;
        std::string steps;
        const uint32_t nsteps = r.Below(8);
        for (uint32_t k = 0; k < nsteps; ++k) {
            const std::string u = kUids[r.Below(7)], nm = Name(r);
            const bool b = r.Below(2) == 0;
            pv::QueueOp(ops, u, nm, b);
            steps += P(P(u) + P(nm) + PB(b));
        }
        std::vector<std::string> enc;
        for (const auto& o : ops) enc.push_back(pv::EncodeOp(o));
        const std::set<std::string> shown = pv::ApplyPending(server, ops);
        Same(PL(enc) + PL(std::vector<std::string>(shown.begin(), shown.end())), 39, PL(serverList) + P(steps), "QueueOp/ApplyPending");
    }
    Report("privacy rules, settings, block lists");

    // ---- JoinLink
    for (int i = 0; i < 40000; ++i) {
        const std::string t = LinkText(r);
        okay::JoinLink l;
        const bool ok = okay::JoinLink::Parse(t, l);
        g_found += ok;
        Same(PB(ok) + LinkOut(l) + P(l.Format()) + PB(l.Full()) + PB(l.Relayed()) + PB(l.Valid()) + P(l.Where()), 50, P(t), "JoinLink::Parse");
        okay::JoinLink m;
        m.game = Text(r); m.addr = r.Below(2) ? "1.2.3.4:5" : ""; m.relay = r.Below(2) ? Text(r) : ""; m.code = r.Below(2) ? "K-1" : "";
        m.room = Text(r); m.name = Text(r); m.password = r.Below(3) ? "" : Text(r); m.needsPassword = r.Below(2) == 0;
        m.host = Name(r); m.version = Text(r); m.engine = Text(r); m.target = r.Below(2) ? "project" : "";
        m.players = int(r.Below(10)) - 2; m.maxPlayers = int(r.Below(10)) - 2; m.inviteId = long(r.Below(100)) - 5;
        Same(P(m.Format()), 51, LinkOut(m), "JoinLink::Format");
        const std::string u = r.Below(2) ? t : m.Format();
        okay::JoinLink a, b;
        okay::JoinLink::Parse(t, a);
        okay::JoinLink::Parse(u, b);
        Same(PB(a.SameSession(b)), 52, P(t) + P(u), "SameSession");
        static const char* const kCounts[] = {"", "0", "1", "100000", "100001", "12x", "-3", "+3", "9999999999999", "99999999999999", "007",
                                              "0000000000012", "00000000000012"};
        const std::string c = kCounts[r.Below(13)];
        long long cap = r.Below(2) ? 100000 : okay::JoinLink::kMaxInviteId;
        if (r.Below(4) == 0) cap = 100000000000000LL;   // a cap past 13 digits: the length rule alone decides
        Same(PI(okay::JoinLink::Count(c, cap)), 53, P(c) + PI(cap), "Count");
        const std::string s = Text(r);
        Same(P(okay::JoinLink::Enc(s)), 54, P(s), "Enc");
        const std::string d = r.Below(2) ? okay::JoinLink::Enc(s) : DamagedText(r, s, "%+0aF", 5, true);
        Same(P(okay::JoinLink::Dec(d)), 55, P(d), "Dec");
    }
    Report("join links");
    std::printf("links read: %ld\n", g_found);
    g_found = 0;

    // ---- Friends' feed, Admin, Parties, Messages
    for (int i = 0; i < 8000; ++i) {
        static const char* const kActors[] = {"maya", "bob", "me", ""};
        static const char* const kIds[] = {"u1", "u2", "me-id", ""};
        static const char* const kEvKinds[] = {"online", "playing", "achievement", "publish"};
        static const char* const kDetails[] = {"", "Star Arena", "MyGame-7"};
        std::vector<okay::FriendEvent> evs;
        std::string items;
        const uint32_t n = r.Below(12);
        for (uint32_t k = 0; k < n; ++k) {
            okay::FriendEvent e;
            e.actor = kActors[r.Below(4)];
            e.actorId = kIds[r.Below(4)];
            e.kind = kEvKinds[r.Below(4)];
            e.detail = kDetails[r.Below(3)];
            e.when = r.Below(5) == 0 ? 0 : now - long(r.Below(1300000));
            evs.push_back(e);
            items += P(P(e.actor) + P(e.actorId) + P(e.kind) + P(e.detail) + PI(e.when));
        }
        const std::string myId = r.Below(3) ? "me-id" : "", myName = r.Below(3) ? "me" : "";
        std::string all;
        for (const auto& l : okay::GroupFeed(evs, myId, myName, now))
            all += P(P(l.latest.actor) + P(l.latest.actorId) + P(l.latest.kind) + P(l.latest.detail) + PI(l.latest.when) + PI(l.count) +
                     PI(l.thisWeek));
        Same(P(all), 60, P(items) + P(myId) + P(myName) + PI(now), "GroupFeed");
    }
    for (int i = 0; i < 30000; ++i) {
        static const char* const kBadges[] = {"admin", "staff", "moderator", "player", "Admin", ""};
        std::vector<std::string> badges;
        const uint32_t nb = r.Below(4);
        for (uint32_t k = 0; k < nb; ++k) badges.push_back(kBadges[r.Below(6)]);
        Same(PI(okay::Admin::RankOf(badges)), 61, PL(badges), "RankOf");
        const int rank = int(r.Below(6)) - 1;
        Same(P(okay::Admin::RankName(rank)), 62, PI(rank), "RankName");
        const std::string pid = r.Below(3) ? Uuid(r) : Text(r), from = Name(r);
        Same(P(okay::Parties::InviteBody(pid, from)), 63, P(pid) + P(from), "InviteBody");
        std::string body = r.Below(2) ? okay::Parties::InviteBody(pid + (r.Below(2) ? " \r" : ""), from) : Text(r);
        if (r.Below(4) == 0) body = DamagedText(r, body, "[] \n\r", 5, true);
        std::string id = "?", fr = "?";
        const bool ok = okay::Parties::ParseInvite(body, id, fr);
        Same(PB(ok) + P(id) + P(fr), 64, P(body), "ParseInvite");
        const std::string cid = Uuid(r);
        Same(P(okay::Messages::ClientIdField(cid)), 65, P(cid), "ClientIdField");
        static const char* const kErr[] = {"client_id", "PGRST204", "42703", "42P01", "PGRST205", "does not exist", "x"};
        std::string eb;
        for (uint32_t k = 0, ne = r.Below(3); k < ne; ++k) eb += kErr[r.Below(7)];
        static const long kSt[] = {400, 404, 401, 500, 0};
        const long st = kSt[r.Below(5)];
        Same(PB(okay::Messages::ClientIdColumnMissing(st, eb)), 66, PI(st) + P(eb), "ClientIdColumnMissing");
        Same(PB(okay::Messages::IsMissingTable(st, eb)), 67, PI(st) + P(eb), "Messages::IsMissingTable");
        const std::string json = Answer(r);
        const std::vector<std::string> objs = okay::Messages::SplitObjects(json);
        const std::string obj = objs.empty() ? json : objs[0];
        const std::string fuid = r.Below(2) ? okay::Messages::Field(obj, "sender") : Uuid(r);
        const okay::DirectMessage dm = okay::Messages::DmFromRow(obj, fuid);
        Same(PI(dm.id) + P(dm.body) + PI(dm.when) + PB(dm.mine) + PB(dm.edited) + PI(dm.replyTo), 68, P(obj) + P(fuid), "DmFromRow");
        const std::string mine = r.Below(3) == 0 ? "" : fuid;
        const okay::Messages::GroupMessage gm = okay::Messages::GroupFromRow(obj, mine);
        Same(PI(gm.id) + P(gm.body) + P(gm.sender) + P(gm.senderName) + PI(gm.when) + PB(gm.mine) + PB(gm.edited) + PI(gm.replyTo), 69,
             P(obj) + P(mine), "GroupFromRow");
        static const unsigned long long kSizes[] = {0, 1, 1023, 1024, 1536, 1048575, 1048576, 1073741823, 1073741824, 5368709120ULL,
                                                    18446744073709551615ULL, 1126, 10485};
        unsigned long long b = kSizes[r.Below(13)];
        if (r.Below(3) == 0) {
            b = r.Next();
            b >>= r.Below(64);
        }
        Same(P(okay::Messages::HumanSize(b)), 70, PU(b), "HumanSize");
        const std::string fname = Text(r), url = "https://x/" + Text(r);
        Same(P(okay::Messages::FileMessageBody(fname, b, url)), 71, P(fname) + PU(b) + P(url), "FileMessageBody");
        static const char* const kFiles[] = {"a.png", "B.JPG", "x.jpeg", "dir/.png", "dir.d/file", ".", "..", "a/.", "a/..", "notes.Md",
                                             "x.tar.gz", "song.MP3", "a.", "/", "a//b.ogg", "c:\\x.wav", ".hidden", "..png", "f.json",
                                             "f.zip", "f.webp", "f.gif", "f.bmp", "f.pdf", "f.txt", "f.log", "f.wav"};
        const std::string fn = r.Below(4) == 0 ? Text(r) : kFiles[r.Below(27)];
        Same(P(okay::Messages::MimeFor(fn)), 72, P(fn), "MimeFor");
    }
    Report("feed, ranks, parties, messages");

    // ---- Workshop
    for (int i = 0; i < 20000; ++i) {
        static const char* const kPlats[] = {"windows", "android", "ios", "web", "mac", ""};
        static const char* const kPkg[] = {"windows_exe", "data", "scene", ""};
        static const char* const kUrls[] = {"https://s/storage/v1/object/public/workshop/a.zip", "https://s/game.EXE", "x.exe", "a.ex",
                                            "", "https://s/storage/v1/object/public/workshop/../x", "https://s/storage/v1/object/public/workshop/",
                                            "http://s/storage/v1/object/public/workshop/b c", "https://s/storage/v1/object/public/workshops/x"};
        okay::WorkshopItem w;
        w.kind = r.Below(4) ? "game" : "scene";
        w.platforms.clear();
        for (uint32_t k = 0, np = r.Below(4); k < np; ++k) w.platforms.push_back(kPlats[r.Below(6)]);
        w.packageKind = kPkg[r.Below(4)];
        w.url = kUrls[r.Below(9)];
        const std::string plat = kPlats[r.Below(6)];
        Same(PB(okay::Workshop::RunsOn(w, plat)), 73, P(w.kind) + PL(w.platforms) + P(w.packageKind) + P(w.url) + P(plat), "RunsOn");
        std::string why;
        const std::string fields = okay::Workshop::PlatformFields(w.platforms, w.packageKind, w.url, &why);
        Same(P(fields) + P(fields.empty() ? why : std::string()), 74, PL(w.platforms) + P(w.packageKind) + P(w.url), "PlatformFields");
        static const char* const kServers[] = {"https://s", "https://s/", "https://s//", "ftp://s", "", "http://s"};
        static const char* const kBuckets[] = {"workshop", "avatars", ""};
        const std::string sv = kServers[r.Below(6)], bk = kBuckets[r.Below(3)];
        std::string u = r.Below(3) == 0 ? DamagedText(r, kUrls[r.Below(9)], " .\\\"'<>\x7f", 9, true) : kUrls[r.Below(9)];
        Same(PB(okay::backend::supabase::routes::IsServerPublicObjectUrl(sv, bk, u)), 75, P(sv) + P(bk) + P(u), "IsServerPublicObjectUrl");
        // a listing answer: rows of the fields ParseItems reads
        std::string body = "[";
        for (uint32_t k = 0, nr = r.Below(4); k < nr; ++k) {   // one draw per statement
            body += (k ? ",{\"id\":" : "{\"id\":") + Number(r);
            body += ",\"title\":" + (r.Below(5) ? "\"T" + std::to_string(k) + "\"" : JsonStr(r));
            body += ",\"author_name\":" + JsonStr(r);
            body += ",\"author\":\"" + Uuid(r) + "\"";
            body += ",\"description\":" + JsonStr(r);
            body += ",\"kind\":\"" + w.kind + "\",\"storage_path\":\"";
            body += r.Below(2) ? "https://s/storage/v1/object/public/workshop/g" + std::to_string(k) + ".zip" : std::string(kUrls[r.Below(9)]);
            body += "\",\"downloads\":" + Number(r);
            body += ",\"created_at\":\"" + IsoText(r) + "\"";
            if (r.Below(2)) {
                body += ",\"status\":" + (r.Below(3) ? std::string("\"pending\"") : JsonStr(r));
                body += ",\"review_note\":" + JsonStr(r);
                body += std::string(",\"reviews_locked\":") + (r.Below(2) ? "true" : "false");
                body += ",\"featured\":" + Value(r, 2);
            }
            if (r.Below(2)) {
                body += ",\"platforms\":" + Value(r, 1);
                body += ",\"package_kind\":" + (r.Below(2) ? std::string("\"data\"") : Value(r, 2));
            }
            body += "}";
        }
        body += "]";
        if (r.Below(5) == 0) body = DamagedText(r, body, "{}\":,", 5, true);
        const bool review = r.Below(2) == 0;
        std::string all;
        const std::vector<okay::WorkshopItem> listed = okay::Workshop::ParseItems(body, sv, review);
        g_found += long(listed.size());
        for (const auto& it : listed)
            all += P(PI(it.id) + P(it.title) + P(it.author) + P(it.description) + P(it.kind) + P(it.url) + PI(it.downloads) + P(it.status) +
                     P(it.reviewNote) + P(it.authorId) + PB(it.reviewsLocked) + PB(it.featured) + PI(it.created) + PL(it.platforms) +
                     P(it.packageKind));
        Same(P(all), 76, P(body) + P(sv) + PB(review), "ParseItems");
    }
    Report("workshop");
    std::printf("listings read: %ld\n", g_found);
    g_found = 0;

    // ---- Invites
    for (int i = 0; i < 30000; ++i) {
        const okay::GameInvite g = Invite(r, now);
        const long t = now - 30000 + long(r.Below(60000));
        const bool known = r.Below(2) == 0;
        const std::string link = r.Below(2) ? g.link : LinkText(r);
        Same(ViewOut(okay::ViewInvite(g, t, known ? okay::PresenceSeen::Known : okay::PresenceSeen::Unknown, link)), 80,
             InviteFields(g) + PI(t) + PB(known) + P(link), "ViewInvite");
        long sent = r.Below(4) == 0 ? 0 : t - long(r.Below(40000));
        if (r.Below(8) == 0) sent = t - 60 + long(r.Below(3)) - 1;   // around the minute: "less than a minute" ends at 60 s
        Same(ViewOut(okay::ViewLegacyInvite(g.senderName, g.title, sent, t)), 81, P(g.senderName) + P(g.title) + PI(sent) + PI(t), "ViewLegacyInvite");
        const std::string rname = r.Below(3) ? Name(r) : "";
        Same(ViewOut(okay::ViewSentInvite(g, t, rname)), 82, InviteFields(g) + PI(t) + P(rname), "ViewSentInvite");
        const bool mine = r.Below(2) == 0, hasRec = r.Below(3) != 0;
        const okay::InviteCard c = okay::CardForInvite(g.title, mine, g.senderName, rname, hasRec ? &g : nullptr, sent, t,
                                                       known ? okay::PresenceSeen::Known : okay::PresenceSeen::Unknown, link);
        Same(ViewOut(c.view) + PB(c.fromRecord) + PB(c.accept) + PB(c.decline) + PB(c.withdraw) + PB(c.join) + P(c.joinLabel), 83,
             P(g.title) + PB(mine) + P(g.senderName) + P(rname) + PB(hasRec) + InviteFields(g) + PI(sent) + PI(t) + PB(known) + P(link),
             "CardForInvite");
        static const char* const kAnswers[] = {"accepted", "declined", "cancelled", "expired", "gone", "already_accepted", "already_",
                                               "rate_limited", "invite_friends", "you_blocked", "bogus", "", "too_long_x"};
        const std::string a = kAnswers[r.Below(13)];
        Same(PB(okay::InviteAnswerOk(a)) + P(okay::InviteAnswerText(a)), 85, P(a), "InviteAnswer");
        okay::Friend f;
        f.id = Uuid(r); f.username = Name(r); f.display = r.Below(2) ? "" : "Maya"; f.status = r.Below(4) ? "accepted" : "pending";
        f.online = r.Below(4) != 0; f.sessionCode = r.Below(4) == 0 ? "" : (r.Below(3) == 0 ? "K7Q-29X" : LinkText(r));
        const bool blocked = r.Below(6) == 0;
        const okay::JoinCheck jc = okay::CheckJoinFriend(f, blocked);
        g_found += jc.ok;
        Same(PB(jc.ok) + LinkOut(jc.link) + P(jc.text) + P(jc.bareCode), 87,
             P(f.id) + P(f.username) + P(f.display) + P(f.status) + PB(f.online) + P(f.sessionCode) + PB(blocked), "CheckJoinFriend");
        Same(PB(okay::Invites::ValidKind(g.kind)), 88, P(g.kind), "ValidKind");
        if (!(g.expires > 0 && g.created > 0 && g.expires > g.created))   // the expiry text is read from the clock: not ported
            Same(P(okay::Invites::SendBody(g.recipientId, g)), 89, P(g.recipientId) + InviteFields(g), "SendBody");
        std::string row;
        if (r.Below(3) == 0) {
            row = Answer(r);
        } else {   // one draw per statement
            row = "{\"id\":" + std::to_string(g.id) + ",\"sender\":\"" + g.senderId + "\",\"recipient\":\"" + g.recipientId + "\",\"kind\":";
            row += JsonStr(r);
            row += ",\"title\":" + JsonStr(r);
            row += ",\"status\":\"" + g.status + "\",\"created_at\":\"" + IsoText(r);
            row += "\",\"expires_at\":\"" + IsoText(r);
            row += "\",\"link\":" + JsonStr(r);
            row += "}";
        }
        okay::GameInvite fr = okay::Invites::FromRow(row);
        Same(InviteFields(fr), 90, P(row), "FromRow");
        std::string rb = r.Below(2) ? "\"" + a + "\"" : a;
        if (r.Below(2)) rb += r.Below(2) ? "\n" : " \n ";
        if (r.Below(5) == 0) rb = DamagedText(r, rb, "\" \n", 3, true);
        Same(P(okay::Invites::RpcAnswer(rb)), 91, P(rb), "RpcAnswer");
    }
    for (int i = 0; i < 5000; ++i) {
        std::vector<okay::GameInvite> list;
        std::string items;
        std::map<long, std::string> known;
        std::map<std::string, std::string> names;
        const uint32_t n = r.Below(8);
        for (uint32_t k = 0; k < n; ++k) {
            okay::GameInvite g = Invite(r, now);
            g.recipientId = r.Below(2) ? "u1" : "u2";
            list.push_back(g);
            items += InviteFields(g);
            if (r.Below(3)) known[g.id] = r.Below(3) ? "pending" : "accepted";
        }
        if (r.Below(2)) names["u1"] = Name(r);
        if (r.Below(2)) names["u2"] = Name(r);
        std::string kt, nt;
        for (const auto& kv : known) kt += P(PI(kv.first) + P(kv.second));
        for (const auto& kv : names) nt += P(P(kv.first) + P(kv.second));
        Same(EventsOut(okay::AnsweredInviteEvents(list, known, names)), 84, P(items) + P(kt) + P(nt), "AnsweredInviteEvents");
        const long seen = long(r.Below(400)) - 10;
        Same(EventsOut(okay::InviteEventsSince(list, seen, now)), 86, P(items) + PI(seen) + PI(now), "InviteEventsSince");
    }
    Report("invites");
    std::printf("joins allowed: %ld\n", g_found);

    if (TimingWanted()) {
        std::string big = "[";
        for (int k = 0; k < 200; ++k)
            big += (k ? "," : "") + std::string("{\"id\":") + std::to_string(k) + ",\"sender\":\"u1\",\"body\":\"hello \\\"there\\\"\\n\",\"created_at\":\"2026-12-08T01:02:03+00:00\",\"edited\":false,\"reply_to\":null}";
        big += "]";
        const std::string in = P(big) + PI(0);
        std::vector<uint8_t> room(1 << 20);
        const double c = BestSeconds([&] {
            for (int k = 0; k < 20; ++k)
                for (const auto& o : okay::Messages::SplitObjects(big)) (void)okay::Messages::DmFromRow(o, "u1");
        });
        // the port: split the answer, then read each row (two calls per row through the C boundary)
        const double o = BestSeconds([&] {
            for (int k = 0; k < 20; ++k) {
                const std::string objs = std::string(reinterpret_cast<const char*>(room.data()),
                                                     okay_platform_social_call(20, CBytes(in), in.size(), room.data(), room.size()));
                size_t p = 0;
                const std::string inner = objs.substr(objs.find(':') + 1);
                while (p < inner.size()) {
                    const size_t colon = inner.find(':', p);
                    const size_t len = std::strtoull(inner.c_str() + p, nullptr, 10);
                    const std::string row = P(inner.substr(colon + 1, len)) + P("u1");
                    okay_platform_social_call(68, CBytes(row), row.size(), room.data(), room.size());
                    p = colon + 1 + len;
                }
            }
        });
        TimingLine("message page", c, o, 20.0 * 200.0, "row");
        const std::string link = "okay://join?game=Star%20Arena&addr=203.0.113.7:45000&room=match-2&name=EU%201&p=3&max=8&inv=12";
        const std::string lin = P(link);
        const double c2 = BestSeconds([&] { for (int k = 0; k < 20000; ++k) { okay::JoinLink l; (void)okay::JoinLink::Parse(link, l); } });
        const double o2 = BestSeconds([&] { for (int k = 0; k < 20000; ++k) okay_platform_social_call(50, CBytes(lin), lin.size(), room.data(), room.size()); });
        TimingLine("join link", c2, o2, 20000.0, "link");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
