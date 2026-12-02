// OkayBackend: the AWS provider (docs/platform/okay_backend.md, section 20 "The move to AWS"). Round 1 is Storage only:
// Amazon S3 for the files, with public reads through Amazon CloudFront. Functions, Database and Auth stay on Supabase until
// their own rounds (the config switch accepts "aws" for them, but nothing is built yet, so they keep using Supabase).
//
//   sigv4::...        AWS Signature Version 4: the canonical request, the string to sign, the signing key, the signature, a
//                     signed request (Authorization header) and a presigned URL (the X-Amz-* query)
//   S3Config          where the files are: the region, the three S3 buckets, the CloudFront address
//   Signer            how a request gets its signature: with access keys (tools and CI only: `okay backend migrate`, the publish
//                     scripts' helper has its own copy in Python) or by asking a server function for a presigned URL (the
//                     programs: a player's computer NEVER holds an AWS key)
//   Storage           okay::backend::Storage over S3's REST API, the same calls and the same answers as the Supabase provider
//
// Written from AWS's public documentation only: "Create a signed AWS API request" and "Elements of an AWS API request signature"
// (AWS Identity and Access Management User Guide), the Amazon S3 API Reference (PutObject, GetObject, DeleteObject,
// ListObjectsV2, conditional writes with If-None-Match) and the S3 Signature Version 4 examples, and from RFC 3986 (percent-
// encoding). No AWS SDK, CLI or other project's code was used (CLAUDE.md rule 19a). "AWS", "Amazon S3" and "Amazon CloudFront"
// are Amazon's trademarks, used here only to name the services we call.
//
// Cryptography (rule 18): the HMAC-SHA256 of the signature is libsodium's crypto_auth_hmacsha256 wherever libsodium is built
// (every release), else the engine's existing HMAC-SHA256 (okay/Crypto/Sha256.hpp, the one used for account passwords and the
// anti-cheat tags). SHA-256 of a body is the engine's one SHA-256. No new cryptography is written here.
//
// Header-only and free of <mutex> / <thread> (CLAUDE.md rule 21a).
#pragma once

#include "okay/Backend/Storage.hpp"
#include "okay/Backend/Transport.hpp"
#include "okay/Core/Json.hpp"                        // okay::json::Quoted (the listing's JSON)
#include "okay/Core/StringUtil.hpp"                  // okay::str::Trim, LowerAscii
#include "okay/Crypto/Sha256.hpp"                    // the engine's one SHA-256 (and HMAC when libsodium is not built)
#include "okay/Platform/Account/AccountDetail.hpp"   // detail::JsonField, detail::ToHex

