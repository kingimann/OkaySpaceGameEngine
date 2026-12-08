// OkayGuard's bans (engine/include/okay/AntiCheat/BanMatch.hpp and the ban list of engine/src/AntiCheat/AntiCheatLog.cpp)
// against the OkayScript port (okayscript/engine/okayguard/ban_match.okay and ban_list.okay through ban_match_c.okay and
// ban_list_c.okay, compiled with `okayscript build --emit obj` and linked here).
// Address and range texts (IPv4, IPv6 in every short form, dotted tails, prefixes, damaged), range checks on random
// bytes and prefixes (out of range too), device ids and their fuzzy match; then ban list files (good, odd and broken
// lines) read by both, and random calls on both lists: IsBanned, Check (accounts, anonymous addresses, address ranges,
// devices; ended bans), Add with fractions of hours, Remove, the saved file, and a list filled to its 10,000 cap. The
// C++ reads and writes real files in the temporary folder; the port gets and gives the same text. Identity checks,
// kind names, UTC times and cleaned text. Every answer: the same text. Our own code.
#include "c_abi.hpp"

#include "okay/AntiCheat/BanMatch.hpp"
#include "okay/AntiCheat/AntiCheatLog.hpp"
#include "../../../engine/src/AntiCheat/AntiCheatLog.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_guard_banmatch_addr(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_banmatch_net(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_banmatch_from_v4(uint32_t v, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_banmatch_contains(const uint8_t* net, uint64_t nn, int32_t prefix, const uint8_t* a, uint64_t na);
OKAY_C bool okay_guard_banmatch_valid_device(const uint8_t* t, uint64_t nt);
OKAY_C bool okay_guard_banmatch_device_match(const uint8_t* x, uint64_t nx, const uint8_t* y, uint64_t ny);

