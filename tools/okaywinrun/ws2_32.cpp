// okay-winrun's own ws2_32 (Windows Sockets 2), on Linux sockets.
//
// Written from Microsoft's documentation of each function (WSAStartup and struct WSADATA's x64 layout, socket, bind,
// connect, listen, accept, send, recv, sendto, recvfrom, select with Windows' fd_set {fd_count; fd_array[64]} and its
// 32-bit struct timeval, ioctlsocket's FIONBIO and FIONREAD, setsockopt / getsockopt with Windows' option numbers
// (SOL_SOCKET is 0xFFFF; SO_RCVTIMEO is a DWORD of milliseconds), getaddrinfo's ADDRINFOA layout, the Windows Sockets
// error codes WSAEWOULDBLOCK ... and WSAGetLastError), and POSIX for the calls underneath. A SOCKET is the Linux
// descriptor number. Address families differ in number (AF_INET6 is 23 on Windows, 10 on Linux) and are translated in
// each sockaddr that goes in or out. Our own code.
#include "handles.hpp"
#include "winrun.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using SOCKET = uint64_t;
constexpr SOCKET kInvalidSocket = ~0ull;
constexpr int kSocketError = -1;
constexpr int kWinAfInet6 = 23;

// Windows Sockets error codes.
int WsaFromErrno(int e) {
    switch (e) {
        case EINTR: return 10004;
        case EBADF: case ENOTSOCK: return 10038;   // WSAENOTSOCK
        case EACCES: case EPERM: return 10013;
        case EFAULT: return 10014;
        case EINVAL: return 10022;
        case EMFILE: case ENFILE: return 10024;
        case EAGAIN: return 10035;                 // WSAEWOULDBLOCK (EWOULDBLOCK is the same value on Linux)
        case EINPROGRESS: return 10036;
        case EALREADY: return 10037;
        case EDESTADDRREQ: return 10039;
        case EMSGSIZE: return 10040;
        case EPROTOTYPE: return 10041;
        case ENOPROTOOPT: return 10042;
        case EPROTONOSUPPORT: return 10043;
        case ESOCKTNOSUPPORT: return 10044;
        case EOPNOTSUPP: return 10045;
        case EAFNOSUPPORT: return 10047;
        case EADDRINUSE: return 10048;
        case EADDRNOTAVAIL: return 10049;
        case ENETDOWN: return 10050;
        case ENETUNREACH: return 10051;
        case ENETRESET: return 10052;
        case ECONNABORTED: return 10053;
        case ECONNRESET: return 10054;
        case ENOBUFS: return 10055;
        case EISCONN: return 10056;
        case ENOTCONN: return 10057;
        case ESHUTDOWN: return 10058;
        case ETIMEDOUT: return 10060;
        case ECONNREFUSED: return 10061;
        case EHOSTDOWN: return 10064;
        case EHOSTUNREACH: return 10065;
        default: return 10022;
    }
}

int Fail() {
    SetLastErrorValue(static_cast<uint32_t>(WsaFromErrno(errno)));
    return kSocketError;
}
int Ok(int v) {
    SetLastErrorValue(0);
    return v;
}

int Fd(SOCKET s) { return s > INT32_MAX ? -1 : static_cast<int>(s); }

int ToLinuxFamily(int af) { return af == kWinAfInet6 ? AF_INET6 : af; }
int ToWinFamily(int af) { return af == AF_INET6 ? kWinAfInet6 : af; }

// A copy of the program's sockaddr with the family translated (the rest of sockaddr_in / sockaddr_in6 is laid out
// the same on both systems).
std::vector<uint8_t> InAddr(const void* addr, int len) {
    std::vector<uint8_t> a(addr && len > 0 ? static_cast<size_t>(len) : 0);
    if (!a.empty()) {
        std::memcpy(a.data(), addr, a.size());
        if (a.size() >= 2) {
            uint16_t fam;
            std::memcpy(&fam, a.data(), 2);
            fam = static_cast<uint16_t>(ToLinuxFamily(fam));
            std::memcpy(a.data(), &fam, 2);
        }
    }
    return a;
}
void OutAddr(void* addr, int* len, const sockaddr_storage& ss, socklen_t got) {
    if (!addr || !len) return;
    uint16_t fam = static_cast<uint16_t>(ToWinFamily(ss.ss_family));
    const size_t n = std::min<size_t>(static_cast<size_t>(*len), got);
    std::memcpy(addr, &ss, n);
    if (n >= 2) std::memcpy(addr, &fam, 2);
    *len = static_cast<int>(got);
}