#if defined(OKAY_HAVE_SODIUM) && !defined(OKAY_OWN_CRYPTO) && defined(__has_include)
#if __has_include(<sodium.h>)
#include <sodium.h>
#define OKAY_AWS_HMAC_SODIUM 1
#endif
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace okay::backend::aws {

/// An access key pair (and a session token for temporary keys). Only ever from the environment of a tool or a CI job
/// (CLAUDE.md rule 15): never in a file, a log or a program a player runs.
struct Credentials {
    std::string accessKeyId, secretAccessKey, sessionToken;
    bool Empty() const { return accessKeyId.empty() || secretAccessKey.empty(); }
    /// AWS_ACCESS_KEY_ID, AWS_SECRET_ACCESS_KEY and AWS_SESSION_TOKEN (the names AWS documents for these values).
    static Credentials FromEnvironment() {
        Credentials c;
        if (const char* v = std::getenv("AWS_ACCESS_KEY_ID")) c.accessKeyId = v;
        if (const char* v = std::getenv("AWS_SECRET_ACCESS_KEY")) c.secretAccessKey = v;
        if (const char* v = std::getenv("AWS_SESSION_TOKEN")) c.sessionToken = v;
        return c;
    }
};

namespace sigv4 {

/// Which HMAC-SHA256 signs ("libsodium" in every release; "okay::crypto" where libsodium is not built).
inline const char* HmacName() {
#ifdef OKAY_AWS_HMAC_SODIUM
    return "libsodium";
#else
    return "okay::crypto";
#endif
}

inline std::array<std::uint8_t, 32> Hmac(const std::uint8_t* key, std::size_t keyLen, const std::string& msg) {
    std::array<std::uint8_t, 32> out{};
#ifdef OKAY_AWS_HMAC_SODIUM
    crypto_auth_hmacsha256_state st;
    crypto_auth_hmacsha256_init(&st, key, keyLen);
    crypto_auth_hmacsha256_update(&st, reinterpret_cast<const unsigned char*>(msg.data()), msg.size());
    crypto_auth_hmacsha256_final(&st, out.data());
    sodium_memzero(&st, sizeof st);
#else
    okay::crypto::HmacSha256Mac(out.data(), key, keyLen, reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size());
#endif
    return out;
}

inline std::string Hex(const std::uint8_t* p, std::size_t n) { return okay::account::detail::ToHex(p, n); }

/// Lowercase hex SHA-256 of `s` (the "hashed payload" and the hash of the canonical request).
inline std::string Sha256Hex(const std::string& s) {
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
    return Hex(d, 32);
}
/// Lowercase hex SHA-256 of a file's bytes, read in pieces; "" when it cannot be read.
inline std::string Sha256FileHex(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    okay::crypto::Sha256 h;
    std::vector<char> buf(1 << 16);
    while (f) {
        f.read(buf.data(), (std::streamsize)buf.size());
        const std::streamsize got = f.gcount();
        if (got > 0) h.Update(reinterpret_cast<const std::uint8_t*>(buf.data()), (std::size_t)got);
    }
    if (f.bad()) return {};
    std::uint8_t d[32];
    h.Final(d);
    return Hex(d, 32);
}
/// The hash of an empty body (the documented value e3b0c442...b855).
inline std::string EmptyHash() { return Sha256Hex(std::string()); }

/// AWS's UriEncode: every byte but A-Z a-z 0-9 - . _ ~ as %XX with capital hex digits; "/" kept unless `encodeSlash`
/// (it is kept in an object key, encoded everywhere else).
inline std::string UriEncode(const std::string& s, bool encodeSlash) {
    static const char* hx = "0123456789ABCDEF";
    std::string o;
    o.reserve(s.size());
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
            c == '~' || (c == '/' && !encodeSlash))
            o += (char)c;
        else { o += '%'; o += hx[c >> 4]; o += hx[c & 15]; }
    }
    return o;
}
/// Undo %XX (a "%" not followed by two hex digits stays as written). "+" is left as it is (it is not a space in a path).
inline std::string PercentDecode(const std::string& s) {
    auto val = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && val(s[i + 1]) >= 0 && val(s[i + 2]) >= 0) {
            o += (char)(val(s[i + 1]) * 16 + val(s[i + 2]));
            i += 2;
        } else o += s[i];
    }
    return o;
}

/// "20130524T000000Z" for unix seconds (UTC). Counted by hand (the Gregorian leap rule), so it is the same on every platform
/// (the inverse of okay::account::detail::ParseIsoUtc).
inline std::string AmzDate(long long unixSeconds) {
    if (unixSeconds < 0) unixSeconds = 0;
    long long days = unixSeconds / 86400, rem = unixSeconds % 86400;
    auto leap = [](int yr) { return (yr % 4 == 0 && yr % 100 != 0) || yr % 400 == 0; };
    int y = 1970;
    while (days >= (leap(y) ? 366 : 365)) { days -= leap(y) ? 366 : 365; ++y; }
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int mo = 0;
    while (days >= kDays[mo] + (mo == 1 && leap(y) ? 1 : 0)) { days -= kDays[mo] + (mo == 1 && leap(y) ? 1 : 0); ++mo; }
    char buf[48];
    std::snprintf(buf, sizeof buf, "%04d%02d%02dT%02d%02d%02dZ", y, mo + 1, (int)days + 1, (int)(rem / 3600), (int)(rem / 60 % 60),
                  (int)(rem % 60));
    return buf;
}

/// The parts of an http(s) address: "https://host:port/path?query" -> scheme, host header value ("host:port" when a port is
/// written), path ("/" when there is none) and the raw query (without "?").
struct Url {
    std::string scheme, host, path, query;
};
inline Url SplitUrl(const std::string& url) {
    Url u;
    std::size_t p = url.find("://");
    std::size_t start = 0;
    if (p != std::string::npos) { u.scheme = url.substr(0, p); start = p + 3; }
    const std::size_t slash = url.find_first_of("/?", start);
    u.host = url.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    std::string rest = slash == std::string::npos ? std::string() : url.substr(slash);
    const std::size_t q = rest.find('?');
    u.path = q == std::string::npos ? rest : rest.substr(0, q);
    u.query = q == std::string::npos ? std::string() : rest.substr(q + 1);
    if (u.path.empty()) u.path = "/";
    return u;
}

