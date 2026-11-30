#include "okay/AntiCheat/CheatSim.hpp"
#include "okay/Net/NetworkManager.hpp"
#include "okay/Net/Packet.hpp"
#include "okay/Net/UdpSocket.hpp"
#include "okay/AntiCheat/AntiCheatLog.hpp"
#include "okay/AntiCheat/AntiCheatHardware.hpp"   // okayac::DeviceId (the bans scenario's made-up machines)
#include "okay/AntiCheat/ClientDetectors.hpp"     // the client detectors the new steps run for real
#include "okay/AntiCheat/RulePack.hpp"
#include "okay/Net/SecureChannel.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Components/CharacterController3D.hpp"   // the spoof scenario's player character
#include "okay/Core/Log.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>   // Sleep: MinGW's win32 thread model has no <thread> (CLAUDE.md rule 21a)
#else
#  include <unistd.h>
#  include <fcntl.h>
#  include <signal.h>
#  include <sys/mman.h>
#  include <sys/wait.h>
#endif
#include <cstring>
#if defined(__GNUC__)
#  define OKAY_CHEATSIM_NOINLINE __attribute__((noinline, used))
#else
#  define OKAY_CHEATSIM_NOINLINE __declspec(noinline)
#endif

namespace okay {

namespace fs = std::filesystem;

const char* CheatSimDefaultRules() {
    return
        "enabled true\n"
        "maxSyncSpeed 8\n"
        "maxRpcsPerSecond 10\n"
        "kickAfterViolations 4\n"
        "serverVar score\n"
        "clientVar player.\n"
        "weapon rifle\n"
        "maxHitRange 100\n"
        "detect.enabled true\n"
        "detect.maxSpeed 8\n"
        "detect.kickAt 60\n"
        "detect.banAt 140\n";
}

namespace {

// Message numbers of the wire protocol (the same values as NetworkManager.cpp's private enum).
enum : std::uint8_t { kJoin = 1, kWelcome = 2, kState = 3, kLeave = 5, kMessage = 6, kSyncVar = 8, kReject = 12, kKicked = 13, kInputCmd = 28 };

void Nap(int ms = 1) {
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000u);
#endif
}

// One headless server with the rules on, and what it reported.
struct Server {
    Scene scene{"CheatSimServer"};
    NetworkManager* net = nullptr;
    std::vector<CheatReport> reports;
    std::vector<NetworkManager::AntiCheatKick> kicks;
    std::map<std::string, int> evidence;   // detector evidence by kind name
    bool Open(const std::string& rules, const std::string& dir, bool encrypt = false) {
        scene.physicsEnabled = false;
        net = scene.CreateGameObject("Net")->AddComponent<NetworkManager>();
        net->interpolationRate = 0.0f;
        net->maxMoveSpeed = 8.0f;       // the move check: faster is corrected and counted
        net->maxMessagesPerSecond = 0;  // the anti-cheat's own limits are the ones on show
        net->encryption = encrypt;      // plain packets unless asked (the bans scenario needs sealed joins)
        AntiCheatSettings s;
        std::string err;
        if (!AntiCheatSettings::Parse(rules, s, &err)) { lastError = err; return false; }
        if (s.banFile.empty()) s.banFile = dir + "/okay_bans.txt";
        if (s.auditLog.empty()) s.auditLog = dir + "/okay_anticheat_audit.log";
        net->anticheat.settings = s;
        net->SetCheatHandler([this](const CheatReport& r) { reports.push_back(r); });
        net->anticheat.detector.onEvidence = [this](std::uint32_t, const Evidence& e) { ++evidence[DetectKindName(e.kind)]; };
        net->SetAntiCheatKickHandler([this](const NetworkManager::AntiCheatKick& k) { kicks.push_back(k); });
        if (!net->StartServer(0)) { lastError = "couldn't open a UDP port on this machine"; return false; }
        scene.Start();
        return true;
    }
    void Pump(int frames, float dt = 0.02f) { for (int i = 0; i < frames; ++i) { scene.Update(dt); Nap(); } }
    ~Server() { if (net) net->Stop(); }
    std::string lastError;
};

// A client that is only packets: it can say anything a modified game could.
struct Rogue {
    net::UdpSocket sock;
    net::Endpoint to{};
    std::uint32_t id = 0;
    bool welcomed = false, kicked = false, rejected = false;
    std::string rejectReason, kickReason;
    bool Open(std::uint16_t port) {
        if (!sock.Open() || !sock.Bind(0)) return false;
        to = net::Endpoint{0x7F000001u, port};
        return true;
    }
    void Send(const net::Packet& p) { sock.SendTo(to, p.Data(), p.Size()); }
    void Join(const std::string& name) {
        net::Packet p(kJoin);
        p.Write(name); p.Write(std::string()); p.Write(std::string()); p.Write(std::string()); p.Write(std::string());
        Send(p);
    }
    void Move(float x, float y, float z) {
        net::Packet p(kState);
        p.Write(id); p.Write(x); p.Write(y); p.Write(z); p.Write(std::uint8_t('@'));
        Send(p);
    }
    void Msg(const std::string& channel, const std::string& data) {
        net::Packet p(kMessage);
        p.Write(id); p.Write(channel); p.Write(data);
        Send(p);
    }
    // Input packets (InputCmd) for `pawn`, one command per server tick from `first` to `last` (at most the last 8),
    // with the PlayerInput buttons `bitsFor(tick)` pressed. Returns how many of those ticks had a button pressed.
    template <class BitsFor>
    int InputTicks(const std::string& pawn, std::uint32_t first, std::uint32_t last, std::uint32_t& seq, BitsFor bitsFor) {
        const std::uint8_t n = (std::uint8_t)std::min<std::uint32_t>(8, last - first + 1);
        net::Packet p(kInputCmd);
        p.Write(pawn); p.Write(n);
        int pressed = 0;
        for (std::uint32_t tk = last + 1 - n; tk <= last; ++tk) {
            const std::uint32_t bits = bitsFor(tk);
            p.Write(tk); p.Write(++seq);
            p.Write(0.0f); p.Write(0.0f); p.Write(0.0f); p.Write(0.0f);
            p.Write(std::uint32_t(0)); p.Write(bits);
            if (bits) ++pressed;
        }
        Send(p);
        return pressed;
    }
    void Var(const std::string& key, const std::string& value) {
        net::Packet p(kSyncVar);
        p.Write(key); p.Write(value);
        Send(p);
    }
    void Listen() {
        std::uint8_t buf[2048]; net::Endpoint from; int n;
        while ((n = sock.RecvFrom(buf, sizeof buf, from)) > 0) {
            net::Packet p(buf, (std::size_t)n);
            const std::uint8_t t = p.ReadU8();
            if (t == kWelcome) { id = p.ReadU32(); welcomed = true; }
            else if (t == kReject) { rejected = true; rejectReason = p.ReadString(); }
            else if (t == kKicked) { kicked = true; kickReason = p.ReadString(); }
        }
    }
};

// The rogue asks to join and the honest client is already connecting: run `pump` until both are in (true) or give up.
template <class Rogue_, class Honest_, class Pump>
bool JoinBoth(Rogue_& rogue, Honest_& honest, Pump&& pump) {
    rogue.Join("Rogue");
    for (int i = 0; i < 300 && !(rogue.welcomed && honest.net->Joined()); ++i) pump(1);
    return rogue.welcomed && honest.net->Joined();
}

// A normal player: the real client class, chatting politely.
struct Honest {
    Scene scene{"CheatSimHonest"};
    NetworkManager* net = nullptr;
    bool Open(std::uint16_t port) {
        scene.physicsEnabled = false;
        net = scene.CreateGameObject("Net")->AddComponent<NetworkManager>();
        net->interpolationRate = 0.0f;
        net->encryption = false;
        if (!net->StartClient("127.0.0.1", port)) return false;
        scene.Start();
        return true;
    }
    ~Honest() { if (net) net->Stop(); }
};

struct Scenario {
    const char* name;
    const char* what;
};
const Scenario kScenarios[] = {
    {"speed", "moves 60 units a second where 8 is the limit"},
    {"teleport", "jumps 500 units in one step, again and again"},
    {"garbage", "sends positions and messages made of NaN, infinity and huge numbers"},
    {"servervar", "writes the server-only variable 'score' to give itself points"},
    {"flood", "sends 300 chat messages in a burst"},
    {"hitclaim", "claims hits with a weapon the server doesn't know"},
    {"macro", "presses a button 30 times at exactly 250 ms (a macro), in real input packets on the server's input path"},
    {"ban", "keeps cheating until it is banned, then the server restarts and it tries to rejoin"},
    {"bans", "is banned by account, by address range and by device (then gets a new disk); each ban is lifted again"},
    {"spoof", "forges input packets from the normal player's address (no session cookie, then a wrong one) to walk that player's character"},
    {"rulepack", "gets rule packs: a signed newer one, one changed after signing, an older one (rollback) and an unsigned one"},
    {"memory", "patches its own game code in memory (one byte), and the game asks for a ban"},
    {"inject", "has executable memory outside every module and loads a known cheat module"},
    {"handle", "runs a helper program that holds the game's memory open with read and write rights"},
    {"automation", "replays a recorded two-button macro (the same four presses with identical timing), in real input packets"},
    {"devtool", "runs a program the rule pack flags as a developer tool (a debugger), and the pack even asks for a ban"},
};

// A real client (NetworkManager) that tries to join and reports what happened.
struct Joiner {
    Scene scene{"CheatSimJoiner"};
    NetworkManager* net = nullptr;
    void Open(std::uint16_t port, const std::string& token, const std::string& device, bool encrypt) {
        scene.physicsEnabled = false;
        net = scene.CreateGameObject("Net")->AddComponent<NetworkManager>();
        net->interpolationRate = 0.0f;
        net->encryption = encrypt;
        net->authTokenToAnyHost = !token.empty();
        if (!token.empty()) net->SetAuthToken(token);
        net->deviceId = device;
        scene.Start();
        net->StartClient("127.0.0.1", port);
    }
    ~Joiner() { if (net) net->Stop(); }
};

// The bans scenario: the server's own ban list with every kind of ban, through NetworkManager::AddBan / RemoveBan
// (what game code and the --ban tool use). Returns true when every step behaved; `log` gets a line per step.
bool RunBansScenario(const std::string& rules, const std::string& dir, std::vector<std::string>& log) {
    const bool crypto = net::SecureChannel::Available();   // a device id only travels inside a sealed (encrypted) join
    Server srv;
    if (!srv.Open(rules, dir, crypto)) { log.push_back("server did not start: " + srv.lastError); return false; }
    // Sign-ins for the scenario: the token "acct-<name>" is the account <name> (a real server checks a real token).
    srv.net->SetTokenVerifier([](const std::string& token, std::string& uid) {
        if (token.rfind("acct-", 0) != 0) return false;
        uid = token.substr(5);
        return !uid.empty();
    });
    bool allOk = true;
    // One join attempt: true = let in; `why` = the refusal or kick text.
    auto tryJoin = [&](const std::string& token, const std::string& device, std::string& why) {
        // Every attempt here comes from 127.0.0.1, and the server's join limit (5 attempts in 10 s per address) is
        // real: let 11 s of server time pass first, as if the attempts were spread out.
        for (int i = 0; i < 22; ++i) srv.scene.Update(0.5f);
        Joiner j;
        j.Open(srv.net->ServerPort(), token, device, crypto);
        for (int i = 0; i < 300 && !j.net->Joined() && j.net->JoinRejectReason().empty(); ++i) {
            srv.scene.Update(0.02f); j.scene.Update(0.02f); Nap();
        }
        why = j.net->JoinRejectReason();
        return j.net->Joined();
    };
    auto step = [&](const std::string& what, bool ok, const std::string& detail) {
        log.push_back(std::string(ok ? "ok   " : "FAIL ") + what + (detail.empty() ? "" : ": " + detail));
        allOk = allOk && ok;
    };
    std::string why;

    // 1. Account ban, timed, with a reason and who made it.
    srv.net->AddBan("u:sim-cheater", 2.0, "aimbot seen by an admin", "cheat-sim");
    bool in = tryJoin("acct-sim-cheater", "", why);
    step("account ban refuses the banned account", !in && why.find("account ban") != std::string::npos && why.find("aimbot") != std::string::npos && why.find("until") != std::string::npos, why);
    in = tryJoin("acct-sim-friend", "", why);
    step("another account on the same machine still gets in", in, why);
    srv.net->RemoveBan("u:sim-cheater");
    in = tryJoin("acct-sim-cheater", "", why);
    step("after the unban the account gets in", in, why);

    // 2. Address range ban (IPv4 CIDR; the simulator runs on 127.0.0.1).
    srv.net->AddBan("ip:127.0.0.0/8", 1.0, "cheat farm on this network", "cheat-sim");
    in = tryJoin("acct-sim-friend", "", why);
    step("address range ban refuses everyone from that range, signed in or not", !in && why.find("address ban") != std::string::npos, why);
    srv.net->RemoveBan("ip:127.0.0.0/8");
    in = tryJoin("acct-sim-friend", "", why);
    step("after the unban the address gets in", in, why);

    // 3. Device ban with a fuzzy match. Made-up machines: only their salted hashes are used, like a real game's.
    if (crypto) {
        okayac::HardwareInfo a, aNewDisk, b;
        a.parts = {{"machine_guid", "3f2504e0-4f89-11d3-9a0c-0305e82c3301"}, {"volume_serial", "1a2b3c4d"}, {"cpu", "GenuineIntel Sim CPU"}};
        aNewDisk.parts = {{"machine_guid", "3f2504e0-4f89-11d3-9a0c-0305e82c3301"}, {"volume_serial", "99999999"}, {"cpu", "GenuineIntel Sim CPU"}};
        b.parts = {{"machine_guid", "6fa459ea-ee8a-3ca4-894e-db77e160355e"}, {"volume_serial", "55aa55aa"}, {"cpu", "GenuineIntel Sim CPU"}};
        const std::string idA = okayac::DeviceId(a, "CheatSim"), idA2 = okayac::DeviceId(aNewDisk, "CheatSim"), idB = okayac::DeviceId(b, "CheatSim");
        srv.net->AddBan("hw:" + idA, 0.0, "wallhack", "cheat-sim");
        in = tryJoin("acct-sim-newaccount", idA, why);
        step("device ban refuses the machine even on a new account", !in && why.find("device ban") != std::string::npos, why);
        in = tryJoin("acct-sim-newaccount", idA2, why);
        step("...and after a new disk (the machine id is the same)", !in && why.find("device ban") != std::string::npos, why);
        in = tryJoin("acct-sim-other", idB, why);
        step("another machine with the same CPU model gets in", in, why);
        srv.net->RemoveBan("hw:" + idA);
        in = tryJoin("acct-sim-newaccount", idA, why);
        step("after the unban the machine gets in", in, why);
    } else {
        log.push_back("skip device ban: this build has no libsodium, so there is no sealed join to carry the device id");
    }

    // 4. A ban made while the player is in the game kicks it, with the reason.
    {
        for (int i = 0; i < 22; ++i) srv.scene.Update(0.5f);
        Joiner j;
        j.Open(srv.net->ServerPort(), "acct-sim-late", "", crypto);
        for (int i = 0; i < 300 && !j.net->Joined(); ++i) { srv.scene.Update(0.02f); j.scene.Update(0.02f); Nap(); }
        srv.net->AddBan("u:sim-late", 0.0, "caught on replay", "cheat-sim");
        for (int i = 0; i < 50 && !j.net->WasKicked(); ++i) { srv.scene.Update(0.02f); j.scene.Update(0.02f); Nap(); }
        step("a ban made during play kicks the player with the reason", j.net->WasKicked() && j.net->KickReason().find("caught on replay") != std::string::npos, j.net->KickReason());
    }

    // 5. A timed ban ends by itself (three seconds here; ban times are whole seconds of the wall clock).
    srv.net->AddBan("u:sim-timed", 3.0 / 3600.0, "three-second ban", "cheat-sim");
    in = tryJoin("acct-sim-timed", "", why);
    step("a timed ban refuses while it runs", !in && why.find("three-second") != std::string::npos, why);
    Nap(3300);
    in = tryJoin("acct-sim-timed", "", why);
    step("...and lets the player in once it has ended", in, why);
    return allOk;
}

std::string Summary(const Server& s, const Rogue& r) {
    std::map<std::string, int> kinds;
    for (const auto& c : s.reports) ++kinds[CheatKindName(c.kind)];
    std::string out;
    for (const auto& [k, n] : kinds) out += (out.empty() ? "" : ", ") + k + " x" + std::to_string(n);
    for (const auto& [k, n] : s.evidence) out += (out.empty() ? "" : ", ") + k + " x" + std::to_string(n);
    if (s.net->HitsRefused() > 0) out += (out.empty() ? "" : ", ") + std::string("hit claims refused x") + std::to_string(s.net->HitsRefused()) + " (no damage done)";
    if (r.kicked) out += (out.empty() ? "" : ", ") + std::string("KICKED (") + r.kickReason + ")";
    if (r.rejected) out += (out.empty() ? "" : ", ") + std::string("REFUSED (") + r.rejectReason + ")";
    return out.empty() ? "nothing" : out;
}

std::string ReadAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}