OKAY_C uint64_t okay_guard_bans_new();
OKAY_C void okay_guard_bans_free(uint64_t h);
OKAY_C int32_t okay_guard_bans_load(uint64_t h, const uint8_t* t, uint64_t nt);
OKAY_C uint64_t okay_guard_bans_size(uint64_t h);
OKAY_C bool okay_guard_bans_is_banned(uint64_t h, const uint8_t* id, uint64_t nid, int64_t now, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_bans_check(uint64_t h, const uint8_t* u, uint64_t nu, bool hasV4, uint32_t v4, const uint8_t* ip,
                                  uint64_t nip, const uint8_t* dev, uint64_t ndev, int64_t now, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_bans_add(uint64_t h, const uint8_t* id, uint64_t nid, int64_t now, double hours, const uint8_t* r,
                                uint64_t nr, const uint8_t* by, uint64_t nby);
OKAY_C bool okay_guard_bans_remove(uint64_t h, const uint8_t* id, uint64_t nid);
OKAY_C uint64_t okay_guard_bans_save(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_bans_valid_ident(const uint8_t* t, uint64_t nt);
OKAY_C uint64_t okay_guard_bans_kind(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_bans_utc(int64_t t, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_bans_clean(const uint8_t* t, uint64_t nt, uint64_t maxBytes, uint8_t* out, uint64_t room);
}

namespace {

namespace bm = okay::banmatch;

std::string AddrText(const bm::Addr& a) {
    std::string s;
    char b[4];
    for (int i = 0; i < 16; ++i) { std::snprintf(b, sizeof b, "%02x", a.b[(size_t)i]); s += b; }
    s += a.v4 ? " 1" : " 0";
    return s;
}
std::string CppAddr(const std::string& t) {
    bm::Addr a;
    const bool ok = bm::ParseAddr(t, a);
    return std::string(ok ? "1 " : "0 ") + AddrText(a);
}
std::string CppNet(const std::string& t) {
    bm::Addr a;
    int prefix = -1;
    const bool ok = bm::ParseNet(t, a, prefix);
    return std::string(ok ? "1 " : "0 ") + AddrText(a) + " " + std::to_string(prefix) + (ok && bm::TooWide(a, prefix) ? " 1" : " 0");
}
std::string OkAddr(const std::string& t) {
    return CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_banmatch_addr(CBytes(t), t.size(), o, n); });
}
std::string OkNet(const std::string& t) {
    return CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_banmatch_net(CBytes(t), t.size(), o, n); });
}

// ---- inputs

std::string Hex4(InputRandom& r, bool upperToo) {
    static const char* lo = "0123456789abcdef";
    static const char* up = "0123456789ABCDEF";
    std::string g;
    const uint32_t n = 1 + r.Below(4);
    for (uint32_t i = 0; i < n; ++i) {
        const bool upper = upperToo && r.Below(3) == 0;
        const uint32_t d = r.Below(16);
        g += upper ? up[d] : lo[d];
    }
    if (r.Below(6) == 0) g = "0";
    return g;
}
std::string V4Text(InputRandom& r) {
    std::string s;
    for (int i = 0; i < 4; ++i) {
        if (i) s += '.';
        const uint32_t k = r.Below(10);
        uint32_t v = 0;
        if (k < 3) v = r.Below(10);
        else if (k < 9) v = r.Below(256);
        else v = 250 + r.Below(10);   // 250..259: some too large
        s += std::to_string(v);
        if (r.Below(40) == 0) s = s + "0";
    }
    return s;
}
std::string V6Text(InputRandom& r) {
    // eight groups, a run of them dropped for "::" (or none), now and then a dotted tail
    const bool tail = r.Below(5) == 0;
    const int groups = tail ? 6 : 8;
    std::vector<std::string> g;
    for (int i = 0; i < groups; ++i) g.push_back(Hex4(r, true));
    if (r.Below(4) == 0) {
        const uint32_t zeroRun = r.Below(4);
        for (uint32_t i = 0; i < zeroRun && i < g.size(); ++i) g[i] = "0";
    }
    std::string s;
    const uint32_t mode = r.Below(4);
    if (mode == 0) {   // no gap
        for (int i = 0; i < groups; ++i) { if (i) s += ':'; s += g[(size_t)i]; }
        if (tail) s += ":" + V4Text(r);
        return s;
    }
    const uint32_t a = r.Below((uint32_t)groups + 1);
    const uint32_t b = a + r.Below((uint32_t)groups + 1 - a);
    for (uint32_t i = 0; i < a; ++i) { if (i) s += ':'; s += g[i]; }
    s += "::";
    bool first = true;
    for (uint32_t i = b; i < (uint32_t)groups; ++i) { if (!first) s += ':'; s += g[i]; first = false; }
    if (tail) s += (first ? "" : ":") + V4Text(r);
    return s;
}
std::string AddressText(InputRandom& r) {
    const uint32_t k = r.Below(10);
    std::string s;
    if (k < 4) s = V4Text(r);
    else if (k < 8) s = V6Text(r);
    else {
        static const char* chars = "0123456789abcdefABCDEF:.:.:/gx ";
        const uint32_t n = r.Below(20);
        for (uint32_t i = 0; i < n; ++i) s += chars[r.Below(31)];
    }
    if (r.Below(5) == 0) s = DamagedText(r, s, "0123456789abcdef:./", 19, true);
    return s;
}
std::string NetText(InputRandom& r) {
    std::string s = AddressText(r);
    const uint32_t k = r.Below(6);
    if (k == 0) return s;
    if (k == 1) return s + "/";
    if (k == 2) return s + "/" + std::to_string(r.Below(1000));
    if (k == 3) return s + "/0" + std::to_string(r.Below(40));
    return s + "/" + std::to_string(r.Below(129));
}

std::vector<std::string> g_parts;
std::string Part(InputRandom& r) {
    if (r.Below(5) == 0) return "-";
    return PickFrom(r, g_parts);
}
std::string DeviceText(InputRandom& r) {
    std::string s = Part(r);
    s += ".";
    s += Part(r);
    s += ".";
    s += Part(r);
    if (r.Below(8) == 0) s = DamagedText(r, s, "0123456789abcdef.-A", 19, false);
    return s;
}

std::string IdentText(InputRandom& r) {
    const uint32_t k = r.Below(12);
    switch (k) {
    case 0: case 1: {
        std::string s = "u:user";
        s += std::to_string(r.Below(30));
        return s;
    }
    case 2: {
        std::string s = "a:";
        s += std::to_string(r.Below(20) * 1000003u);
        return s;
    }
    case 3: case 4: case 5: return "ip:" + NetText(r);
    case 6: case 7: return "hw:" + DeviceText(r);
    case 8: {
        std::string s = PickFrom(r, std::vector<std::string>{"u:", "a:", "x:", "u", "ip:", "hw:", "u:a b", "a:-_.:Z9", "U:x"});
        return s;
    }
    default: {
        std::string s = "u:id" + std::to_string(r.Below(50));
        return DamagedText(r, s, "abc:._-\t #", 10, true);
    }
    }
}
std::string ReasonText(InputRandom& r) {
    std::string s;
    const uint32_t n = r.Below(r.Below(10) == 0 ? 200 : 20);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t k = r.Below(12);
        if (k == 0) s += char(r.Below(32));
        else if (k == 1) s += char(127 + r.Below(129));
        else s += char('a' + r.Below(26));
    }
    return s;
}
std::string NumberText(InputRandom& r) {
    const uint32_t k = r.Below(12);
    if (k == 0) return "";
    if (k == 1) return "-5";
    if (k == 2) return "1234567890123456789";   // 19 digits: refused
    if (k == 3) return "12x";
    if (k == 4) return "0";
    return std::to_string(1700000000u + r.Below(200000));
}
std::string BanFileText(InputRandom& r) {
    std::string t;
    const uint32_t lines = r.Below(r.Below(8) == 0 ? 400 : 30);
    for (uint32_t i = 0; i < lines; ++i) {
        const uint32_t k = r.Below(20);
        if (k == 0) { t += "# a comment\n"; continue; }
        if (k == 1) { t += "\n"; continue; }
        if (k == 2) {   // lines at the length limit (512 bytes, after a \r is taken off) and one past it
            std::string line = "u:long" + std::to_string(i) + "\t1700000000\t0\t";
            line += std::string(512 - line.size() + r.Below(2), 'r');
            if (r.Below(2) == 0) line += "\r";
            t += line + "\n";
            continue;
        }
        std::string line = IdentText(r);
        const uint32_t cols = r.Below(6);
        if (cols >= 1) line += "\t" + NumberText(r);
        if (cols >= 2) line += "\t" + NumberText(r);
        if (cols >= 3) line += "\t" + ReasonText(r);
        if (cols >= 4) line += "\t" + ReasonText(r);
        if (cols >= 5) line += "\textra\tmore";
        if (r.Below(6) == 0) line += "\r";
        t += line;
        if (i + 1 < lines || r.Below(2) == 0) t += "\n";
    }
    if (r.Below(20) == 0) t = DamagedText(r, t, "\t\n\r:0", 5, true);
    return t;
}

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream o;
    o << f.rdbuf();
    return o.str();
}
void WriteFile(const std::string& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}