/// The canonical query string: every parameter's name and value URI-encoded (after undoing any encoding they already had),
/// sorted by name, then value; a parameter with no "=" gets an empty value ("lifecycle" -> "lifecycle=").
inline std::string CanonicalQuery(const std::string& raw) {
    std::vector<std::pair<std::string, std::string>> params;
    for (std::size_t i = 0; i < raw.size();) {
        std::size_t amp = raw.find('&', i);
        if (amp == std::string::npos) amp = raw.size();
        const std::string part = raw.substr(i, amp - i);
        if (!part.empty()) {
            const std::size_t eq = part.find('=');
            const std::string k = eq == std::string::npos ? part : part.substr(0, eq);
            const std::string v = eq == std::string::npos ? std::string() : part.substr(eq + 1);
            params.emplace_back(UriEncode(PercentDecode(k), true), UriEncode(PercentDecode(v), true));
        }
        i = amp + 1;
    }
    std::sort(params.begin(), params.end());
    std::string o;
    for (std::size_t j = 0; j < params.size(); ++j) o += (j ? "&" : "") + params[j].first + "=" + params[j].second;
    return o;
}

/// A header value as signed: spaces around it trimmed (okay::str::Trim), runs of spaces inside made one.
inline std::string SignedHeaderValue(const std::string& v) {
    std::string o;
    for (char c : okay::str::Trim(v)) {
        const bool space = c == ' ' || c == '\t';
        if (space && !o.empty() && o.back() == ' ') continue;
        o += space ? ' ' : c;
    }
    return o;
}

