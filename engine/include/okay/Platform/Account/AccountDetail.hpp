// Helpers of the account service, used by AccountService (AccountService.hpp), the community headers and the OkayBackend
// Supabase provider (okay/Backend/Supabase.hpp): the public name rule, SHA-256 / PBKDF2 wrappers, OS random bytes, the small
// JSON readers and writers, percent-encoding, plain-words network reasons and the atomic file write. Moved here unchanged
// from AccountService.hpp (OkayBackend round 2) so the backend layer can use them without including AccountService.
#pragma once

#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#if !defined(_WIN32)
#include <time.h>   // nanosleep (detail::NapMs)
#include <fcntl.h>      // open (detail::WriteFileAtomic: the temp file is made owner-only, mode 0600)
#include <sys/stat.h>   // fchmod
#include <unistd.h>     // write, close
#endif
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#if defined(_WIN32)
#  include <windows.h>
#  if defined(OKAY_XBOX_UWP)
#    include <bcrypt.h>
#  endif
#endif
#include "okay/Core/StringUtil.hpp" // okay::str::HexDigitValue (detail::FromHex)
#include "okay/Core/Json.hpp"       // okay::json::Escape (detail::JsonEscape)
#include "okay/Crypto/Sha256.hpp"   // the engine's one SHA-256 / HMAC / PBKDF2

namespace okay::account {

namespace fs = std::filesystem;

/// The name shown to OTHER people for an account: never an email address. Names come from the server as free text
/// (author_name, sender_name, display_name, username...) and old clients stored the email there; an email is cut to the
/// part before the "@" ("alex.doe@x.com" -> "alex.doe"), and when nothing is left the name is "Player" plus the first
/// characters of the account id (or just "Player"). Empty stays empty (callers have their own "unknown"). Every place the
/// launcher and the editor read a person's name from the server goes through this (tests/test_public_name.cpp).
inline std::string PublicName(const std::string& name, const std::string& userId = {}) {
    if (name.find('@') == std::string::npos) return name;
    std::string local = name.substr(0, name.find('@'));
    while (!local.empty() && std::isspace((unsigned char)local.back())) local.pop_back();
    while (!local.empty() && std::isspace((unsigned char)local.front())) local.erase(local.begin());
    if (!local.empty()) return local;
    std::string tag;
    for (char c : userId) { if (std::isalnum((unsigned char)c)) tag += c; if (tag.size() == 4) break; }
    return tag.empty() ? std::string("Player") : "Player-" + tag;
}

// ===========================================================================
// SHA-256 / PBKDF2. These are thin wrappers over the engine's one implementation, okay/Crypto/Sha256.hpp (docs/platform/sha256_comparison.md).
// The wrapper keeps the interface the account service, the updater and the anti-cheat code already use.
// ===========================================================================
namespace detail {

class Sha256 {
public:
    void Update(const std::uint8_t* data, std::size_t len) { impl_.Update(data, len); }
    void Update(const std::string& s) { impl_.Update(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()); }

