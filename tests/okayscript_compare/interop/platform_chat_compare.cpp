// Chat delivery, the text filter and the HTTP answer cache (engine/include/okay/Platform/ChatDelivery.hpp,
// TextFilter.hpp, HttpCache.hpp) against the OkayScript port (okayscript/engine/platform/chat_delivery.okay,
// text_filter.okay, http_cache.okay through chat_delivery_c.okay, text_filter_c.okay and http_cache_c.okay, compiled with
// `okayscript build --emit obj` and linked here). Inputs: client ids good and damaged; call answers of every kind; queue
// files written and damaged (tabs, escapes, numbers past a long, zero bytes); history pages; unread rows; messages with
// links, pictures and files; links of every scheme with user info, ports, IPv6, punycode, zero bytes; texts made of the
// list's words, their look-alikes, endings, spaced letters and everyday words that contain them; the player's own word
// lists; cache records and Cache-Control heads written and damaged; and cache sessions: the C++ ResponseCache on a
// folder of files with a scripted network and clock, the port on a list with the same answers, compared after every
// step (the answer, what was asked, and every stored record). Every answer: the same fields, byte for byte. Our own code.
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
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// ResponseCache::Key and the filter's lists are private; the test reads them in place.
#define private public
#include "okay/Platform/ChatDelivery.hpp"
#include "okay/Platform/HttpCache.hpp"
#include "okay/Platform/TextFilter.hpp"
#undef private

#include "compare_util.hpp"

