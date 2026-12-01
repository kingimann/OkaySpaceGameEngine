// The GET answer cache (okay/Platform/HttpCache.hpp) over a fake network: a miss is fetched and kept; a fresh entry is answered
// from the disk with no request; a stale one is asked about with If-None-Match (or If-Modified-Since) and a 304 keeps the
// stored body; a changed answer replaces it; Cache-Control max-age / no-cache / no-store are followed; offline an expired copy
// is given back marked stale; the size cap drops the least recently used entries; two users' requests never share an entry;
// a damaged entry is not trusted. Time is a fake clock. Written from RFC 9111 and RFC 7232; every value is made up.
#include "okay/Platform/HttpCache.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace okay::http;
namespace fs = std::filesystem;
static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

namespace {
struct CacheNet {
    struct Sent { std::string url; std::vector<std::string> headers; RequestOptions ro; };
    std::vector<Sent> sent;
    std::map<std::string, std::string> bodies, etags, lastMod, cacheControl;
    std::map<std::string, long> status;   // default 200
    bool offline = false;
    ExResult Fetch(const std::string& url, const std::vector<std::string>& h, const RequestOptions& ro) {
        sent.push_back({url, h, ro});
        ExResult r;
        if (offline) { r.error = "connect: network is unreachable"; return r; }
        r.reached = true;
        r.status = status.count(url) ? status[url] : 200;
        const std::string etag = etags.count(url) ? etags[url] : std::string();
        const std::string lm = lastMod.count(url) ? lastMod[url] : std::string();
        if (r.status == 200 && ((!ro.ifNoneMatch.empty() && ro.ifNoneMatch == etag) ||
                                (!ro.ifModifiedSince.empty() && etag.empty() && ro.ifModifiedSince == lm))) {
            r.status = 304; r.notModified = true;
        } else {
            r.body = bodies[url];
        }
        r.etag = etag; r.lastModified = lm;
        r.rawHead = "HTTP/1.1 " + std::to_string(r.status) + " X\r\n";
        if (cacheControl.count(url)) r.rawHead += "Cache-Control: " + cacheControl[url] + "\r\n";
        r.rawHead += "\r\n";
        return r;
    }
};
} // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / ("okay_http_cache_" + okay::account::detail::RandomHex(6));
    std::error_code ec;
    long long clock = 1000000;
    CacheNet net;
    auto make = [&](std::uint64_t cap) {
        CacheOptions o; o.dir = dir; o.maxBytes = cap; o.defaultMaxAgeSec = 60; o.now = [&]() { return clock; };
        return ResponseCache(o, [&](const std::string& u, const std::vector<std::string>& h, const RequestOptions& ro) { return net.Fetch(u, h, ro); });
    };
    const std::string news = "https://example.invalid/rest/v1/news";
    net.bodies[news] = "[{\"title\":\"made up\"}]";
    net.etags[news] = "\"n1\"";
    const std::vector<std::string> userA = {"apikey: made-up-anon", "Authorization: Bearer made-up-a"};
    const std::vector<std::string> userB = {"apikey: made-up-anon", "Authorization: Bearer made-up-b"};

    std::printf("-- miss, fresh hit, conditional request, 304\n");
    {
        ResponseCache c = make(1 << 20);
        CachedAnswer a = c.Get(news, userA);
        CHECK(a.reached && a.ok && a.status == 200 && !a.fromCache && a.body == net.bodies[news]);
        CHECK(net.sent.size() == 1 && net.sent[0].ro.ifNoneMatch.empty() && c.Count() == 1);
        clock += 30;   // still fresh (60 s by default): no request
        a = c.Get(news, userA);
        CHECK(a.ok && a.fromCache && !a.revalidated && a.body == net.bodies[news] && net.sent.size() == 1);
        clock += 31;   // stale: asked with the ETag; 304 keeps the body
        a = c.Get(news, userA);
        CHECK(net.sent.size() == 2 && net.sent[1].ro.ifNoneMatch == "\"n1\"" && net.sent[1].ro.ifModifiedSince.empty());
        CHECK(a.ok && a.fromCache && a.revalidated && a.status == 200 && a.body == net.bodies[news]);
        clock += 59;   // the 304 started the age again
        a = c.Get(news, userA);
        CHECK(a.fromCache && !a.revalidated && net.sent.size() == 2);
        // Another user's request is its own entry (its Authorization differs): fetched, not served from A's copy.
        a = c.Get(news, userB);
        CHECK(!a.fromCache && net.sent.size() == 3 && c.Count() == 2);
    }

    std::printf("-- a changed answer replaces the entry; the caller's max age wins\n");
    {
        ResponseCache c = make(1 << 20);
        clock += 120;
        net.bodies[news] = "[{\"title\":\"newer\"}]";
        net.etags[news] = "\"n2\"";
        CachedAnswer a = c.Get(news, userA);
        CHECK(a.ok && !a.fromCache && a.body == "[{\"title\":\"newer\"}]");
        clock += 5;
        a = c.Get(news, userA, 0);   // max age 0: always ask
        CHECK(a.revalidated && net.sent.back().ro.ifNoneMatch == "\"n2\"" && a.body == "[{\"title\":\"newer\"}]");
        clock += 5;
        a = c.Get(news, userA, 3600);
        CHECK(a.fromCache && !a.revalidated);
    }

    std::printf("-- Last-Modified only; Cache-Control max-age, no-cache, no-store\n");
    {
        ResponseCache c = make(1 << 20);
        const std::string lm = "https://example.invalid/lm";
        net.bodies[lm] = "lm-body"; net.lastMod[lm] = "Mon, 30 Nov 2026 10:00:00 GMT"; net.cacheControl[lm] = "public, max-age=10";
        c.Get(lm);
        clock += 11;
        CachedAnswer a = c.Get(lm);
        CHECK(net.sent.back().ro.ifModifiedSince == "Mon, 30 Nov 2026 10:00:00 GMT" && net.sent.back().ro.ifNoneMatch.empty() && a.revalidated);
        clock += 9;
        CHECK(c.Get(lm).fromCache && !c.Get(lm).revalidated);

        const std::string nc = "https://example.invalid/nc";
        net.bodies[nc] = "nc-body"; net.etags[nc] = "\"c\""; net.cacheControl[nc] = "no-cache";
        c.Get(nc);
        const size_t before = net.sent.size();
        a = c.Get(nc);   // kept, but asked about every time
        CHECK(net.sent.size() == before + 1 && a.revalidated && a.body == "nc-body");

        const std::string ns = "https://example.invalid/ns";
        net.bodies[ns] = "secret-ish"; net.cacheControl[ns] = "private, no-store";
        const size_t count = c.Count();
        a = c.Get(ns);
        CHECK(a.ok && a.body == "secret-ish" && c.Count() == count);   // never written
        a = c.Get(ns);
        CHECK(!a.fromCache);
    }

    std::printf("-- offline: an expired copy, marked stale; errors are not cached\n");
    {
        ResponseCache c = make(1 << 20);
        clock += 1000;
        net.offline = true;
        CachedAnswer a = c.Get(news, userA);
        CHECK(a.reached && a.ok && a.fromCache && a.stale && !a.error.empty() && a.body == "[{\"title\":\"newer\"}]");
        a = c.Get("https://example.invalid/never-seen");
        CHECK(!a.reached && !a.ok && a.error.find("unreachable") != std::string::npos);
        net.offline = false;
        const std::string gone = "https://example.invalid/gone";
        net.status[gone] = 404; net.bodies[gone] = "nope";
        const size_t count = c.Count();
        a = c.Get(gone);
        CHECK(a.reached && !a.ok && a.status == 404 && a.body == "nope" && c.Count() == count);
    }

    std::printf("-- the size cap: least recently used first; too large is never kept\n");
    {
        ResponseCache c0 = make(1 << 20);
        c0.Clear();
        CHECK(c0.Count() == 0 && c0.TotalBytes() == 0);
        ResponseCache c = make(250);
        for (int i = 0; i < 3; ++i) {
            const std::string u = "https://example.invalid/item" + std::to_string(i);
            net.bodies[u] = std::string(100, (char)('a' + i));
            clock += 1;
            c.Get(u);
        }
        // 300 bytes > 250: item0 (oldest) went when item2 came in.
        CHECK(c.Count() == 2 && c.TotalBytes() == 200);
        clock += 1;
        CHECK(c.Get("https://example.invalid/item1").fromCache);   // item1 used now: item2 is the least recent
        const std::string u3 = "https://example.invalid/item3";
        net.bodies[u3] = std::string(100, 'd');
        clock += 1;
        c.Get(u3);
        CHECK(c.Count() == 2);
        clock += 1;
        const size_t before = net.sent.size();
        CHECK(c.Get("https://example.invalid/item1").fromCache && c.Get(u3).fromCache && net.sent.size() == before);
        CHECK(!c.Get("https://example.invalid/item2").fromCache);   // evicted: fetched again
        const std::string big = "https://example.invalid/big";
        net.bodies[big] = std::string(251, 'z');
        const CachedAnswer a = c.Get(big);
        CHECK(a.ok && a.body.size() == 251 && !c.Get(big).fromCache);   // larger than the whole cache: never kept
        CHECK(c.TotalBytes() <= 250);
    }

    std::printf("-- a damaged entry is not trusted; Remove; files are owner-only\n");
    {
        ResponseCache c = make(1 << 20);
        c.Clear();
        const std::string u = "https://example.invalid/damaged";
        net.bodies[u] = "whole body";
        c.Get(u);
#if !defined(_WIN32)
        for (const auto& e : fs::directory_iterator(dir, ec)) {   // WriteFileAtomic: mode 0600
            const fs::perms p = fs::status(e.path(), ec).permissions();
            CHECK((p & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
        }
#endif
        for (const auto& e : fs::directory_iterator(dir, ec))
            if (e.path().extension() == ".body") std::ofstream(e.path(), std::ios::binary | std::ios::trunc) << "cut";
        clock += 1;
        const size_t before = net.sent.size();
        CachedAnswer a = c.Get(u);
        CHECK(!a.fromCache && a.body == "whole body" && net.sent.size() == before + 1 && net.sent.back().ro.ifNoneMatch.empty());
        CHECK(c.Remove(u) && c.Count() == 0);
    }

    fs::remove_all(dir, ec);
    std::printf("http_cache: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