    /// The digest; the object starts a fresh message afterwards (as it always did).
    std::array<std::uint8_t, 32> Digest() {
        std::array<std::uint8_t, 32> out{};
        impl_.Final(out.data());
        impl_ = okay::crypto::Sha256();
        return out;
    }

private:
    okay::crypto::Sha256 impl_;
};

inline std::string ToHex(const std::uint8_t* data, std::size_t len) {
    static const char* hx = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (std::size_t i = 0; i < len; ++i) {
        out.push_back(hx[data[i] >> 4]);
        out.push_back(hx[data[i] & 0xf]);
    }
    return out;
}

inline std::string Sha256Hex(const std::string& s) {
    Sha256 h;
    h.Update(s);
    auto d = h.Digest();
    return ToHex(d.data(), d.size());
}

// Salt + iterate so a leaked database can't be reversed with a quick lookup.
inline std::string HashPassword(const std::string& password, const std::string& saltHex) {
    std::string acc = saltHex + ":" + password;
    for (int i = 0; i < 50000; ++i) acc = Sha256Hex(acc);
    return acc;
}

// Random bytes from the operating system's CSPRNG (never a seeded Mersenne Twister): getrandom-style /dev/urandom on POSIX,
// RtlGenRandom (SystemFunction036) on Windows, found at run time so nothing extra is linked. False when the system has none.
inline bool OsRandom(std::uint8_t* out, std::size_t n) {
#if defined(OKAY_XBOX_UWP)
    // UWP: no LoadLibrary. BCryptGenRandom with the system-preferred RNG needs no algorithm handle (Microsoft's BCryptGenRandom page).
    return BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(out), (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
#elif defined(_WIN32)
    typedef unsigned char (__stdcall *RtlGenRandomFn)(void*, unsigned long);
    static RtlGenRandomFn fn = [] {
        HMODULE m = LoadLibraryA("advapi32.dll");
        return m ? reinterpret_cast<RtlGenRandomFn>(reinterpret_cast<void*>(GetProcAddress(m, "SystemFunction036"))) : nullptr;
    }();
    return fn && fn(out, (unsigned long)n) != 0;
#else
    std::ifstream f("/dev/urandom", std::ios::binary);
    if (!f) return false;
    f.read(reinterpret_cast<char*>(out), (std::streamsize)n);
    return (std::size_t)f.gcount() == n;
#endif
}

inline std::string RandomHex(std::size_t bytes) {
    std::vector<std::uint8_t> buf(bytes);
    if (!OsRandom(buf.data(), buf.size())) {      // no OS source: std::random_device per byte (still not a seeded generator)
        std::random_device rd;
        for (auto& b : buf) b = std::uint8_t(rd() & 0xff);
    }
    return ToHex(buf.data(), buf.size());
}

// ---- PBKDF2-HMAC-SHA256 (RFC 8018 / RFC 2898), one 32-byte block ----------------------------------------------------------------
inline std::vector<std::uint8_t> HexBytes(const std::string& hex) {
    std::vector<std::uint8_t> out;
    auto nib = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    if (hex.size() % 2) return {};
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int a = nib(hex[i]), b = nib(hex[i + 1]);
        if (a < 0 || b < 0) return {};
        out.push_back(std::uint8_t(a * 16 + b));
    }
    return out;
}
inline std::array<std::uint8_t, 32> Pbkdf2Sha256(const std::string& password, const std::vector<std::uint8_t>& salt, std::uint32_t iterations) {
    std::array<std::uint8_t, 32> out{};
    okay::crypto::Pbkdf2HmacSha256(out.data(), out.size(), reinterpret_cast<const std::uint8_t*>(password.data()), password.size(),
                                   salt.data(), salt.size(), iterations);
    return out;
}

// The stored form: "$pbkdf2-sha256$<iterations>$<hash hex>" (the salt sits in its own column). A bare 64-hex string is the old
// SHA-256 chain (HashPassword). Raising kPasswordRounds later makes every sign-in with a weaker record re-hash it.
inline constexpr std::uint32_t kPasswordRounds = 600000;
inline constexpr std::uint32_t kMinRounds = 1000, kMaxRounds = 20000000;   // what a stored record may claim (a damaged file can't stall a login)
inline std::string HashPasswordV2(const std::string& password, const std::string& saltHex, std::uint32_t rounds = kPasswordRounds) {
    const std::vector<std::uint8_t> salt = HexBytes(saltHex);
    const auto d = Pbkdf2Sha256(password, salt, rounds);
    return "$pbkdf2-sha256$" + std::to_string(rounds) + "$" + ToHex(d.data(), d.size());
}
inline bool IsHashV2(const std::string& stored) { return stored.rfind("$pbkdf2-sha256$", 0) == 0; }
inline bool StoredRounds(const std::string& stored, std::uint32_t& rounds) {
    if (!IsHashV2(stored)) return false;
    const std::size_t a = 15, b = stored.find('$', a);
    if (b == std::string::npos || b == a || b - a > 9) return false;
    std::uint64_t n = 0;
    for (std::size_t i = a; i < b; ++i) { if (stored[i] < '0' || stored[i] > '9') return false; n = n * 10 + (std::uint64_t)(stored[i] - '0'); }
    if (n < kMinRounds || n > kMaxRounds) return false;
    rounds = (std::uint32_t)n;
    return true;
}
// Constant-time string compare so a local login can't be timed.
inline bool SecureEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        diff |= (unsigned)(a[i] ^ b[i]);
    return diff == 0;
}

// Minimal JSON helpers — just enough to send credentials and read a token back.
// The text of `s` as it goes between the quotes of a JSON string: the engine's one JSON escaper (okay::json::Escape, RFC 8259
// section 7) without its quotes. '"', '\\', line feed, carriage return and tab as before; every other control character
// (U+0000 to U+001F) as \u00xx, so a cloud save or a name holding one is still valid JSON (before OkayBackend round 4 they went
// out raw and the server refused the request). UTF-8 and every other byte go as they are.
inline std::string JsonEscape(const std::string& s) {   // dup-allow: not a second escaper, okay::json::Escape without its quotes (the form every caller here needs)
    std::string quoted;
    quoted.reserve(s.size() + 2);
    okay::json::Escape(s, quoted);
    return quoted.substr(1, quoted.size() - 2);
}

// The JSON string literal whose opening quote is at json[q], with its escapes
// decoded (\n, \t, ... and \uXXXX as UTF-8: Supabase's auth server writes "&",
// "<" and ">" as &, <, >). Returns the index just past the
// closing quote (json.size() if there is none).
inline std::size_t JsonReadString(const std::string& json, std::size_t q, std::string& out) {
    auto hex4 = [&](std::size_t at, unsigned& v) {
        if (at + 4 > json.size()) return false;
        v = 0;
        for (std::size_t k = at; k < at + 4; ++k) {
            const char h = json[k];
            v <<= 4;
            if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
            else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
            else return false;
        }
        return true;
    };
    std::size_t i = q + 1;
    for (; i < json.size(); ++i) {
        char c = json[i];
        if (c == '"') return i + 1;
        if (c != '\\' || i + 1 >= json.size()) { out += c; continue; }
        c = json[++i];
        switch (c) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                unsigned cp = 0, lo = 0;
                if (!hex4(i + 1, cp)) { out += 'u'; break; }
                i += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && i + 2 < json.size() && json[i + 1] == '\\' && json[i + 2] == 'u' &&
                    hex4(i + 3, lo) && lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    i += 6;
                }
                if (cp < 0x80) out += (char)cp;
                else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
                else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F));
                       out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
                break;
            }
            default: out += c; break;   // \" \\ \/
        }
    }
    return i;
}