// WSADATA on x64: wVersion, wHighVersion, iMaxSockets, iMaxUdpDg, lpVendorInfo, szDescription[257],
// szSystemStatus[129].
struct WsaData {
    uint16_t wVersion, wHighVersion, iMaxSockets, iMaxUdpDg;
    char* lpVendorInfo;
    char szDescription[257];
    char szSystemStatus[129];
};

int WINAPI WSAStartup(uint16_t version, WsaData* data) {
    if (!data) return 10014;  // WSAEFAULT
    std::memset(data, 0, sizeof *data);
    const uint8_t major = version & 0xFF, minor = version >> 8;
    if (major < 1 || (major == 1 && minor < 1)) return 10092;  // WSAVERNOTSUPPORTED
    data->wVersion = (major > 2 || (major == 2 && minor > 2)) ? 0x0202 : version;
    data->wHighVersion = 0x0202;
    std::strcpy(data->szDescription, "WinSock 2.0");
    std::strcpy(data->szSystemStatus, "Running");
    return 0;
}
int WINAPI WSACleanup() { return 0; }
int WINAPI WSAGetLastError() { return static_cast<int>(LastErrorValue()); }
void WINAPI WSASetLastError(int e) { SetLastErrorValue(static_cast<uint32_t>(e)); }

SOCKET WINAPI Socket(int af, int type, int protocol) {
    const int fd = ::socket(ToLinuxFamily(af), type | SOCK_CLOEXEC, protocol);
    if (fd < 0) { Fail(); return kInvalidSocket; }
    SetLastErrorValue(0);
    return static_cast<SOCKET>(fd);
}

int WINAPI CloseSocket(SOCKET s) { return ::close(Fd(s)) == 0 ? Ok(0) : Fail(); }

int WINAPI Bind(SOCKET s, const void* addr, int len) {
    const auto a = InAddr(addr, len);
    return ::bind(Fd(s), reinterpret_cast<const sockaddr*>(a.data()), static_cast<socklen_t>(a.size())) == 0 ? Ok(0) : Fail();
}
int WINAPI Connect(SOCKET s, const void* addr, int len) {
    const auto a = InAddr(addr, len);
    int r;
    do r = ::connect(Fd(s), reinterpret_cast<const sockaddr*>(a.data()), static_cast<socklen_t>(a.size())); while (r < 0 && errno == EINTR);
    if (r < 0 && errno == EINPROGRESS) errno = EAGAIN;  // a non-blocking connect reports WSAEWOULDBLOCK on Windows
    return r == 0 ? Ok(0) : Fail();
}
int WINAPI Listen(SOCKET s, int backlog) { return ::listen(Fd(s), backlog) == 0 ? Ok(0) : Fail(); }

SOCKET WINAPI Accept(SOCKET s, void* addr, int* len) {
    sockaddr_storage ss{};
    socklen_t got = sizeof ss;
    int fd;
    do fd = ::accept4(Fd(s), reinterpret_cast<sockaddr*>(&ss), &got, SOCK_CLOEXEC); while (fd < 0 && errno == EINTR);
    if (fd < 0) { Fail(); return kInvalidSocket; }
    OutAddr(addr, len, ss, got);
    SetLastErrorValue(0);
    return static_cast<SOCKET>(fd);
}

// Windows' MSG_OOB 1, MSG_PEEK 2, MSG_DONTROUTE 4 have the same values on Linux; MSG_WAITALL is 8 (Linux 0x100).
int Flags(int f) { return (f & 7) | ((f & 8) ? MSG_WAITALL : 0) | MSG_NOSIGNAL; }

