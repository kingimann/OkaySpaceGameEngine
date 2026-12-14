// The engine's HTTP/1.1 client logic (engine/include/okay/Platform/OwnHttp.hpp: okay::ownhttp) against the OkayScript
// port (okayscript/engine/platform/http.okay through http_c.okay, compiled with `okayscript build --emit obj` and linked
// here). URLs built from pieces (schemes in any case, hosts, IPv6 literals, user info, ports in and out of range,
// paths with dot segments, queries, fragments, bytes that are not allowed) and damaged; Location values resolved
// against them; header lines; requests built from any method, raw URL parts, headers (the client's own in any case,
// bad names and values) and bodies; responses (interim answers, status lines good and bad, headers with every framing
// and its conflicts, Content-Length, chunked with extensions and trailers, close-delimited, gzip and zlib bodies made by
// the engine's own DEFLATE writer and damaged, several answers on one connection) cut into random reads, with read
// errors, small limits, a sink that stops the transfer, and damage; cookie jars fed Set-Cookie values with every
// attribute; Content-Range values and Range headers; sensitive header names; the error names. Every answer: the same
// text. The cookie jar's clock: the C++ reads the steady clock and the port takes 0; a cookie lives at least one
// second, and a session here lasts microseconds, so none expires on either side. Our own code.
#include "c_abi.hpp"

#include "okay/Platform/OwnHttp.hpp"
#include "../../../engine/src/Core/ImageWrite.cpp"   // DeflateCpp: the bodies' compressed bytes