// Pull the string value of a top-level "key" out of a flat JSON object.
inline std::string JsonField(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    std::size_t k = json.find(needle);
    if (k == std::string::npos) return {};
    std::size_t colon = json.find(':', k + needle.size());
    if (colon == std::string::npos) return {};
    std::size_t q1 = json.find('"', colon + 1);
    if (q1 == std::string::npos) return {};
    std::string out;
    JsonReadString(json, q1, out);
    return out;
}

// Pull an array of strings for a top-level "key" (e.g. {"keys":["a","b"]}).
inline std::vector<std::string> JsonStringArray(const std::string& json,
                                                const std::string& key) {
    std::vector<std::string> out;
    std::string needle = "\"" + key + "\"";
    std::size_t k = json.find(needle);
    if (k == std::string::npos) return out;
    std::size_t lb = json.find('[', k + needle.size());
    if (lb == std::string::npos) return out;
    std::size_t rb = json.find(']', lb);
    if (rb == std::string::npos) rb = json.size();
    std::size_t i = lb + 1;
    while (i < rb) {
        std::size_t q1 = json.find('"', i);
        if (q1 == std::string::npos || q1 >= rb) break;
        std::string s;
        i = JsonReadString(json, q1, s);
        out.push_back(s);
    }
    return out;
}

// Collect the string value of EVERY occurrence of "key":"value" — handy for a
// PostgREST array of objects like [{"key":"a"},{"key":"b"}] -> ["a","b"].
inline std::vector<std::string> JsonFieldValues(const std::string& json, const std::string& key) {
    std::vector<std::string> out;
    std::string needle = "\"" + key + "\"";
    std::size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos) {
        std::size_t colon = json.find(':', pos + needle.size());
        pos += needle.size();
        if (colon == std::string::npos) break;
        std::size_t q1 = json.find('"', colon + 1);
        if (q1 == std::string::npos) break;
        std::string s;
        pos = JsonReadString(json, q1, s);
        out.push_back(s);
    }
    return out;
}

// Collect the numeric value of every "key":<number> occurrence (unquoted), for a
// PostgREST array like [{"score":500},{"score":300}] -> [500, 300].
inline std::vector<long> JsonNumberValues(const std::string& json, const std::string& key) {
    std::vector<long> out;
    std::string needle = "\"" + key + "\"";
    std::size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos) {
        std::size_t colon = json.find(':', pos + needle.size());
        pos += needle.size();
        if (colon == std::string::npos) break;
        std::size_t i = colon + 1;
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t')) ++i;
        std::size_t start = i;
        if (i < json.size() && (json[i] == '-' || json[i] == '+')) ++i;
        while (i < json.size() && std::isdigit((unsigned char)json[i])) ++i;
        if (i > start) { try { out.push_back(std::stol(json.substr(start, i - start))); } catch (...) {} }
        pos = i;
    }
    return out;
}

/// Unix seconds of a server time "YYYY-MM-DDTHH:MM:SS" (PostgREST's timestamptz text; a fraction and a "+00:00" / "Z" zone
/// after it are read as UTC, which is what the server sends), 0 when it is not one. Counted by hand (days per month, the
/// Gregorian leap rule), so it is the same on every platform (no timegm / _mkgmtime).
inline long long ParseIsoUtc(const std::string& t) {
    auto num = [&t](std::size_t at, std::size_t n, int& out) {
        if (at + n > t.size()) return false;
        out = 0;
        for (std::size_t i = at; i < at + n; ++i) { if (t[i] < '0' || t[i] > '9') return false; out = out * 10 + (t[i] - '0'); }
        return true;
    };
    int y, mo, d, h, mi, se;
    if (!num(0, 4, y) || !num(5, 2, mo) || !num(8, 2, d) || !num(11, 2, h) || !num(14, 2, mi) || !num(17, 2, se)) return 0;
    if (t[4] != '-' || t[7] != '-' || (t[10] != 'T' && t[10] != ' ') || t[13] != ':' || t[16] != ':') return 0;
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || se > 60) return 0;
    auto leap = [](int yr) { return (yr % 4 == 0 && yr % 100 != 0) || yr % 400 == 0; };
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    long long days = 0;
    for (int yr = 1970; yr < y; ++yr) days += leap(yr) ? 366 : 365;
    for (int m = 1; m < mo; ++m) days += kDays[m - 1] + (m == 2 && leap(y) ? 1 : 0);
    days += d - 1;
    return ((days * 24 + h) * 60 + mi) * 60 + se;
}