/// The canonical headers (each "name:value\n", lowercase names, sorted, repeated names joined with ",") and the signed header
/// list ("host;x-amz-date"), from the request's header lines ("Name: value") plus host when they do not name it.
inline void CanonicalHeaders(const std::vector<std::string>& lines, const std::string& host, std::string& canonical,
                             std::string& signedList) {
    std::vector<std::pair<std::string, std::string>> h;
    bool hasHost = false;
    for (const std::string& line : lines) {
        const std::size_t c = line.find(':');
        if (c == std::string::npos || c == 0) continue;
        const std::string name = okay::str::LowerAscii(okay::str::Trim(line.substr(0, c)));
        const std::string value = SignedHeaderValue(line.substr(c + 1));
        if (name == "host") hasHost = true;
        bool merged = false;
        for (auto& kv : h) if (kv.first == name) { kv.second += "," + value; merged = true; break; }
        if (!merged) h.emplace_back(name, value);
    }
    if (!hasHost) h.emplace_back("host", host);
    std::stable_sort(h.begin(), h.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    canonical.clear();
    signedList.clear();
    for (std::size_t i = 0; i < h.size(); ++i) {
        canonical += h[i].first + ":" + h[i].second + "\n";
        signedList += (i ? ";" : "") + h[i].first;
    }
}

/// "<date>/<region>/<service>/aws4_request".
inline std::string Scope(const std::string& amzDate, const std::string& region, const std::string& service) {
    return amzDate.substr(0, 8) + "/" + region + "/" + service + "/aws4_request";
}

/// The canonical request: method, canonical URI (the path as sent; S3 paths are already encoded once), canonical query,
/// canonical headers, signed headers, hashed payload, one per line.
inline std::string CanonicalRequest(const std::string& method, const std::string& path, const std::string& rawQuery,
                                    const std::string& canonicalHeaders, const std::string& signedList, const std::string& payloadHash) {
    return method + "\n" + (path.empty() ? std::string("/") : path) + "\n" + CanonicalQuery(rawQuery) + "\n" + canonicalHeaders + "\n" +
           signedList + "\n" + payloadHash;
}

/// "AWS4-HMAC-SHA256\n<amz date>\n<scope>\n<hex SHA-256 of the canonical request>".
inline std::string StringToSign(const std::string& amzDate, const std::string& scope, const std::string& canonicalRequest) {
    return "AWS4-HMAC-SHA256\n" + amzDate + "\n" + scope + "\n" + Sha256Hex(canonicalRequest);
}

/// The signing key: HMAC("AWS4" + secret, date) -> region -> service -> "aws4_request".
inline std::array<std::uint8_t, 32> SigningKey(const std::string& secret, const std::string& date8, const std::string& region,
                                               const std::string& service) {
    const std::string k0 = "AWS4" + secret;
    auto k = Hmac(reinterpret_cast<const std::uint8_t*>(k0.data()), k0.size(), date8);
    k = Hmac(k.data(), k.size(), region);
    k = Hmac(k.data(), k.size(), service);
    return Hmac(k.data(), k.size(), "aws4_request");
}

/// The signature (lowercase hex) of `stringToSign`.
inline std::string Signature(const std::string& secret, const std::string& amzDate, const std::string& region, const std::string& service,
                             const std::string& stringToSign) {
    const auto key = SigningKey(secret, amzDate.substr(0, 8), region, service);
    const auto sig = Hmac(key.data(), key.size(), stringToSign);
    return Hex(sig.data(), sig.size());
}

/// Sign `r` in place with an Authorization header. Adds "x-amz-date" (and, for S3, "x-amz-content-sha256" with
/// `payloadHash`; and "x-amz-security-token" for temporary keys) first; every header line of the request is signed.
/// `canonicalOut`, when given, receives the canonical request (tests compare it with the documented one).
inline void SignRequest(Request& r, const Credentials& c, const std::string& region, const std::string& service, long long unixNow,
                        const std::string& payloadHash, bool contentShaHeader, std::string* canonicalOut = nullptr) {
    const std::string amz = AmzDate(unixNow);
    std::vector<std::string> keep;
    for (const std::string& h : r.headers) {
        const std::string n = okay::str::LowerAscii(okay::str::Trim(h.substr(0, h.find(':'))));
        if (n != "authorization" && n != "x-amz-date" && n != "x-amz-content-sha256" && n != "x-amz-security-token") keep.push_back(h);
    }
    r.headers = keep;
    r.headers.push_back("x-amz-date: " + amz);
    if (contentShaHeader) r.headers.push_back("x-amz-content-sha256: " + payloadHash);
    if (!c.sessionToken.empty()) r.headers.push_back("x-amz-security-token: " + c.sessionToken);
    const Url u = SplitUrl(r.url);
    std::string canonHeaders, signedList;
    CanonicalHeaders(r.headers, u.host, canonHeaders, signedList);
    const std::string creq = CanonicalRequest(r.method, u.path, u.query, canonHeaders, signedList, payloadHash);
    if (canonicalOut) *canonicalOut = creq;
    const std::string scope = Scope(amz, region, service);
    const std::string sig = Signature(c.secretAccessKey, amz, region, service, StringToSign(amz, scope, creq));
    r.headers.push_back("Authorization: AWS4-HMAC-SHA256 Credential=" + c.accessKeyId + "/" + scope + ", SignedHeaders=" + signedList +
                        ", Signature=" + sig);
}

/// A presigned URL: `url` with the X-Amz-* query that lets whoever holds it make this one request (`method`) until it
/// expires (`expiresSec`, 1 to 604800), signing only the host header and an unsigned payload (as S3 documents for presigned
/// URLs). The secret never leaves the signer.
inline std::string Presign(const std::string& method, const std::string& url, const Credentials& c, const std::string& region,
                           const std::string& service, long long unixNow, int expiresSec) {
    if (expiresSec < 1) expiresSec = 1;
    if (expiresSec > 604800) expiresSec = 604800;
    const std::string amz = AmzDate(unixNow);
    const std::string scope = Scope(amz, region, service);
    const Url u = SplitUrl(url);
    std::string q = u.query;
    auto add = [&q](const std::string& k, const std::string& v) { q += (q.empty() ? "" : "&") + k + "=" + UriEncode(v, true); };
    add("X-Amz-Algorithm", "AWS4-HMAC-SHA256");
    add("X-Amz-Credential", c.accessKeyId + "/" + scope);
    add("X-Amz-Date", amz);
    add("X-Amz-Expires", std::to_string(expiresSec));
    if (!c.sessionToken.empty()) add("X-Amz-Security-Token", c.sessionToken);
    add("X-Amz-SignedHeaders", "host");
    const std::string creq = CanonicalRequest(method, u.path, q, "host:" + u.host + "\n", "host", "UNSIGNED-PAYLOAD");
    const std::string sig = Signature(c.secretAccessKey, amz, region, service, StringToSign(amz, scope, creq));
    return u.scheme + "://" + u.host + u.path + "?" + q + "&X-Amz-Signature=" + sig;
}

} // namespace sigv4

