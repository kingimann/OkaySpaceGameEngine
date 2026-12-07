// The engine's UdpSocket (engine/src/Net/UdpSocket.cpp) against its OkayScript port (okayscript/engine/net/
// udp_socket.okay, on okay.net) over loopback only: this program binds a C++ socket on 127.0.0.1, starts the OkayScript
// program udp_peer (run_udp_loopback.sh builds it) with its port, and then
//   1. reads the peer's hello (its port, and that the datagram comes from that port on 127.0.0.1);
//   2. sends COUNT datagrams of 1 to 1,400 bytes (and a few of 8,000, 30,000 and 65,507: the largest a UDP datagram
//      can carry over IPv4) one at a time and checks that each comes back from the peer with the same bytes;
//   3. asks the peer for 1,000 channel packets made in OkayScript (engine.net.channels.BuildChanRel from a shared
//      pseudo-random sequence), builds the same with the C++ BuildChanRel and compares them byte for byte;
//   4. runs the same edge cases on a C++ UdpSocket (nothing waiting, a second Bind, a socket before Open and after
//      Close, Resolve of addresses and "localhost", Endpoint::ToString) and checks the peer printed the same lines.
// With TIME=1 it also times 20,000 echo round trips through the peer against a C++ echo in a child process (fork).
//   udp_loopback <udp_peer program> [runner]   (runner: arm64_run for the linux-arm64 peer)
// Our own code.
#include "../../../engine/src/Net/UdpSocket.cpp"
#include "../../../engine/src/Net/NetChannels.cpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace okay::net;

namespace {

struct InputRandom {   // xorshift64*, as tests/okayscript_compare/interop/compare_util.hpp and udp_peer.okay
    uint64_t s;
    uint64_t Next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 0x2545F4914F6CDD1DULL; }
    uint64_t Below(uint64_t n) { return Next() % n; }
};

int failures = 0;
void Fail(const std::string& what) {
    if (failures++ < 10) std::printf("  FAIL %s\n", what.c_str());
}

// The next datagram within about 4 seconds; -1 when none came.
int Wait(UdpSocket& s, std::vector<uint8_t>& buf, Endpoint& from) {
    for (int tries = 0; tries < 400; ++tries) {
        int n = s.RecvFrom(buf.data(), buf.size(), from);
        if (n != 0) return n;
        s.WaitReadable(10);
    }
    return -1;
}

const char* B(bool b) { return b ? "true" : "false"; }