/// RFC 3986 percent-encoding of everything but unreserved characters (for a query value).
inline std::string PercentEncode(const std::string& in) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : in) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}

/// The community headers' small row readers (Forums, Messages, Servers, Workshop, Friends, Admin, Parties, Profiles,
/// MatchResults, Matchmaking). Each of those classes had its own copy; they now forward here (2026-12-05, dedup round 2).
///
/// The top-level JSON objects of a PostgREST answer ("[{...},{...}]"), each as its own text. A brace inside a string
/// ("a { in a post") does not count, and a stray "}" at the top level is skipped.
inline std::vector<std::string> TopLevelObjects(const std::string& json) {
    std::vector<std::string> out; int depth = 0; std::size_t start = std::string::npos;
    bool inStr = false;
    for (std::size_t i = 0; i < json.size(); ++i) {
        char c = json[i];
        if (inStr) { if (c == '\\') ++i; else if (c == '"') inStr = false; continue; }
        if (c == '"') inStr = true;
        else if (c == '{') { if (depth == 0) start = i; ++depth; }
        else if (c == '}' && depth > 0) { if (--depth == 0 && start != std::string::npos) { out.push_back(json.substr(start, i - start + 1)); start = std::string::npos; } }
    }
    return out;
}

/// The value of "key" in one flat row object, as text: a string with only \n and \t decoded (any other escaped character
/// is kept as the character), a number or true / false as written, "" for null or a missing key. The first "key" in the
/// text wins (the rows are flat). The reader of Forums, Messages, Servers and Admin.
inline std::string RowField(const std::string& obj, const std::string& key) {
    std::string k = "\"" + key + "\"";
    std::size_t p = obj.find(k); if (p == std::string::npos) return "";
    p = obj.find(':', p + k.size()); if (p == std::string::npos) return "";
    ++p; while (p < obj.size() && obj[p] == ' ') ++p;
    if (p >= obj.size()) return "";
    if (obj[p] == '"') {
        std::string v; ++p;
        while (p < obj.size() && obj[p] != '"') {
            if (obj[p] == '\\' && p + 1 < obj.size()) { ++p; char e = obj[p]; v += (e=='n'?'\n':e=='t'?'\t':e); }
            else v += obj[p];
            ++p;
        }
        return v;
    }
    std::size_t e = p; while (e < obj.size() && obj[e] != ',' && obj[e] != '}') ++e;
    std::string v = obj.substr(p, e - p);
    while (!v.empty() && v.back() == ' ') v.pop_back();
    return v == "null" ? "" : v;
}

/// `s` as a quoted JSON string the short way the community headers always wrote it: '"' and '\\' escaped, line feed as
/// \n, tab as \t, carriage return dropped, every other byte as it is (other control characters are NOT escaped; Friends
/// and the account service use JsonEscape, which escapes them). The writer of Forums, Messages, Servers, Workshop and
/// Admin; moving them onto JsonEscape is a behaviour change (a "\r" would be kept), so it is left for its own change.
inline std::string QuotedRowText(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (c == '\n') o += "\\n"; else if (c == '\t') o += "\\t";
        else if (c == '\r') {} else o += c;
    }
    return o + "\"";
}

/// The row helpers of the community clients (Forums, Messages, Servers, Workshop, Admin, Friends, Parties, Profiles,
/// MatchResults, Matchmaking) under the short names their code uses. Each client class derives from this (an empty
/// base) instead of repeating the same one-line forwarders; a class that needs its own Field or JStr declares it and
/// that one wins. Public, so the tests can call Forums::SplitObjects and the like.
struct RowHelpers {
    static long ParseIso(const std::string& ls) { return (long)ParseIsoUtc(ls); }
    static std::vector<std::string> SplitObjects(const std::string& json) { return TopLevelObjects(json); }  // dup-allow: not a string Split; the row splitter's public name (tests, launcher)
    static std::string Field(const std::string& obj, const std::string& key) { return RowField(obj, key); }
    static std::string JStr(const std::string& s) { return QuotedRowText(s); }
    static std::string Url(const std::string& v) { return PercentEncode(v); }
};

