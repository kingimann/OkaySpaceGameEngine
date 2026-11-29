#pragma once
// ---------------------------------------------------------------------------
// BanMatch.hpp : the matching rules behind the three kinds of ban (owner request 2026-11-29:
// "for anti cheat allow hardware bans, ip bans, account bans").
//
//   Address ranges  "203.0.113.7", "198.51.100.0/24", "2001:db8::/32": IPv4 and IPv6 in CIDR form. An IPv4
//                   address is kept as an IPv4-mapped IPv6 address (::ffff:a.b.c.d, RFC 4291 section 2.5.5.2)
//                   so one comparison covers both; an IPv4 prefix /n is /(96+n) there.
//   Device ids      "<machine>.<volume>.<cpu>": three salted one-way hashes made on the player's machine
//                   (okayac::DeviceId in AntiCheatHardware.hpp), 32 lower-case hex digits each, "-" for a part
//                   the machine didn't have. Two ids are the same machine when the machine part is the same, or
//                   when at least two of the three parts are: a ban still holds after a new disk or a new CPU.
//
// Written from RFC 4291 section 2.2 (the text forms of an IPv6 address: eight groups of up to four hex digits,
// one "::" for a run of zero groups, an optional dotted IPv4 tail) and RFC 4632 section 3.1 (prefix notation).
// No outside code. Header-only and pure: the server (AntiCheatLog.cpp) and the tests use it.
// ---------------------------------------------------------------------------
#include <array>
#include <cstdint>
#include <string>