extern "C" {
OKAY_C uint64_t okay_platform_chat_call(int32_t op, const uint8_t* in, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_text_filter_new();
OKAY_C void okay_platform_text_filter_free(uint64_t h);
OKAY_C uint64_t okay_platform_text_filter_call(uint64_t h, int32_t op, const uint8_t* in, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_platform_http_cache_new(uint64_t maxBytes, int32_t defaultMaxAgeSec);
OKAY_C void okay_platform_http_cache_free(uint64_t h);
OKAY_C uint64_t okay_platform_http_cache_call(uint64_t h, int32_t op, const uint8_t* in, uint64_t n, uint8_t* out, uint64_t room);
}

namespace {

namespace ch = okay::chat;
namespace tf = okay::textfilter;
namespace fs = std::filesystem;

std::string P(const std::string& s) { return std::to_string(s.size()) + ":" + s; }
std::string PI(long long v) { return P(std::to_string(v)); }
std::string PU(unsigned long long v) { return P(std::to_string(v)); }
std::string PB(bool b) { return P(b ? "1" : "0"); }
std::string PL(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += P(x);
    return P(s);
}
std::string Chat(int op, const std::string& in) {
    return RoomText([&](uint8_t* o, uint64_t room) { return okay_platform_chat_call(op, CBytes(in), in.size(), o, room); });
}
std::string Filter(uint64_t h, int op, const std::string& in) {
    std::string b(65536, '\0');   // answered within the first room (op 7 changes the filter)
    const uint64_t n = okay_platform_text_filter_call(h, op, CBytes(in), in.size(), reinterpret_cast<uint8_t*>(&b[0]), b.size());
    b.resize(n < b.size() ? n : b.size());
    return b;
}
std::string Cache(uint64_t h, int op, const std::string& in) {
    std::string b(1 << 20, '\0');   // answered within the first room (Get changes the cache)
    const uint64_t n = okay_platform_http_cache_call(h, op, CBytes(in), in.size(), reinterpret_cast<uint8_t*>(&b[0]), b.size());
    b.resize(n < b.size() ? n : b.size());
    return b;
}

int g_n = 0, g_bad = 0;
bool Check(const std::string& want, const std::string& got, const char* what) {
    ++g_n;
    if (SameTextShown(want, got, what, g_n)) return true;
    ++g_bad;
    return false;
}
void Report(const char* name) {
    ReportCount(name, g_n, g_bad);
    g_n = g_bad = 0;
}

std::string Uuid(InputRandom& r) {
    static const char* hex = "0123456789abcdefABCDEF";
    std::string s;
    for (int i = 0; i < 36; ++i) s += (i == 8 || i == 13 || i == 18 || i == 23) ? '-' : hex[r.Below(r.Below(5) == 0 ? 22 : 16)];
    if (r.Below(6) == 0) s = DamagedText(r, s, "-g0", 3, false);
    return s;
}
std::string Piece(InputRandom& r) {
    static const char* const kPieces[] = {"hello", " ", "\t", "\n", "\r", "\\", "\\t", "\\n", "\\x", "12", "-7", "\xc3\xa9", "\xe2\x82\xac",
                                          "\xf0\x9f\x8e\xae", "\xff", "okay_rule:rate_limited", "okay_rule:dm_nobody", "#", "a"};
    return kPieces[r.Below(sizeof(kPieces) / sizeof(kPieces[0]))];
}
std::string Text(InputRandom& r) {
    std::string s;
    const uint32_t n = r.Below(7);
    for (uint32_t i = 0; i < n; ++i) s += Piece(r);
    if (r.Below(4) == 0) s += char(r.Next() >> 56);
    return s;
}
std::string NumText(InputRandom& r) {
    static const char* const kNums[] = {"0", "12", "-3", " 5", "5 ", "+7", "", "x", "9223372036854775807", "9223372036854775808",
                                        "-9223372036854775809", "2147483648", "1e3", "007", "-", "12\x00" "34"};
    const uint32_t k = r.Below(16);
    if (k == 15) return std::string("12\0" "34", 5);
    return kNums[k];
}

ch::QueuedMessage Queued(InputRandom& r, long now) {
    ch::QueuedMessage m;
    m.clientId = Uuid(r);
    m.toUid = r.Below(3) ? "" : Uuid(r);
    m.toGroup = r.Below(3) ? 0 : long(r.Below(50)) - 5;
    m.toChannel = r.Below(3) ? 0 : long(r.Below(50)) - 5;
    m.body = r.Below(8) == 0 ? "" : Text(r);
    m.replyTo = r.Below(3) ? 0 : long(r.Below(900));
    m.created = r.Below(5) == 0 ? 0 : now - long(r.Below(1300000));
    m.attempts = int(r.Below(9));
    return m;
}
std::string QueueOut(const std::vector<ch::QueuedMessage>& q) {
    std::string all;
    for (const auto& m : q)
        all += P(P(m.clientId) + P(m.toUid) + PI(m.toGroup) + PI(m.toChannel) + P(m.body) + PI(m.replyTo) + PI(m.created) + PI(m.attempts));
    return P(all);
}

struct LogRow { long id = 0; std::string text; };

std::string Link(InputRandom& r) {
    static const char* const kStarts[] = {"https://", "http://", "HTTPS://", "okay://join?game=A", "javascript:", "file:///", "ftp://",
                                          " https://", "\thttp://", "data:", "", "//"};
    static const char* const kHosts[] = {"example.com", "bank.com@evil.example", "xn--80ak6aa92e.com", "a.xn--p1ai", "[::1]", "[::1",
                                         "Host.COM:8080", "user:pw@h.io:1", "", "@", "h", "a b", "x\"y", "x\x00y"};
    static const char* const kPaths[] = {"", "/", "/a/b.png", "/p.JPG?x=1", "?q=1", "#f", "/x.webp", "/y.jpeg?", "/%20", "/(a)",
                                         "/<b>", "/a.gif#x", " \n", "\r\n", "/{x}"};
    std::string s = kStarts[r.Below(12)];
    const uint32_t hk = r.Below(14);
    if (hk == 13) s += std::string("x\0y", 3);
    else s += kHosts[hk];
    s += kPaths[r.Below(15)];
    if (r.Below(20) == 0) s += std::string(4100, 'a');
    if (r.Below(5) == 0) s = DamagedText(r, s, "/@:[]%.\n ", 9, true);
    return s;
}

// A text for the filter: the list's words and look-alikes, endings, spaced letters, everyday words that hold them.
std::string FilterText(InputRandom& r) {
    static const char* const kWords[] = {"fuck", "FuUuCK", "f u c k", "f.u.c.k", "fvck", "ph0rn", "p0rn", "porns", "porning", "raping",
                                         "rapes", "raped", "rapist", "Scunthorpe", "cockpit", "raccoon", "analysis", "anal", "c0ck",
                                         "d1ck", "dicks", "dickens", "sluttt", "wh0re", "whores", "b00bs", "t1ts", "cum", "cumulus",
                                         "hentai", "n1gg3r", "niggers", "faggot", "fag", "fags", "fagging", "retarded", "spic", "spice",
                                         "kike", "chinks", "coon", "c00n", "dyke", "paki", "pakistan", "gook", "beaners", "towelheads",
                                         "wetback", "blowjob", "handjobs", "dildos", "tranny", "cunt", "pussy", "puss", "kitten", "hello",
                                         "a b c", "x", "!", "|", "1", "$", "@", "+", "\xc3\xa9t\xc3\xa9", "\xd0\xbf\xd1\x80\xd0\xb8",
                                         "shit", "bad", "fooer", "foos", "fooing", "mydirtyword", "w o r d", "xe", "xed", "xer", "xes", "xing",
                                         "xers", "ss"};
    static const char* const kSeps[] = {" ", ", ", ".", "\n", "-", "_", "", "  ", "?!"};
    std::string s;
    const uint32_t n = r.Below(6);
    for (uint32_t i = 0; i < n; ++i) {
        s += kWords[r.Below(sizeof(kWords) / sizeof(kWords[0]))];
        s += kSeps[r.Below(9)];
    }
    if (r.Below(4) == 0) s = DamagedText(r, s, "aeiou1!| .", 10, true);
    return s;
}

// The scripted network of a cache session.
struct Net {
    okay::http::ExResult answer;
    bool fetched = false;
    std::string ifNoneMatch, ifModifiedSince;
};
std::string Head(InputRandom& r) {
    static const char* const kLines[] = {"HTTP/1.1 200 OK", "Cache-Control: max-age=30", "cache-control: no-store",
                                         "Cache-Control: no-cache, max-age=5", "CACHE-CONTROL : max-age=\"10\"", "Cache-Control:max-age=0",
                                         "Cache-Control: private, max-age=99999999999", "Cache-Control: max-age=-1",
                                         "Cache-Control: max-age=12x", "Cache-Control: , ,max-age=7 ,", "Cache-Control\t: No-Cache",
                                         "X-Cache-Control: no-store", "Cache-Control: max-age=2147483648", "ETag: \"x\"", "Cache-Control",
                                         "Cache-Control: max-age=00000000003", "Cache-Control: max-age=\"\"", "Cache-Control: max-age=\""};
    std::string s;
    const uint32_t n = r.Below(4);
    for (uint32_t i = 0; i < n; ++i) {
        s += kLines[r.Below(sizeof(kLines) / sizeof(kLines[0]))];
        s += r.Below(3) ? "\r\n" : "\n";
    }
    if (r.Below(5) == 0) s = DamagedText(r, s, ":,=-\r\n \"", 8, true);
    return s;
}
std::string MetaText(InputRandom& r) {
    okay::http::cache_detail::Entry e;
    e.url = r.Below(5) ? "https://x/a?b=1" : Text(r);
    e.etag = r.Below(2) ? "\"v1\"" : "";
    e.lastModified = r.Below(2) ? "Tue, 08 Dec 2026 01:02:03 GMT" : "";
    e.stored = long(r.Below(100000));
    e.used = long(r.Below(100000));
    e.seq = long(r.Below(1000));
    e.maxAge = int(r.Below(100000));
    e.size = r.Below(70000);
    std::string s = okay::http::cache_detail::WriteMeta(e);
    if (r.Below(3) == 0) {
        static const char* const kLines[] = {"stored=", "used=-5", "seq=9223372036854775808", "max-age=99999999999", "max-age=-3",
                                             "size=-1", "size=12x", "url", "=x", "etag=a=b", "max-age= 7", "seq=+4", "url=", "\n\n"};
        s += kLines[r.Below(14)];
        s += "\n";
    }
    if (r.Below(3) == 0) s = DamagedText(r, s, "=\n0123456789-", 13, true);
    return s;
}

}  // namespace

int main() {
    InputRandom r(0xc4a7de11eeULL);
    const long now = 1765000000L;

    // ---- client ids, retries, the queue file
    for (int i = 0; i < 40000; ++i) {
        const std::string id = r.Below(4) == 0 ? Text(r) : Uuid(r);
        Check(PB(ch::IsClientId(id)), Chat(1, P(id)), "IsClientId");
        okay::account::ApiResponse a;
        a.ok = r.Below(5) == 0;
        a.reached = r.Below(4) != 0;
        static const long kSt[] = {0, 200, 400, 401, 404, 408, 425, 429, 500, 503, 302};
        a.status = kSt[r.Below(11)];
        a.body = Text(r);
        Check(PB(ch::IsRetryable(a)), Chat(2, PB(a.ok) + PB(a.reached) + PI(a.status) + P(a.body)), "IsRetryable");
        const int at = int(r.Below(40)) - 5;
        Check(PI(ch::RetryDelaySeconds(at)), Chat(3, PI(at)), "RetryDelaySeconds");
        const std::string t = Text(r);
        Check(P(ch::detail::Esc(t)), Chat(4, P(t)), "Esc");
        Check(P(ch::detail::Unesc(t)), Chat(5, P(t)), "Unesc");
        const std::string nt = NumText(r);
        Check(PI(ch::detail::ToLong(nt)), Chat(6, P(nt)), "ToLong");
        const long created = r.Below(4) == 0 ? 0 : now - long(r.Below(1300000));
        ch::QueuedMessage m;
        m.created = created;
        Check(PB(ch::ShouldGiveUp(m, now)), Chat(10, PI(created) + PI(now)), "ShouldGiveUp");
    }
    long decoded = 0;
    for (int i = 0; i < 15000; ++i) {
        std::vector<ch::QueuedMessage> q;
        const uint32_t n = r.Below(7);
        for (uint32_t k = 0; k < n; ++k) {
            if (!q.empty() && r.Below(5) == 0) q.push_back(q[r.Below(uint32_t(q.size()))]);
            else q.push_back(Queued(r, now));
        }
        const std::string qin = QueueOut(q);
        const std::string text = ch::EncodeQueue(q);
        Check(P(text), Chat(7, qin), "EncodeQueue");
        std::string damaged = text;
        if (r.Below(2) == 0) damaged = DamagedText(r, text, "\t\n\\0-9", 6, true);
        if (r.Below(10) == 0) {   // one draw per statement
            damaged = "okaychatq1\n" + Uuid(r);
            damaged += "\t\t" + NumText(r);
            damaged += "\t0\t0\t0\t" + NumText(r);
            damaged += "\tbody\n";
        }
        const std::vector<ch::QueuedMessage> back = ch::DecodeQueue(damaged);
        decoded += long(back.size());
        Check(QueueOut(back), Chat(8, P(damaged)), "DecodeQueue");
        Check(QueueOut(ch::ResumeQueue(q, now)), Chat(9, qin + PI(now)), "ResumeQueue");
    }
    Report("client ids, retries, queue files");
    std::printf("queued messages read back: %ld\n", decoded);

    // ---- history, scroll, unread counts
    for (int i = 0; i < 15000; ++i) {
        std::vector<LogRow> log, inc;
        std::string lin, iin;
        for (uint32_t k = 0, n = r.Below(8); k < n; ++k) {
            LogRow row;
            row.id = long(r.Below(20)) - 3;
            row.text = Text(r);
            log.push_back(row);
            lin += P(PI(row.id) + P(row.text));
        }
        for (uint32_t k = 0, n = r.Below(8); k < n; ++k) {
            LogRow row;
            row.id = long(r.Below(20)) - 3;
            row.text = Text(r);
            inc.push_back(row);
            iin += P(PI(row.id) + P(row.text));
        }
        ch::MergeById(log, inc);
        std::string want;
        for (const auto& row : log) want += P(PI(row.id) + P(row.text));
        Check(P(want) + PI(ch::OldestId(log)), Chat(11, P(lin) + P(iin)), "MergeById");
        const float a = RandIn(r, -500.0f, 3000.0f), b = RandIn(r, -10.0f, 3000.0f), c = RandIn(r, -10.0f, 4000.0f);
        uint32_t ba = 0, bb = 0, bc = 0;
        std::memcpy(&ba, &a, 4);
        std::memcpy(&bb, &b, 4);
        std::memcpy(&bc, &c, 4);
        const float k = ch::KeepScrollAfterPrepend(a, b, c);
        uint32_t bk = 0;
        std::memcpy(&bk, &k, 4);
        Check(PU(bk), Chat(12, PU(ba) + PU(bb) + PU(bc)), "KeepScrollAfterPrepend");
        static const char* const kPeople[] = {"me", "u1", "u2", "u3", ""};
        std::vector<ch::UnreadRow> rows;
        std::string rin;
        for (uint32_t j = 0, n = r.Below(12); j < n; ++j) {
            ch::UnreadRow u;
            u.id = long(r.Below(50));
            u.sender = kPeople[r.Below(5)];
            u.recipient = kPeople[r.Below(5)];
            rows.push_back(u);
            rin += P(PI(u.id) + P(u.sender) + P(u.recipient));
        }
        std::map<std::string, long> seen;
        for (uint32_t j = 0, n = r.Below(4); j < n; ++j) {
            const std::string who = kPeople[r.Below(5)];
            seen[who] = long(r.Below(50));
        }
        std::string sin;
        for (const auto& kv : seen) sin += P(P(kv.first) + PI(kv.second));
        std::set<std::string> blocked;
        if (r.Below(3) == 0) blocked.insert(kPeople[1 + r.Below(3)]);
        const std::vector<std::string> bl(blocked.begin(), blocked.end());
        const ch::UnreadSummary u = ch::CountUnread(rows, "me", seen, blocked);
        std::string per;
        for (const auto& kv : u.perPeer) per += P(P(kv.first) + PI(kv.second));
        Check(P(per) + PI(u.total) + PI(u.conversations), Chat(13, P(rin) + P("me") + P(sin) + PL(bl)), "CountUnread");
        const long floor = long(r.Below(40)) - 5;
        std::string sw;
        for (const auto& kv : ch::SeenWithFloor(seen, rows, floor)) sw += P(P(kv.first) + PI(kv.second));
        Check(P(sw), Chat(14, P(sin) + P(rin) + PI(floor)), "SeenWithFloor");
    }
    Report("history, scroll, unread counts");

    // ---- messages with pictures, files and links
    long webLinks = 0;
    for (int i = 0; i < 40000; ++i) {
        std::string body;
        for (uint32_t k = 0, n = r.Below(4); k < n; ++k) {
            body += r.Below(2) ? Link(r) : Text(r);
            body += r.Below(2) ? " " : "\n";
        }
        Check(P(ch::FirstImageUrl(body)), Chat(15, P(body)), "FirstImageUrl");
        std::string fm;
        switch (r.Below(4)) {
        case 0: fm = "[File] " + Text(r); fm += " (" + Text(r); fm += ") " + Link(r); break;
        case 1: fm = "[File] report.pdf (12.0 KB) https://x/report.pdf"; break;
        case 2: fm = DamagedText(r, "[File] a (b) http://c", "( )[]", 5, true); break;
        default: fm = Text(r);
        }
        ch::FileMessage f;
        f.name = f.size = f.url = "?";
        const bool ok = ch::ParseFileMessage(fm, f);
        Check(PB(ok) + P(f.name) + P(f.size) + P(f.url), Chat(16, P(fm)), "ParseFileMessage");
        const int bn = int(r.Below(130)) - 5;
        Check(P(ch::BadgeText(bn)), Chat(17, PI(bn)), "BadgeText");
        const std::string url = Link(r);
        Check(P(ch::LinkHost(url)), Chat(18, P(url)), "LinkHost");
        const ch::LinkKind kind = ch::ClassifyLink(url);
        webLinks += kind == ch::LinkKind::Web;
        Check(PI(int(kind)), Chat(19, P(url)), "ClassifyLink");
        Check(PB(ch::LooksDeceptive(url)), Chat(20, P(url)), "LooksDeceptive");
        Check(P(ch::ConfirmText(url)), Chat(21, P(url)), "ConfirmText");
        const ch::LinkClick click = ch::ClickLink(url);
        Check(PI(int(click.action)) + P(click.url) + P(click.text), Chat(22, P(url)), "ClickLink");
        std::string out = r.Below(5) == 0 ? std::string(" \t\r\n") : Text(r);
        if (r.Below(20) == 0) out = std::string(3990 + r.Below(20), 'a') + "\xc3\xa9\xe2\x82";
        std::vector<long> sends;
        std::vector<std::string> sendText;
        for (uint32_t k = 0, n = r.Below(3) == 0 ? 25 + r.Below(10) : r.Below(5); k < n; ++k) {
            sends.push_back(now - long(r.Below(90)));
            sendText.push_back(std::to_string(sends.back()));
        }
        Check(P(ch::CheckOutgoing(out, sends, now)), Chat(23, P(out) + PL(sendText) + PI(now)), "CheckOutgoing");
    }
    Report("pictures, files, links, limits");
    std::printf("web links: %ld\n", webLinks);

    // ---- the text filter
    long refused = 0;
    for (int sess = 0; sess < 2000; ++sess) {
        tf::Filter f;
        const uint64_t h = okay_platform_text_filter_new();
        for (int step = 0; step < 20; ++step) {
            switch (r.Below(10)) {
            case 0: {
                std::string w = r.Below(2) ? FilterText(r) : std::string("mydirtyword");
                if (r.Below(4) == 0) w = "xe";   // a two-letter word: the endings rule's shortest stem
                Check(PB(f.AddWord(w)), Filter(h, 1, P(w)), "AddWord");
                break;
            }
            case 1: {
                const std::string w = r.Below(2) ? FilterText(r) : std::string("MyDirtyWord");
                Check(PB(f.RemoveWord(w)), Filter(h, 2, P(w)), "RemoveWord");
                break;
            }
            case 2: {
                std::string list;
                for (uint32_t k = 0, n = r.Below(5); k < n; ++k) {
                    if (r.Below(3) == 0) {
                        list += "# note\n";
                    } else {
                        list += FilterText(r);   // one draw per statement
                        if (r.Below(4) == 0) list += "#x";
                    }
                    list += r.Below(4) == 0 ? "\r\n" : "\n";
                }
                if (r.Below(2)) list += "lastword";
                const fs::path p = fs::temp_directory_path() / ("okay_textfilter_cmp_" + std::to_string(sess) + ".txt");
                { std::ofstream o(p, std::ios::binary); o << list; }
                f.LoadUserList(p.string());
                fs::remove(p);
                Filter(h, 7, P(list));
                Check(PL(f.UserWords()), Filter(h, 3, ""), "LoadUserList");
                break;
            }
            case 3: {
                const fs::path p = fs::temp_directory_path() / ("okay_textfilter_save_" + std::to_string(sess) + ".txt");
                f.SaveUserList(p.string());
                std::ifstream in(p, std::ios::binary);
                const std::string saved((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                in.close();
                fs::remove(p);
                Check(P(saved), Filter(h, 8, ""), "SaveUserList");
                break;
            }
            default: {
                const std::string t = FilterText(r);
                const tf::Verdict v = f.Check(t);
                refused += !v.allowed;
                Check(PB(v.allowed) + P(v.term), Filter(h, 4, P(t)), "Check");
                Check(PL(tf::Words(t)), Filter(h, 5, P(t)), "Words");
                Check(P(tf::detail::FoldWord(t)), Filter(h, 6, P(t)), "FoldWord");
            }
            }
        }
        okay_platform_text_filter_free(h);
    }
    Report("text filter");
    std::printf("texts refused: %ld\n", refused);

    // ---- the HTTP cache: records, Cache-Control, sessions
    for (int i = 0; i < 30000; ++i) {
        const std::string mt = MetaText(r);
        okay::http::cache_detail::Entry e;
        const bool any = okay::http::cache_detail::ParseMeta(mt, e);
        Check(PB(any) + P(okay::http::cache_detail::WriteMeta(e)), Cache(0, 11, P(mt)), "ParseMeta");
        Check(P(okay::http::cache_detail::WriteMeta(e)),
              Cache(0, 10, P(e.url) + P(e.etag) + P(e.lastModified) + PI(e.stored) + PI(e.used) + PI(e.seq) + PI(e.maxAge) + PU(e.size)),
              "WriteMeta");
        const std::string head = Head(r);
        bool ns = false, nc = false;
        int ma = 0;
        okay::http::cache_detail::ReadCacheControl(head, ns, nc, ma);
        Check(PB(ns) + PB(nc) + PI(ma), Cache(0, 12, P(head)), "ReadCacheControl");
    }
    const fs::path dir = fs::temp_directory_path() /
                         ("okay_http_cache_cmp_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count() % 1000000007));
    long fresh = 0, revalidated = 0, stale = 0, stored = 0;
    for (int sess = 0; sess < 600; ++sess) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        long clock = 1000 + long(r.Below(100000));
        Net net;
        okay::http::CacheOptions opt;
        opt.dir = dir;
        opt.maxBytes = r.Below(2) == 0 ? 24 + r.Below(120) : 4096;   // small: entries are dropped often
        opt.defaultMaxAgeSec = int(r.Below(120));
        opt.now = [&clock] { return (long long)clock; };
        okay::http::ResponseCache cache(opt, [&net](const std::string&, const std::vector<std::string>&, const okay::http::RequestOptions& ro) {
            net.fetched = true;
            net.ifNoneMatch = ro.ifNoneMatch;
            net.ifModifiedSince = ro.ifModifiedSince;
            return net.answer;
        });
        const uint64_t h = okay_platform_http_cache_new(opt.maxBytes, opt.defaultMaxAgeSec);
        static const char* const kUrls[] = {"https://x/a", "https://x/b", "https://x/c?q=1", "https://y/", "https://x/a#\r\n"};
        for (int step = 0; step < 25; ++step) {
            if (r.Below(2) != 0) clock += long(r.Below(5) == 0 ? r.Below(400) : r.Below(20));   // else the same second (ties in age)
            const std::string url = kUrls[r.Below(5)];
            std::vector<std::string> headers;
            if (r.Below(3) == 0) headers.push_back("Authorization: Bearer u" + std::to_string(r.Below(2)));
            const std::string key = okay::http::ResponseCache::Key(url, headers);
            if (r.Below(12) == 0) {
                const bool gone = cache.Remove(url, headers);
                Check(PB(gone), Cache(h, 2, P(key)), "Remove");
            } else if (r.Below(40) == 0) {
                cache.Clear();
                Cache(h, 3, "");
            } else {
                okay::http::ExResult a;
                a.reached = r.Below(6) != 0;
                static const long kSt[] = {200, 200, 200, 304, 304, 404, 500, 206};
                a.status = a.reached ? kSt[r.Below(8)] : 0;
                a.rawHead = Head(r);
                a.etag = r.Below(2) ? "\"e" + std::to_string(r.Below(3)) + "\"" : "";
                a.lastModified = r.Below(2) ? "Tue, 08 Dec 2026 0" + std::to_string(r.Below(9)) + ":00:00 GMT" : "";
                a.body = r.Below(4) == 0 ? std::string(10 + r.Below(120), 'b') : "body " + std::to_string(r.Below(1000));
                a.error = a.reached || r.Below(2) ? "" : "connect: refused";
                net.answer = a;
                net.fetched = false;
                net.ifNoneMatch.clear();
                net.ifModifiedSince.clear();
                const int maxAge = r.Below(4) == 0 ? int(r.Below(60)) : -1;
                const okay::http::CachedAnswer got = cache.Get(url, headers, maxAge);
                fresh += got.fromCache && !got.revalidated && !got.stale;
                revalidated += got.revalidated;
                stale += got.stale;
                stored += got.reached && !got.fromCache && got.status == 200;
                const std::string want = PB(got.reached) + PB(got.ok) + PI(got.status) + P(got.body) + PB(got.fromCache) + PB(got.revalidated) +
                                         PB(got.stale) + P(got.error) + PB(net.fetched) + P(net.ifNoneMatch) + P(net.ifModifiedSince);
                Check(want, Cache(h, 1, P(key) + P(url) + PI(maxAge) + PI(clock) + PB(a.reached) + PI(a.status) + P(a.rawHead) + P(a.etag) +
                                            P(a.lastModified) + P(a.body) + P(a.error)),
                      "Get");
            }
            // every stored record, by key
            std::vector<std::string> keys;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                if (it->path().extension() == ".meta") keys.push_back(it->path().stem().string());
            std::sort(keys.begin(), keys.end());
            std::string all;
            for (const auto& k : keys) {
                std::ifstream in(dir / (k + ".meta"), std::ios::binary);
                all += P(k) + P(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
            }
            Check(P(all) + PU(cache.TotalBytes()) + PU(cache.Count()), Cache(h, 4, ""), "cache records");
        }
        okay_platform_http_cache_free(h);
    }
    {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    Report("http cache");
    std::printf("cache: %ld fresh, %ld revalidated, %ld stale, %ld stored\n", fresh, revalidated, stale, stored);

    if (TimingWanted()) {
        std::vector<ch::QueuedMessage> q;
        InputRandom t(7);
        for (int k = 0; k < 200; ++k) {
            ch::QueuedMessage m = Queued(t, now);
            m.clientId = "0123abcd-0123-4abc-8abc-0123456789ab";
            m.body = "a message with\ttabs\nand lines " + std::to_string(k);
            m.toUid = "u1";
            q.push_back(m);
        }
        const std::string text = ch::EncodeQueue(q);
        const std::string in = P(text);
        std::vector<uint8_t> room(1 << 20);
        const double c = BestSeconds([&] { for (int k = 0; k < 20; ++k) (void)ch::DecodeQueue(text); });
        const double o = BestSeconds([&] { for (int k = 0; k < 20; ++k) okay_platform_chat_call(8, CBytes(in), in.size(), room.data(), room.size()); });
        TimingLine("queue file", c, o, 20.0 * 200.0, "message");
        const std::string msg = "hey look at this f u c k i n g raccoon in Scunthorpe, it's the best porn0graphy of cockpits";
        const std::string min = P(msg);
        const uint64_t h = okay_platform_text_filter_new();
        const double c2 = BestSeconds([&] { for (int k = 0; k < 2000; ++k) (void)tf::Default().Check(msg); });
        const double o2 = BestSeconds([&] { for (int k = 0; k < 2000; ++k) okay_platform_text_filter_call(h, 4, CBytes(min), min.size(), room.data(), room.size()); });
        okay_platform_text_filter_free(h);
        TimingLine("text filter", c2, o2, 2000.0, "text");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