/// Where the files are on AWS (config/backend.json "aws"; public values only, never a key).
struct S3Config {
    std::string region;          ///< "us-east-1"
    std::string publicBucket;    ///< releases, test builds, downloads, chat, workshop, game content (public reads through CloudFront)
    std::string privateBucket;   ///< "projects" (cloud projects and test sessions; never public)
    std::string avatarsBucket;   ///< profile pictures (public reads through CloudFront); "" = the public bucket
    std::string cdn;             ///< "https://d111111abcdef8.cloudfront.net" (public reads); "" = S3's own address
    std::string endpoint;        ///< "" = AWS (https://<bucket>.s3.<region>.amazonaws.com); set = path-style "<endpoint>/<bucket>" (tests)
    bool Ready() const { return !region.empty() && !publicBucket.empty(); }

    /// The S3 bucket that holds the OkayBackend bucket `bucket` ("projects" -> private, "avatars" -> avatars, else public).
    /// Inside it every object keeps the OkayBackend bucket as its first folder ("releases/VERSION.txt"), so one CloudFront
    /// address serves them all at "<cdn>/<bucket>/<path>".
    std::string S3Bucket(const std::string& bucket) const {
        if (bucket == "projects") return privateBucket;
        if (bucket == "avatars" && !avatarsBucket.empty()) return avatarsBucket;
        return publicBucket;
    }
    /// The object key of `path` (as the programs send it: already percent-encoded where needed) in `bucket`, unencoded.
    static std::string Key(const std::string& bucket, const std::string& path) { return bucket + "/" + sigv4::PercentDecode(path); }
    /// The S3 address of a bucket ("" key: the bucket itself, ending in "/").
    std::string BucketUrl(const std::string& s3Bucket) const {
        if (!endpoint.empty()) {
            std::string e = endpoint;
            while (!e.empty() && e.back() == '/') e.pop_back();
            return e + "/" + s3Bucket + "/";
        }
        return "https://" + s3Bucket + ".s3." + region + ".amazonaws.com/";
    }
    std::string ObjectUrl(const std::string& bucket, const std::string& path) const {
        return BucketUrl(S3Bucket(bucket)) + sigv4::UriEncode(Key(bucket, path), false);
    }
    /// The public address of an object: "<cdn>/<bucket>/<path>" (the path as given), or S3's own address with no CDN.
    std::string PublicUrl(const std::string& bucket, const std::string& path) const {
        if (cdn.empty()) return ObjectUrl(bucket, path);
        std::string c = cdn;
        while (!c.empty() && c.back() == '/') c.pop_back();
        return c + "/" + bucket + "/" + path;
    }
};

/// What a program asks the server for when it holds no key: a presigned URL for one request.
struct PresignAsk {
    std::string method;        ///< "GET", "PUT", "DELETE"; a listing is a "GET" with `query` set
    std::string bucket, path;  ///< the OkayBackend bucket and the path as the program sends it
    std::string query;         ///< a listing's query ("list-type=2&prefix=..."), else ""
    std::string contentType;   ///< an upload's type
};

/// How S3 requests get signed. Keys: tools and CI, from the environment. Presign: the programs, which ask a server function
/// (Supabase's "storage-presign" during the move, then a Lambda function) for a short-lived URL; the server's own rules
/// decide who may do what, as Supabase's storage rules do today. Neither: public reads only (through the CDN).
class Signer {
public:
    using Presigner = std::function<std::string(const PresignAsk&, std::string& error)>;   ///< the URL, or "" and why
    using Clock = std::function<long long()>;

