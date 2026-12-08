#pragma once
// ---------------------------------------------------------------------------
// HttpCache - a small on-disk cache for GET answers in front of the HTTP seam (NativeHttp.hpp RequestEx), so a phone shows the
// last data at once, asks the server only "has it changed?" and still has something to show offline.
//
//   fresh     an entry younger than its max age is answered from the disk; nothing goes on the network
//   stale     the request is sent again as a conditional one (If-None-Match with the ETag, else If-Modified-Since with the
//             Last-Modified date); a 304 Not Modified answer keeps the stored body and starts its age again
//   offline   when no answer comes, an expired entry is still given back, marked `stale`
//   size cap  the bodies together stay under CacheOptions::maxBytes: the least recently used entries go first
//
// The max age comes from the caller, else the answer's Cache-Control: max-age=N, else CacheOptions::defaultMaxAgeSec.
// Cache-Control: no-store is never kept; no-cache is kept but asked about every time. Only 200 answers are kept. The key is
// the address plus the request's header lines, so answers for two signed-in users never mix. The files are owner-only (mode
// 0600 on Linux, macOS, Android and iOS: WriteFileAtomic) and live in the folder the caller names (the app's cache folder).
// One ResponseCache is used from one thread at a time.
//
// Written for this engine from RFC 9111 (HTTP caching: freshness, max-age, no-store, no-cache, validation) and RFC 7232
// (conditional requests: ETag, If-None-Match, Last-Modified, If-Modified-Since, 304). No other project's code.
// ---------------------------------------------------------------------------
#include "okay/Platform/NativeHttp.hpp"
#include "okay/Platform/Account/AccountDetail.hpp"   // WriteFileAtomic (owner-only, atomic), Sha256Hex

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace okay::http {

struct CacheOptions {
    std::filesystem::path dir;              ///< where the entries live (created when missing)
    std::uint64_t maxBytes = 16ull << 20;   ///< the bodies together; an answer larger than this is not kept
    int defaultMaxAgeSec = 60;              ///< when neither the caller nor the server says how long an answer stays fresh
    std::function<long long()> now;         ///< seconds; empty = the system clock (tests set their own)
};

/// What Get gives back. `reached` is true when there is an answer (from the network or the disk).
struct CachedAnswer {
    bool reached = false;
    bool ok = false;            ///< a 2xx answer (a 304 to our conditional request counts as the stored 200)
    long status = 0;
    std::string body;
    bool fromCache = false;     ///< the body came from the disk
    bool revalidated = false;   ///< the server answered 304 Not Modified
    bool stale = false;         ///< no answer came, so an expired entry was used
    std::string error;          ///< why no answer came (the seam's reason)
};

/// One GET on the network. The default goes through RequestEx (WinHTTP, our own client, or the phone's platform client).
using CacheFetch = std::function<ExResult(const std::string& url, const std::vector<std::string>& headers, const RequestOptions& ro)>;

namespace cache_detail {
struct Entry {
    std::string url, etag, lastModified;
    long long stored = 0, used = 0, seq = 0;
    int maxAge = 0;
    std::uint64_t size = 0;
};

inline std::string ReadAll(const std::filesystem::path& p, bool& ok) {
    std::ifstream f(p, std::ios::binary);
    ok = (bool)f;
    if (!f) return std::string();
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

inline std::string OneLine(std::string v) {
    for (char& c : v) if (c == '\r' || c == '\n') c = ' ';
    return v;
}

inline std::string WriteMeta(const Entry& e) {
    return "url=" + OneLine(e.url) + "\netag=" + OneLine(e.etag) + "\nlast-modified=" + OneLine(e.lastModified) +
           "\nstored=" + std::to_string(e.stored) + "\nused=" + std::to_string(e.used) + "\nseq=" + std::to_string(e.seq) +
           "\nmax-age=" + std::to_string(e.maxAge) + "\nsize=" + std::to_string(e.size) + "\n";
}

inline bool ParseMeta(const std::string& text, Entry& e) {
    std::size_t p = 0;
    bool any = false;
    while (p < text.size()) {
        std::size_t nl = text.find('\n', p);
        if (nl == std::string::npos) nl = text.size();
        const std::string line = text.substr(p, nl - p);
        p = nl + 1;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        auto num = [&](long long& out) {   // std::stoll's rule (a number at the start, 0 when none or out of range), read by okay::numparse
            std::int64_t x = 0;
            bool range = false;
            out = okay::numparse::ReadLong(v, x, &range) > 0 && !range ? (long long)x : 0;
        };
        long long n = 0;
        if (k == "url") { e.url = v; any = true; }
        else if (k == "etag") e.etag = v;
        else if (k == "last-modified") e.lastModified = v;
        else if (k == "stored") num(e.stored);
        else if (k == "used") num(e.used);
        else if (k == "seq") num(e.seq);
        else if (k == "max-age") { num(n); e.maxAge = n < 0 ? 0 : (n > 0x7fffffff ? 0x7fffffff : (int)n); }
        else if (k == "size") { num(n); e.size = n < 0 ? 0 : (std::uint64_t)n; }
    }
    return any;
}

/// Cache-Control of an answer's head (RFC 9111 section 5.2.2): no-store, no-cache, max-age=N. `maxAge` stays -1 when not given.
inline void ReadCacheControl(const std::string& rawHead, bool& noStore, bool& noCache, int& maxAge) {
    noStore = noCache = false;
    maxAge = -1;
    std::size_t p = 0;
    while (p < rawHead.size()) {
        std::size_t nl = rawHead.find('\n', p);
        if (nl == std::string::npos) nl = rawHead.size();
        std::string line = rawHead.substr(p, nl - p);
        p = nl + 1;
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string name = line.substr(0, colon);
        for (char& c : name) c = (char)std::tolower((unsigned char)c);
        while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
        if (name != "cache-control") continue;
        std::string v = line.substr(colon + 1);
        for (char& c : v) c = (char)std::tolower((unsigned char)c);
        std::size_t q = 0;
        while (q <= v.size()) {
            std::size_t comma = v.find(',', q);
            if (comma == std::string::npos) comma = v.size();
            std::string d = v.substr(q, comma - q);
            q = comma + 1;
            const std::size_t a = d.find_first_not_of(" \t\r"), b = d.find_last_not_of(" \t\r");
            if (a == std::string::npos) continue;
            d = d.substr(a, b - a + 1);
            if (d == "no-store") noStore = true;
            else if (d == "no-cache") noCache = true;
            else if (d.compare(0, 8, "max-age=") == 0) {
                std::string n = d.substr(8);
                if (n.size() >= 2 && n.front() == '"' && n.back() == '"') n = n.substr(1, n.size() - 2);
                long long x = 0;
                bool digits = !n.empty() && n.size() < 12;
                for (char c : n) { if (c < '0' || c > '9') digits = false; else if (digits) x = x * 10 + (c - '0'); }   // only while it can be a value: no overflow
                if (digits) maxAge = x > 0x7fffffff ? 0x7fffffff : (int)x;
            }
        }
    }
}
} // namespace cache_detail

class ResponseCache {
public:
    explicit ResponseCache(CacheOptions o, CacheFetch fetch = CacheFetch()) : opt_(std::move(o)), fetch_(std::move(fetch)) {
        if (!fetch_)
            fetch_ = [](const std::string& url, const std::vector<std::string>& h, const RequestOptions& ro) {
                return RequestEx("GET", url, h, std::string(), std::string(), std::string(), ro);
            };
        std::error_code ec;
        std::filesystem::create_directories(opt_.dir, ec);
        for (const auto& kv : Entries()) if (kv.second.seq > seq_) seq_ = kv.second.seq;
    }

    /// GET `url` with `headers` ("Name: value" lines) through the cache. `maxAgeSec` >= 0 overrides how long an answer stays
    /// fresh; `timeoutMs` > 0 limits a network call.
    CachedAnswer Get(const std::string& url, const std::vector<std::string>& headers = {}, int maxAgeSec = -1, int timeoutMs = 0) {
        const std::string key = Key(url, headers);
        cache_detail::Entry e;
        std::string body;
        const bool have = Load(key, e, body);
        const long long t = Now();
        CachedAnswer out;
        if (have) {
            const int maxAge = maxAgeSec >= 0 ? maxAgeSec : e.maxAge;
            if (t - e.stored >= 0 && t - e.stored < maxAge) {   // fresh: no network
                Touch(key, e);
                out.reached = out.ok = out.fromCache = true;
                out.status = 200;
                out.body = std::move(body);
                return out;
            }
        }
        RequestOptions ro;
        if (timeoutMs > 0) { ro.totalMs = timeoutMs; ro.ioMs = timeoutMs; ro.connectMs = timeoutMs < 5000 ? timeoutMs : 5000; }
        if (have) {   // RFC 7232 section 6: If-None-Match wins; If-Modified-Since only without an ETag
            if (!e.etag.empty()) ro.ifNoneMatch = e.etag;
            else if (!e.lastModified.empty()) ro.ifModifiedSince = e.lastModified;
        }
        ExResult r = fetch_(url, headers, ro);
        if (!r.reached) {
            out.error = r.error.empty() ? std::string("no answer") : r.error;
            if (have) {   // offline: the expired copy is better than nothing
                Touch(key, e);
                out.reached = out.ok = out.fromCache = out.stale = true;
                out.status = 200;
                out.body = std::move(body);
            }
            return out;
        }
        bool noStore = false, noCache = false;
        int serverAge = -1;
        cache_detail::ReadCacheControl(r.rawHead, noStore, noCache, serverAge);
        const int freshFor = noCache ? 0 : (serverAge >= 0 ? serverAge : opt_.defaultMaxAgeSec);
        if (r.status == 304 && have) {
            e.stored = t;
            e.maxAge = freshFor;
            if (!r.etag.empty()) e.etag = r.etag;
            if (!r.lastModified.empty()) e.lastModified = r.lastModified;
            if (noStore) Remove(url, headers); else Touch(key, e);
            out.reached = out.ok = out.fromCache = out.revalidated = true;
            out.status = 200;
            out.body = std::move(body);
            return out;
        }
        out.reached = true;
        out.status = r.status;
        out.ok = r.status >= 200 && r.status < 300;
        out.body = r.body;
        if (r.status == 200 && !noStore && (std::uint64_t)r.body.size() <= opt_.maxBytes) {
            cache_detail::Entry ne;
            ne.url = url; ne.etag = r.etag; ne.lastModified = r.lastModified;
            ne.stored = t; ne.maxAge = freshFor; ne.size = r.body.size();
            Store(key, ne, r.body);
        } else if (r.status == 200 && have) {
            Remove(url, headers);   // no-store now, or too large: the old copy is out of date
        }
        return out;
    }

    /// Forget one entry. True when it is gone.
    bool Remove(const std::string& url, const std::vector<std::string>& headers = {}) { return Drop(Key(url, headers)); }

    /// Forget every entry (sign-out).
    void Clear() { for (const auto& kv : Entries()) Drop(kv.first); }

    /// The stored bodies' bytes together, and how many entries there are.
    std::uint64_t TotalBytes() const { std::uint64_t n = 0; for (const auto& kv : Entries()) n += kv.second.size; return n; }
    std::size_t Count() const { return Entries().size(); }

private:
    CacheOptions opt_;
    CacheFetch fetch_;
    long long seq_ = 0;

    long long Now() const {
        if (opt_.now) return opt_.now();
        return (long long)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }
    static std::string Key(const std::string& url, const std::vector<std::string>& headers) {
        std::string k = "GET " + url;
        for (const std::string& h : headers) k += "\n" + h;
        return okay::account::detail::Sha256Hex(k).substr(0, 40);
    }
    std::filesystem::path Meta(const std::string& key) const { return opt_.dir / (key + ".meta"); }
    std::filesystem::path Body(const std::string& key) const { return opt_.dir / (key + ".body"); }

    bool Load(const std::string& key, cache_detail::Entry& e, std::string& body) const {
        bool ok = false;
        const std::string meta = cache_detail::ReadAll(Meta(key), ok);
        if (!ok || !cache_detail::ParseMeta(meta, e)) return false;
        body = cache_detail::ReadAll(Body(key), ok);
        return ok && (std::uint64_t)body.size() == e.size;   // a body that does not match its record is not trusted
    }
    void Touch(const std::string& key, cache_detail::Entry& e) {
        e.used = Now();
        e.seq = ++seq_;
        okay::account::detail::WriteFileAtomic(Meta(key), cache_detail::WriteMeta(e));
    }
    void Store(const std::string& key, cache_detail::Entry& e, const std::string& body) {
        e.used = Now();
        e.seq = ++seq_;
        // The body first, then its record: a record never points at a body that is not complete (Load checks the size too).
        if (!okay::account::detail::WriteFileAtomic(Body(key), body) ||
            !okay::account::detail::WriteFileAtomic(Meta(key), cache_detail::WriteMeta(e))) {
            Drop(key);
            return;
        }
        Evict(key);
    }
    bool Drop(const std::string& key) {
        std::error_code ec;
        std::filesystem::remove(Meta(key), ec);
        std::filesystem::remove(Body(key), ec);
        return !std::filesystem::exists(Meta(key), ec);
    }
    std::vector<std::pair<std::string, cache_detail::Entry>> Entries() const {
        std::vector<std::pair<std::string, cache_detail::Entry>> out;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(opt_.dir, ec), end; !ec && it != end; it.increment(ec)) {
            const std::filesystem::path p = it->path();
            if (p.extension() != ".meta") continue;
            bool ok = false;
            cache_detail::Entry e;
            if (cache_detail::ParseMeta(cache_detail::ReadAll(p, ok), e) && ok) out.emplace_back(p.stem().string(), e);
        }
        return out;
    }
    /// Least recently used first, until the bodies fit under maxBytes; `keep` (the entry just stored) goes last.
    void Evict(const std::string& keep) {
        auto all = Entries();
        std::uint64_t total = 0;
        for (const auto& kv : all) total += kv.second.size;
        if (total <= opt_.maxBytes) return;
        std::sort(all.begin(), all.end(), [&](const auto& a, const auto& b) {
            if ((a.first == keep) != (b.first == keep)) return b.first == keep;
            if (a.second.used != b.second.used) return a.second.used < b.second.used;
            return a.second.seq < b.second.seq;
        });
        for (const auto& kv : all) {
            if (total <= opt_.maxBytes) break;
            if (Drop(kv.first)) total -= kv.second.size;
        }
    }
};

} // namespace okay::http
