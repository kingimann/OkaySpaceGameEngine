#include "okay/Net/ServerQuery.hpp"
#include "okay/Net/Packet.hpp"
#include "okay/Net/UdpSocket.hpp"

#include <chrono>
#include <cstdlib>

#if defined(_WIN32)
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#else
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <arpa/inet.h>
#  include <unistd.h>
#endif

namespace okay {

namespace {
    constexpr std::uint8_t kMsgQuery = 17, kMsgQueryInfo = 18;   // NetworkManager's ids
    constexpr std::uint8_t kMsgPlayerQuery = 20, kMsgPlayerList = 21, kMsgPlayerChallenge = 22;
    constexpr std::uint32_t kLanNonce = 0x80000000u;

    void NapMs(int ms) {
#if defined(_WIN32)
        Sleep((DWORD)ms);
#else
        usleep((useconds_t)ms * 1000);
#endif
    }

    std::vector<std::uint8_t> BuildQuery(std::uint32_t nonce) {
        net::Packet p(kMsgQuery);
        p.Write(std::string(net::kQueryMagic));
        p.Write(nonce);
        std::vector<std::uint8_t> out(p.Data(), p.Data() + p.Size());
        if (out.size() < net::kQueryMinSize) out.resize(net::kQueryMinSize, 0);
        return out;
    }

    std::string Dotted(std::uint32_t a) {
        return std::to_string((a >> 24) & 0xFF) + "." + std::to_string((a >> 16) & 0xFF) + "." +
               std::to_string((a >> 8) & 0xFF) + "." + std::to_string(a & 0xFF);
    }
}

bool SplitHostPort(const std::string& text, std::string& host, std::uint16_t& port, std::uint16_t defaultPort) {
    std::string t = text;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\t' || t.back() == '/')) t.pop_back();
    std::size_t b = 0; while (b < t.size() && (t[b] == ' ' || t[b] == '\t')) ++b;
    t = t.substr(b);
    if (t.empty()) return false;
    const std::size_t colon = t.rfind(':');
    if (colon == std::string::npos) { host = t; port = defaultPort; return true; }
    host = t.substr(0, colon);
    const std::string ps = t.substr(colon + 1);
    if (host.empty() || ps.empty() || ps.size() > 5) return false;
    for (char c : ps) if (c < '0' || c > '9') return false;
    const long v = std::atol(ps.c_str());
    if (v <= 0 || v > 65535) return false;
    port = (std::uint16_t)v;
    return true;
}

// ---- one round of server queries (QueryServers is one round run to its end) -------------------------------------------

struct ServerQueryRound::Impl {
    using Clock = std::chrono::steady_clock;
    std::vector<QueryTarget> targets;
    std::vector<ServerInfo> out;
    std::vector<net::Endpoint> eps;
    std::vector<bool> resolved;
    std::vector<Clock::time_point> sentAt;
    Clock::time_point start{}, lanSent{};
    int timeoutMs = 0;
    bool lan = false, resent = false, done = true, netUp = false;
    net::UdpSocket sock;
    std::vector<std::uint8_t> buf;