/// Why a request got no HTTP answer, in plain words, from the HTTP seam's low-level reason (okay::http::Result::error:
/// "connect: winhttp error 12029" on Windows, our own client's "ErrName: message" elsewhere, e.g. "connect: cannot resolve
/// host: ..." or "tls: certificate not verified"; okay::ownhttp::ErrName). The code stays at the end in brackets so a
/// report can be looked up. Never holds a secret: the seam's reasons carry no header, body or query string, and any "?..."
/// part is cut anyway. Empty in, empty out. Written from the WinHTTP error-code list (winhttp.h) and our own client's
/// error names (OwnHttp.hpp). (There is no curl fallback any more, so curl's exit codes are not translated.)
inline std::string PlainNetReason(std::string raw) {
    if (raw.empty()) return {};
    for (std::size_t q = raw.find('?'); q != std::string::npos; q = raw.find('?')) {   // no query strings in what we show
        std::size_t e = raw.find_first_of(" \t\r\n", q);
        raw.erase(q, e == std::string::npos ? std::string::npos : e - q);
    }
    for (char& c : raw) if (c == '\r' || c == '\n') c = ' ';
    if (raw.size() > 160) raw.resize(160);
    auto code = [&](const char* tag) -> long {   // the number after `tag`, -1 when absent
        const std::size_t p = raw.find(tag);
        if (p == std::string::npos) return -1;
        long v = 0; bool any = false;
        for (std::size_t i = p + std::strlen(tag); i < raw.size() && raw[i] >= '0' && raw[i] <= '9'; ++i) { v = v * 10 + (raw[i] - '0'); any = true; if (v > 99999) break; }
        return any ? v : -1;
    };
    const char* words = nullptr;
    const long w = code("winhttp error ");
    switch (w) {
        case 12002: words = "The server took too long to answer."; break;
        case 12007: words = "The server's name could not be looked up (no internet, or DNS is blocked)."; break;
        case 12029: words = "Could not connect to the server (no internet, or a firewall blocks it)."; break;
        case 12030: case 12031: words = "The connection was cut off before the server answered."; break;
        case 12152: words = "The server sent an answer that could not be read."; break;
        case 12037: case 12038: case 12044: case 12045: case 12057: case 12157: case 12169: case 12170: case 12175: case 12179:
            words = "The secure connection failed (a certificate or security setting on this PC, or a program that inspects HTTPS)."; break;
        case 12166: case 12167: case 12180: words = "Windows' proxy settings could not be used."; break;
        default: break;
    }
    auto starts = [&](const char* tag) { return raw.compare(0, std::strlen(tag), tag) == 0; };   // our own client: "ErrName: ..."
    if (!words && w < 0) {
        if (starts("connect: cannot resolve host")) words = "The server's name could not be looked up (no internet, or DNS is blocked).";
        else if (starts("connect: connect timed out")) words = "The server took too long to answer.";
        else if (starts("connect: ")) words = "Could not connect to the server (no internet, or a firewall blocks it).";
        else if (starts("tls: ")) words = "The secure connection failed (a certificate or security setting on this PC, or a program that inspects HTTPS).";
        else if (starts("io: ")) words = "The connection was cut off before the server answered.";
        else if (starts("proxy: ")) words = "A proxy on this network refused the connection.";
    }
    if (!words) {
        if (raw.find("timeout") != std::string::npos) words = "The server took too long to answer.";
        else if (raw.find("proxy-auth") != std::string::npos) words = "A proxy on this network wants a password.";
        else if (raw.find("bad-url") != std::string::npos) words = "The account server address is not a valid web address.";
    }
    return words ? std::string(words) + " [" + raw + "]" : "[" + raw + "]";
}

/// The sign-in's "not reached" message: the fixed first line (the launcher's FriendlyError keys on it) plus the reason
/// in plain words on a second line when the seam gave one.
inline std::string NotReachedMessage(const std::string& base, const std::string& rawReason) {
    const std::string why = PlainNetReason(rawReason);
    return why.empty() ? base : base + "\nDetails: " + why;
}

/// Write `body` to `path` whole: a temp file beside it (a random name, so two programs writing the same file at once never
/// share one), then a rename over `path`, so a reader (the launcher and the editor share session.txt) sees the old file
/// or the new one, never half of one. Windows refuses the rename while another program has the file open, so it is tried
/// again for about a quarter of a second before the old file is removed to make room. False = not written (the temp
/// file is removed). Used by AccountService::SaveSession and GameIpc::WriteAtomic.
/// On Linux and macOS the temp file is created owner-only (mode 0600) BEFORE anything is written, so the finished file
/// (the rename keeps the mode) is never readable by other users, not even for a moment (session.txt holds sign-in tokens;
/// GameIpc's presence files are read only by the same user's launcher, so 0600 changes nothing for them).
/// A short pause without <thread> (CLAUDE.md rule 21a: this header reaches the Windows programs).
inline void NapMs(int ms) {
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0) {}
#endif
}

inline bool WriteFileAtomic(const fs::path& path, const std::string& body) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    const fs::path tmp = path.string() + "." + RandomHex(4) + ".tmp";
#if defined(_WIN32)
    {
        std::ofstream f(tmp, std::ios::trunc | std::ios::binary);
        if (!f) return false;
        f << body;
        f.flush();
        if (!f) { f.close(); fs::remove(tmp, ec); return false; }
    }