    Signer() = default;
    static Signer WithKeys(Credentials c, std::string region, Clock now = {}) {
        Signer s;
        s.creds_ = std::move(c);
        s.region_ = std::move(region);
        s.now_ = now ? std::move(now) : Clock([] { return (long long)std::time(nullptr); });
        return s;
    }
    static Signer WithPresigner(Presigner p) { Signer s; s.presign_ = std::move(p); return s; }

    bool HasKeys() const { return !creds_.Empty(); }
    bool CanSign() const { return HasKeys() || static_cast<bool>(presign_); }

    /// Sign `r` (its url and headers are final, `payloadHash` is its body's hash): with keys, the Authorization header; with a
    /// presigner, its url is replaced by the server's presigned one. False (and `error`) when it cannot be signed.
    bool Sign(Request& r, const PresignAsk& ask, const std::string& payloadHash, std::string& error) const {
        if (HasKeys()) {
            sigv4::SignRequest(r, creds_, region_, "s3", now_(), payloadHash, true);
            return true;
        }
        if (presign_) {
            const std::string url = presign_(ask, error);
            if (url.empty()) { if (error.empty()) error = "no presigned address"; return false; }
            if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) { error = "the presigned address is not http(s)"; return false; }
            r.url = url;
            return true;
        }
        error = "AWS storage is not set up for writing here (no key and no presign function)";
        return false;
    }

private:
    Credentials creds_;
    std::string region_;
    Clock now_;
    Presigner presign_;
};

/// A presigner that asks a server function: POST {"method","bucket","path","query","contentType"} to `invoke` (a Functions
/// call, so it carries the signed-in token) and reads "url" from the answer.
inline Signer::Presigner FunctionPresigner(std::function<Response(const std::string& json)> invoke) {
    return [invoke](const PresignAsk& a, std::string& error) -> std::string {
        using okay::json::Quoted;
        const std::string body = "{\"method\":" + Quoted(a.method) + ",\"bucket\":" + Quoted(a.bucket) + ",\"path\":" + Quoted(a.path) +
                                 ",\"query\":" + Quoted(a.query) + ",\"contentType\":" + Quoted(a.contentType) + "}";
        const Response r = invoke(body);
        if (!r.ok) {
            error = r.status == 404 ? "the storage-presign function is not deployed yet" : (r.reached ? "the server refused to sign" : r.error);
            return {};
        }
        return okay::account::detail::JsonField(r.body, "url");
    };
}

namespace detail {
/// The text of XML character data with its five predefined entities and numeric references (&#NN; &#xNN;, ASCII only)
/// decoded (XML 1.0, sections 4.1 and 4.6). Enough for S3's answers, whose keys come back escaped.
inline std::string XmlText(const std::string& s) {
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { o += s[i]; continue; }
        const std::size_t semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 8) { o += s[i]; continue; }
        const std::string e = s.substr(i + 1, semi - i - 1);
        char c = 0;
        if (e == "amp") c = '&'; else if (e == "lt") c = '<'; else if (e == "gt") c = '>'; else if (e == "quot") c = '"';
        else if (e == "apos") c = '\'';
        else if (e.size() > 1 && e[0] == '#') {
            const long v = e[1] == 'x' ? std::strtol(e.c_str() + 2, nullptr, 16) : std::strtol(e.c_str() + 1, nullptr, 10);
            if (v > 0 && v < 128) c = (char)v;
        }
        if (!c) { o += s[i]; continue; }
        o += c;
        i = semi;
    }
    return o;
}
/// The text of every <tag>...</tag> inside `xml`, in order.
inline std::vector<std::string> XmlAll(const std::string& xml, const std::string& tag) {
    std::vector<std::string> out;
    const std::string open = "<" + tag + ">", close = "</" + tag + ">";
    std::size_t p = 0;
    while ((p = xml.find(open, p)) != std::string::npos) {
        const std::size_t b = p + open.size();
        const std::size_t e = xml.find(close, b);
        if (e == std::string::npos) break;
        out.push_back(xml.substr(b, e - b));
        p = e + close.size();
    }
    return out;
}
inline std::string XmlFirst(const std::string& xml, const std::string& tag) {
    auto v = XmlAll(xml, tag);
    return v.empty() ? std::string() : XmlText(v[0]);
}
} // namespace detail

/// One entry of a listing, as S3 gives it.
struct ListEntry {
    std::string name;      ///< relative to the listed folder; a folder without its "/"
    bool folder = false;
    long long size = 0;
    std::string etag, lastModified;
};