int WINAPI Send(SOCKET s, const char* buf, int len, int flags) {
    ssize_t n;
    do n = ::send(Fd(s), buf, static_cast<size_t>(len), Flags(flags)); while (n < 0 && errno == EINTR);
    return n < 0 ? Fail() : Ok(static_cast<int>(n));
}
int WINAPI Recv(SOCKET s, char* buf, int len, int flags) {
    ssize_t n;
    do n = ::recv(Fd(s), buf, static_cast<size_t>(len), Flags(flags) & ~MSG_NOSIGNAL); while (n < 0 && errno == EINTR);
    return n < 0 ? Fail() : Ok(static_cast<int>(n));
}
int WINAPI SendTo(SOCKET s, const char* buf, int len, int flags, const void* to, int tolen) {
    const auto a = InAddr(to, tolen);
    ssize_t n;
    do n = ::sendto(Fd(s), buf, static_cast<size_t>(len), Flags(flags), a.empty() ? nullptr : reinterpret_cast<const sockaddr*>(a.data()),
                    static_cast<socklen_t>(a.size()));
    while (n < 0 && errno == EINTR);
    return n < 0 ? Fail() : Ok(static_cast<int>(n));
}
int WINAPI RecvFrom(SOCKET s, char* buf, int len, int flags, void* from, int* fromlen) {
    sockaddr_storage ss{};
    socklen_t got = sizeof ss;
    ssize_t n;
    do n = ::recvfrom(Fd(s), buf, static_cast<size_t>(len), Flags(flags) & ~MSG_NOSIGNAL, reinterpret_cast<sockaddr*>(&ss), &got);
    while (n < 0 && errno == EINTR);
    if (n < 0) return Fail();
    OutAddr(from, fromlen, ss, got);
    return Ok(static_cast<int>(n));
}

int WINAPI GetSockName(SOCKET s, void* addr, int* len) {
    sockaddr_storage ss{};
    socklen_t got = sizeof ss;
    if (!addr || !len) { errno = EFAULT; return Fail(); }
    if (::getsockname(Fd(s), reinterpret_cast<sockaddr*>(&ss), &got) != 0) return Fail();
    OutAddr(addr, len, ss, got);
    return Ok(0);
}
int WINAPI GetPeerName(SOCKET s, void* addr, int* len) {
    sockaddr_storage ss{};
    socklen_t got = sizeof ss;
    if (!addr || !len) { errno = EFAULT; return Fail(); }
    if (::getpeername(Fd(s), reinterpret_cast<sockaddr*>(&ss), &got) != 0) return Fail();
    OutAddr(addr, len, ss, got);
    return Ok(0);
}
int WINAPI Shutdown(SOCKET s, int how) { return ::shutdown(Fd(s), how) == 0 ? Ok(0) : Fail(); }

// Windows option numbers to Linux ones. Returns false for an option okay-winrun does not know.
bool MapOption(int level, int name, int& lvl, int& opt) {
    if (level == 0xFFFF) {  // SOL_SOCKET
        lvl = SOL_SOCKET;
        switch (name) {
            case 0x0004: opt = SO_REUSEADDR; return true;
            case 0x0008: opt = SO_KEEPALIVE; return true;
            case 0x0020: opt = SO_BROADCAST; return true;
            case 0x0080: opt = SO_LINGER; return true;
            case 0x1001: opt = SO_SNDBUF; return true;
            case 0x1002: opt = SO_RCVBUF; return true;
            case 0x1005: opt = SO_SNDTIMEO; return true;
            case 0x1006: opt = SO_RCVTIMEO; return true;
            case 0x1007: opt = SO_ERROR; return true;
            case 0x1008: opt = SO_TYPE; return true;
            default: return false;
        }
    }
    if (level == IPPROTO_TCP) { lvl = IPPROTO_TCP; if (name == 1) { opt = TCP_NODELAY; return true; } return false; }
    if (level == IPPROTO_IP) {
        lvl = IPPROTO_IP;
        switch (name) {
            case 4: opt = IP_TTL; return true;
            case 9: opt = IP_MULTICAST_IF; return true;
            case 10: opt = IP_MULTICAST_TTL; return true;
            case 11: opt = IP_MULTICAST_LOOP; return true;
            case 12: opt = IP_ADD_MEMBERSHIP; return true;
            case 13: opt = IP_DROP_MEMBERSHIP; return true;
            default: return false;
        }
    }
    if (level == IPPROTO_IPV6) {
        lvl = IPPROTO_IPV6;
        if (name == 27) { opt = IPV6_V6ONLY; return true; }
        return false;
    }
    return false;
}