// What udp_peer prints in step 4, from the C++ UdpSocket.
std::string EdgeLines(const Endpoint& peerTarget) {
    std::string out;
    char line[256];
    UdpSocket u;
    u.Open();
    u.Bind(0);
    std::vector<uint8_t> buf(100);
    Endpoint from;
    std::snprintf(line, sizeof line, "nothing waiting: recv %d readable %s negative wait %s\n", u.RecvFrom(buf.data(), 100, from),
                  B(u.WaitReadable(30)), B(u.WaitReadable(-1)));
    out += line;
    std::snprintf(line, sizeof line, "second bind: %s\n", B(u.Bind(0)));
    out += line;
    UdpSocket fresh;
    const bool fOpen = fresh.IsOpen();
    const unsigned fPort = fresh.LocalPort();
    const bool fSend = fresh.SendTo(peerTarget, "x", 1);
    const int fRecv = fresh.RecvFrom(buf.data(), 10, from);
    const bool fBind = fresh.Bind(0);
    std::snprintf(line, sizeof line, "before open: open %s port %u send %s recv %d bind %s\n", B(fOpen), fPort, B(fSend), fRecv, B(fBind));
    out += line;
    std::snprintf(line, sizeof line, "opened, not bound: port %u\n", fresh.Open() ? unsigned(fresh.LocalPort()) : 1u);
    out += line;
    fresh.Close();
    u.Close();
    const bool cOpen = u.IsOpen();
    const unsigned cPort = u.LocalPort();
    const bool cSend = u.SendTo(peerTarget, "x", 1);
    const int cRecv = u.RecvFrom(buf.data(), 10, from);
    const bool cWait = u.WaitReadable(0);
    const bool cBroad = u.EnableBroadcast();
    std::snprintf(line, sizeof line, "closed: open %s port %u send %s recv %d wait %s broadcast %s\n", B(cOpen), cPort, B(cSend), cRecv,
                  B(cWait), B(cBroad));
    out += line;
    for (const char* h : {"127.0.0.1", "10.1.2.3", "255.255.255.255", "localhost", "0.0.0.0"}) {
        Endpoint e;
        const bool ok = UdpSocket::Resolve(h, 4500, e);
        std::snprintf(line, sizeof line, "resolve %s: %s %s\n", h, B(ok), e.ToString().c_str());
        out += line;
    }
    InputRandom t{99};
    for (int i = 0; i < 5; ++i) {
        Endpoint e;
        e.address = uint32_t(t.Next());
        e.port = uint16_t(t.Next());
        out += e.ToString() + "\n";
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: udp_loopback <udp_peer> [runner]\n"); return 2; }
    const std::string peerProgram = argv[1];
    const std::string runner = argc > 2 ? std::string(argv[2]) + " " : std::string();
    const int count = 3000;
    Startup();
    UdpSocket s;
    if (!s.Open() || !s.Bind(0)) { std::printf("FAIL: no C++ socket\n"); return 1; }
    const uint16_t port = s.LocalPort();
    const std::string cmd = runner + peerProgram + " " + std::to_string(port) + " " + std::to_string(count);
    FILE* peer = popen(cmd.c_str(), "r");
    if (!peer) { std::printf("FAIL: cannot start %s\n", cmd.c_str()); return 1; }

    std::vector<uint8_t> buf(kMaxDatagram);
    Endpoint from;
    // 1. hello
    int n = Wait(s, buf, from);
    Endpoint peerAt;
    if (n <= 6 || std::memcmp(buf.data(), "hello ", 6) != 0) {
        std::printf("FAIL: no hello from the peer (%s)\n", cmd.c_str());
        pclose(peer);
        return 1;
    } else {
        peerAt.address = 0x7F000001u;
        peerAt.port = uint16_t(std::atoi(std::string(reinterpret_cast<char*>(buf.data()) + 6, size_t(n - 6)).c_str()));
        if (!(from == peerAt)) Fail("the hello came from " + from.ToString() + ", not " + peerAt.ToString());
    }
    // 2. echoes
    InputRandom rnd{0x75647065636830ULL};
    int same = 0;
    size_t bytes = 0;
    for (int i = 0; i < count; ++i) {
        size_t len = 1 + rnd.Below(1400);   // not 0: an empty datagram reads as 0, as "nothing waiting" does
        if (i % 500 == 1) len = 8000;
        if (i % 1000 == 2) len = 30000;
        if (i == 3) len = 65507;
        std::vector<uint8_t> d(len);
        for (auto& c : d) c = uint8_t(rnd.Next() >> 56);
        if (!s.SendTo(peerAt, d.data(), d.size())) { Fail("send " + std::to_string(i)); continue; }
        n = Wait(s, buf, from);
        if (n < 0) { Fail("no echo " + std::to_string(i)); continue; }
        if (size_t(n) == len && std::memcmp(buf.data(), d.data(), len) == 0 && from == peerAt) { ++same; bytes += len; }
        else Fail("echo " + std::to_string(i) + ": " + std::to_string(n) + " bytes, sent " + std::to_string(len));
    }
    std::printf("datagrams echoed by OkayScript: %d of %d the same (%zu bytes)\n", same, count, bytes);
    // 3. packets made in OkayScript
    const int gen = 1000;
    std::string ask = "gen " + std::to_string(gen);
    s.SendTo(peerAt, ask.data(), ask.size());
    InputRandom r{7310818793455478137ULL};
    int packetsSame = 0;
    for (int i = 0; i < gen; ++i) {
        const uint32_t seq = uint32_t(r.Next());
        const std::string chan = "chan" + std::to_string(r.Below(20));
        std::string data(r.Below(1200), '\0');
        for (auto& c : data) c = char(r.Next() >> 56);
        const uint64_t cookie = r.Below(2) == 0 ? 0 : r.Next();
        const std::vector<uint8_t> want = BuildChanRel(seq, chan, data, cookie);
        n = Wait(s, buf, from);
        if (n == int(want.size()) && std::memcmp(buf.data(), want.data(), want.size()) == 0 && from == peerAt) ++packetsSame;
        else Fail("packet " + std::to_string(i));
        if (i % 64 == 63) s.SendTo(peerAt, "next", 4);
    }
    std::printf("channel packets built in OkayScript, sent over UDP: %d of %d byte-identical to the C++\n", packetsSame, gen);
    s.SendTo(peerAt, "done", 4);

    // the peer's printed lines
    std::string printed;
    char line[512];
    while (std::fgets(line, sizeof line, peer)) printed += line;
    const int status = pclose(peer);
    const std::string head = "open true bind true broadcast true\necho" "ed " + std::to_string(count) + " from others 0\npackets sent " +
                             std::to_string(gen) + "\n";
    const std::string want = head + EdgeLines(peerAt);
    if (printed != want) {
        Fail("the peer's lines differ");
        std::printf("--- C++:\n%s--- OkayScript:\n%s", want.c_str(), printed.c_str());
    } else {
        std::printf("edge cases: the same %zu lines\n", size_t(std::count(want.begin(), want.end(), '\n')));
    }
    if (status != 0) Fail("the peer ended with " + std::to_string(status));

    if (std::getenv("TIME") && runner.empty()) {
        // the same echo loop: C++ to the OkayScript peer, then C++ to a C++ echo in a child process
        const int trips = 20000;
        auto timeTrips = [&](const Endpoint& to) {
            auto t0 = std::chrono::steady_clock::now();
            std::vector<uint8_t> d(64, 7);
            for (int i = 0; i < trips; ++i) { s.SendTo(to, d.data(), d.size()); Wait(s, buf, from); }
            return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        };
        FILE* p2 = popen((peerProgram + " " + std::to_string(port) + " " + std::to_string(trips)).c_str(), "r");
        n = Wait(s, buf, from);
        if (n <= 6) { std::printf("FAIL: no hello for the timing\n"); return 1; }
        Endpoint at{0x7F000001u, uint16_t(std::atoi(std::string(reinterpret_cast<char*>(buf.data()) + 6, size_t(n - 6)).c_str()))};
        const double okayTime = timeTrips(at);
        s.SendTo(at, "gen 0", 5);
        s.SendTo(at, "done", 4);
        while (std::fgets(line, sizeof line, p2)) {}
        pclose(p2);
        UdpSocket echo;
        echo.Open();
        echo.Bind(0);
        const Endpoint echoAt{0x7F000001u, echo.LocalPort()};
        const pid_t child = fork();
        if (child == 0) {
            std::vector<uint8_t> b(kMaxDatagram);
            Endpoint f;
            for (int i = 0; i < trips; ++i) { int m = Wait(echo, b, f); if (m < 0) break; echo.SendTo(f, b.data(), size_t(m)); }
            _exit(0);
        }
        const double cppTime = timeTrips(echoAt);
        waitpid(child, nullptr, 0);
        std::fprintf(stderr, "udp echo round trip: C++ echo %.2f us, OkayScript echo %.2f us, ratio %.2f\n", cppTime * 1e6 / trips,
                     okayTime * 1e6 / trips, okayTime / cppTime);
    }
    Shutdown();
    std::printf(failures == 0 ? "identical\n" : "DIFFERENT\n");
    return failures == 0 ? 0 : 1;
}