#else
    {   // POSIX open(2): O_EXCL makes a new file (never follows a planted link); 0600 is masked by the umask, so fchmod(2) sets it exactly.
        const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) return false;
        bool ok = ::fchmod(fd, 0600) == 0;
        std::size_t done = 0;
        while (ok && done < body.size()) {
            const ssize_t n = ::write(fd, body.data() + done, body.size() - done);
            if (n < 0) { if (errno == EINTR) continue; ok = false; break; }
            done += (std::size_t)n;
        }
        if (::close(fd) != 0) ok = false;
        if (!ok) { fs::remove(tmp, ec); return false; }
    }
#endif
    for (int i = 0; i < 50; ++i) {
        ec.clear();
        fs::rename(tmp, path, ec);
        if (!ec) return true;
#if defined(_WIN32)
        Sleep(5);
#else
        break;   // POSIX rename replaces an open file: a failure will not go away
#endif
    }
    fs::remove(path, ec); ec.clear();
    fs::rename(tmp, path, ec);
    if (ec) { std::error_code e2; fs::remove(tmp, e2); }
    return !ec;
}

// ---- Saved sign-in files (session.txt): protected on disk ----
// Written from Microsoft's DPAPI pages (CryptProtectData / CryptUnprotectData, "Data Protection API") and POSIX chmod(2).
// No cipher of our own: on Windows the operating system protects the bytes for the signed-in Windows user (DPAPI, current-
// user scope), so another Windows user cannot read them and the file is no longer plain text. On Linux and macOS the file
// stays plain text but is owner-only (mode 0600; see WriteFileAtomic and FixSecretFileMode). Xbox (UWP) keeps plain text:
// the app's own folder is already private to it, and DPAPI's desktop functions are not offered to UWP apps.
//
// A protected file is the marker line, then the protected bytes as lower-case hex on one line:
//     okay-protected-session 1
//     01000000d08c9ddf...
// Anything else is an older plain file (user, token, refresh token, one per line), which still loads and is written
// protected on the next save. A protected file that cannot be opened (another Windows user's, a damaged one, or one
// copied to Linux) reads as "no sign-in": signed out, never a crash, and the token is never logged.

inline constexpr const char* kProtectedMarker = "okay-protected-session 1";

/// The bytes of a hex string (either case). False on an odd length or a character that is not hex.
inline bool FromHex(const std::string& hex, std::string& out) {
    if (hex.size() % 2) return false;
    std::string r; r.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int hi = okay::str::HexDigitValue(hex[i]), lo = okay::str::HexDigitValue(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        r.push_back((char)((hi << 4) | lo));
    }
    out.swap(r);
    return true;
}

/// True when `text` starts with the protected-file marker line.
inline bool IsProtectedText(const std::string& text) {
    const std::string m = kProtectedMarker;
    if (text.compare(0, m.size(), m) != 0) return false;
    return text.size() == m.size() || text[m.size()] == '\n' || text[m.size()] == '\r';
}

/// The protected file's text for the OS-protected bytes `blob`.
inline std::string WrapProtected(const std::string& blob) {
    return std::string(kProtectedMarker) + "\n" + ToHex(reinterpret_cast<const std::uint8_t*>(blob.data()), blob.size()) + "\n";
}

/// The OS-protected bytes inside a protected file's text. False when it is not one or is damaged (bad or empty hex).
inline bool UnwrapProtected(const std::string& text, std::string& blob) {
    if (!IsProtectedText(text)) return false;
    std::size_t p = std::string(kProtectedMarker).size();
    while (p < text.size() && (text[p] == '\r' || text[p] == '\n')) ++p;
    std::size_t e = p;
    while (e < text.size() && text[e] != '\r' && text[e] != '\n') ++e;
    for (std::size_t q = e; q < text.size(); ++q)
        if (text[q] != '\r' && text[q] != '\n') return false;   // anything after the hex line: damaged
    if (e == p) return false;
    return FromHex(text.substr(p, e - p), blob);
}

/// Protect / unprotect with the operating system (DPAPI on Windows desktop). Signature shared with the test fakes.
using ProtectFn = bool (*)(const std::string& in, std::string& out);