int WINAPI SetSockOpt(SOCKET s, int level, int name, const char* value, int len) {
    int lvl, opt;
    if (!MapOption(level, name, lvl, opt)) { errno = ENOPROTOOPT; return Fail(); }
    if (lvl == SOL_SOCKET && (opt == SO_RCVTIMEO || opt == SO_SNDTIMEO)) {  // a DWORD of milliseconds on Windows
        uint32_t ms = 0;
        if (len >= 4) std::memcpy(&ms, value, 4);
        timeval tv{static_cast<time_t>(ms / 1000), static_cast<suseconds_t>((ms % 1000) * 1000)};
        return ::setsockopt(Fd(s), lvl, opt, &tv, sizeof tv) == 0 ? Ok(0) : Fail();
    }
    if (lvl == SOL_SOCKET && opt == SO_LINGER) {  // struct linger: two u_shorts on Windows, two ints on Linux
        uint16_t onoff = 0, secs = 0;
        if (len >= 4) { std::memcpy(&onoff, value, 2); std::memcpy(&secs, value + 2, 2); }
        linger l{onoff, secs};
        return ::setsockopt(Fd(s), lvl, opt, &l, sizeof l) == 0 ? Ok(0) : Fail();
    }
    int v = 0;  // Windows lets a BOOL option be one byte
    if (len >= 4) std::memcpy(&v, value, 4);
    else if (len >= 1) v = static_cast<unsigned char>(value[0]);
    if (len > 4) return ::setsockopt(Fd(s), lvl, opt, value, static_cast<socklen_t>(len)) == 0 ? Ok(0) : Fail();
    return ::setsockopt(Fd(s), lvl, opt, &v, sizeof v) == 0 ? Ok(0) : Fail();
}

int WINAPI GetSockOpt(SOCKET s, int level, int name, char* value, int* len) {
    int lvl, opt;
    if (!value || !len) { errno = EFAULT; return Fail(); }
    if (!MapOption(level, name, lvl, opt)) { errno = ENOPROTOOPT; return Fail(); }
    if (lvl == SOL_SOCKET && (opt == SO_RCVTIMEO || opt == SO_SNDTIMEO)) {
        timeval tv{};
        socklen_t n = sizeof tv;
        if (::getsockopt(Fd(s), lvl, opt, &tv, &n) != 0) return Fail();
        const uint32_t ms = static_cast<uint32_t>(tv.tv_sec * 1000 + tv.tv_usec / 1000);
        if (*len < 4) { errno = EFAULT; return Fail(); }
        std::memcpy(value, &ms, 4);
        *len = 4;
        return Ok(0);
    }
    int v = 0;
    socklen_t n = sizeof v;
    if (::getsockopt(Fd(s), lvl, opt, &v, &n) != 0) return Fail();
    if (lvl == SOL_SOCKET && opt == SO_ERROR && v) v = WsaFromErrno(v);
    if (*len < 4) { errno = EFAULT; return Fail(); }
    std::memcpy(value, &v, 4);
    *len = 4;
    return Ok(0);
}