    void Finish() {
        if (done) return;
        done = true;
        sock.Close();
        if (netUp) { net::Shutdown(); netUp = false; }
    }
    void SendAll(bool onlyUnanswered) {
        for (std::size_t i = 0; i < targets.size(); ++i) {
            if (!resolved[i] || (onlyUnanswered && out[i].responded)) continue;
            auto q = BuildQuery((std::uint32_t)i + 1);
            sentAt[i] = Clock::now();
            sock.SendTo(eps[i], q.data(), q.size());
        }
        if (lan && !onlyUnanswered) {
            auto q = BuildQuery(kLanNonce);
            lanSent = Clock::now();
            for (std::uint16_t p = net::kLanPortFirst; p <= net::kLanPortLast; ++p) {
                sock.SendTo(net::Endpoint{0xFFFFFFFFu, p}, q.data(), q.size());   // the LAN
                sock.SendTo(net::Endpoint{0x7F000001u, p}, q.data(), q.size());   // this machine
            }
        }
    }
    void Read(const std::uint8_t* data, int n, const net::Endpoint& from) {
        net::Packet p(data, (std::size_t)n);
        if (p.ReadU8() != kMsgQueryInfo || p.ReadString() != net::kQueryMagic) return;
        const std::uint32_t nonce = p.ReadU32();
        ServerInfo s;
        if (p.ReadU8() < 1) return;   // protocol
        s.name = p.ReadString(); s.game = p.ReadString(); s.map = p.ReadString();
        s.players = (int)p.ReadU32(); s.maxPlayers = (int)p.ReadU32();
        const std::uint8_t f = p.ReadU8();
        if (!p.Ok()) return;
        s.password = (f & net::kQueryPassword) != 0; s.dedicated = (f & net::kQueryDedicated) != 0;
        s.auth = (f & net::kQueryAuth) != 0;         s.encrypted = (f & net::kQueryEncrypted) != 0;
        s.responded = true;
        const Clock::time_point now = Clock::now();
        if (nonce == kLanNonce) {
            s.lan = true; s.host = Dotted(from.address); s.port = from.port;
            s.pingMs = (int)std::chrono::duration_cast<std::chrono::milliseconds>(now - lanSent).count();
            // One entry per server: a local server answers both the broadcast and 127.0.0.1.
            for (std::size_t k = targets.size(); k < out.size(); ++k)
                if (out[k].port == s.port && out[k].name == s.name && out[k].game == s.game) {
                    if (out[k].host == "127.0.0.1" && s.host != "127.0.0.1") out[k].host = s.host;   // prefer the LAN address
                    return;
                }
            out.push_back(s);
        } else if (nonce >= 1 && nonce <= targets.size()) {
            ServerInfo& t = out[nonce - 1];
            if (t.responded) return;
            s.host = t.host; s.port = t.port;
            s.pingMs = (int)std::chrono::duration_cast<std::chrono::milliseconds>(now - sentAt[nonce - 1]).count();
            t = s;
        }
    }
};

ServerQueryRound::ServerQueryRound() : m(new Impl) {}
ServerQueryRound::~ServerQueryRound() { m->Finish(); }

bool ServerQueryRound::Start(const std::vector<QueryTarget>& targets, int timeoutMs, bool lan) {
    m->Finish();
    m->targets = targets;
    m->out.assign(targets.size(), ServerInfo{});
    m->eps.assign(targets.size(), net::Endpoint{});
    m->resolved.assign(targets.size(), false);
    m->sentAt.assign(targets.size(), Impl::Clock::time_point{});
    m->timeoutMs = timeoutMs; m->lan = lan; m->resent = false;
    for (std::size_t i = 0; i < targets.size(); ++i) { m->out[i].host = targets[i].host; m->out[i].port = targets[i].port; }
    if (!net::Startup()) return false;
    m->netUp = true;
    m->done = false;
    if (!m->sock.Open()) { m->Finish(); return false; }
    if (lan) m->sock.EnableBroadcast();
    for (std::size_t i = 0; i < targets.size(); ++i)
        m->resolved[i] = !targets[i].host.empty() && targets[i].port &&
                         net::UdpSocket::Resolve(targets[i].host, targets[i].port, m->eps[i]);
    m->buf.resize(net::kMaxDatagram);
    m->SendAll(false);
    m->start = Impl::Clock::now();
    return true;
}

bool ServerQueryRound::Poll() {
    if (m->done) return false;
    net::Endpoint from; int n;
    while ((n = m->sock.RecvFrom(m->buf.data(), m->buf.size(), from)) != 0) {
        if (n < 0) break;   // e.g. Windows reports "port unreachable" from a dead server here
        m->Read(m->buf.data(), n, from);
    }
    bool allIn = !m->lan;
    for (std::size_t i = 0; i < m->targets.size() && allIn; ++i) if (m->resolved[i] && !m->out[i].responded) allIn = false;
    const int elapsed = (int)std::chrono::duration_cast<std::chrono::milliseconds>(Impl::Clock::now() - m->start).count();
    if (allIn || elapsed >= m->timeoutMs) { m->Finish(); return false; }
    if (!m->resent && elapsed >= m->timeoutMs / 3) { m->SendAll(true); m->resent = true; }   // a lost packet gets a second chance
    return true;
}

bool ServerQueryRound::Done() const { return m->done; }
const std::vector<ServerInfo>& ServerQueryRound::Results() const { return m->out; }

std::vector<ServerInfo> QueryServers(const std::vector<QueryTarget>& targets, int timeoutMs, bool lan) {
    ServerQueryRound round;
    if (!round.Start(targets, timeoutMs, lan)) return round.Results();
    while (round.Poll()) NapMs(2);
    return round.Results();
}

// ---- who is playing: the two-step player query, one round (QueryPlayers runs it to its end) ---------------------------

struct PlayerQueryRound::Impl {
    using Clock = std::chrono::steady_clock;
    net::UdpSocket sock;
    net::Endpoint ep;
    std::uint32_t challenge = 0;
    Clock::time_point start{}, lastSend{};
    int timeoutMs = 0;
    bool done = true, ok = false, netUp = false;
    std::vector<ServerPlayer> players;
    std::vector<std::uint8_t> buf;