#include "compare_util.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_platform_http_parse_url(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_remove_dots(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_resolve(const uint8_t* b, uint64_t nb, const uint8_t* l, uint64_t nl, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_header_line(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_build(const uint8_t* m, uint64_t nm, const uint8_t* s, uint64_t ns, const uint8_t* h, uint64_t nh,
                                         int32_t port, const uint8_t* t, uint64_t nt, const uint8_t* hd, uint64_t nhd,
                                         const uint8_t* b, uint64_t nb, uint32_t flags, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_read(const uint8_t* bytes, uint64_t nbytes, const int64_t* lens, uint64_t nlens, const uint8_t* m,
                                        uint64_t nm, const uint64_t* limits, uint64_t nlimits, int32_t sinkMode, int64_t abortAt,
                                        uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_jar_new();
OKAY_C void okay_platform_http_jar_free(uint64_t h);
OKAY_C bool okay_platform_http_jar_store(uint64_t h, const uint8_t* u, uint64_t nu, const uint8_t* c, uint64_t nc, int64_t now);
OKAY_C uint64_t okay_platform_http_jar_header(uint64_t h, const uint8_t* u, uint64_t nu, int64_t now, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_jar_items(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_content_range(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_range_start(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_range_request(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C bool okay_platform_http_sensitive(const uint8_t* t, uint64_t n);
OKAY_C uint64_t okay_platform_http_err_name(int32_t code, uint8_t* out, uint64_t room);
}

namespace {

namespace oh = okay::ownhttp;

const std::string kUs = "\x1f";
const std::string kRs = "\x1e";

std::string UrlText(bool ok, const oh::Url& u, const std::string& why) {
    return std::string(ok ? "1" : "0") + kUs + u.scheme + kUs + u.host + kUs + std::to_string(u.port) + kUs + u.target + kUs + why +
           kUs + u.HostPort() + kUs + (u.IsV6() ? "1" : "0");
}
template <class F>
std::string Out(F f) {
    return RoomText(f);
}

std::string Pick(InputRandom& r, const std::vector<std::string>& v) { return PickFrom(r, v); }

const std::vector<std::string> kSchemes = {"http://", "https://", "HTTP://", "Https://", "ftp://", "//", "http:/", ""};
const std::vector<std::string> kHosts = {"example.com", "Ex-AMPLE.org", "[::1]", "[2001:db8::1]", "[::1", "[]", "[1.2.3.4]",
                                         "user@host", "1.2.3.4", "host_name", "", "a.b.c", "h\xc3\xa9", "x:y", "[fe80::1%25]"};
const std::vector<std::string> kPorts = {"", "", "", ":80", ":443", ":8080", ":0", ":65535", ":65536", ":abc", ":", ":123456",
                                         ":00080"};
const std::vector<std::string> kPaths = {"", "/", "/a/b/../c", "/./x", "/a/", "/..", "/a/./b/.", "?q=1", "#frag", "/p?x#y", "/%20",
                                         "/a b", "/\\x", "/\x7f", "/a//b", "/../../c/", "?", "/x?y=/../z"};

std::string UrlPieces(InputRandom& r) {
    // Half the time a scheme and host that read, so the rest of the URL is what decides.
    static const std::vector<std::string> kGood = {"http://", "https://", "HTTP://"};
    static const std::vector<std::string> kGoodHosts = {"example.com", "a.b", "[::1]", "Host-1.org", "1.2.3.4"};
    const bool good = r.Below(2) == 0;
    std::string u = good ? Pick(r, kGood) : Pick(r, kSchemes);
    u += good ? Pick(r, kGoodHosts) : Pick(r, kHosts);
    u += Pick(r, kPorts);
    const uint32_t n = r.Below(4);
    for (uint32_t i = 0; i < n; ++i) u += good && r.Below(2) ? std::string("/seg") : Pick(r, kPaths);
    if (r.Below(5) == 0) u = DamagedText(r, u, "/:?#[]@.%", 9, true);
    return u;
}

const std::vector<std::string> kLocs = {"../x", "./y", "/abs", "?q=2", "#f", "//other.org/x", "http://a.b/c", "https://s.t:8443/",
                                        "mailto:x", "a:b/c", " /sp ", "", "  ", "x/y/../z", "..", ".", "a?b#c", "//", "/\x01",
                                        "%2e%2e/x", "HTTPS://UP.COM", "x\\y", "\t/tab"};

// ---- requests
const std::vector<std::string> kMethods = {"GET", "POST", "PUT", "PATCH", "HEAD", "DELETE", "OPTIONS", "BAD METHOD", "",
                                           "ABCDEFGHIJKLMNOPQ", "ABCDEFGHIJKLMNOP", "get", "M\r\n"};
const std::vector<std::string> kHeaderNames = {"Accept", "X-Id", "User-Agent", "user-AGENT", "Host", "CONTENT-LENGTH",
                                               "Transfer-Encoding", "connection", "Accept-Encoding", "Expect", "Upgrade", "TE",
                                               "Proxy-Connection", "Trailer", "Bad Name", "", "X:Y", "Authorization", "Cookie",
                                               "Range", "range"};
const std::vector<std::string> kHeaderValues = {"1", "text/html", "a\r\nb", "tab\tok", "bytes=0-", "bytes=10-20", "bytes=-5",
                                                "bytes=5", "bytes=1-2,3-4", "bytes=-0", "bytes=9-3", "", "\x7f", "Bearer fake-token",
                                                " bytes=7-", "BYTES=12-", "bytes=1234567890123456789-", "bytes=0-1-2"};

std::string HeaderBlob(InputRandom& r, std::vector<oh::Header>& hs) {
    std::string blob;
    const uint32_t n = r.Below(5);
    for (uint32_t i = 0; i < n; ++i) {
        oh::Header h;
        h.name = Pick(r, kHeaderNames);
        h.value = Pick(r, kHeaderValues);
        if (r.Below(8) == 0) h.value = DamagedText(r, h.value, "-=,0 ", 5, false);
        for (char& c : h.value)
            if (c == 0x1e || c == 0x1f) c = '!';   // the blob's separators
        hs.push_back(h);
        blob += h.name + kUs + h.value + kRs;
    }
    return blob;
}

// ---- responses
std::string RandomBytes(InputRandom& r, uint32_t n) {
    std::string s(n, '\0');
    const bool text = r.Below(2) == 0;
    for (char& c : s) c = text ? char('a' + r.Below(26)) : char(r.Next() >> 56);
    return s;
}
std::string Hex(uint64_t v, bool upper) {
    char b[24];
    std::snprintf(b, sizeof b, upper ? "%llX" : "%llx", (unsigned long long)v);
    return b;
}
// A gzip member (RFC 1952) or zlib stream (RFC 1950) of `body`, written with the engine's DEFLATE writer.
std::string Compressed(const std::string& body, bool gzip) {
    const auto* p = reinterpret_cast<const uint8_t*>(body.data());
    const std::vector<uint8_t> d = okay::ImageWrite::DeflateCpp(p, body.size());
    std::string s;
    if (gzip) {
        s = std::string("\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\x03", 10);
        s.append(d.begin(), d.end());
        const uint32_t crc = okay::ImageWrite::Crc32Cpp(p, body.size());
        const uint32_t size = uint32_t(body.size());
        for (int k = 0; k < 4; ++k) s += char(crc >> (8 * k));
        for (int k = 0; k < 4; ++k) s += char(size >> (8 * k));
    } else {
        s = "\x78\x9c";
        s.append(d.begin(), d.end());
        const uint32_t a = okay::ImageWrite::Adler32Cpp(p, body.size());
        for (int k = 3; k >= 0; --k) s += char(a >> (8 * k));
    }
    return s;
}

const std::vector<std::string> kStatus = {"HTTP/1.1 200 OK", "HTTP/1.1 200 OK", "HTTP/1.0 200 OK", "HTTP/1.1 204 No Content",
                                          "HTTP/1.1 304 Not Modified", "HTTP/1.1 404 Not Found", "HTTP/1.1 206 Partial",
                                          "HTTP/1.1 301 Moved", "HTTP/1.1 200", "HTTP/1.1 200 ", "HTTP/2.0 200 OK",
                                          "HTTP/1.1 099 Low", "HTTP/1.1 2x0 Bad", "HTTP/1.1 200OK", "HTTP/1.1 500 \x01",
                                          "http/1.1 200 OK", "HTTP/1.1 101 Switching", "HTTP/1.1 999 Odd"};
const std::vector<std::string> kExtra = {"Server: test", "X-A:b", "X-B:   spaced   ", "Connection: close", "Connection: keep-alive",
                                         "Connection: Keep-Alive, CLOSE", "Set-Cookie: a=1", " folded", "NoColon",
                                         "Bad Name: x", "X-C: \x7f", "Content-Encoding: identity", "Content-Encoding: br",
                                         "Content-Encoding: compress", "Transfer-Encoding: gzip", "Content-Length: 5",
                                         "Content-Length: abc", "Content-Length: 99999999999999999999", "Location: /x",
                                         "Content-Type: multipart/byteranges"};

std::string ResponseWire(InputRandom& r, const std::string& method) {
    std::string w;
    if (r.Below(6) == 0) w += "HTTP/1.1 100 Continue\r\nX-I: 1\r\n\r\n";
    if (r.Below(30) == 0)
        for (int k = 0; k < 9; ++k) w += "HTTP/1.1 103 Early\r\n\r\n";
    std::string status = Pick(r, kStatus);
    if (r.Below(40) == 0) status = "HTTP/1.1 200 " + std::string(4080 + r.Below(20), 'r');   // around the 4096-byte line limit
    w += status + "\r\n";
    if (r.Below(10) == 0) w += "X-Long: " + std::string(r.Below(600), 'h') + "\r\n";   // around a small head limit
    const uint32_t bodyLen = r.Below(8) == 0 ? r.Below(40000) : r.Below(300);
    std::string body = RandomBytes(r, bodyLen);
    const uint32_t coding = r.Below(4);   // 0 none, 1 gzip, 2 x-gzip, 3 deflate
    std::string sent = body;
    if (coding) {
        sent = Compressed(body, coding != 3);
        w += coding == 1 ? "Content-Encoding: gzip\r\n" : coding == 2 ? "Content-Encoding: X-GZIP\r\n" : "Content-Encoding: deflate\r\n";
        if (r.Below(6) == 0 && !sent.empty()) sent = DamagedText(r, sent, "\x00\x01\xff", 3, true);
    }
    const uint32_t framing = r.Below(4);   // 0 length, 1 chunked, 2 until close, 3 length and chunked
    const uint32_t extras = r.Below(4);
    for (uint32_t i = 0; i < extras; ++i)
        if (r.Below(3) == 0) w += Pick(r, kExtra) + "\r\n";
    if (framing == 0 || framing == 3) {
        const uint64_t cl = r.Below(10) == 0 ? sent.size() + r.Below(3) : sent.size();
        w += (r.Below(2) ? "Content-Length: " : "content-length:") + std::to_string(cl) + "\r\n";
        if (r.Below(10) == 0) w += "Content-Length: " + std::to_string(cl + r.Below(2)) + "\r\n";
    }
    if (framing == 1 || framing == 3) w += r.Below(5) == 0 ? "Transfer-Encoding: gzip, chunked\r\n" : "Transfer-Encoding: Chunked\r\n";
    w += "\r\n";
    if (method == "HEAD" && r.Below(2)) return w;
    if (framing == 1 || framing == 3) {
        size_t at = 0;
        while (at < sent.size()) {
            const size_t n = std::min<size_t>(sent.size() - at, 1 + r.Below(r.Below(4) == 0 ? 20000 : 200));
            if (r.Below(12) == 0) w += std::string(r.Below(2) ? 17 - Hex(n, false).size() : 16 - Hex(n, false).size(), '0');
            w += Hex(n, r.Below(2) == 0);
            if (r.Below(6) == 0) w += ";ext=1";
            w += "\r\n" + sent.substr(at, n) + "\r\n";
            at += n;
        }
        w += r.Below(8) == 0 ? "00000" : "0";
        w += "\r\n";
        if (r.Below(5) == 0) w += "X-Trailer: t\r\n";
        if (r.Below(15) == 0) w += " bad\r\n";
        w += "\r\n";
    } else {
        w += sent;
    }
    return w;
}

struct ChunkStream : oh::Stream {
    std::vector<std::string> data;
    std::vector<int> err;   // < 0: data
    size_t next = 0, within = 0;
    long Read(void* buf, size_t n, oh::Err& e) override {
        while (next < data.size()) {
            if (err[next] >= 0) {
                e = oh::Err(err[next]);
                return -1;
            }
            const size_t take = std::min(n, data[next].size() - within);
            std::memcpy(buf, data[next].data() + within, take);
            within += take;
            if (within >= data[next].size()) {
                ++next;
                within = 0;
            }
            if (take) return long(take);
        }
        return 0;
    }
    bool Write(const void*, size_t, oh::Err&) override { return true; }
};

std::string ResponseText(const oh::Response& h) {
    std::string s = std::to_string(h.status) + kUs + std::to_string(h.minor) + kUs + h.reason + kUs;
    for (const oh::Header& x : h.headers) s += x.name + kUs + x.value + kRs;
    return s;
}

// The C++ side of okay_platform_http_read.
std::string ReadAll(ChunkStream& st, const std::string& method, const oh::Limits& lim, uint64_t responses, int sinkMode, long long abortAt) {
    oh::Reader rd(st);
    std::string s;
    for (uint64_t k = 0; k < responses; ++k) {
        oh::Response head;
        oh::Err e = oh::Err::None;
        std::string m;
        const bool ok = oh::ReadHead(rd, lim, head, e, &m);
        s += std::string(ok ? "H1" : "H0") + kUs + std::to_string(int(e)) + kUs + m + kUs + ResponseText(head);
        if (!ok) break;
        long long calls = 0;
        std::string data;
        oh::DataFn sink;
        if (sinkMode)
            sink = [&](const char* p, size_t n) {
                if (abortAt >= 0 && calls == abortAt) return false;
                ++calls;
                data.append(p, n);
                return true;
            };
        uint64_t total = 0;
        oh::Err e2 = oh::Err::None;
        std::string m2;
        const bool bodyOk = oh::ReadBody(rd, head, method, lim, sink, total, e2, &m2);
        s += std::string(bodyOk ? "|B1" : "|B0") + kUs + std::to_string(int(e2)) + kUs + m2 + kUs + std::to_string(total) + kUs +
             std::to_string(calls) + kUs + data + kUs + (bodyOk && oh::ConnectionReusable(head, method, lim, rd) ? "reuse" : "-") + kUs +
             std::to_string(rd.received) + "\n";
        if (!bodyOk) break;
    }
    return s;
}

// ---- cookies
const std::vector<std::string> kCookieUrls = {"http://a.com/", "https://a.com/x/y", "http://a.com/x/", "https://b.org:8443/p?q=/z",
                                              "http://A.COM/x/y/z", "https://a.com", "http://[::1]/d/e"};
const std::vector<std::string> kAttrs = {"; Path=/", "; path=/x", "; Path=x", "; Domain=a.com", "; domain=.A.COM", "; Domain=b.org",
                                         "; Domain=other.net", "; Secure", "; secure", "; Max-Age=0", "; Max-Age=-1",
                                         "; max-age=3600", "; Max-Age=abc", "; Max-Age=1234567890", "; Max-Age=", "; HttpOnly",
                                         "; Expires=Wed, 21 Oct 2015 07:28:00 GMT", ";", "; =x", "; Path=/x/y"};
std::string SetCookie(InputRandom& r) {
    static const std::vector<std::string> kNames = {"a", "b", "sid", "Bad Name", "", "c\x01", "x"};
    static const std::vector<std::string> kVals = {"1", "two", "\"q\"", " spaced ", "", "v=w", "\x7f"};
    std::string s = Pick(r, kNames);
    if (r.Below(10)) s += "=";
    s += Pick(r, kVals);
    const uint32_t n = r.Below(4);
    for (uint32_t i = 0; i < n; ++i) s += Pick(r, kAttrs);
    if (r.Below(8) == 0) s = DamagedText(r, s, ";= /", 4, true);
    if (r.Below(200) == 0) s += std::string(4100, 'z');
    return s;
}
std::string JarItems(const oh::CookieJar& j) {
    std::string s;
    for (const auto& c : j.Items())
        s += c.name + kUs + c.value + kUs + c.host + kUs + c.path + kUs + (c.secure ? "1" : "0") + kUs + (c.hasExpiry ? "1" : "0") + kRs;
    return s;
}

}  // namespace

int main() {
    InputRandom r(0x6874747000c0ffeeULL);
    // ---- URLs, dot segments, Location
    {
        int bad = 0, n = 0, ok = 0, resolved = 0;
        for (int i = 0; i < 60000; ++i, ++n) {
            const std::string t = UrlPieces(r);
            oh::Url u;
            std::string why;
            const bool good = oh::ParseUrl(t, u, &why);
            ok += good ? 1 : 0;
            if (!SameTextShown(UrlText(good, u, why), Out([&](uint8_t* o, uint64_t room) { return okay_platform_http_parse_url(CBytes(t), t.size(), o, room); }),
                               "url", i))
                ++bad;
            std::string loc = Pick(r, kLocs);
            if (r.Below(3) == 0) loc += Pick(r, kPaths);
            if (r.Below(6) == 0) loc = DamagedText(r, loc, "/.?#:", 5, true);
            oh::Url out;
            std::string why2;
            const bool good2 = oh::ResolveLocation(u, loc, out, &why2);
            resolved += good2 ? 1 : 0;
            const std::string base = good ? t : std::string();
            if (!SameTextShown(UrlText(good2, out, why2), Out([&](uint8_t* o, uint64_t room) {
                                   return okay_platform_http_resolve(CBytes(base), base.size(), CBytes(loc), loc.size(), o, room);
                               }),
                               "resolve", i))
                ++bad;
            std::string path = "/";
            const uint32_t segs = r.Below(8);
            for (uint32_t k = 0; k < segs; ++k) {
                static const std::vector<std::string> kSeg = {"a", "..", ".", "", "b.c", "...", "x/"};
                path += Pick(r, kSeg);
                if (r.Below(4)) path += "/";
            }
            if (!SameTextShown(oh::RemoveDotSegments(path), Out([&](uint8_t* o, uint64_t room) {
                                   return okay_platform_http_remove_dots(CBytes(path), path.size(), o, room);
                               }),
                               "dots", i))
                ++bad;
        }
        ReportCount("urls, locations and dot segments", n, bad);
        std::printf("urls read: %d, locations resolved: %d\n", ok, resolved);
    }
    // ---- header lines and requests
    {
        int bad = 0, n = 0, built = 0;
        for (int i = 0; i < 40000; ++i, ++n) {
            std::string line = Pick(r, kHeaderNames);
            if (r.Below(8)) line += ":";
            line += Pick(r, kHeaderValues);
            if (r.Below(4) == 0) line = DamagedText(r, line, ": \t\r", 4, true);
            oh::Header h;
            const bool good = oh::ParseHeaderLine(line, h);
            if (!SameTextShown(std::string(good ? "1" : "0") + kUs + h.name + kUs + h.value,
                               Out([&](uint8_t* o, uint64_t room) { return okay_platform_http_header_line(CBytes(line), line.size(), o, room); }),
                               "header line", i))
                ++bad;
            const std::string method = Pick(r, kMethods);
            oh::Url u;
            std::string why;
            const std::string ut = UrlPieces(r);
            oh::ParseUrl(ut, u, &why);
            if (r.Below(6) == 0) u.target = Pick(r, kPaths);
            if (r.Below(10) == 0) u.host.clear();
            std::vector<oh::Header> hs;
            const std::string blob = HeaderBlob(r, hs);
            const std::string body = r.Below(2) ? std::string() : RandomBytes(r, r.Below(40));
            const uint32_t flags = r.Below(16);
            std::string wire;
            oh::Err e = oh::Err(-1);
            std::string m;
            const bool good2 = oh::BuildRequest(method, u, hs, body, flags & 1, wire, e, &m, flags & 2, flags & 4, flags & 8);
            built += good2 ? 1 : 0;
            const std::string want = std::string(good2 ? "1" : "0") + kUs + std::to_string(int(e)) + kUs + m + kUs + wire;
            const std::string got = Out([&](uint8_t* o, uint64_t room) {
                return okay_platform_http_build(CBytes(method), method.size(), CBytes(u.scheme), u.scheme.size(), CBytes(u.host),
                                                u.host.size(), u.port, CBytes(u.target), u.target.size(), CBytes(blob), blob.size(),
                                                CBytes(body), body.size(), flags, o, room);
            });
            if (!SameTextShown(want, got, "build", i)) ++bad;
            // ranges and sensitive names on the same headers
            uint64_t start = 0;
            bool any = false;
            const bool rs = oh::RequestedRangeStart(hs, start, any);
            if (!SameTextShown(std::string(rs ? "1 " : "0 ") + (any ? "1 " : "0 ") + std::to_string(start),
                               Out([&](uint8_t* o, uint64_t room) { return okay_platform_http_range_start(CBytes(blob), blob.size(), o, room); }),
                               "range start", i))
                ++bad;
            const oh::RangeSpec spec = oh::ParseRangeRequest(hs);
            if (!SameTextShown(std::to_string(int(spec.kind)) + " " + std::to_string(spec.first) + " " + std::to_string(spec.last),
                               Out([&](uint8_t* o, uint64_t room) { return okay_platform_http_range_request(CBytes(blob), blob.size(), o, room); }),
                               "range request", i))
                ++bad;
            for (const oh::Header& x : hs)
                if (!SameIntShown(oh::SensitiveHeader(x.name), okay_platform_http_sensitive(CBytes(x.name), x.name.size()), "sensitive", i)) ++bad;
        }
        ReportCount("header lines, requests and ranges", n, bad);
        std::printf("requests built: %d\n", built);
    }
    // ---- responses
    {
        int bad = 0, n = 0, heads = 0, bodies = 0, reused = 0;
        for (int i = 0; i < 25000; ++i, ++n) {
            static const std::vector<std::string> kM = {"GET", "GET", "HEAD", "POST"};
            const std::string method = Pick(r, kM);
            const uint64_t responses = 1 + r.Below(3);
            std::string wire;
            for (uint64_t k = 0; k < responses; ++k) wire += ResponseWire(r, method);
            if (r.Below(8) == 0) wire = DamagedText(r, wire, "\r\n: 0", 5, true);
            if (r.Below(20) == 0) wire.resize(r.Below(uint32_t(wire.size() + 1)));
            ChunkStream st;
            std::vector<int64_t> lens;
            size_t at = 0;
            while (at < wire.size()) {
                const size_t take = std::min<size_t>(wire.size() - at, r.Below(5) == 0 ? r.Below(20000) : 1 + r.Below(300));
                st.data.push_back(wire.substr(at, take));
                st.err.push_back(-1);
                lens.push_back(int64_t(take));
                at += take;
                if (r.Below(200) == 0) {
                    const int code = int(r.Below(14));
                    st.data.push_back(std::string());
                    st.err.push_back(code);
                    lens.push_back(-1 - code);
                }
            }
            oh::Limits lim;
            if (r.Below(4) == 0) lim.maxHeaderBytes = 100 + r.Below(400);
            if (r.Below(6) == 0) lim.maxHeaders = r.Below(4);
            if (r.Below(4) == 0) lim.maxBodyBytes = r.Below(6000);
            lim.allowGzip = r.Below(3) != 0;
            if (r.Below(6) == 0) lim.maxEncodedBytes = r.Below(3000);
            const uint64_t limits[6] = {uint64_t(lim.maxHeaderBytes), uint64_t(lim.maxHeaders), lim.maxBodyBytes, lim.allowGzip ? 1u : 0u,
                                        lim.maxEncodedBytes, responses};
            const int sinkMode = r.Below(6) == 0 ? 0 : 1;
            const long long abortAt = r.Below(10) == 0 ? (long long)r.Below(4) : -1;
            const std::string want = ReadAll(st, method, lim, responses, sinkMode, abortAt);
            heads += int(std::count(want.begin(), want.end(), '\n'));
            bodies += int(want.find("|B1") != std::string::npos);
            reused += int(want.find("reuse") != std::string::npos);
            const std::string got = BufferText([&](char* o, uint64_t room) {
                return okay_platform_http_read(CBytes(wire), wire.size(), lens.data(), lens.size(), CBytes(method), method.size(),
                                               limits, 6, sinkMode, abortAt, reinterpret_cast<uint8_t*>(o), room);
            });
            if (!SameTextShown(want, got, "response", i)) ++bad;
        }
        ReportCount("responses", n, bad);
        std::printf("answers read whole: %d, connections with a body read: %d, reusable: %d\n", heads, bodies, reused);
    }
    // ---- cookies
    {
        int bad = 0, n = 0, stored = 0;
        for (int sess = 0; sess < 4000; ++sess) {
            oh::CookieJar jar;
            const uint64_t h = okay_platform_http_jar_new();
            for (int step = 0; step < 20; ++step, ++n) {
                const std::string url = Pick(r, kCookieUrls);
                oh::Url u;
                std::string why;
                oh::ParseUrl(url, u, &why);
                if (r.Below(3) != 0) {
                    const std::string c = SetCookie(r);
                    const bool a = jar.Store(u, c);
                    stored += a ? 1 : 0;
                    if (!SameIntShown(a, okay_platform_http_jar_store(h, CBytes(url), url.size(), CBytes(c), c.size(), 0), "store", n)) ++bad;
                } else {
                    if (!SameTextShown(jar.HeaderFor(u), Out([&](uint8_t* o, uint64_t room) {
                                           return okay_platform_http_jar_header(h, CBytes(url), url.size(), 0, o, room);
                                       }),
                                       "cookie header", n))
                        ++bad;
                }
                if (!SameTextShown(JarItems(jar), Out([&](uint8_t* o, uint64_t room) { return okay_platform_http_jar_items(h, o, room); }),
                                   "jar", n))
                    ++bad;
            }
            okay_platform_http_jar_free(h);
        }
        ReportCount("cookie jar steps", n, bad);
        std::printf("cookies stored: %d\n", stored);
    }
    // ---- Content-Range, error names
    {
        int bad = 0, n = 0;
        static const std::vector<std::string> kCr = {"bytes 0-9/10", "bytes 5-9/*", " BYTES  1-2/3 ", "bytes 9-5/10", "bytes 0-10/10",
                                                     "bytes 0-9", "bytes -9/10", "bytes 1-2/x", "items 1-2/3", "bytes 0-0/1",
                                                     "bytes 1234567890123456789-1/2", "bytes 1-2/3/4", "bytes 2/1-3"};
        for (int i = 0; i < 50000; ++i, ++n) {
            std::string t = Pick(r, kCr);
            if (r.Below(3) == 0) t = DamagedText(r, t, "0123456789-/* ", 14, true);
            uint64_t a = 0, b = 0, tot = 0;
            const bool ok = oh::ParseContentRange(t, a, b, tot);
            if (!SameTextShown(std::string(ok ? "1 " : "0 ") + std::to_string(a) + " " + std::to_string(b) + " " + std::to_string(tot),
                               Out([&](uint8_t* o, uint64_t room) { return okay_platform_http_content_range(CBytes(t), t.size(), o, room); }),
                               "content range", i))
                ++bad;
        }
        for (int c = -2; c < 16; ++c, ++n)
            if (!SameTextShown(oh::ErrName(oh::Err(c)), Out([&](uint8_t* o, uint64_t room) { return okay_platform_http_err_name(c, o, room); }),
                               "err name", c))
                ++bad;
        ReportCount("content ranges and error names", n, bad);
    }
    if (TimingWanted()) {
        std::string wire = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nServer: x\r\nTransfer-Encoding: chunked\r\n\r\n";
        for (int k = 0; k < 64; ++k) wire += "400\r\n" + std::string(1024, 'q') + "\r\n";
        wire += "0\r\n\r\n";
        std::vector<int64_t> lens;
        for (size_t at = 0; at < wire.size(); at += 1460) lens.push_back(int64_t(std::min<size_t>(1460, wire.size() - at)));
        const uint64_t limits[6] = {65536, 100, 1 << 26, 0, 1 << 26, 1};
        std::vector<uint8_t> room(1 << 18);
        const double c = BestSeconds([&] {
            for (int k = 0; k < 50; ++k) {
                ChunkStream st;
                for (size_t at = 0; at < wire.size(); at += 1460) {
                    st.data.push_back(wire.substr(at, 1460));
                    st.err.push_back(-1);
                }
                oh::Limits lim;
                (void)ReadAll(st, "GET", lim, 1, 1, -1);
            }
        });
        const double o = BestSeconds([&] {
            for (int k = 0; k < 50; ++k)
                okay_platform_http_read(CBytes(wire), wire.size(), lens.data(), lens.size(), CBytes(std::string("GET")), 3, limits, 6, 1, -1,
                                        room.data(), room.size());
        });
        TimingLine("http response", c, o, 50.0 * double(wire.size()), "byte");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