// FIONBIO (0x8004667E): non-blocking on or off; FIONREAD (0x4004667F): bytes waiting.
int WINAPI IoctlSocket(SOCKET s, int32_t cmd, uint32_t* arg) {
    const int fd = Fd(s);
    if (static_cast<uint32_t>(cmd) == 0x8004667Eu) {
        const int fl = fcntl(fd, F_GETFL);
        if (fl < 0) return Fail();
        const int want = (arg && *arg) ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK);
        return fcntl(fd, F_SETFL, want) == 0 ? Ok(0) : Fail();
    }
    if (static_cast<uint32_t>(cmd) == 0x4004667Fu) {
        int n = 0;
        if (::ioctl(fd, FIONREAD, &n) != 0) return Fail();
        if (arg) *arg = static_cast<uint32_t>(n);
        return Ok(0);
    }
    errno = EINVAL;
    return Fail();
}

// WSAIoctl: FIONBIO and FIONREAD as ioctlsocket does them (a 4-byte input or output), and SIO_UDP_CONNRESET
// (0x9800000C, a 4-byte BOOL): whether a UDP socket reports a port-unreachable reply as WSAECONNRESET on its next
// receive. An unconnected Linux UDP socket never reports one, which is the "off" setting programs ask for; asking for
// "on" is accepted too (the report only exists on Windows). Overlapped calls are not supported. Other codes:
// WSAEOPNOTSUPP. Written from Microsoft's WSAIoctl and "Winsock IOCTLs" pages.
int WINAPI WSAIoctl(SOCKET s, uint32_t code, void* in, uint32_t inLen, void* out, uint32_t outLen, uint32_t* returned,
                    void* overlapped, void* completion) {
    if (Fd(s) < 0) { errno = EBADF; return Fail(); }
    if (overlapped || completion) { SetLastErrorValue(10045); return kSocketError; }  // WSAEOPNOTSUPP
    if (returned) *returned = 0;
    if (code == 0x8004667Eu) {  // FIONBIO
        if (!in || inLen < 4) { errno = EFAULT; return Fail(); }
        return IoctlSocket(s, static_cast<int32_t>(code), static_cast<uint32_t*>(in));
    }
    if (code == 0x4004667Fu) {  // FIONREAD
        if (!out || outLen < 4) { errno = EFAULT; return Fail(); }
        const int rc = IoctlSocket(s, static_cast<int32_t>(code), static_cast<uint32_t*>(out));
        if (rc == 0 && returned) *returned = 4;
        return rc;
    }
    if (code == 0x9800000Cu) {  // SIO_UDP_CONNRESET
        if (!in || inLen < 4) { errno = EFAULT; return Fail(); }
        return Ok(0);
    }
    SetLastErrorValue(10045);
    return kSocketError;
}

// Windows' fd_set: a count, then up to 64 SOCKETs. struct timeval: two 32-bit longs.
struct WinFdSet {
    uint32_t fd_count;
    SOCKET fd_array[64];
};
struct WinTimeval {
    int32_t tv_sec, tv_usec;
};

int WINAPI Select(int /*nfds*/, WinFdSet* readSet, WinFdSet* writeSet, WinFdSet* exceptSet, const WinTimeval* timeout) {
    std::vector<pollfd> polls;
    auto add = [&](WinFdSet* set, short events) {
        if (!set) return;
        for (uint32_t i = 0; i < set->fd_count && i < 64; ++i) {
            const int fd = Fd(set->fd_array[i]);
            bool found = false;
            for (pollfd& p : polls) if (p.fd == fd) { p.events |= events; found = true; }
            if (!found) polls.push_back(pollfd{fd, events, 0});
        }
    };
    add(readSet, POLLIN);
    add(writeSet, POLLOUT);
    add(exceptSet, POLLPRI);
    if (polls.empty()) { errno = EINVAL; return Fail(); }  // Windows refuses a select with no sockets (WSAEINVAL)
    const int ms = timeout ? timeout->tv_sec * 1000 + timeout->tv_usec / 1000 : -1;
    int r;
    do r = ::poll(polls.data(), polls.size(), ms); while (r < 0 && errno == EINTR);
    if (r < 0) return Fail();
    for (const pollfd& p : polls)
        if (p.revents & POLLNVAL) { errno = ENOTSOCK; return Fail(); }
    int total = 0;
    auto keep = [&](WinFdSet* set, short mask) {
        if (!set) return;
        uint32_t out = 0;
        for (uint32_t i = 0; i < set->fd_count && i < 64; ++i) {
            const int fd = Fd(set->fd_array[i]);
            for (const pollfd& p : polls)
                if (p.fd == fd && (p.revents & mask)) { set->fd_array[out++] = set->fd_array[i]; break; }
        }
        set->fd_count = out;
        total += static_cast<int>(out);
    };
    keep(readSet, POLLIN | POLLHUP | POLLERR);
    keep(writeSet, POLLOUT | POLLERR);
    keep(exceptSet, POLLPRI);
    return Ok(total);
}