    void Finish() {
        if (done) return;
        done = true;
        sock.Close();
        if (netUp) { net::Shutdown(); netUp = false; }
    }
    void Send() {
        net::Packet p(kMsgPlayerQuery);
        p.Write(std::string(net::kQueryMagic)); p.Write(challenge);
        std::vector<std::uint8_t> b(p.Data(), p.Data() + p.Size());
        if (b.size() < net::kQueryMinSize) b.resize(net::kQueryMinSize, 0);
        sock.SendTo(ep, b.data(), b.size());
        lastSend = Clock::now();
    }
};

PlayerQueryRound::PlayerQueryRound() : m(new Impl) {}
PlayerQueryRound::~PlayerQueryRound() { m->Finish(); }

bool PlayerQueryRound::Start(const std::string& host, std::uint16_t port, int timeoutMs) {
    m->Finish();
    m->players.clear(); m->ok = false; m->challenge = 0; m->timeoutMs = timeoutMs;
    if (!net::Startup()) return false;
    m->netUp = true;
    m->done = false;
    if (!m->sock.Open() || !net::UdpSocket::Resolve(host, port, m->ep)) { m->Finish(); return false; }
    m->buf.resize(net::kMaxDatagram);
    m->start = Impl::Clock::now();
    m->Send();
    return true;
}

bool PlayerQueryRound::Poll() {
    if (m->done) return false;
    net::Endpoint from; int n;
    while ((n = m->sock.RecvFrom(m->buf.data(), m->buf.size(), from)) != 0) {
        if (n < 0) break;
        if (!(from == m->ep)) continue;
        net::Packet p(m->buf.data(), (std::size_t)n);
        const std::uint8_t type = p.ReadU8();
        if (p.ReadString() != net::kQueryMagic) continue;
        if (type == kMsgPlayerChallenge) {
            m->challenge = p.ReadU32();
            if (p.Ok()) m->Send();
        } else if (type == kMsgPlayerList) {
            const std::uint32_t count = p.ReadU32();
            std::vector<ServerPlayer> list;
            for (std::uint32_t i = 0; i < count && i < 256 && p.Ok(); ++i) {
                ServerPlayer sp; sp.name = p.ReadString(); sp.userId = p.ReadString();
                sp.score = p.ReadI32(); sp.seconds = p.ReadF32();
                list.push_back(sp);
            }
            if (p.Ok()) { m->players = std::move(list); m->ok = true; m->Finish(); return false; }
        }
    }
    const auto now = Impl::Clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m->start).count() >= m->timeoutMs) { m->Finish(); return false; }
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m->lastSend).count() >= m->timeoutMs / 3)
        m->Send();   // a lost packet gets another go
    return true;
}

bool PlayerQueryRound::Answered() const { return m->ok; }
const std::vector<ServerPlayer>& PlayerQueryRound::Players() const { return m->players; }

bool QueryPlayers(const std::string& host, std::uint16_t port, std::vector<ServerPlayer>& out, int timeoutMs) {
    out.clear();
    PlayerQueryRound round;
    if (!round.Start(host, port, timeoutMs)) return false;
    while (round.Poll()) NapMs(2);
    out = round.Players();
    return round.Answered();
}

std::string LocalNetworkAddress() {
    if (!net::Startup()) return {};
    std::string out;
#if defined(_WIN32)
    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    const bool ok = s != INVALID_SOCKET;
#else
    int s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    const bool ok = s >= 0;
#endif
    if (ok) {
        // "Connecting" a UDP socket picks the outgoing interface without sending anything.
        sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(53);
        to.sin_addr.s_addr = htonl(0x08080808u);
        if (::connect(s, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == 0) {
            sockaddr_in me{};
#if defined(_WIN32)
            int len = sizeof(me);
#else
            socklen_t len = sizeof(me);
#endif
            if (::getsockname(s, reinterpret_cast<sockaddr*>(&me), &len) == 0 && me.sin_addr.s_addr != 0)
                out = Dotted(ntohl(me.sin_addr.s_addr));
        }
#if defined(_WIN32)
        closesocket(s);
#else
        ::close(s);
#endif
    }
    net::Shutdown();
    return out;
}

} // namespace okay