#if defined(_WIN32) && !defined(OKAY_XBOX_UWP)
namespace dpapi {
// The DATA_BLOB layout from Microsoft's DPAPI pages (a byte count, then a pointer), declared here so <wincrypt.h> is not
// needed (it is left out under WIN32_LEAN_AND_MEAN). crypt32.dll is loaded at run time, the way OsRandom finds advapi32.
struct Blob { DWORD cbData; BYTE* pbData; };
typedef BOOL (WINAPI *ProtectProc)(Blob*, LPCWSTR, Blob*, PVOID, PVOID, DWORD, Blob*);
typedef BOOL (WINAPI *UnprotectProc)(Blob*, LPWSTR*, Blob*, PVOID, PVOID, DWORD, Blob*);
constexpr DWORD kUiForbidden = 0x1;   // CRYPTPROTECT_UI_FORBIDDEN: never show a prompt
inline HMODULE Crypt32() { static HMODULE m = LoadLibraryA("crypt32.dll"); return m; }
inline ProtectProc ProtectP() {
    static ProtectProc f = Crypt32() ? reinterpret_cast<ProtectProc>(reinterpret_cast<void*>(GetProcAddress(Crypt32(), "CryptProtectData"))) : nullptr;
    return f;
}
inline UnprotectProc UnprotectP() {
    static UnprotectProc f = Crypt32() ? reinterpret_cast<UnprotectProc>(reinterpret_cast<void*>(GetProcAddress(Crypt32(), "CryptUnprotectData"))) : nullptr;
    return f;
}
// Extra "entropy" bytes both calls must pass: ties the protected bytes to this use, so another program's DPAPI data
// cannot be passed off as a session (and ours cannot be unprotected without them).
inline Blob Entropy() {
    static const char k[] = "OkaySpace session.txt v1";
    Blob b; b.cbData = (DWORD)(sizeof(k) - 1); b.pbData = (BYTE*)k; return b;
}
} // namespace dpapi
#endif

/// A phone's secure store for saved secrets, installed by the platform code at start (SetPlatformSecretStore):
///   Android  an AES-256-GCM key that lives in the AndroidKeyStore (it never leaves it); the file holds the IV and the
///            ciphertext (platform/android/native/AndroidJni.cpp, KeystoreProtect / KeystoreUnprotect)
///   iOS      a Keychain item (kSecClassGenericPassword, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly) holds the secret;
///            the file holds only the item's name, and `forget` deletes the item (platform/ios/app/IosServices.mm)
/// No cipher of our own (CLAUDE.md rule 18): the operating system does the protecting. Desktop builds install none, so
/// Windows keeps DPAPI and Linux / macOS keep owner-only plain text, exactly as before.
struct PlatformSecretStore {
    ProtectFn protect = nullptr;     ///< plain -> the bytes to save (the file never holds the plain secret)
    ProtectFn unprotect = nullptr;   ///< those bytes -> plain; false when they cannot be opened (another device, a reset key)
    /// Drop whatever `blob` refers to outside the file (iOS: the Keychain item). Null when the blob holds everything.
    void (*forget)(const std::string& blob) = nullptr;
    const char* name = "";           ///< "android-keystore", "ios-keychain" (for logs)
};
inline std::atomic<const PlatformSecretStore*>& PlatformSecretStoreSlot() { static std::atomic<const PlatformSecretStore*> s{nullptr}; return s; }
/// Install the phone's secure store (null takes it out). The caller keeps it alive for the rest of the process.
inline void SetPlatformSecretStore(const PlatformSecretStore* s) {
    PlatformSecretStoreSlot().store(s && s->protect && s->unprotect ? s : nullptr);
}
inline const PlatformSecretStore* ActivePlatformSecretStore() { return PlatformSecretStoreSlot().load(); }