// ---- OkayAntiCheat rules database, client detectors and enforcement levels (docs/online/okay_anticheat.md section 12) ----
// These steps run the real client detectors in THIS process (the simulator plays the cheater's machine too), send what
// they find to a local server on "__ac/sig" the way a game does, and show what the server's enforcement policy decides.
// Where a platform cannot do the real thing, the step says "simulated" and feeds the detector made-up input instead.

// A throwaway signing key for the simulator's own rule packs. It is derived from a fixed text, is public by construction,
// and is trusted only by the simulator's servers (NetworkManager::SetAntiCheatRuleKeys): never by a real game.
okayac::ed25519::Seed SimSeed() {
    const std::string t = "okayac cheat simulator throwaway key: trusted by nothing but the simulator";
    okayac::ed25519::Seed s{};
    okay::crypto::Sha256Hash(s.data(), reinterpret_cast<const std::uint8_t*>(t.data()), t.size());
    return s;
}
std::string SimPublicKeyHex() {
    const auto pk = okayac::ed25519::PublicKeyFromSeed(SimSeed());
    return okayac::ToHex(pk.data(), pk.size());
}
std::string SimPack(std::uint64_t version, const std::string& rules) {
    return okayac::SignRulePack("okayac-rules/1\nversion " + std::to_string(version) + "\ngame *\n" + rules, SimSeed());
}
bool WriteText(const std::string& path, const std::string& text) {
    std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
    f << text;
    return (bool)f;
}