namespace okay::banmatch {

struct Addr {
    std::array<std::uint8_t, 16> b{};
    bool v4 = false;   ///< written as an IPv4 address (stored IPv4-mapped)
};

/// An IPv4 address given as the engine's address number (first octet in the high byte, as in net::Endpoint).
inline Addr FromV4(std::uint32_t a) {
    Addr r;
    r.b[10] = r.b[11] = 0xFF;
    r.b[12] = (std::uint8_t)(a >> 24); r.b[13] = (std::uint8_t)(a >> 16);
    r.b[14] = (std::uint8_t)(a >> 8);  r.b[15] = (std::uint8_t)a;
    r.v4 = true;
    return r;
}

namespace detail {
// "a.b.c.d": four decimal numbers 0..255, no leading "+", no empty part, at most three digits each.
inline bool ParseV4(const std::string& s, std::uint8_t out[4]) {
    int part = 0, digits = 0, val = 0;
    for (std::size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == '.') {
            if (digits == 0 || part > 3) return false;
            out[part++] = (std::uint8_t)val;
            digits = 0; val = 0;
            continue;
        }
        const char c = s[i];
        if (c < '0' || c > '9' || ++digits > 3) return false;
        val = val * 10 + (c - '0');
        if (val > 255) return false;
    }
    return part == 4;
}
inline int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
// RFC 4291 2.2: groups split on ':', one "::" allowed, the last group may be a dotted IPv4 address.
inline bool ParseV6(const std::string& s, std::uint8_t out[16]) {
    if (s.size() < 2 || s.size() > 45) return false;
    std::uint16_t head[8], tail[8];
    int nHead = 0, nTail = 0;
    bool gap = false;
    std::size_t i = 0;
    if (s.compare(0, 2, "::") == 0) { gap = true; i = 2; }
    else if (s[0] == ':') return false;
    while (i < s.size()) {
        std::size_t j = s.find(':', i);
        const std::string g = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
        const bool last = j == std::string::npos;
        if (g.empty()) return false;
        int groups = nHead + nTail;
        if (last && g.find('.') != std::string::npos) {   // dotted IPv4 tail: two groups
            std::uint8_t q[4];
            if (!ParseV4(g, q) || groups + 2 > 8) return false;
            std::uint16_t* dst = gap ? tail : head; int& n = gap ? nTail : nHead;
            dst[n++] = (std::uint16_t)((q[0] << 8) | q[1]);
            dst[n++] = (std::uint16_t)((q[2] << 8) | q[3]);
            break;
        }
        if (g.size() > 4 || groups + 1 > 8) return false;
        unsigned v = 0;
        for (char c : g) { const int h = HexVal(c); if (h < 0) return false; v = v * 16 + (unsigned)h; }
        (gap ? tail[nTail++] : head[nHead++]) = (std::uint16_t)v;
        if (last) break;
        if (j + 1 < s.size() && s[j + 1] == ':') {          // "::"
            if (gap) return false;                            // only one
            gap = true;
            i = j + 2;
            if (i == s.size()) break;                         // trailing "::"
        } else {
            i = j + 1;
            if (i == s.size()) return false;                  // a single trailing ':'
        }
    }
    const int total = nHead + nTail;
    if (gap ? total > 7 : total != 8) return false;          // "::" stands for at least one zero group
    std::uint16_t w[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (int k = 0; k < nHead; ++k) w[k] = head[k];
    for (int k = 0; k < nTail; ++k) w[8 - nTail + k] = tail[k];
    for (int k = 0; k < 8; ++k) { out[2 * k] = (std::uint8_t)(w[k] >> 8); out[2 * k + 1] = (std::uint8_t)w[k]; }
    return true;
}
} // namespace detail

/// One address, IPv4 dotted or IPv6 text.
inline bool ParseAddr(const std::string& s, Addr& out) {
    Addr r;
    std::uint8_t q[4];
    if (s.find(':') == std::string::npos) {
        if (!detail::ParseV4(s, q)) return false;
        r = FromV4(((std::uint32_t)q[0] << 24) | ((std::uint32_t)q[1] << 16) | ((std::uint32_t)q[2] << 8) | q[3]);
    } else {
        if (!detail::ParseV6(s, r.b.data())) return false;
        r.v4 = false;
    }
    out = r;
    return true;
}

/// "address" or "address/prefix". `prefix` comes back in the 128-bit space (an IPv4 /24 is 120); a bare address
/// is the whole address (/32 or /128).
inline bool ParseNet(const std::string& s, Addr& out, int& prefix) {
    const std::size_t slash = s.find('/');
    if (!ParseAddr(s.substr(0, slash), out)) return false;
    const int full = out.v4 ? 32 : 128;
    int p = full;
    if (slash != std::string::npos) {
        const std::string n = s.substr(slash + 1);
        if (n.empty() || n.size() > 3) return false;
        p = 0;
        for (char c : n) { if (c < '0' || c > '9') return false; p = p * 10 + (c - '0'); }
        if (p > full) return false;
    }
    prefix = out.v4 ? 96 + p : p;
    return true;
}

/// Does the range (net, prefix in the 128-bit space) hold `a`?
inline bool Contains(const Addr& net, int prefix, const Addr& a) {
    if (prefix < 0 || prefix > 128) return false;
    const int whole = prefix / 8, rest = prefix % 8;
    for (int i = 0; i < whole; ++i) if (net.b[(std::size_t)i] != a.b[(std::size_t)i]) return false;
    if (rest == 0) return true;
    const std::uint8_t mask = (std::uint8_t)(0xFF << (8 - rest));
    return (net.b[(std::size_t)whole] & mask) == (a.b[(std::size_t)whole] & mask);
}

/// A range wide enough to be a mistake: shorter than /8 for IPv4 or /16 for IPv6 (the SQL file has the same rule).
inline bool TooWide(const Addr& net, int prefix) { return net.v4 ? prefix < 96 + 8 : prefix < 16; }

// ---- Device ids --------------------------------------------------------------------------------------------
inline bool IsPart(const std::string& p) {
    if (p == "-") return true;
    if (p.size() != 32) return false;
    for (char c : p) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}
/// Split "<machine>.<volume>.<cpu>"; false unless it is exactly that shape. A usable id has the machine part, or
/// both of the other two (a CPU model alone is shared by thousands of machines).
inline bool SplitDevice(const std::string& id, std::string parts[3]) {
    const std::size_t a = id.find('.');
    const std::size_t b = a == std::string::npos ? a : id.find('.', a + 1);
    if (a == std::string::npos || b == std::string::npos || id.find('.', b + 1) != std::string::npos) return false;
    parts[0] = id.substr(0, a); parts[1] = id.substr(a + 1, b - a - 1); parts[2] = id.substr(b + 1);
    for (int i = 0; i < 3; ++i) if (!IsPart(parts[i])) return false;
    return parts[0] != "-" || (parts[1] != "-" && parts[2] != "-");
}
inline bool ValidDevice(const std::string& id) { std::string p[3]; return SplitDevice(id, p); }

/// Same machine: the machine part matches, or at least two of the three parts do. A missing part ("-") never counts.
inline bool DeviceMatch(const std::string& x, const std::string& y) {
    std::string a[3], b[3];
    if (!SplitDevice(x, a) || !SplitDevice(y, b)) return false;
    int same = 0;
    for (int i = 0; i < 3; ++i) if (a[i] != "-" && a[i] == b[i]) ++same;
    return (a[0] != "-" && a[0] == b[0]) || same >= 2;
}

} // namespace okay::banmatch