/// Protect `plain` with the operating system: the phone's secure store when one is installed, else DPAPI for the current
/// Windows user. False when the OS offers no protection (Linux, macOS, Xbox) or it failed.
inline bool OsProtect(const std::string& plain, std::string& blob) {
    if (const PlatformSecretStore* ps = ActivePlatformSecretStore()) return ps->protect(plain, blob);
#if defined(_WIN32) && !defined(OKAY_XBOX_UWP)
    auto fn = dpapi::ProtectP();
    if (!fn) return false;
    dpapi::Blob in; in.cbData = (DWORD)plain.size(); in.pbData = (BYTE*)plain.data();
    dpapi::Blob ent = dpapi::Entropy();
    dpapi::Blob out; out.cbData = 0; out.pbData = nullptr;
    if (!fn(&in, L"OkaySpace session", &ent, nullptr, nullptr, dpapi::kUiForbidden, &out) || !out.pbData) return false;
    blob.assign(reinterpret_cast<const char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    return true;
#else
    (void)plain; (void)blob;
    return false;
#endif
}

/// Unprotect bytes made by OsProtect. False when they belong to another Windows user or another phone, are damaged, or
/// there is no protection here.
inline bool OsUnprotect(const std::string& blob, std::string& plain) {
    if (const PlatformSecretStore* ps = ActivePlatformSecretStore()) return ps->unprotect(blob, plain);
#if defined(_WIN32) && !defined(OKAY_XBOX_UWP)
    auto fn = dpapi::UnprotectP();
    if (!fn || blob.empty()) return false;
    dpapi::Blob in; in.cbData = (DWORD)blob.size(); in.pbData = (BYTE*)blob.data();
    dpapi::Blob ent = dpapi::Entropy();
    dpapi::Blob out; out.cbData = 0; out.pbData = nullptr;
    if (!fn(&in, nullptr, &ent, nullptr, nullptr, dpapi::kUiForbidden, &out) || !out.pbData) return false;
    plain.assign(reinterpret_cast<const char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return true;
#else
    (void)blob; (void)plain;
    return false;
#endif
}

/// The text to save for the secret `plain`: protected with `protect` when it works, else `plain` unchanged (Linux, macOS
/// and Xbox, or DPAPI missing: the file is then owner-only plain text, as before, so signing in never breaks).
inline std::string EncodeSecretText(const std::string& plain, ProtectFn protect = &OsProtect) {
    std::string blob;
    if (protect && protect(plain, blob) && !blob.empty()) return WrapProtected(blob);
    return plain;
}

/// The secret held in a saved file's `text`: an older plain file as it is; a protected one unprotected with `unprotect`.
/// False when a protected file cannot be opened (treat it as signed out).
inline bool DecodeSecretText(const std::string& text, std::string& plain, ProtectFn unprotect = &OsUnprotect) {
    if (!IsProtectedText(text)) { plain = text; return true; }
    std::string blob;
    if (!UnwrapProtected(text, blob) || !unprotect) return false;
    return unprotect(blob, plain);
}

/// Linux and macOS: make an existing secret file owner-only (0600) when it is readable or writable by others (files saved
/// by older versions got the default mode). Nothing on Windows (it has no such mode bits). Best effort: errors are ignored.
inline void FixSecretFileMode(const fs::path& path) {
#if !defined(_WIN32)
    std::error_code ec;
    const fs::perms p = fs::status(path, ec).permissions();
    if (ec || p == fs::perms::unknown) return;
    if ((p & (fs::perms::group_all | fs::perms::others_all)) != fs::perms::none)
        fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
#else
    (void)path;
#endif
}

/// Read a secret file written by WriteSecretFile (or an older plain one): fixes its mode, then decodes it. False when
/// there is no file or it cannot be opened (a protected file of another user, a damaged one).
inline bool ReadSecretFile(const fs::path& path, std::string& plain, ProtectFn unprotect = &OsUnprotect) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    FixSecretFileMode(path);
    return DecodeSecretText(text, plain, unprotect);
}

/// The protected bytes a saved secret file refers to ("" when there is no file or it is not a protected one).
inline std::string SavedSecretBlob(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::string();
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::string blob;
    return UnwrapProtected(text, blob) ? blob : std::string();
}

/// Let the phone's secure store drop what an old protected file referred to (iOS: its Keychain item), when the store
/// keeps anything outside the file and `blob` is not the one still in use (`keep`).
inline void ForgetSecretBlob(const std::string& blob, const std::string& keep = std::string()) {
    const PlatformSecretStore* ps = ActivePlatformSecretStore();
    if (ps && ps->forget && !blob.empty() && blob != keep) ps->forget(blob);
}

/// Save a secret file whole and atomically (WriteFileAtomic: owner-only on Linux and macOS), protected where the OS can.
/// With the OS protection (the default) on a phone whose store keeps the secret outside the file (iOS), the item the old file
/// referred to is dropped once the new file is in place.
inline bool WriteSecretFile(const fs::path& path, const std::string& plain, ProtectFn protect = &OsProtect) {
    const bool platformStore = protect == &OsProtect && ActivePlatformSecretStore();
    const std::string oldBlob = platformStore ? SavedSecretBlob(path) : std::string();
    const std::string text = EncodeSecretText(plain, protect);
    if (!WriteFileAtomic(path, text)) {
        std::string newBlob;
        if (platformStore && UnwrapProtected(text, newBlob)) ForgetSecretBlob(newBlob, oldBlob);   // not saved: drop the new item
        return false;
    }
    if (platformStore) { std::string newBlob; UnwrapProtected(text, newBlob); ForgetSecretBlob(oldBlob, newBlob); }
    return true;
}

/// Remove a saved secret file (signing out, clearing a key) and, on a phone whose store keeps the secret outside the file
/// (iOS), the item it referred to. True when no file is left.
inline bool RemoveSecretFile(const fs::path& path) {
    ForgetSecretBlob(SavedSecretBlob(path));
    std::error_code ec;
    fs::remove(path, ec);
    return !fs::exists(path, ec);
}

/// Pick the account server address the way the launcher always has: a configured value (env var or file) counts only
/// when it is an http(s) address, so an empty or junk value (a stale "Use local (clear)" leftover) falls back to the one
/// built in instead of knocking the program offline. Trailing spaces and line ends are dropped. Used by the launcher and by
/// okay::Account::Get (the editor, the player), so both programs talk to the same server.
inline std::string ChooseServerUrl(std::string configured, const std::string& builtIn) {
    while (!configured.empty() && (configured.back() == '\r' || configured.back() == '\n' || configured.back() == ' ')) configured.pop_back();
    while (!configured.empty() && configured.front() == ' ') configured.erase(configured.begin());
    return configured.rfind("http", 0) == 0 ? configured : builtIn;
}

} // namespace detail

} // namespace okay::account