// This program's own name, as the handle probe will see it (Linux: /proc/<pid>/comm; Windows: the .exe file name).
std::string ProgramFileName() {
#if defined(_WIN32)
    wchar_t w[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, w, MAX_PATH * 2);
    if (n == 0 || n >= MAX_PATH * 2) return "?";
    char b[MAX_PATH * 4];
    const int m = WideCharToMultiByte(CP_UTF8, 0, w, -1, b, (int)sizeof b, nullptr, nullptr);
    return m > 1 ? okayac::FileNameOf(std::string(b, (std::size_t)(m - 1))) : "?";
#else
    std::string c = ReadAll("/proc/self/comm");
    while (!c.empty() && (c.back() == '\n' || c.back() == '\r')) c.pop_back();
    return c.empty() ? "?" : c;
#endif
}

} // namespace

// The function the "memory" step patches: part of this program's own code, never called.
extern "C" OKAY_CHEATSIM_NOINLINE int okay_cheatsim_patch_target(int x) { return x * 7 + 3; }

// Flip (or flip back) one byte of okay_cheatsim_patch_target in memory. Real self-modification of this program's code, the
// way a memory-patching cheat changes a game; the byte is restored before anything could call it. False = the OS refused.
bool CheatSimFlipCodeByte() {
    std::uint8_t* at = reinterpret_cast<std::uint8_t*>(reinterpret_cast<std::uintptr_t>(&okay_cheatsim_patch_target)) + 1;
#if defined(_WIN32)
    DWORD old = 0;
    if (!VirtualProtect(at, 1, PAGE_EXECUTE_READWRITE, &old)) return false;
    *at ^= 0xFF;
    DWORD dummy = 0;
    VirtualProtect(at, 1, old, &dummy);
    FlushInstructionCache(GetCurrentProcess(), at, 1);
    return true;
#elif defined(__linux__)
    const long ps = sysconf(_SC_PAGESIZE);
    if (ps <= 0) return false;
    void* page = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(at) & ~(std::uintptr_t)(ps - 1));
    if (mprotect(page, (std::size_t)ps * 2, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return false;
    *at ^= 0xFF;
    mprotect(page, (std::size_t)ps * 2, PROT_READ | PROT_EXEC);
    __builtin___clear_cache(reinterpret_cast<char*>(at), reinterpret_cast<char*>(at) + 1);
    return true;
#else
    (void)at;
    return false;
#endif
}

namespace {

// Executable memory outside every module, the way injected code looks (128 KiB, never run). Freed by the destructor.
struct ExecPage {
    void* p = nullptr;
    std::size_t n = 128 * 1024;
    bool Alloc() {
#if defined(_WIN32)
        p = VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
#elif defined(__linux__)
        p = mmap(nullptr, n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) p = nullptr;
#endif
        if (p) std::memset(p, 0xC3, 64);   // a few "ret" bytes, never executed
        return p != nullptr;
    }
    ~ExecPage() {
        if (!p) return;
#if defined(_WIN32)
        VirtualFree(p, 0, MEM_RELEASE);
#elif defined(__linux__)
        munmap(p, n);
#endif
    }
};

// A helper process that holds this process's memory open (read and write rights), the way an external memory editor
// does. Linux: a child that keeps an inherited descriptor of /proc/<us>/mem. Windows: a copy of this program started with
// --cheat-sim-hold, holding an inherited process handle with VM_READ | VM_WRITE | VM_OPERATION.
struct MemoryHolder {
    bool running = false;
#if defined(_WIN32)
    PROCESS_INFORMATION pi{};
    bool Start() {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        (void)sa;
        HANDLE h = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_LIMITED_INFORMATION, TRUE, GetCurrentProcessId());
        if (!h) return false;
        wchar_t exe[MAX_PATH * 2];
        const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
        if (n == 0 || n >= MAX_PATH * 2) { CloseHandle(h); return false; }
        std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --server --cheat-sim-hold 20";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        running = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != FALSE;
        CloseHandle(h);   // only the child keeps it
        if (running) Sleep(300);
        return running;
    }
    ~MemoryHolder() {
        if (!running) return;
        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
#elif defined(__linux__)
    pid_t child = -1;
    bool Start() {
        const int fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        // The child keeps the descriptor (fork copies it; O_CLOEXEC only matters for exec, which it never does).
        child = fork();
        if (child == 0) {
            for (int i = 0; i < 200; ++i) usleep(100000);   // 20 s at most; normally killed long before
            _exit(0);
        }
        close(fd);
        running = child > 0;
        if (running) usleep(100000);
        return running;
    }
    ~MemoryHolder() {
        if (child > 0) { kill(child, SIGKILL); waitpid(child, nullptr, 0); }
    }
#else
    bool Start() { return false; }
#endif
};

// One client-detector step: a server with enforcement on and the step's signed pack, a rogue that reports `signals`
// (each `times` times) on "__ac/sig", and the honest player next to it. `decisions` gets what the server decided.
struct EnforceRun {
    std::vector<NetworkManager::AntiCheatDecision> decisions;
    bool kicked = false, honestHarmed = false, started = false;
    std::string kickReason, error;
    std::uint64_t packVersion = 0;
};
EnforceRun RunEnforce(const std::string& baseRules, const std::string& extraRules, const std::string& pack, const std::string& dir,
                      const std::vector<okayac::Signal>& signals, int times) {
    EnforceRun out;
    Server srv;
    std::string rules = baseRules + "enforce.enabled true\n" + extraRules;
    if (!pack.empty()) {
        WriteText(dir + "/rules.okayacrules", pack);
        rules += "rulePack " + dir + "/rules.okayacrules\n";
    }
    rules += "incidentLog " + dir + "/okay_anticheat_incidents.log\n";
    // The rule keys must be set before the pack is read: Open starts the server, the first tick reads the pack.
    if (!srv.Open(rules, dir)) { out.error = "server did not start: " + srv.lastError; return out; }
    srv.net->SetAntiCheatRuleKeys(SimPublicKeyHex());
    srv.net->SetAntiCheatDecisionHandler([&](const NetworkManager::AntiCheatDecision& d) { out.decisions.push_back(d); });
    Honest honest;
    Rogue rogue;
    if (!honest.Open(srv.net->ServerPort()) || !rogue.Open(srv.net->ServerPort())) { out.error = "couldn't open sockets"; return out; }
    auto pump = [&](int n) { for (int i = 0; i < n; ++i) { srv.scene.Update(0.02f); honest.scene.Update(0.02f); Nap(); rogue.Listen(); } };
    if (!JoinBoth(rogue, honest, pump)) { out.error = "couldn't join the local server"; return out; }
    out.started = true;
    pump(30);
    for (int k = 0; k < times && !rogue.kicked; ++k)
        for (const okayac::Signal& s : signals) { rogue.Msg("__ac/sig", s.rule + "|" + s.evidence); pump(3); }
    pump(20);
    out.packVersion = srv.net->AntiCheatRulesVersion();
    out.kicked = rogue.kicked;
    out.kickReason = rogue.kickReason;
    out.honestHarmed = honest.net->WasKicked() || !honest.net->Joined();
    for (const auto& d : out.decisions)
        if (d.peer != rogue.id) out.honestHarmed = true;   // a decision about anyone but the rogue is a false positive
    return out;
}
std::string DecisionText(const NetworkManager::AntiCheatDecision& d) {
    return d.rule + " -> " + d.level + (d.why.empty() ? std::string() : " (" + d.why + ")");
}
bool AnyLevel(const EnforceRun& r, const std::string& level) {
    for (const auto& d : r.decisions) if (d.level == level) return true;
    return false;
}

// The steps. Each returns caught (the detector found it AND the server did what the rules say) and writes lines.
bool RunRulePackStep(const std::string& dir, std::vector<std::string>& log) {
    okayac::RuleKeySet keys;
    okayac::ParseKeyList(SimPublicKeyHex(), keys.keys);
    keys.source = "simulator";
    okayac::RulePackStore store(dir, "*", keys);
    store.Load();
    const std::string rule = "rule sim.example\ncategory injection\nseverity 3\naction warn\nend\n";
    bool ok = true;
    auto step = [&](const std::string& what, bool good, const std::string& detail) {
        log.push_back(std::string(good ? "ok    " : "FAIL  ") + what + (detail.empty() ? "" : ": " + detail));
        ok = ok && good;
    };
    auto o = store.Take(SimPack(2, rule), "the update server");
    step("a signed pack, version 2, is taken", o.accepted && store.Version() == 2, o.why);
    std::string tampered = SimPack(3, rule);
    tampered.replace(tampered.find("action warn"), 11, "action log ");   // one word changed after signing
    o = store.Take(tampered, "the update server");
    step("a pack changed after signing is refused, version 2 stays", !o.accepted && store.Version() == 2, o.why);
    o = store.Take(SimPack(1, rule), "the update server");
    step("an older pack (version 1, a rollback) is refused", !o.accepted && store.Version() == 2, o.why);
    o = store.Take("okayac-rules/1\nversion 9\ngame *\n" + rule, "the update server");
    step("an unsigned pack is refused", !o.accepted && store.Version() == 2, o.why);
    okayac::RulePackStore restarted(dir, "*", keys);
    restarted.Load();
    step("after a restart the cached pack is version 2 and version 2 is not taken again", restarted.Version() == 2 &&
         !restarted.Take(SimPack(2, rule), "x").accepted, "");
    o = restarted.Take(SimPack(3, rule), "the update server");
    step("a newer signed pack (version 3) is taken", o.accepted && restarted.Version() == 3, o.why);
    log.push_back("the cached pack and its state file: " + store.PackPath() + ", " + store.StatePath());
    return ok;
}


// memory: the game's own code patched in memory.
bool RunMemoryStep(const std::string& rules, const std::string& dir, std::vector<std::string>& log, bool& harmed) {
    okayac::ClientProbes probes = okayac::SystemClientProbes(dir, nullptr);
    okayac::CodeIntegrity code;
    const okayac::RulePack builtIns = okayac::WithBuiltIns(okayac::RulePack{});
    std::vector<okayac::Signal> found;
    std::string how = "simulated";
    std::vector<okayac::CodeRegion> regions = probes.codeRegions ? probes.codeRegions() : std::vector<okayac::CodeRegion>{};
    if (!regions.empty()) {
        const auto before = code.Check(regions, false, builtIns);
        log.push_back("before the patch: " + std::string(before.empty() ? "the code in memory matches the program file" :
                                                          "already differs (" + before[0].evidence + ")"));
        if (before.empty() && CheatSimFlipCodeByte()) {
            found = code.Check(regions, false, builtIns);
            CheatSimFlipCodeByte();   // put the byte back
            const auto after = code.Check(regions, false, builtIns);
            how = "real: one byte of this program's own code was changed in memory, then put back";
            log.push_back(std::string("after putting it back: ") + (after.empty() ? "clean again" : "still differs"));
        }
    }
    if (found.empty()) {   // simulated: a copy of some code with one byte changed
        okayac::CodeRegion r;
        r.name = ".text";
        r.memory.assign(256, 0x90);
        auto e = std::make_shared<std::vector<std::uint8_t>>(r.memory);
        r.memory[17] ^= 0xFF;
        r.expected = e;
        found = code.Check({r}, false, builtIns);
        how = probes.codeRegions ? "simulated (the real patch was refused here)" : "simulated (no code probe on this platform)";
    }
    log.push_back("detector (" + how + "): " + (found.empty() ? std::string("nothing found") : found[0].rule + " " + found[0].evidence));
    if (found.empty()) return false;
    // The game asks for a ban; a client finding is capped at disconnect. Repeat 2: the second report disconnects.
    const EnforceRun r = RunEnforce(rules, "enforce.ac.memory.code_patched ban\n", "", dir, {found[0]}, 2);
    if (!r.started) { log.push_back("FAIL  " + r.error); return false; }
    for (const auto& d : r.decisions) log.push_back("server: " + DecisionText(d));
    harmed = r.honestHarmed;
    const bool neverBanned = !AnyLevel(r, "ban");
    log.push_back(std::string(r.kicked ? "the rogue was disconnected (" + r.kickReason + ")" : "the rogue was NOT disconnected") +
                  (neverBanned ? "; never banned on a client finding alone" : "; BANNED (wrong)"));
    return r.kicked && neverBanned;
}

// inject: executable memory outside every module (real), and a known cheat module (its file is real, "loaded" is simulated).
bool RunInjectStep(const std::string& rules, const std::string& dir, std::vector<std::string>& log, bool& harmed) {
    okayac::ClientProbes probes = okayac::SystemClientProbes(dir, nullptr);
    // A file standing in for a cheat DLL; the pack lists its SHA-256 (as a real pack lists real cheat modules).
    const std::string dll = dir + "/okay_sim_cheat.dll";
    WriteText(dll, "not a real module: the cheat simulator's stand-in for a known cheat DLL\n");
    const std::string sha = okayofficial::FileSha256(fs::u8path(dll));
    const std::string packRules = "rule inject.sim_cheat_module\ncategory injection\nseverity 4\naction disconnect\n"
                                  "desc the cheat simulator's stand-in cheat module\nmatch module_sha256 " + sha + "\nend\n";
    okayac::RulePack pack;
    std::string err;
    okayac::ParseRulePack(SimPack(2, packRules), pack, &err);
    const okayac::RulePack merged = okayac::WithBuiltIns(pack);
    std::vector<okayac::Signal> sigs;
    ExecPage page;
    std::size_t beforeN = probes.execPrivate ? probes.execPrivate().size() : 0;
    if (probes.execPrivate && page.Alloc()) {
        const auto regions = probes.execPrivate();
        const auto s = okayac::CheckExecPrivate(regions, merged);
        log.push_back("real: 128 KiB of executable memory outside every module; the probe sees " + std::to_string(regions.size()) +
                      " such region(s) (" + std::to_string(beforeN) + " before)");
        for (const auto& x : s) sigs.push_back(x);
    } else {
        sigs = okayac::CheckExecPrivate({{0x10000, 128 * 1024}}, merged);
        log.push_back("simulated: executable memory outside every module (no probe, or the allocation was refused here)");
    }
    const okayac::ModuleAllowlist none;
    const auto mods = okayac::CheckInjectedModules({{dll, sha}}, none, merged);
    log.push_back("simulated load of okay_sim_cheat.dll (the file and its hash are real): " +
                  (mods.empty() ? std::string("nothing found") : mods[0].rule + " " + mods[0].evidence));
    for (const auto& x : mods) sigs.push_back(x);
    for (const auto& x : sigs) log.push_back("detector: " + x.rule + " " + x.evidence);
    if (mods.empty()) return false;
    const EnforceRun r = RunEnforce(rules, "", SimPack(2, packRules), dir, sigs, 1);
    if (!r.started) { log.push_back("FAIL  " + r.error); return false; }
    log.push_back("server rule pack version " + std::to_string(r.packVersion));
    for (const auto& d : r.decisions) log.push_back("server: " + DecisionText(d));
    harmed = r.honestHarmed;
    log.push_back(r.kicked ? "the rogue was disconnected (" + r.kickReason + ")" : "the rogue was NOT disconnected");
    return r.kicked && r.packVersion == 2 && !AnyLevel(r, "ban");
}

// handle: another process holds this game's memory open with read / write rights.
std::vector<okayac::Signal> HolderSignals(const okayac::RulePack& merged, const std::string& dir, std::string& how) {
    okayac::ClientProbes probes = okayac::SystemClientProbes(dir, nullptr);
    std::vector<okayac::Signal> s;
    MemoryHolder holder;
    if (probes.handleHolders && holder.Start()) {
        for (const auto& x : okayac::CheckProcessAccess(probes.handleHolders(), false, merged)) s.push_back(x);
        how = s.empty() ? "a real helper process held our memory, but this system did not show its handle (newer Windows hides it "
                          "from programs without admin rights): simulated instead"
                        : "real: a helper process held this program's memory open";
    }
    if (s.empty()) {
        okayac::HandleHolder h;
        h.pid = 4242; h.access = 0x38; h.image = ProgramFileName();
        s = okayac::CheckProcessAccess({h}, false, merged);
        if (how.empty()) how = "simulated (no handle probe on this platform, or the helper could not start)";
    }
    return s;
}
bool RunHandleStep(const std::string& rules, const std::string& dir, std::vector<std::string>& log, bool& harmed) {
    const std::string packRules = "rule process.sim_memory_tool\ncategory process\nseverity 4\naction disconnect\n"
                                  "desc a program that edits game memory (the simulator's helper)\nmatch holder_sha256 " +
                                  okayac::NameHash(ProgramFileName()) + "\nend\n";
    okayac::RulePack pack;
    okayac::ParseRulePack(SimPack(2, packRules), pack, nullptr);
    std::string how;
    const auto sigs = HolderSignals(okayac::WithBuiltIns(pack), dir, how);
    log.push_back(how);
    for (const auto& x : sigs) log.push_back("detector: " + x.rule + " " + x.evidence + " (the holder is sent as a hash, never its name)");
    if (sigs.empty()) return false;
    const EnforceRun r = RunEnforce(rules, "", SimPack(2, packRules), dir, sigs, 1);
    if (!r.started) { log.push_back("FAIL  " + r.error); return false; }
    for (const auto& d : r.decisions) log.push_back("server: " + DecisionText(d));
    harmed = r.honestHarmed;
    log.push_back(r.kicked ? "the rogue was disconnected (" + r.kickReason + ")" : "the rogue was NOT disconnected");
    return r.kicked && !AnyLevel(r, "ban");
}

// devtool: the same kind of finding, but the pack flags the program as a developer tool (a debugger) and even asks for a
// ban: the player may only ever be warned.
bool RunDevToolStep(const std::string& rules, const std::string& dir, std::vector<std::string>& log, bool& harmed) {
    const std::string packRules = "rule devtool.sim_debugger\ncategory debugger\nseverity 2\naction ban\ndevtool true\n"
                                  "cooldown 0\ndesc a debugger (the simulator's helper, flagged as a developer tool)\nmatch holder_sha256 " +
                                  okayac::NameHash(ProgramFileName()) + "\nend\n";
    okayac::RulePack pack;
    okayac::ParseRulePack(SimPack(2, packRules), pack, nullptr);
    std::string how;
    const auto sigs = HolderSignals(okayac::WithBuiltIns(pack), dir, how);
    log.push_back(how);
    for (const auto& x : sigs) log.push_back("detector: " + x.rule + " " + x.evidence);
    if (sigs.empty()) return false;
    const EnforceRun r = RunEnforce(rules, "", SimPack(2, packRules), dir, sigs, 5);   // five times, no cooldown
    if (!r.started) { log.push_back("FAIL  " + r.error); return false; }
    for (const auto& d : r.decisions) log.push_back("server: " + DecisionText(d));
    harmed = r.honestHarmed;
    bool onlyWarned = !r.kicked && AnyLevel(r, "warn");
    for (const auto& d : r.decisions) if (d.level != "warn" && d.level != "log") onlyWarned = false;
    log.push_back(onlyWarned ? "the rogue was only warned, 5 times out of 5 (a developer tool never disconnects or bans on its own)"
                             : "the rogue got more than a warning (wrong)");
    return onlyWarned;
}

} // namespace

CheatSimReport RunCheatSim(const CheatSimOptions& opts) {
    CheatSimReport report;
    net::Startup();   // (counted; the sockets below need it on Windows)
    auto say = [&](const std::string& line) { if (opts.out) { std::fprintf(opts.out, "%s\n", line.c_str()); std::fflush(opts.out); } };

    std::string dir = opts.dir;
    if (dir.empty()) {
        std::error_code ec;
        std::random_device rd;
        dir = (fs::temp_directory_path(ec) / ("okay_cheatsim_" + std::to_string(rd()))).string();
    }
    { std::error_code ec; fs::create_directories(dir, ec); }

    auto wanted = [&](const std::string& n) {
        if (opts.only.empty()) return true;
        std::stringstream ss(opts.only); std::string tok;
        while (std::getline(ss, tok, ',')) if (tok == n) return true;
        return false;
    };
    const std::string rules = opts.rules.empty() ? CheatSimDefaultRules() : opts.rules;
    auto sink = Log::sink;
    Log::sink = [](Log::Level, const std::string&) {};   // the server's own log lines would bury the report

    say("Cheat simulator: a server on this machine with the anti-cheat on, and a rogue client that cheats on purpose.");
    say("Nothing leaves this machine. Files: " + dir);
    for (const Scenario& sc : kScenarios) {
        if (!wanted(sc.name)) continue;
        CheatSimResult res;
        res.name = sc.name; res.what = sc.what;
        const std::string sdir = dir + "/" + sc.name;
        { std::error_code ec; fs::remove_all(sdir, ec); fs::create_directories(sdir, ec); }
        say(std::string("\n[") + sc.name + "] the rogue " + sc.what);

        if (res.name == "rulepack" || res.name == "memory" || res.name == "inject" || res.name == "handle" || res.name == "devtool") {
            std::vector<std::string> lines;
            bool harmed = false;
            if (res.name == "rulepack") res.caught = RunRulePackStep(sdir, lines);
            else if (res.name == "memory") res.caught = RunMemoryStep(rules, sdir, lines, harmed);
            else if (res.name == "inject") res.caught = RunInjectStep(rules, sdir, lines, harmed);
            else if (res.name == "handle") res.caught = RunHandleStep(rules, sdir, lines, harmed);
            else res.caught = RunDevToolStep(rules, sdir, lines, harmed);
            for (const auto& l : lines) say("    " + l);
            res.honestHarmed = harmed;
            res.how = lines.empty() ? std::string("nothing") : lines.back();
            report.results.push_back(res);
            say(std::string("    ") + (res.caught ? "CAUGHT" : "MISSED") + "; the normal client next to it: " +
                (res.honestHarmed ? "HARMED" : "untouched"));
            continue;
        }
        if (res.name == "bans") {
            std::vector<std::string> lines;
            res.caught = RunBansScenario(rules, sdir, lines);
            int okN = 0, failN = 0;
            for (const auto& l : lines) { say("    " + l); if (l.rfind("ok", 0) == 0) ++okN; else if (l.rfind("FAIL", 0) == 0) ++failN; }
            res.how = std::to_string(okN) + " ban step(s) behaved" + (failN ? ", " + std::to_string(failN) + " did not" : std::string());
            report.results.push_back(res);
            say(std::string("    ") + (res.caught ? "CAUGHT" : "MISSED") + ": " + res.how + "; the ban file is " + sdir + "/okay_bans.txt");
            continue;
        }

        const bool banScenario = res.name == "ban";
        std::string r2 = rules;
        if (banScenario) r2 += "banAfterKicks 1\n";
        if (res.name == "automation") r2 += "enforce.enabled true\nincidentLog " + sdir + "/okay_anticheat_incidents.log\n";
        auto srv = std::make_unique<Server>();
        if (!srv->Open(r2, sdir)) { res.how = "server did not start: " + srv->lastError; report.results.push_back(res); say("    FAILED: " + res.how); continue; }
        std::vector<NetworkManager::AntiCheatDecision> decisions;
        srv->net->SetAntiCheatDecisionHandler([&](const NetworkManager::AntiCheatDecision& d) { decisions.push_back(d); });
        if (res.name == "macro" || res.name == "spoof" || res.name == "automation") {   // the input path: the server moves players from their input packets, 20 ticks a second
            srv->net->authoritativeMovement = true;
            srv->net->netTickRate = 20.0f;
        }
        Honest honest;
        Rogue rogue;
        if (!honest.Open(srv->net->ServerPort()) || !rogue.Open(srv->net->ServerPort())) { res.how = "couldn't open sockets"; report.results.push_back(res); say("    FAILED: " + res.how); continue; }
        auto pump = [&](int n) { for (int i = 0; i < n; ++i) { srv->scene.Update(0.02f); honest.scene.Update(0.02f); Nap(); rogue.Listen(); } };
        if (!JoinBoth(rogue, honest, pump)) { res.how = "couldn't join the local server"; report.results.push_back(res); say("    FAILED: " + res.how); continue; }
        pump(60);   // past the join warm-up
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        bool spoofOk = false;

        if (res.name == "speed") {
            float x = 0.0f;
            for (int i = 0; i < 200 && !rogue.kicked; ++i) { x += 1.2f; rogue.Move(x, 0.0f, 0.0f); pump(1); }
        } else if (res.name == "teleport") {
            float x = 0.0f;
            for (int i = 0; i < 60 && !rogue.kicked; ++i) { x += 500.0f; rogue.Move(x, 0.0f, 0.0f); pump(5); }
        } else if (res.name == "garbage") {
            for (int i = 0; i < 80 && !rogue.kicked; ++i) {
                rogue.Move(i % 2 ? nan : inf, 1e30f, -1e30f);
                rogue.Msg("__xform", "x|" + std::to_string(nan) + " " + std::to_string(inf) + " 1e999 0 0 0 1");
                rogue.Msg("", std::string(4000, '\xff'));
                rogue.Var("", "x"); rogue.Var(std::string(5000, 'k'), "v");
                pump(1);
            }
        } else if (res.name == "servervar") {
            for (int i = 0; i < 30 && !rogue.kicked; ++i) { rogue.Var("score", std::to_string(1000000 + i)); pump(2); }
        } else if (res.name == "flood") {
            for (int i = 0; i < 300 && !rogue.kicked; ++i) { rogue.Msg("__rpc/chat", "spam " + std::to_string(i)); if (i % 10 == 0) pump(1); }
            pump(5);
        } else if (res.name == "hitclaim") {
            for (int i = 0; i < 20 && !rogue.kicked; ++i) { rogue.Msg("__hit", "1|plasma_cannon_9000|0|0 0 0|1 0 0"); pump(2); }
        } else if (res.name == "macro") {
            // Real input packets (InputCmd), the way a game with server-authoritative movement sends them: one per server
            // tick for the rogue's own player object, with the Use button pressed every 5th tick (250 ms) exactly. The
            // server times each press on the input's own tick, as it does for every player. (The player object is made
            // on the server here; in a game the player's spawn makes it.)
            const std::string pawn = "sp/" + std::to_string(rogue.id) + "/1";
            GameObject* body = srv->scene.CreateGameObject("RoguePawn");
            srv->net->RegisterSync(pawn, body->transform, false);
            std::uint32_t lastTick = 0, seq = 0;
            int presses = 0;
            for (int f = 0; f < 2000 && presses < 30 && !rogue.kicked; ++f) {
                const std::uint32_t t = srv->net->NetTick();
                if (t != lastTick) {
                    // One command per server tick, as a game sends them (several ticks can pass in one frame).
                    presses += rogue.InputTicks(pawn, lastTick == 0 ? t : lastTick + 1, t, seq,
                                                [](std::uint32_t tk) { return tk % 5 == 0 ? (1u << 6) : 0u; });   // bit 6 = Use
                    lastTick = t;
                }
                // A position packet about once a second keeps the connection alive, as a real client's does
                // (with authoritative movement the server only takes it as a sign of life).
                if (f % 25 == 0) rogue.Move(0.0f, 0.0f, 0.0f);
                pump(1);
            }
            pump(20);
            const CheatDetector& d = srv->net->anticheat.detector;
            const int n = d.Count(rogue.id, DetectKind::InputRegularity);
            // A hand next to it, in the detector alone: the same button at 250 ms on average, give or take 60 ms.
            CheatDetector h; h.settings = d.settings; h.NoteJoin(1, 0.0);
            std::mt19937 g(7); std::uniform_real_distribution<double> j(-0.06, 0.06);
            double tt = 10.0;
            for (int i = 0; i < 60; ++i) { tt += 0.25 + j(g); h.OnPress(1, 0, tt, tt); }
            const bool handFlagged = h.Count(1, DetectKind::InputRegularity) > 0;
            say(std::string("    ") + std::to_string(presses) + " presses sent as input packets; input_regularity x" + std::to_string(n) +
                (handFlagged ? "; a human-like presser was flagged too (HARMED)" : "; a human-like presser was left alone"));
            if (handFlagged) res.honestHarmed = true;
        } else if (res.name == "spoof") {
            // The normal player's character on the server (in a game its spawn makes it). The rogue knows the player's
            // address and port and forges input packets from there: on a session without encryption only the session
            // cookie (the player's Welcome gave it, the rogue never saw it) tells them apart. A local socket cannot send
            // from someone else's address, so the server is handed the forged packets as if they came from there.
            const std::uint32_t victim = honest.net->LocalId();
            const std::string pawn = "sp/" + std::to_string(victim) + "/1";
            GameObject* body = srv->scene.CreateGameObject("PlayerPawn");
            auto* cc = body->AddComponent<CharacterController3D>();
            cc->speed = 5.0f; cc->canJump = false; cc->fallResetY = 0.0f; cc->driveAnimation = false;
            srv->net->RegisterSync(pawn, body->transform, false);
            const Vec3 start = body->transform->localPosition;
            const std::uint32_t dropsBefore = srv->net->CookieDrops();
            std::uint32_t seq = 0;
            int forged = 0;
            for (int f = 0; f < 80; ++f) {
                net::Packet p(kInputCmd);
                p.Write(pawn); p.Write(std::uint8_t(1));
                p.Write(srv->net->NetTick()); p.Write(++seq);
                p.Write(0.0f); p.Write(1.0f); p.Write(0.0f); p.Write(0.0f);   // full stick forward
                p.Write(std::uint32_t(0)); p.Write(std::uint32_t(0));
                if (f >= 40) { p.Write(std::uint32_t(0xDEADBEEFu)); p.Write(std::uint32_t(0x5A5A1234u)); }   // a guessed cookie
                if (srv->net->FeedDatagramAsPeerForTest(victim, p.Data(), p.Size())) ++forged;
                pump(1);
            }
            pump(10);
            const Vec3 end = body->transform->localPosition;
            const float moved = std::fabs(end.x - start.x) + std::fabs(end.z - start.z);
            const std::uint32_t refused = srv->net->CookieDrops() - dropsBefore;
            spoofOk = forged == 80 && refused == 80 && moved < 0.05f;
            char line[200];
            std::snprintf(line, sizeof line, "    %d forged input packets: refused for the session cookie x%u; the player's character moved %.2f units%s",
                          forged, refused, moved, moved < 0.05f ? "" : " (the forged inputs drove it)");
            say(line);
        } else if (res.name == "automation") {
            // A recorded macro: Use, Reload, Use, Reload at ticks 0, 3, 7, 10 of every 12 (exactly), replayed 12 times. Each
            // button on its own is irregular enough for the regularity check; the repeated sequence is what gives it away.
            const std::string pawn = "sp/" + std::to_string(rogue.id) + "/1";
            GameObject* body = srv->scene.CreateGameObject("RoguePawn");
            srv->net->RegisterSync(pawn, body->transform, false);
            std::uint32_t lastTick = 0, seq = 0, startTick = 0;
            int presses = 0;
            for (int f = 0; f < 4000 && presses < 48 && !rogue.kicked; ++f) {
                const std::uint32_t t = srv->net->NetTick();
                if (t != lastTick) {
                    if (!startTick) startTick = t;
                    presses += rogue.InputTicks(pawn, lastTick == 0 ? t : lastTick + 1, t, seq, [startTick](std::uint32_t tk) {
                        const std::uint32_t ph = (tk - startTick) % 12;
                        return ph == 0 || ph == 7 ? (1u << 6) : ph == 3 || ph == 10 ? (1u << 7) : 0u;   // Use, Reload
                    });
                    lastTick = t;
                }
                if (f % 25 == 0) rogue.Move(0.0f, 0.0f, 0.0f);   // a sign of life about once a second, as a real client sends
                pump(1);
            }
            pump(20);
            const CheatDetector& d = srv->net->anticheat.detector;
            say("    " + std::to_string(presses) + " presses sent as input packets; macro_pattern x" + std::to_string(d.Count(rogue.id, DetectKind::MacroPattern)) +
                ", input_regularity x" + std::to_string(d.Count(rogue.id, DetectKind::InputRegularity)));
            for (const auto& dd : decisions) say("    server: " + DecisionText(dd));
            // A hand next to it, in the detector alone: the same combo, each press 20 to 60 ms off, on a 60 Hz input clock.
            CheatDetector h; h.settings = d.settings; h.NoteJoin(1, 0.0);
            std::mt19937 g(11); std::uniform_real_distribution<double> j(-0.04, 0.04);
            for (int cyc = 0; cyc < 40; ++cyc) {
                const double base = 10.0 + cyc * 0.6;
                const double at[4] = {0.0, 0.15, 0.35, 0.5};
                for (int k = 0; k < 4; ++k) {
                    const double tt = std::round((base + at[k] + j(g)) * 60.0) / 60.0;
                    h.OnPress(1, k % 2 ? 7 : 6, tt, tt);
                }
            }
            const bool handFlagged = h.Count(1, DetectKind::MacroPattern) > 0;
            say(std::string("    a human-like player pressing the same combo: ") + (handFlagged ? "flagged too (HARMED)" : "left alone"));
            if (handFlagged) res.honestHarmed = true;
        } else if (banScenario) {
            float x = 0.0f;
            for (int i = 0; i < 400 && !rogue.kicked; ++i) { x += 5.0f; rogue.Move(x, 0.0f, 0.0f); pump(1); }
        }
        pump(10);
        res.caught = rogue.kicked || !srv->reports.empty() || !srv->evidence.empty() || srv->net->HitsRefused() > 0;
        if (res.name == "macro")   // only the macro check counts here (not, say, a move correction)
            res.caught = srv->net->anticheat.detector.Count(rogue.id, DetectKind::InputRegularity) > 0;
        if (res.name == "spoof") res.caught = spoofOk;   // every forged packet refused, the character never moved
        if (res.name == "automation") {   // found by the pattern check, and the server warned (srv.macro_pattern: warn after 2)
            bool warned = false;
            for (const auto& dd : decisions) if (dd.rule == "srv.macro_pattern" && dd.level == "warn") warned = true;
            res.caught = srv->net->anticheat.detector.Count(rogue.id, DetectKind::MacroPattern) > 0 && warned;
            for (const auto& dd : decisions) if (dd.peer != rogue.id) res.honestHarmed = true;
        }
        res.how = Summary(*srv, rogue);
        if (res.name == "spoof" && res.how == "nothing")   // the refusals are counted, not reported as a cheat by the rogue
            res.how = std::to_string(srv->net->CookieDrops()) + " packets without the session cookie refused";
        res.honestHarmed = res.honestHarmed || honest.net->WasKicked() || !honest.net->Joined();
        say(std::string("    ") + (res.caught ? "CAUGHT" : "MISSED") + ": " + res.how);
        say(std::string("    the normal client next to it: ") + (res.honestHarmed ? "HARMED (kicked or dropped)" : "untouched, still playing"));

        if (banScenario) {
            // Restart the server (a new process would do the same): the ban is in the file, not in memory.
            srv->net->Stop();
            srv.reset();
            auto srv2 = std::make_unique<Server>();
            if (srv2->Open(r2, sdir)) {
                Rogue again;
                again.Open(srv2->net->ServerPort());
                again.Join("Rogue");
                for (int i = 0; i < 200 && !again.rejected && !again.welcomed; ++i) { srv2->scene.Update(0.02f); Nap(); again.Listen(); }
                const bool refused = again.rejected && again.rejectReason.find("banned") != std::string::npos;
                say(std::string("    after a server restart the rogue tries again: ") + (refused ? "REFUSED (" + again.rejectReason + ")" : again.welcomed ? "LET IN (the ban did not hold)" : "no answer"));
                res.caught = res.caught && refused;
                res.how += refused ? "; after a restart: refused (" + again.rejectReason + ")" : "; after a restart: NOT refused";
            } else res.caught = false;
            report.banFile = sdir + "/okay_bans.txt";
            report.auditFile = sdir + "/okay_anticheat_audit.log";
            report.auditText = ReadAll(report.auditFile);
            say("\nThe ban list file (" + report.banFile + "):");
            say(ReadAll(report.banFile));
            say("The audit log (" + report.auditFile + "); players appear only as a short tag, never a name, address or account id:");
            say(report.auditText);
        }
        report.results.push_back(res);
    }
    Log::sink = sink;
    net::Shutdown();
    int caught = 0;
    for (const auto& r : report.results) if (r.caught && !r.honestHarmed) ++caught;
    say("\nResult: " + std::to_string(caught) + " of " + std::to_string(report.results.size()) + " cheats caught, normal players left alone: " +
        (report.Ok() ? "YES. The server's anti-cheat works." : "NO. See the lines marked MISSED or HARMED above."));
    return report;
}

} // namespace okay
