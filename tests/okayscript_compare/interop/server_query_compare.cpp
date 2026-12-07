// The server browser's datagrams and address text (engine/src/Net/ServerQuery.cpp: SplitHostPort, BuildQuery, the
// player query's datagram, Dotted) against their OkayScript port (okayscript/engine/net/server_query.okay through
// server_query_c.okay). SplitHostPort on 200,000 texts: made-up hosts with and without ports, every port edge (0, 1,
// 65535, 65536, five and six digits, leading zeros, signs, letters), several colons, spaces, tabs and slashes around
// them, empty and random bytes; the answer, host and port must be the same. The query datagrams for 100,000 nonces and
// challenges (0, the LAN nonce, random) and the dotted text of 100,000 addresses: the same bytes.
// ServerQuery.cpp opens sockets in its rounds, so UdpSocket.cpp comes in too and this program is not built for
// windows-x64 (the MinGW link here has no ws2_32; the other runs cover the same OkayScript code). Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Net/UdpSocket.cpp"
#include "../../../engine/src/Net/ServerQuery.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_netquery_build_query(uint32_t nonce, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_netquery_build_player_query(uint32_t challenge, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_netquery_dotted(uint32_t address, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_netquery_split(const uint8_t* text, uint64_t n, uint16_t defaultPort, uint8_t* out, uint64_t room);
}

namespace {

InputRandom rnd(0x7365727665727131ULL);

// The player query datagram as PlayerQueryRound::Impl::Send makes it (its packet and padding, with the C++ Packet).
std::string PlayerQueryCpp(uint32_t challenge) {
    okay::net::Packet p(okay::kMsgPlayerQuery);
    p.Write(std::string(okay::net::kQueryMagic));
    p.Write(challenge);
    std::string b(reinterpret_cast<const char*>(p.Data()), p.Size());
    if (b.size() < okay::net::kQueryMinSize) b.resize(okay::net::kQueryMinSize, '\0');
    return b;
}

std::string Piece() {
    static const char* parts[] = {"localhost", "127.0.0.1", "example.org", "10.0.0.5", "::1", "[::1]", "a", "host-name",
                                  "0", "1", "80", "45000", "65535", "65536", "00080", "000080", "123456", "+5", "-5", "8o", ""};
    return parts[rnd.Below(21)];
}

std::string Around() {
    static const char* sp[] = {"", "", "", " ", "\t", "/", " /", "\t \t", "//"};
    return sp[rnd.Below(9)];
}

std::string RandomText() {
    switch (rnd.Below(6)) {
    case 0: {
        std::string s(rnd.Below(12), '\0');
        for (auto& c : s) c = char(rnd.Next() >> 56);
        return s;
    }
    case 1: return Around() + Piece() + Around();
    case 2: return Around() + Piece() + ":" + Piece() + ":" + Piece() + Around();
    default: return Around() + Piece() + (rnd.Below(5) ? ":" : "") + Piece() + Around();
    }
}

} // namespace

int main() {
    int bad = 0;
    const int nSplit = 200000;
    for (int i = 0; i < nSplit; ++i) {
        const std::string t = RandomText();
        const uint16_t def = rnd.Below(4) ? 45000 : uint16_t(rnd.Next());
        std::string host = "-";
        uint16_t port = 7;
        const bool ok = okay::SplitHostPort(t, host, port, def);
        const std::string want = std::string(ok ? "1 " : "0 ") + std::to_string(port) + " " + host;
        const std::string got = BufferText([&](char* p, uint64_t room) {
            return okay_netquery_split(reinterpret_cast<const uint8_t*>(t.data()), t.size(), def, reinterpret_cast<uint8_t*>(p), room);
        });
        if (!SameTextShown(want, got, "split", i)) ++bad;
    }
    ReportCount("SplitHostPort texts", nSplit, bad);
    bad = 0;
    const int nPackets = 100000;
    for (int i = 0; i < nPackets; ++i) {
        const uint32_t v = i == 0 ? 0 : i == 1 ? okay::kLanNonce : i == 2 ? 0xFFFFFFFFu : uint32_t(rnd.Next());
        const std::vector<uint8_t> q = okay::BuildQuery(v);
        const std::string want(q.begin(), q.end());
        if (!SameTextShown(want, BufferText([&](char* p, uint64_t room) { return okay_netquery_build_query(v, reinterpret_cast<uint8_t*>(p), room); }), "query", i)) ++bad;
        if (!SameTextShown(PlayerQueryCpp(v), BufferText([&](char* p, uint64_t room) { return okay_netquery_build_player_query(v, reinterpret_cast<uint8_t*>(p), room); }), "player query", i)) ++bad;
        if (!SameTextShown(okay::Dotted(v), BufferText([&](char* p, uint64_t room) { return okay_netquery_dotted(v, reinterpret_cast<uint8_t*>(p), room); }), "dotted", i)) ++bad;
    }
    ReportCount("query datagrams, player queries and dotted addresses", nPackets, bad);
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