// __WSAFDIsSet: what the FD_ISSET macro calls.
int WINAPI WSAFDIsSet(SOCKET s, WinFdSet* set) {
    if (!set) return 0;
    for (uint32_t i = 0; i < set->fd_count && i < 64; ++i)
        if (set->fd_array[i] == s) return 1;
    return 0;
}

uint16_t WINAPI Htons(uint16_t v) { return htons(v); }
uint16_t WINAPI Ntohs(uint16_t v) { return ntohs(v); }
uint32_t WINAPI Htonl(uint32_t v) { return htonl(v); }
uint32_t WINAPI Ntohl(uint32_t v) { return ntohl(v); }

// inet_addr: a dotted IPv4 address in network order, or INADDR_NONE.
uint32_t WINAPI InetAddr(const char* text) {
    in_addr a{};
    if (!text || inet_aton(text, &a) == 0) return 0xFFFFFFFFu;
    return a.s_addr;
}
char* WINAPI InetNtoa(in_addr a) {
    static thread_local char buf[16];
    const auto* b = reinterpret_cast<const uint8_t*>(&a.s_addr);
    std::snprintf(buf, sizeof buf, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return buf;
}
int WINAPI InetPton(int af, const char* src, void* dst) {
    const int r = ::inet_pton(ToLinuxFamily(af), src, dst);
    if (r < 0) { errno = EAFNOSUPPORT; Fail(); }
    return r;
}
const char* WINAPI InetNtop(int af, const void* src, char* dst, size_t size) {
    const char* r = ::inet_ntop(ToLinuxFamily(af), src, dst, static_cast<socklen_t>(size));
    if (!r) Fail();
    return r;
}

int WINAPI GetHostName(char* name, int len) {
    if (!name || len <= 0) { errno = EFAULT; return Fail(); }
    return ::gethostname(name, static_cast<size_t>(len)) == 0 ? Ok(0) : Fail();
}

// ADDRINFOA on Windows: ai_flags, ai_family, ai_socktype, ai_protocol, ai_addrlen (size_t), ai_canonname, ai_addr,
// ai_next (Linux has ai_addr before ai_canonname).
struct WinAddrInfo {
    int ai_flags, ai_family, ai_socktype, ai_protocol;
    size_t ai_addrlen;
    char* ai_canonname;
    void* ai_addr;
    WinAddrInfo* ai_next;
};

int EaiToWsa(int e) {
    switch (e) {
        case EAI_AGAIN: return 11002;      // WSATRY_AGAIN
        case EAI_BADFLAGS: return 10022;   // WSAEINVAL
        case EAI_FAIL: return 11003;       // WSANO_RECOVERY
        case EAI_FAMILY: return 10047;     // WSAEAFNOSUPPORT
        case EAI_MEMORY: return 8;         // WSA_NOT_ENOUGH_MEMORY
        case EAI_NONAME: return 11001;     // WSAHOST_NOT_FOUND
        case EAI_SERVICE: return 10109;    // WSATYPE_NOT_FOUND
        case EAI_SOCKTYPE: return 10044;   // WSAESOCKTNOSUPPORT
        default: return 11003;
    }
}

void WINAPI FreeAddrInfo(WinAddrInfo* info) {
    while (info) {
        WinAddrInfo* next = info->ai_next;
        std::free(info->ai_canonname);
        std::free(info->ai_addr);
        std::free(info);
        info = next;
    }
}

int WINAPI GetAddrInfo(const char* node, const char* service, const WinAddrInfo* hints, WinAddrInfo** result) {
    if (!result) return 10022;
    *result = nullptr;
    addrinfo h{};
    if (hints) {
        h.ai_flags = hints->ai_flags & 0x7;  // AI_PASSIVE 1, AI_CANONNAME 2, AI_NUMERICHOST 4: the same on Linux
        if (hints->ai_flags & 0x8) h.ai_flags |= AI_NUMERICSERV;
        if (hints->ai_flags & 0x800) h.ai_flags |= AI_V4MAPPED;
        if (hints->ai_flags & 0x100) h.ai_flags |= AI_ALL;
        if (hints->ai_flags & 0x400) h.ai_flags |= AI_ADDRCONFIG;
        h.ai_family = ToLinuxFamily(hints->ai_family);
        h.ai_socktype = hints->ai_socktype;
        h.ai_protocol = hints->ai_protocol;
    }
    addrinfo* list = nullptr;
    const int rc = ::getaddrinfo(node, service, hints ? &h : nullptr, &list);
    if (rc != 0) {
        const int e = EaiToWsa(rc);
        SetLastErrorValue(static_cast<uint32_t>(e));
        return e;
    }
    WinAddrInfo** tail = result;
    for (addrinfo* a = list; a; a = a->ai_next) {
        auto* w = static_cast<WinAddrInfo*>(std::calloc(1, sizeof(WinAddrInfo)));
        if (!w) break;
        w->ai_flags = a->ai_flags & 0x7;
        w->ai_family = ToWinFamily(a->ai_family);
        w->ai_socktype = a->ai_socktype;
        w->ai_protocol = a->ai_protocol;
        w->ai_addrlen = a->ai_addrlen;
        if (a->ai_canonname) w->ai_canonname = strdup(a->ai_canonname);
        if (a->ai_addr) {
            w->ai_addr = std::malloc(a->ai_addrlen);
            if (w->ai_addr) {
                std::memcpy(w->ai_addr, a->ai_addr, a->ai_addrlen);
                const uint16_t fam = static_cast<uint16_t>(ToWinFamily(a->ai_addr->sa_family));
                std::memcpy(w->ai_addr, &fam, 2);
            }
        }
        *tail = w;
        tail = &w->ai_next;
    }
    ::freeaddrinfo(list);
    return Ok(0);
}

#define X(name, fn) {"ws2_32.dll", name, reinterpret_cast<void*>(fn)}
const Export kWinsock[] = {
    X("WSAStartup", &WSAStartup), X("WSACleanup", &WSACleanup), X("WSAGetLastError", &WSAGetLastError),
    X("WSASetLastError", &WSASetLastError), X("socket", &Socket), X("closesocket", &CloseSocket), X("bind", &Bind),
    X("connect", &Connect), X("listen", &Listen), X("accept", &Accept), X("send", &Send), X("recv", &Recv),
    X("sendto", &SendTo), X("recvfrom", &RecvFrom), X("getsockname", &GetSockName), X("getpeername", &GetPeerName),
    X("shutdown", &Shutdown), X("setsockopt", &SetSockOpt), X("getsockopt", &GetSockOpt),
    X("ioctlsocket", &IoctlSocket), X("WSAIoctl", &WSAIoctl), X("select", &Select), X("__WSAFDIsSet", &WSAFDIsSet), X("htons", &Htons),
    X("ntohs", &Ntohs), X("htonl", &Htonl), X("ntohl", &Ntohl), X("inet_addr", &InetAddr), X("inet_ntoa", &InetNtoa),
    X("inet_pton", &InetPton), X("inet_ntop", &InetNtop), X("gethostname", &GetHostName),
    X("getaddrinfo", &GetAddrInfo), X("freeaddrinfo", &FreeAddrInfo),
};
#undef X
const RegisterExports<sizeof(kWinsock) / sizeof(kWinsock[0])> gWinsock(kWinsock);

}  // namespace
}  // namespace okaywinrun