/// The Storage calls on S3. Answers have the Supabase provider's shapes (an upload's {"Key":...}, a listing's JSON array with
/// "id": null for a folder, a removal's [{"name":...}]), so a program cannot tell the two apart.
class Storage final : public okay::backend::Storage {
public:
    Storage(S3Config cfg, Signer signer, Transport& transport) : cfg_(std::move(cfg)), signer_(std::move(signer)), t_(&transport) {}

    const S3Config& Config() const { return cfg_; }
    const Signer& GetSigner() const { return signer_; }

    /// PutObject. "upsert" false sends "If-None-Match: *" (S3 refuses with 412 when the object exists, as Supabase refuses).
    Response Upload(const std::string& bucket, const std::string& path, const std::string& localFile, const std::string& contentType,
                    const UploadOptions& options = {}) override {
        Request r;
        r.method = "PUT";
        r.url = cfg_.ObjectUrl(bucket, path);
        r.bodyFile = localFile;
        const std::string type = contentType.empty() ? "application/octet-stream" : contentType;
        r.headers.push_back("Content-Type: " + type);
        if (options.cacheSeconds >= 0) r.headers.push_back("Cache-Control: max-age=" + std::to_string(options.cacheSeconds));
        if (!options.upsert) r.headers.push_back("If-None-Match: *");
        std::string hash;
        if (signer_.HasKeys()) {
            hash = sigv4::Sha256FileHex(localFile);
            if (hash.empty()) return Fail("cannot read " + localFile);
        }
        Response out = SignAndSend(r, {"PUT", bucket, path, {}, type}, hash);
        if (out.ok && out.body.empty()) out.body = "{\"Key\":" + okay::json::Quoted(bucket + "/" + path) + "}";
        return out;
    }
    /// A public object: from the CDN when there is one (no signature), else a signed GetObject.
    Response ReadPublic(const std::string& bucket, const std::string& path, const std::string& query = {}) override {
        if (!cfg_.cdn.empty()) {
            Request r;
            r.method = "GET";
            r.url = cfg_.PublicUrl(bucket, path) + (query.empty() ? std::string() : "?" + query);
            return t_->Send(r);
        }
        return Read(bucket, path);
    }
    /// GetObject, signed (a private bucket's object).
    Response Read(const std::string& bucket, const std::string& path) override {
        Request r;
        r.method = "GET";
        r.url = cfg_.ObjectUrl(bucket, path);
        return SignAndSend(r, {"GET", bucket, path, {}, {}}, sigv4::EmptyHash());
    }
    /// ListObjectsV2 with "/" as the folder mark, paged with continuation tokens until offset + limit entries are known (S3 has
    /// no offset). Sorted by name (the only order S3 lists in; `descending` reads every page, then reverses).
    Response List(const std::string& bucket, const ListOptions& o) override {
        std::vector<ListEntry> all;
        Response last;
        if (!ListEntries(bucket, o.prefix, o.descending ? -1 : (long long)o.offset + (o.limit < 0 ? 0 : o.limit), all, last)) return last;
        if (o.descending) std::reverse(all.begin(), all.end());
        std::string body = "[";
        int n = 0;
        for (std::size_t i = (std::size_t)(o.offset < 0 ? 0 : o.offset); i < all.size() && n < o.limit; ++i, ++n) {
            const ListEntry& e = all[i];
            body += n ? "," : "";
            if (e.folder) {
                body += "{\"name\":" + okay::json::Quoted(e.name) + ",\"id\":null,\"updated_at\":null,\"created_at\":null,\"metadata\":null}";
            } else {
                std::string id = e.etag;
                id.erase(std::remove(id.begin(), id.end(), '"'), id.end());
                body += "{\"name\":" + okay::json::Quoted(e.name) + ",\"id\":" + okay::json::Quoted(id) + ",\"updated_at\":" +
                        okay::json::Quoted(e.lastModified) + ",\"created_at\":" + okay::json::Quoted(e.lastModified) +
                        ",\"metadata\":{\"size\":" + std::to_string(e.size) + ",\"eTag\":" + okay::json::Quoted(e.etag) + "}}";
            }
        }
        last.body = body + "]";
        return last;
    }
    /// DeleteObject for each path, one request each (S3's batch delete needs a Content-MD5, which we do not compute). The answer
    /// lists the removed objects; it is not ok when any removal was not.
    Response Remove(const std::string& bucket, const std::vector<std::string>& paths) override {
        Response out;
        out.ok = true;
        out.reached = true;
        out.status = 200;
        std::string body = "[";
        int n = 0;
        for (const std::string& p : paths) {
            const Response r = RemoveObject(bucket, p);
            if (r.ok) { body += (n++ ? "," : "") + std::string("{\"name\":") + okay::json::Quoted(bucket + "/" + p) + "}"; continue; }
            if (out.ok) { out.ok = false; out.status = r.status; out.reached = r.reached; out.error = r.error; out.maybeSent = r.maybeSent; }
        }
        out.body = body + "]";
        return out;
    }
    Response RemoveObject(const std::string& bucket, const std::string& path) override {
        Request r;
        r.method = "DELETE";
        r.url = cfg_.ObjectUrl(bucket, path);
        return SignAndSend(r, {"DELETE", bucket, path, {}, {}}, sigv4::EmptyHash());
    }
    std::string PublicUrl(const std::string& bucket, const std::string& path) const override { return cfg_.PublicUrl(bucket, path); }