std::string EntryText(const okay::BanEntry& e) {
    return e.ident + "\t" + std::to_string(e.when) + "\t" + std::to_string(e.until) + "\t" + e.reason + "\t" + e.by;
}

}  // namespace

int main() {
    InputRandom r(0x6f6b6179677561ULL);
    {
        std::string part;
        for (int i = 0; i < 6; ++i) {
            part.clear();
            for (int j = 0; j < 32; ++j) part += "0123456789abcdef"[r.Below(16)];
            g_parts.push_back(part);
        }
    }

    // ---- addresses and ranges
    int compared = 0, bad = 0;
    for (int i = 0; i < 60000; ++i) {
        const std::string a = AddressText(r);
        ++compared;
        if (!SameTextShown(CppAddr(a), OkAddr(a), "address", i)) ++bad;
        const std::string n = NetText(r);
        ++compared;
        if (!SameTextShown(CppNet(n), OkNet(n), "range", i)) ++bad;
    }
    int parsed = 0;
    for (int i = 0; i < 3000; ++i) {
        bm::Addr a;
        if (bm::ParseAddr(AddressText(r), a)) ++parsed;
    }
    ReportCount("addresses and ranges", compared, bad);
    std::printf("addresses read (of 3000 more): %d\n", parsed);

    compared = bad = 0;
    for (int i = 0; i < 40000; ++i) {
        bm::Addr net, a;
        for (int k = 0; k < 16; ++k) net.b[(size_t)k] = (uint8_t)r.Below(256);
        a = net;
        const int prefix = (int)r.Below(136) - 3;
        const uint32_t flips = r.Below(3);
        for (uint32_t f = 0; f < flips; ++f) {
            uint32_t bit = r.Below(128);
            if (r.Below(2) == 0) {   // most often next to the prefix's edge, where a wrong mask shows
                const int near = prefix + (int)r.Below(3) - 1;
                bit = (uint32_t)(near < 0 ? 0 : near > 127 ? 127 : near);
            }
            a.b[bit / 8] ^= (uint8_t)(0x80u >> (bit % 8));
        }
        ++compared;
        const bool c = bm::Contains(net, prefix, a);
        const bool o = okay_guard_banmatch_contains(net.b.data(), 16, prefix, a.b.data(), 16);
        if (!SameIntShown(c, o, "contains", i)) ++bad;
        const uint32_t v = (uint32_t)r.Next();
        ++compared;
        if (!SameTextShown(AddrText(bm::FromV4(v)), CBufferText([&](uint8_t* out, uint64_t n) { return okay_guard_banmatch_from_v4(v, out, n); }),
                           "from_v4", i)) ++bad;
    }
    ReportCount("range checks", compared, bad);

    compared = bad = 0;
    int valid = 0, same = 0;
    for (int i = 0; i < 40000; ++i) {
        const std::string x = DeviceText(r);
        const std::string y = r.Below(3) == 0 ? x : DeviceText(r);
        ++compared;
        const bool vc = bm::ValidDevice(x);
        if (!SameIntShown(vc, okay_guard_banmatch_valid_device(CBytes(x), x.size()), "valid device", i)) ++bad;
        valid += vc;
        ++compared;
        const bool mc = bm::DeviceMatch(x, y);
        if (!SameIntShown(mc, okay_guard_banmatch_device_match(CBytes(x), x.size(), CBytes(y), y.size()), "device match", i)) ++bad;
        same += mc;
    }
    ReportCount("devices", compared, bad);
    std::printf("devices valid: %d, matching pairs: %d\n", valid, same);

    // ---- identities, kinds, times, clean text
    compared = bad = 0;
    for (int i = 0; i < 40000; ++i) {
        const std::string id = IdentText(r);
        ++compared;
        if (!SameIntShown(okay::BanList::ValidIdent(id), okay_guard_bans_valid_ident(CBytes(id), id.size()), "valid ident", i)) ++bad;
        ++compared;
        if (!SameTextShown(okay::BanKindName(id), CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_bans_kind(CBytes(id), id.size(), o, n); }),
                           "kind", i)) ++bad;
        // gmtime: the Windows runtime refuses times before 1970 and after 3000-12-31, so the range both agree on
        int64_t t = 0;
        const uint32_t k = r.Below(8);
        if (k == 0) t = (int64_t)r.Below(100000);
        else if (k == 1) t = 32535215999 - (int64_t)r.Below(100000);
        else if (k == 2) t = (int64_t)(r.Next() % 32535216000ULL);
        else t = 946684800 + (int64_t)(r.Next() % 4000000000ULL);
        ++compared;
        if (!SameTextShown(okay::UtcTimeText(t), CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_bans_utc(t, o, n); }), "utc", i)) ++bad;
        const std::string reason = ReasonText(r);
        const uint64_t cap = r.Below(150);
        ++compared;
        if (!SameTextShown(okay::BanList::CleanText(reason, cap),
                           CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_bans_clean(CBytes(reason), reason.size(), cap, o, n); }),
                           "clean", i)) ++bad;
    }
    ReportCount("identities, kinds, times, clean text", compared, bad);

    // ---- ban lists
    const std::string path = (std::filesystem::temp_directory_path() /
                              ("okayguard_ban_compare_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()) + ".txt")).string();
    compared = bad = 0;
    int loadedEntries = 0, skipped = 0, banned = 0, checked = 0, added = 0, removed = 0;
    for (int f = 0; f < 1500; ++f) {
        const std::string text = BanFileText(r);
        WriteFile(path, text);
        okay::BanList cpp;
        std::string err;
        cpp.Load(path, &err);
        const uint64_t h = okay_guard_bans_new();
        const int32_t oskip = okay_guard_bans_load(h, CBytes(text), text.size());
        ++compared;
        if (!SameIntShown(cpp.Skipped(), oskip, "skipped", f)) ++bad;
        ++compared;
        if (!SameIntShown((long long)cpp.Size(), (long long)okay_guard_bans_size(h), "size", f)) ++bad;
        loadedEntries += (int)cpp.Size();
        skipped += cpp.Skipped();
        const int ops = 40;
        for (int k = 0; k < ops; ++k) {
            const int64_t now = 1700000000 + (int64_t)r.Below(250000);
            const uint32_t op = r.Below(10);
            if (op <= 2) {
                std::string id = IdentText(r);
                if (r.Below(3) == 0 && !cpp.Entries().empty()) {
                    auto it = cpp.Entries().begin();
                    std::advance(it, r.Below((uint32_t)cpp.Entries().size()));
                    id = it->first;
                }
                okay::BanEntry e;
                const bool c = cpp.IsBanned(id, now, &e);
                std::string full(512, '\0');
                const bool o = okay_guard_bans_is_banned(h, CBytes(id), id.size(), now, reinterpret_cast<uint8_t*>(&full[0]), full.size());
                full.resize(full.find('\0'));
                ++compared;
                if (!SameIntShown(c, o, "is banned", k)) ++bad;
                banned += c;
                // the entry text (the port writes it whatever the answer; compared only when banned)
                if (c) {   // the entry (the port writes one whatever the answer; compared when banned)
                    ++compared;
                    if (!SameTextShown(EntryText(e), full, "banned entry", k)) ++bad;
                }
            } else if (op <= 5) {
                okay::BanQuery q;
                const uint32_t who = r.Below(4);
                if (who == 0) q.userId = "user" + std::to_string(r.Below(30));
                q.hasV4 = r.Below(2) == 0;
                q.v4 = r.Below(2) == 0 ? (uint32_t)r.Next() : (uint32_t)(r.Below(20) * 1000003u);
                if (!q.hasV4 && r.Below(2) == 0) q.ip = AddressText(r);
                if (r.Below(2) == 0) q.device = DeviceText(r);
                okay::BanEntry e;
                const bool c = cpp.Check(q, now, &e);
                std::string until(32, '\0');
                const bool o = okay_guard_bans_check(h, CBytes(q.userId), q.userId.size(), q.hasV4, q.v4, CBytes(q.ip), q.ip.size(),
                                                     CBytes(q.device), q.device.size(), now, reinterpret_cast<uint8_t*>(&until[0]), until.size());
                until.resize(until.find('\0'));
                ++compared;
                if (!SameIntShown(c, o, "check", k)) ++bad;
                if (c) {
                    ++compared;
                    if (!SameTextShown(std::to_string(e.until), until, "check until", k)) ++bad;
                }
                checked += c;
            } else if (op <= 7) {
                const std::string id = IdentText(r);
                double hours = 0;
                const uint32_t hk = r.Below(8);
                if (hk == 0) hours = 0;
                else if (hk == 1) hours = -1;
                else if (hk == 2) hours = (double)r.Below(1000) / 7200.0;   // fractions of a second, halves
                else if (hk == 3) hours = 1e9;
                else if (hk == 4) hours = std::numeric_limits<double>::infinity();
                else if (hk == 5) hours = std::numeric_limits<double>::quiet_NaN();
                else hours = (double)r.Below(100000) / 64.0;
                const std::string reason = ReasonText(r);
                const std::string by = ReasonText(r);
                const bool c = cpp.Add(id, now, hours, reason, by);
                const bool o = okay_guard_bans_add(h, CBytes(id), id.size(), now, hours, CBytes(reason), reason.size(), CBytes(by), by.size());
                ++compared;
                if (!SameIntShown(c, o, "add", k)) ++bad;
                added += c;
                if (r.Below(4) == 0) {   // the same ban again, ending at the same second, with other words
                    const std::string again = "again " + reason;
                    const bool c2 = cpp.Add(id, now, hours, again, by);
                    ++compared;
                    if (!SameIntShown(c2, okay_guard_bans_add(h, CBytes(id), id.size(), now, hours, CBytes(again), again.size(), CBytes(by), by.size()),
                                      "add again", k)) ++bad;
                }
            } else if (op == 8) {
                std::string id = IdentText(r);
                if (r.Below(2) == 0 && !cpp.Entries().empty()) {
                    auto it = cpp.Entries().begin();
                    std::advance(it, r.Below((uint32_t)cpp.Entries().size()));
                    id = it->first;
                }
                const bool c = cpp.Remove(id);
                ++compared;
                if (!SameIntShown(c, okay_guard_bans_remove(h, CBytes(id), id.size()), "remove", k)) ++bad;
                removed += c;
            } else {
                ++compared;
                if (!SameIntShown((long long)cpp.Size(), (long long)okay_guard_bans_size(h), "size", k)) ++bad;
            }
        }
        cpp.Save(&err);
        ++compared;
        if (!SameTextShown(ReadFile(path), CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_bans_save(h, o, n); }), "saved", f)) ++bad;
        okay_guard_bans_free(h);
    }
    ReportCount("ban lists", compared, bad);
    std::printf("entries read: %d, lines skipped: %d, banned: %d, checks that matched: %d, added: %d, removed: %d\n",
                loadedEntries, skipped, banned, checked, added, removed);

    // ---- a list at its cap
    compared = bad = 0;
    {
        okay::BanList cpp;
        cpp.Load(path + ".none");
        const uint64_t h = okay_guard_bans_new();
        okay_guard_bans_load(h, nullptr, 0);
        int refused = 0;
        for (int i = 0; i < 10100; ++i) {
            const std::string id = "u:cap" + std::to_string(i);
            const double hours = i % 3 == 0 ? 0.0 : 10.0 + 10.0 * (double)(i % 7);
            const bool c = cpp.Add(id, 1700000000 + i, hours, "cap", "");
            ++compared;
            if (!SameIntShown(c, okay_guard_bans_add(h, CBytes(id), id.size(), 1700000000 + i, hours, CBytes(std::string("cap")), 3, nullptr, 0), "cap add", i)) ++bad;
            refused += !c;
        }
        // later, every timed ban has ended: adding drops them first, so there is room again
        const std::string id = "u:late";
        const bool c = cpp.Add(id, 1800000000, 2.0, "", "");
        ++compared;
        if (!SameIntShown(c, okay_guard_bans_add(h, CBytes(id), id.size(), 1800000000, 2.0, nullptr, 0, nullptr, 0), "late add", 0)) ++bad;
        ++compared;
        if (!SameIntShown((long long)cpp.Size(), (long long)okay_guard_bans_size(h), "cap size", 0)) ++bad;
        std::printf("cap: %d refused, %zu after the timed bans ended\n", refused, cpp.Size());
        okay_guard_bans_free(h);
    }
    ReportCount("a list at its cap", compared, bad);
    std::remove(path.c_str());
    std::remove((path + ".tmp").c_str());

    if (TimingWanted()) {
        std::vector<std::string> nets, addrs;
        InputRandom tr(7);
        for (int i = 0; i < 2000; ++i) { nets.push_back(NetText(tr)); addrs.push_back(AddressText(tr)); }
        const double c = BestSeconds([&] {
            int k = 0;
            for (size_t i = 0; i < nets.size(); ++i) { k += (int)CppNet(nets[i]).size(); k += (int)CppAddr(addrs[i]).size(); }
            if (k == -1) std::printf("x");
        });
        const double o = BestSeconds([&] {
            uint8_t buf[128];
            for (size_t i = 0; i < nets.size(); ++i) {
                okay_guard_banmatch_net(CBytes(nets[i]), nets[i].size(), buf, sizeof buf);
                okay_guard_banmatch_addr(CBytes(addrs[i]), addrs[i].size(), buf, sizeof buf);
            }
        });
        TimingLine("address texts", c, o, 4000, "text");
    }

    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