    /// Every entry under `prefix` (a folder path ending in "/", or ""), sorted by name; stops once `want` entries are known
    /// (`want` < 0: all). False with `answer` set when a page could not be read.
    bool ListEntries(const std::string& bucket, const std::string& prefix, long long want, std::vector<ListEntry>& out, Response& answer) {
        const std::string full = bucket + "/" + sigv4::PercentDecode(prefix);
        std::string token;
        for (int page = 0; page < 1000; ++page) {
            std::string q = "list-type=2&delimiter=%2F&max-keys=1000&prefix=" + sigv4::UriEncode(full, true);
            if (!token.empty()) q += "&continuation-token=" + sigv4::UriEncode(token, true);
            Request r;
            r.method = "GET";
            r.url = cfg_.BucketUrl(cfg_.S3Bucket(bucket)) + "?" + q;
            answer = SignAndSend(r, {"GET", bucket, prefix, q, {}}, sigv4::EmptyHash());
            if (!answer.ok) return false;
            std::vector<ListEntry> pageEntries;
            for (const std::string& c : detail::XmlAll(answer.body, "Contents")) {
                ListEntry e;
                const std::string key = detail::XmlFirst(c, "Key");
                if (key.size() <= full.size() || key.compare(0, full.size(), full) != 0) continue;
                e.name = key.substr(full.size());
                e.size = std::atoll(detail::XmlFirst(c, "Size").c_str());
                e.etag = detail::XmlFirst(c, "ETag");
                e.lastModified = detail::XmlFirst(c, "LastModified");
                pageEntries.push_back(e);
            }
            for (const std::string& c : detail::XmlAll(answer.body, "CommonPrefixes")) {
                std::string p = detail::XmlFirst(c, "Prefix");
                if (p.size() <= full.size() || p.compare(0, full.size(), full) != 0) continue;
                p = p.substr(full.size());
                if (!p.empty() && p.back() == '/') p.pop_back();
                ListEntry e;
                e.name = p;
                e.folder = true;
                pageEntries.push_back(e);
            }
            std::sort(pageEntries.begin(), pageEntries.end(), [](const ListEntry& a, const ListEntry& b) { return a.name < b.name; });
            out.insert(out.end(), pageEntries.begin(), pageEntries.end());
            token = detail::XmlFirst(answer.body, "NextContinuationToken");
            const bool truncated = detail::XmlFirst(answer.body, "IsTruncated") == "true";
            if (!truncated || token.empty() || (want >= 0 && (long long)out.size() >= want)) return true;
        }
        return true;
    }

private:
    static Response Fail(const std::string& why) { Response r; r.error = why; return r; }
    Response SignAndSend(Request& r, const PresignAsk& ask, const std::string& payloadHash) {
        std::string why;
        if (!signer_.Sign(r, ask, payloadHash, why)) return Fail("aws storage: " + why);
        return t_->Send(r);
    }

    S3Config cfg_;
    Signer signer_;
    Transport* t_;
};

} // namespace okay::backend::aws
