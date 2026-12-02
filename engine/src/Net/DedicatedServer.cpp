#include "okay/Net/DedicatedServer.hpp"
#include "okay/AntiCheat/CheatSim.hpp"
#include "okay/AntiCheat/BanMatch.hpp"
#include "okay/Net/NetworkManager.hpp"
#include "okay/Net/SessionTicket.hpp"
#include "okay/AntiCheat/AntiCheatBackend.hpp"   // the ac_reports request (#270)
#include <thread>
#include "okay/Net/Matchmaking.hpp"
#include "okay/Net/MatchResults.hpp"
#include "okay/Platform/Account/Account.hpp"
#include "okay/Platform/Account/AccountService.hpp"   // Sha256Hex: the cache is keyed by a token's hash
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Core/TickPacer.hpp"
#include "okay/Core/Game.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <fstream>
#include <iterator>
#include <functional>
#include <map>
#include <memory>
#include <vector>
#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>   // native threads: MinGW's "win32" thread model has no std::thread
#else
#  include <condition_variable>
#  include <mutex>
#  include <thread>
#endif

namespace okay {

namespace {
std::atomic<bool> g_stop{false};
void OnSignal(int) { g_stop = true; }

std::string EnvStr(const char* name) { const char* v = std::getenv(name); return v ? std::string(v) : std::string(); }

bool ParseInt(const std::string& s, int lo, int hi, int& out) {
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (s.empty() || !end || *end != '\0' || v < lo || v > hi) return false;
    out = (int)v;
    return true;
}
bool ParseFloat(const std::string& s, float lo, float hi, float& out) {
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (s.empty() || !end || *end != '\0' || v < lo || v > hi) return false;
    out = (float)v;
    return true;
}

// The host identity seed from a file (base64url, 32 bytes; whitespace around it
// is fine). Never echoed: an error names the file, not what's in it.
bool LoadHostKey(const std::string& path, std::string& seed, std::string& why) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { why = "can't open " + path; return false; }
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const auto a = text.find_first_not_of(" \t\r\n"), b = text.find_last_not_of(" \t\r\n");
    text = a == std::string::npos ? std::string() : text.substr(a, b - a + 1);
    std::vector<std::uint8_t> raw;
    if (!okay::net::SessionTicket::Base64UrlDecode(text, raw) || raw.size() != 32) {
        why = path + " must hold a 32-byte ed25519 seed in base64url";
        return false;
    }
    seed = text;
    return true;
}

// "1h 02m 05s" style uptime.
std::string Uptime(double secs) {
    long s = (long)secs;
    char b[32];
    if (s >= 3600) std::snprintf(b, sizeof(b), "%ldh %02ldm %02lds", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(b, sizeof(b), "%ldm %02lds", s / 60, s % 60);
    return b;
}
} // namespace

std::string KickReporter::EvidenceFor(const NetworkManager::AntiCheatKick& k) const {
    if (k.evidence.empty()) return {};
    EvidenceBundle b;
    if (!EvidenceBundle::Parse(k.evidence, b)) return {};
    if (!includeIdentifiers) { b.account.clear(); b.address.clear(); }
    if (b.action.empty()) b.action = k.banRequested ? "ban" : "kick";
    if (b.risk <= 0.0f) b.risk = k.risk;
    const std::string json = b.ToJson(okayac::backend::kMaxEvidenceBytes);
    return okayac::backend::ValidEvidence(json) ? json : std::string();
}

bool KickReporter::File(const NetworkManager::AntiCheatKick& k, double now) {
    if (k.userId.empty() || !m_send) return false;   // anonymous: nobody to name
    if (auto it = m_lastByUser.find(k.userId); it != m_lastByUser.end() && now - it->second < 3600.0) return false;
    while (!m_sent.empty() && now - m_sent.front() >= 3600.0) m_sent.pop_front();
    if ((int)m_sent.size() >= kPerHour) return false;
    std::string kinds, details;
    for (const CheatReport& r : k.recent) {
        const std::string kind = CheatKindName(r.kind);
        if (kinds.find(kind) == std::string::npos) kinds += (kinds.empty() ? "" : ", ") + kind;
        details += kind + (r.detail.empty() ? std::string() : ": " + r.detail) + "\n";
    }
    const std::string reason = std::string("[server check] ") + (k.banRequested ? "ban requested by" : "kicked by") + " the server's anti-cheat" + (kinds.empty() ? std::string() : " (" + kinds + ")");
    okayac::backend::Request q;
    if (!okayac::backend::FileServerKick(k.userId, m_game, reason, "player: " + k.name + "\n" + details, q, nullptr, EvidenceFor(k))) return false;
    m_lastByUser[k.userId] = now;
    m_sent.push_back(now);
    m_send(q.path, q.method, q.body, q.header);
    return true;
}


const char* DedicatedServerUsage() {
    return
        "Dedicated server:\n"
        "  --server               run headless as the game's server (no window)\n"
        "  --config FILE          read settings from FILE (default: server.cfg beside the game)\n"
        "  --port N               UDP port to listen on (default 45000)\n"
        "  --scene PATH           scene to run (default: the game's startup scene)\n"
        "  --max-players N        player limit (default 16)\n"
        "  --tick HZ              simulation + network rate (default 30)\n"
        "  --name TEXT            server name shown to players\n"
        "  --password TEXT        require a password to join\n"
        "  --auth                 only signed-in OkaySpace accounts may join\n"
        "  --no-encryption        don't encrypt traffic\n"
        "  --status SECONDS       print a status line this often (default 60, 0 = off)\n"
        "  --run-for SECONDS      stop after this long (for tests)\n"
        "  --log FILE             write everything the server prints to FILE (on Windows\n"
        "                         the game has no console, so this is where output goes)\n"
        "  --advertise            list this server in the launcher's server browser\n"
        "                         (sign in to OkaySpace on this machine first)\n"
        "  --public-addr HOST     the address players connect to (IP or hostname)\n"
        "  --region TEXT          region shown in the browser (e.g. EU)\n"
        "  --max-speed UNITS      reject player moves faster than this (units/second)\n"
        "  --rate-limit N         drop a player's messages beyond N per second\n"
        "  --kick-after N         kick after N rejected moves in a minute\n"
        "  --anticheat FILE       enforce the anti-cheat rules in FILE (.okayac)\n"
        "  --host-key FILE        sign joins with the identity seed in FILE (clients can pin it)\n"
        "  --report-kicks         file anti-cheat kicks of signed-in players for admin review\n"
        "  --fixed-tick           run the network on a fixed tick at --tick (clients send once a tick)\n"
        "  --authoritative        the server moves players from their inputs (no scene edit)\n"
        "  --no-ban-file          with the anti-cheat on, don't keep okay_bans.txt (bans last until restart)\n"
        "  --no-audit-log         with the anti-cheat on, don't write okay_anticheat_audit.log\n"
        "  --cheat-sim            run the cheat simulator on this machine (a rogue client against a\n"
        "                         local server), print what the anti-cheat caught, and exit\n"
        "  --cheat-sim-only LIST  just these cheats: speed,teleport,garbage,servervar,flood,hitclaim,macro,ban,bans,spoof,\n"
        "                         rulepack,memory,inject,handle,automation,devtool\n"
        "  --ban IDENT            add a ban to the ban file and exit (a running server applies it in a few seconds):\n"
        "                         u:<account>, ip:<address or range, e.g. 198.51.100.0/24 or 2001:db8::/48>, hw:<device id>\n"
        "  --hours H              how long (0 = until lifted; default 168 for an address, else until lifted)\n"
        "  --reason TEXT          the reason the player is shown;  --by NAME  who made it\n"
        "  --unban IDENT          lift that ban and exit;  --bans  list the bans and exit\n"
        "  --ban-file FILE        the ban file for --ban / --unban / --bans (default okay_bans.txt)\n"
        "Environment: OKAY_SERVER_PORT, OKAY_SERVER_MAX_PLAYERS, OKAY_SERVER_TICK,\n"
        "OKAY_SERVER_NAME, OKAY_SERVER_PASSWORD, OKAY_SERVER_AUTH=1, OKAY_SERVER_ADVERTISE=1,\n"
        "OKAY_SERVER_PUBLIC_ADDR, OKAY_SERVER_REGION (flags win).\n";
}

namespace { std::string g_configPath; }
const std::string& DedicatedServerConfigPath() { return g_configPath; }

bool LoadDedicatedServerConfig(const std::string& path, DedicatedServerOptions& out, std::string* error) {
    std::ifstream f(path);
    if (!f) { if (error) *error = "can't read " + path; return false; }
    auto trim = [](std::string v) {
        std::size_t a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
    };
    auto truthy = [](const std::string& v) { return v == "1" || v == "true" || v == "yes" || v == "on"; };
    std::string line; int n = 0; int iv = 0; float fv = 0.0f;
    auto bad = [&](const std::string& why) { if (error) *error = path + " line " + std::to_string(n) + ": " + why; return false; };
    while (std::getline(f, line)) {
        ++n;
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) return bad("expected key = value");
        const std::string k = trim(line.substr(0, eq));
        std::string v = trim(line.substr(eq + 1));
        if (!v.empty() && v.front() == '"') {   // "quoted" (may hold # or spaces), then an optional # comment
            const std::size_t close = v.find('"', 1);
            if (close == std::string::npos) return bad("missing closing quote");
            const std::string rest = trim(v.substr(close + 1));
            if (!rest.empty() && rest[0] != '#' && rest[0] != ';') return bad("unexpected text after the quoted value");
            v = v.substr(1, close - 1);
        } else {                                // a # after whitespace starts a comment: max_speed = 12   # units/s
            for (std::size_t i = 1; i < v.size(); ++i)
                if ((v[i] == '#' || v[i] == ';') && (v[i - 1] == ' ' || v[i - 1] == '\t')) { v = trim(v.substr(0, i)); break; }
        }
        if (k == "port") { if (!ParseInt(v, 1, 65535, iv)) return bad("port must be 1-65535"); out.port = (std::uint16_t)iv; }
        else if (k == "name") out.name = v;
        else if (k == "max_players") { if (!ParseInt(v, 1, 1024, iv)) return bad("max_players must be 1-1024"); out.maxPlayers = iv; }
        else if (k == "tick") { if (!ParseFloat(v, 1.0f, 240.0f, fv)) return bad("tick must be 1-240"); out.tickRate = fv; }
        else if (k == "password") out.password = v;
        else if (k == "auth") out.requireAuth = truthy(v);
        else if (k == "encryption") out.encryption = truthy(v);
        else if (k == "status") { if (!ParseFloat(v, 0.0f, 86400.0f, fv)) return bad("status must be seconds"); out.statusEvery = fv; }
        else if (k == "scene") out.scenePath = v;
        else if (k == "advertise") out.advertise = truthy(v);
        else if (k == "public_addr") out.publicAddr = v;
        else if (k == "region") out.region = v;
        else if (k == "anticheat") {
            std::string why;
            if (!out.anticheat.LoadFile(v, &why)) return bad("anticheat: " + why);
            out.anticheatFile = v;
        }
        else if (k == "report_kicks") out.reportKicks = truthy(v);
        else if (k == "fixed_tick") out.fixedTick = truthy(v);
        else if (k == "authoritative") out.authoritative = truthy(v);
        else if (k == "ban_file") out.noBanFile = (v == "off" || v == "none" || v == "0" || v == "false");
        else if (k == "audit_log") out.noAuditLog = (v == "off" || v == "none" || v == "0" || v == "false");
        else if (k == "host_key") {
            std::string why;
            if (!LoadHostKey(v, out.hostKeySeed, why)) return bad("host_key: " + why);
            out.hostKeyFile = v;
        }
        else if (k == "max_speed") { if (!ParseFloat(v, 0.0f, 1e6f, fv)) return bad("max_speed must be a number"); out.maxSpeed = fv; }
        else if (k == "rate_limit") { if (!ParseInt(v, 0, 100000, iv)) return bad("rate_limit must be a number"); out.rateLimit = iv; }
        else if (k == "kick_after") { if (!ParseInt(v, 0, 100000, iv)) return bad("kick_after must be a number"); out.kickAfter = iv; }
        else return bad("unknown setting '" + k + "'");
    }
    return true;
}

bool ParseDedicatedServerArgs(int argc, char** argv, DedicatedServerOptions& out, std::string* error) {
    bool server = false;
    for (int i = 1; i < argc; ++i) if (std::string(argv[i]) == "--server") server = true;
    if (!server) return false;
    auto fail = [&](const std::string& why) { if (error) *error = why; return true; };

    // A config file first (the exported server folder ships one), then the
    // environment, then flags — each overrides the one before.
    g_configPath.clear();
    {
        std::string cfg;
        for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--config") cfg = argv[i + 1];
        if (cfg.empty()) {
            std::vector<std::string> tries = {"server.cfg"};
            std::string exe = argc > 0 && argv[0] ? argv[0] : "";
            const std::size_t slash = exe.find_last_of("/\\");
            if (slash != std::string::npos) {
                const std::string dir = exe.substr(0, slash + 1);
                tries.push_back(dir + "server.cfg");
                tries.push_back(dir + "Data/server.cfg");
            }
            for (const auto& t : tries) if (std::ifstream(t).good()) { cfg = t; break; }
        }
        if (!cfg.empty()) {
            std::string e;
            if (!LoadDedicatedServerConfig(cfg, out, &e)) return fail(e);
            g_configPath = cfg;
        }
    }

    // Environment first (container hosts set these), then flags override.
    int iv = 0; float fv = 0.0f;
    if (std::string e = EnvStr("OKAY_CHEAT_SIM"); !e.empty() && e != "0" && e != "off" && e != "false") {   // "1" = every cheat; or a list: speed,flood
        out.cheatSim = true;
        if (e != "1" && e != "on" && e != "true" && e != "all") out.cheatSimOnly = e;
    }
    if (std::string e = EnvStr("OKAY_SERVER_PORT"); !e.empty()) {
        if (!ParseInt(e, 1, 65535, iv)) return fail("OKAY_SERVER_PORT must be 1-65535");
        out.port = (std::uint16_t)iv;
    }
    if (std::string e = EnvStr("OKAY_SERVER_MAX_PLAYERS"); !e.empty()) {
        if (!ParseInt(e, 1, 1024, iv)) return fail("OKAY_SERVER_MAX_PLAYERS must be 1-1024");
        out.maxPlayers = iv;
    }
    if (std::string e = EnvStr("OKAY_SERVER_TICK"); !e.empty()) {
        if (!ParseFloat(e, 1.0f, 240.0f, fv)) return fail("OKAY_SERVER_TICK must be 1-240");
        out.tickRate = fv;
    }
    if (std::string e = EnvStr("OKAY_SERVER_NAME"); !e.empty()) out.name = e;
    if (std::string e = EnvStr("OKAY_SERVER_PASSWORD"); !e.empty()) out.password = e;
    if (EnvStr("OKAY_SERVER_AUTH") == "1") out.requireAuth = true;
    if (EnvStr("OKAY_SERVER_ADVERTISE") == "1") out.advertise = true;
    if (std::string e = EnvStr("OKAY_SERVER_PUBLIC_ADDR"); !e.empty()) out.publicAddr = e;
    if (std::string e = EnvStr("OKAY_SERVER_REGION"); !e.empty()) out.region = e;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto value = [&](std::string& v) -> bool {
            if (i + 1 >= argc) return false;
            v = argv[++i];
            return true;
        };
        std::string v;
        if (a == "--server") continue;
        else if (a == "--config") { ++i; continue; }   // loaded above
        else if (a == "--port") {
            if (!value(v) || !ParseInt(v, 1, 65535, iv)) return fail("--port needs a number from 1 to 65535");
            out.port = (std::uint16_t)iv;
        } else if (a == "--scene") {
            if (!value(v)) return fail("--scene needs a path");
            out.scenePath = v;
        } else if (a == "--max-players") {
            if (!value(v) || !ParseInt(v, 1, 1024, iv)) return fail("--max-players needs a number from 1 to 1024");
            out.maxPlayers = iv;
        } else if (a == "--tick") {
            if (!value(v) || !ParseFloat(v, 1.0f, 240.0f, fv)) return fail("--tick needs a rate from 1 to 240");
            out.tickRate = fv;
        } else if (a == "--name") {
            if (!value(v)) return fail("--name needs text");
            out.name = v;
        } else if (a == "--password") {
            if (!value(v)) return fail("--password needs text");
            out.password = v;
        } else if (a == "--auth") out.requireAuth = true;
        else if (a == "--no-encryption") out.encryption = false;
        else if (a == "--status") {
            if (!value(v) || !ParseFloat(v, 0.0f, 86400.0f, fv)) return fail("--status needs seconds (0 = off)");
            out.statusEvery = fv;
        } else if (a == "--run-for") {
            if (!value(v) || !ParseFloat(v, 0.0f, 1e7f, fv)) return fail("--run-for needs seconds");
            out.maxRuntime = fv;
        } else if (a == "--log") {
            if (!value(v) || v.empty()) return fail("--log needs a file path");
            out.logPath = v;
        } else if (a == "--advertise") out.advertise = true;
        else if (a == "--public-addr") {
            if (!value(v) || v.empty()) return fail("--public-addr needs the address players connect to");
            out.publicAddr = v;
        } else if (a == "--region") {
            if (!value(v)) return fail("--region needs text");
            out.region = v;
        } else if (a == "--max-speed") {
            if (!value(v) || !ParseFloat(v, 0.0f, 1e6f, fv)) return fail("--max-speed needs units per second");
            out.maxSpeed = fv;
        } else if (a == "--rate-limit") {
            if (!value(v) || !ParseInt(v, 0, 100000, iv)) return fail("--rate-limit needs messages per second");
            out.rateLimit = iv;
        } else if (a == "--kick-after") {
            if (!value(v) || !ParseInt(v, 0, 100000, iv)) return fail("--kick-after needs a count");
            out.kickAfter = iv;
        } else if (a == "--anticheat") {
            if (!value(v) || v.empty()) return fail("--anticheat needs an .okayac file");
            std::string why;
            AntiCheatSettings s;
            if (!s.LoadFile(v, &why)) return fail("--anticheat: " + why);
            out.anticheat = s; out.anticheatFile = v;
        } else if (a == "--report-kicks") {
            out.reportKicks = true;
        } else if (a == "--fixed-tick") {
            out.fixedTick = true;
        } else if (a == "--authoritative") {
            out.authoritative = true;
        } else if (a == "--no-ban-file") {
            out.noBanFile = true;
        } else if (a == "--no-audit-log") {
            out.noAuditLog = true;
        } else if (a == "--cheat-sim") {
            out.cheatSim = true;
        } else if (a == "--cheat-sim-hold") {
            if (!value(v) || std::atoi(v.c_str()) <= 0) return fail("--cheat-sim-hold needs seconds");
            out.cheatSimHold = std::min(120, std::atoi(v.c_str()));
        } else if (a == "--cheat-sim-only") {
            if (!value(v) || v.empty()) return fail("--cheat-sim-only needs a list, e.g. speed,flood");
            out.cheatSim = true; out.cheatSimOnly = v;
        } else if (a == "--ban" || a == "--unban") {
            if (!value(v) || v.empty()) return fail(a + " needs an identity, e.g. u:<account>, ip:198.51.100.0/24 or hw:<device id>");
            if (!BanList::ValidIdent(v)) {
                banmatch::Addr net; int prefix = 0;
                if (v.rfind("ip:", 0) == 0 && banmatch::ParseNet(v.substr(3), net, prefix))
                    return fail(a + ": '" + v + "' is too wide a range (at least /8 for IPv4, /16 for IPv6): it would ban a large part of the internet");
                return fail(a + ": '" + v + "' isn't an identity (u:<account>, ip:<address or range>, hw:<device id>)");
            }
            out.banTool = a == "--ban" ? DedicatedServerOptions::BanTool::Ban : DedicatedServerOptions::BanTool::Unban;
            out.banIdent = v;
        } else if (a == "--bans") {
            out.banTool = DedicatedServerOptions::BanTool::List;
        } else if (a == "--hours") {
            if (!value(v)) return fail("--hours needs a number");
            char* end = nullptr; const double h = std::strtod(v.c_str(), &end);
            if (v.empty() || end != v.c_str() + v.size() || !(h >= 0.0) || h > 24.0 * 365.0 * 50.0) return fail("--hours needs a number of hours >= 0 (0 = until lifted)");
            out.banHours = h;
        } else if (a == "--reason") {
            if (!value(v) || v.empty()) return fail("--reason needs a text");
            out.banReason = v;
        } else if (a == "--by") {
            if (!value(v) || v.empty()) return fail("--by needs a name");
            out.banBy = v;
        } else if (a == "--ban-file") {
            if (!value(v) || v.empty()) return fail("--ban-file needs a file");
            out.banFilePath = v;
        } else if (a == "--host-key") {
            if (!value(v) || v.empty()) return fail("--host-key needs a file");
            std::string why;
            if (!LoadHostKey(v, out.hostKeySeed, why)) return fail("--host-key: " + why);
            out.hostKeyFile = v;
        } else if (a.rfind("--", 0) == 0) return fail("unknown option " + a);
        else if (out.scenePath.empty()) out.scenePath = a;   // a bare path = the scene
    }
    if (out.advertise && out.publicAddr.empty())
        return fail("--advertise needs --public-addr (the address players connect to)");
    return true;
}

// ---- AsyncTokenCheck ---------------------------------------------------------
// A single worker thread drains a queue of tokens to verify; answers land in a
// cache the network tick reads. The lock/condition/thread are native on Windows
// (MinGW builds there use the win32 thread model, which has no std::thread).

namespace {
#if defined(_WIN32)
struct Lock {
    CRITICAL_SECTION cs; CONDITION_VARIABLE cv;
    Lock()  { InitializeCriticalSection(&cs); InitializeConditionVariable(&cv); }
    ~Lock() { DeleteCriticalSection(&cs); }
    void lock()   { EnterCriticalSection(&cs); }
    void unlock() { LeaveCriticalSection(&cs); }
    void wait()   { SleepConditionVariableCS(&cv, &cs, INFINITE); }   // call while locked
    void notify() { WakeAllConditionVariable(&cv); }
};
#else
struct Lock {
    std::mutex mu; std::condition_variable cv;
    void lock()   { mu.lock(); }
    void unlock() { mu.unlock(); }
    void wait()   { std::unique_lock<std::mutex> lk(mu, std::adopt_lock); cv.wait(lk); lk.release(); }
    void notify() { cv.notify_all(); }
};
#endif
struct Guard { Lock& l; explicit Guard(Lock& x) : l(x) { l.lock(); } ~Guard() { l.unlock(); } };

double NowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Runs web requests (server-browser listing + heartbeats) one at a time on a
// worker, so the game tick never waits on the network.
class BackgroundJobs {
public:
    BackgroundJobs() {
#if defined(_WIN32)
        thread_ = CreateThread(nullptr, 0, &Entry, this, 0, nullptr);
#else
        thread_ = std::thread([this] { Run(); });
#endif
    }
    ~BackgroundJobs() {   // finishes what's queued, then stops
        { Guard g(lock_); stop_ = true; }
        lock_.notify();
#if defined(_WIN32)
        if (thread_) { WaitForSingleObject(thread_, INFINITE); CloseHandle(thread_); }
#else
        if (thread_.joinable()) thread_.join();
#endif
    }
    void Post(std::function<void()> job) {
        { Guard g(lock_); jobs_.push_back(std::move(job)); }
        lock_.notify();
    }
    bool Idle() { Guard g(lock_); return jobs_.empty() && !busy_; }

private:
    void Run() {
        for (;;) {
            std::function<void()> job;
            {
                Guard g(lock_);
                while (!stop_ && jobs_.empty()) lock_.wait();
                if (jobs_.empty()) return;   // stopping and drained
                job = std::move(jobs_.front()); jobs_.pop_front();
                busy_ = true;
            }
            try { job(); } catch (...) {}
            Guard g(lock_); busy_ = false;
        }
    }
    Lock lock_;
    std::deque<std::function<void()>> jobs_;
    bool stop_ = false, busy_ = false;
#if defined(_WIN32)
    HANDLE thread_ = nullptr;
    static DWORD WINAPI Entry(LPVOID p) { static_cast<BackgroundJobs*>(p)->Run(); return 0; }
#else
    std::thread thread_;
#endif
};
} // namespace

struct AsyncTokenCheck::Impl {
    struct Entry { int state = -1; std::string userId; double at = 0.0; };
    Verify verify;
    float cacheSeconds = 300.0f;
    Lock lock;
    std::map<std::string, Entry> cache;               // by SHA-256 of the token, not the token itself
    std::deque<std::pair<std::string, std::string>> queue;   // (token, its hash)
    bool stop = false;
#if defined(_WIN32)
    HANDLE thread = nullptr;
    static DWORD WINAPI Entry_(LPVOID p) { static_cast<Impl*>(p)->Run(); return 0; }
#else
    std::thread thread;
#endif

    void Run() {
        for (;;) {
            std::string token, key;
            {
                Guard g(lock);
                while (!stop && queue.empty()) lock.wait();
                if (stop) return;
                token = std::move(queue.front().first);
                key = std::move(queue.front().second);
                queue.pop_front();
            }
            std::string uid;
            bool ok = false;
            try { ok = verify && verify(token, uid); } catch (...) { ok = false; }
            Guard g(lock);
            const double now = NowSeconds();
            cache[key] = Entry{ok ? 1 : 0, ok ? uid : std::string(), now};
            // Forget long-expired answers so a long-running server doesn't grow forever.
            for (auto it = cache.begin(); it != cache.end();)
                it = (it->second.state >= 0 && now - it->second.at > cacheSeconds * 4) ? cache.erase(it) : std::next(it);
        }
    }
};

AsyncTokenCheck::AsyncTokenCheck(Verify verify, float cacheSeconds) : m(new Impl) {
    m->verify = std::move(verify);
    m->cacheSeconds = cacheSeconds;
#if defined(_WIN32)
    m->thread = CreateThread(nullptr, 0, &Impl::Entry_, m.get(), 0, nullptr);
#else
    m->thread = std::thread([this] { m->Run(); });
#endif
}

AsyncTokenCheck::~AsyncTokenCheck() {
    { Guard g(m->lock); m->stop = true; }
    m->lock.notify();
#if defined(_WIN32)
    if (m->thread) { WaitForSingleObject(m->thread, INFINITE); CloseHandle(m->thread); }
#else
    if (m->thread.joinable()) m->thread.join();
#endif
}

int AsyncTokenCheck::Check(const std::string& token, std::string& outUserId) {
    if (token.empty()) return 0;   // anonymous: rejected when sign-in is required
    const std::string key = account::detail::Sha256Hex(token);
    Guard g(m->lock);
    const double now = NowSeconds();
    auto it = m->cache.find(key);
    if (it != m->cache.end()) {
        if (it->second.state < 0) return -1;   // the worker is on it
        if (now - it->second.at <= m->cacheSeconds) {
            outUserId = it->second.userId;
            return it->second.state;
        }
    }
    // Every new token is a web request: a flood of them waits no longer than
    // a short queue, the rest are told to come back.
    if (m->queue.size() >= kMaxQueued) return -2;
    m->cache[key] = Impl::Entry{-1, std::string(), now};
    m->queue.emplace_back(token, key);
    m->lock.notify();
    return -1;
}

std::size_t AsyncTokenCheck::Pending() const {
    Guard g(m->lock);
    return m->queue.size();
}

// ---- The server loop ---------------------------------------------------------

void RequestDedicatedServerStop() { g_stop = true; }

int RunBanTool(const DedicatedServerOptions& opts, std::FILE* out) {
    std::string path = opts.banFilePath;
    if (path.empty() && opts.anticheat.enabled) path = opts.anticheat.banFile;
    if (path.empty()) path = "okay_bans.txt";
    BanList list;
    std::string err;
    if (!list.Load(path, &err)) { std::fprintf(out, "[bans] %s\n", err.c_str()); return 1; }
    const std::int64_t now = (std::int64_t)std::time(nullptr);
    if (opts.banTool == DedicatedServerOptions::BanTool::List) {
        std::fprintf(out, "[bans] %s: %zu ban(s)\n", path.c_str(), list.Size());
        for (const auto& [ident, e] : list.Entries()) {
            const bool over = e.until != 0 && now >= e.until;
            std::fprintf(out, "  %-8s %s\n           %s, made %s by %s%s%s\n", BanKindName(ident), ident.c_str(),
                         e.until ? ("until " + UtcTimeText(e.until)).c_str() : "permanent", UtcTimeText(e.when).c_str(),
                         e.by.empty() ? "(unknown)" : e.by.c_str(), e.reason.empty() ? "" : (": " + e.reason).c_str(), over ? " (ended)" : "");
        }
        return 0;
    }
    if (opts.banTool == DedicatedServerOptions::BanTool::Unban) {
        if (!list.Remove(opts.banIdent)) { std::fprintf(out, "[bans] %s has no ban for %s\n", path.c_str(), opts.banIdent.c_str()); return 1; }
        if (!list.Save(&err)) { std::fprintf(out, "[bans] %s\n", err.c_str()); return 1; }
        std::fprintf(out, "[bans] lifted the %s ban %s (%s)\n", BanKindName(opts.banIdent), opts.banIdent.c_str(), path.c_str());
        return 0;
    }
    // Addresses are shared (home routers, cafes, schools, mobile carriers): an address ban is timed unless asked.
    const bool address = opts.banIdent.rfind("ip:", 0) == 0 || opts.banIdent.rfind("a:", 0) == 0;
    const double hours = opts.banHours >= 0.0 ? opts.banHours : (address ? 168.0 : 0.0);
    if (!list.Add(opts.banIdent, now, hours, opts.banReason, opts.banBy)) {
        std::fprintf(out, "[bans] couldn't add %s (the list is full)\n", opts.banIdent.c_str()); return 1;
    }
    if (!list.Save(&err)) { std::fprintf(out, "[bans] %s\n", err.c_str()); return 1; }
    BanEntry e; list.IsBanned(opts.banIdent, now, &e);
    std::fprintf(out, "[bans] %s ban %s: %s, reason \"%s\", by %s (%s). A running server applies it within a few seconds.\n",
                 BanKindName(opts.banIdent), opts.banIdent.c_str(), e.until ? ("until " + UtcTimeText(e.until)).c_str() : "permanent",
                 e.reason.c_str(), e.by.c_str(), path.c_str());
    return 0;
}

int RunDedicatedServer(Scene& scene, const DedicatedServerOptions& opts) {
    if (opts.banTool != DedicatedServerOptions::BanTool::None) return RunBanTool(opts, stdout);
    if (opts.cheatSimHold > 0) {   // the cheat simulator's helper: hold the inherited handle for a while, then exit
        std::this_thread::sleep_for(std::chrono::seconds(opts.cheatSimHold));
        return 0;
    }
    if (opts.cheatSim) {   // not a server run: a self-test of the anti-cheat (nothing leaves this machine)
        CheatSimOptions so;
        so.only = opts.cheatSimOnly;
        if (opts.anticheatFile.size() && opts.anticheat.enabled) so.rules = opts.anticheat.ToText();   // your own rules, if you gave a file
        so.out = stdout;
        const CheatSimReport r = RunCheatSim(so);
        return r.Ok() ? 0 : 1;
    }
    g_stop = false;
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);

    // The scene's NetworkManager (its settings and any game code wired to it), or a
    // fresh one when the scene doesn't have one.
    NetworkManager* net = scene.FindObjectOfType<NetworkManager>();
    if (!net) net = scene.CreateGameObject("Network")->AddComponent<NetworkManager>();
    net->autoStart  = NetworkManager::AutoStart::None;   // we host below, on our port
    net->dedicated  = true;
    net->maxPlayers = opts.maxPlayers;
    net->snapshotRate = opts.tickRate;
    net->serverName = opts.name;
    net->password   = opts.password;
    net->encryption = opts.encryption;
    if (opts.maxSpeed > 0.0f) net->maxMoveSpeed = opts.maxSpeed;
    if (opts.rateLimit > 0) net->maxMessagesPerSecond = opts.rateLimit;
    if (opts.kickAfter > 0) net->kickAfterViolations = opts.kickAfter;
    if (!opts.game.empty()) net->gameId = opts.game;
    if (net->mapName.empty()) net->mapName = scene.Name();

    std::unique_ptr<AsyncTokenCheck> auth;
    if (opts.requireAuth) {
        auth = std::make_unique<AsyncTokenCheck>([](const std::string& token, std::string& uid) {
            return Account::VerifyToken(token, uid);
        });
        AsyncTokenCheck* a = auth.get();
        net->SetJoinCheck([a](const std::string& token, std::string& uid) { return a->Check(token, uid); });
    }

    // A new session: Reset() plus time scale 1. The server steps Time itself by a fixed tick, and its options
    // carry no time scale, so a scale left from an earlier run in this process (a test, an embedding host)
    // would only be stale state that slows the world. A scene script's Start() below may still set its own.
    Game::BeginSession();
    scene.Start();
    // The command line's .okayac wins over a scene's AntiCheatConfig (which
    // applied its own at Start).
    if (!opts.anticheatFile.empty()) net->anticheat.settings = opts.anticheat;
    if (net->anticheat.settings.enabled && !net->anticheat.settings.ticketKey.empty() && net->anticheat.settings.ticketAudience.empty()) {
        // Without one, a ticket for any other server would let its holder in.
        std::fprintf(stderr, "[server] the anti-cheat rules set a ticketKey but no ticketAudience (this server's id in tickets); not starting\n");
        return 2;
    }
    // The anti-cheat on: bans and an audit log are on too, in the server's folder, unless the rules name
    // other files or they are switched off. (Nothing here leaves the machine.)
    if (net->anticheat.settings.enabled) {
        AntiCheatSettings& as = net->anticheat.settings;
        if (as.banFile.empty() && !opts.noBanFile) as.banFile = "okay_bans.txt";
        if (as.auditLog.empty() && !opts.noAuditLog) as.auditLog = "okay_anticheat_audit.log";
        if (as.incidentLog.empty() && !opts.noAuditLog) as.incidentLog = "okay_anticheat_incidents.log";   // the evidence log
    }
    if (!opts.hostKeySeed.empty()) net->SetHostIdentity(opts.hostKeySeed);
    if (opts.fixedTick) net->netTickRate = opts.tickRate;
    if (opts.authoritative) net->authoritativeMovement = true;
    // --report-kicks: the account this machine is signed in to files them, and
    // says so, so whoever reviews them knows which server sent them.
    std::shared_ptr<KickReporter> kickReporter;
    if (opts.reportKicks) {
        if (!Account::IsLoggedIn()) {
            std::fprintf(stderr, "[server] --report-kicks needs this machine signed in to an OkaySpace account (it files the reports)\n");
            return 2;
        }
        kickReporter = std::make_shared<KickReporter>(opts.name, [](const std::string& path, const std::string& method,
                                                                      const std::string& body, const std::string& header) {
            std::thread([=] { Account::Api(path, method, body, header); }).detach();   // never stalls the tick
        });
        auto started = std::chrono::steady_clock::now();
        // OkayAntiCheat's evidence log too: every decision above "log" (at most 120 an hour from this server).
        auto sentAt = std::make_shared<std::deque<double>>();
        net->SetAntiCheatIncidentSink([sentAt, started, kickReporter](const std::string& path, const std::string& method,
                                                                      const std::string& body, const std::string& header) {
            const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            while (!sentAt->empty() && now - sentAt->front() >= 3600.0) sentAt->pop_front();
            if (sentAt->size() >= 120) return;
            sentAt->push_back(now);
            kickReporter->Send(path, method, body, header);   // the same account and the same non-blocking sender as the kick reports
        });
        net->SetAntiCheatKickHandler([kickReporter, started](const NetworkManager::AntiCheatKick& k) {
            const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            if (kickReporter->File(k, now))
                std::printf("[server] anti-cheat kick of %s reported for review\n", k.name.c_str());
        });
    }
    if (opts.encryption && !net::SecureChannel::Available()) {
        std::fprintf(stderr, "[server] encryption is on, but this server was built without libsodium (--no-encryption to run unencrypted)\n");
        return 2;
    }
    if (!net->StartServer(opts.port)) {
        std::fprintf(stderr, "[server] couldn't listen on UDP port %u (is it in use?)\n", (unsigned)opts.port);
        return 2;
    }
    if (!g_configPath.empty()) std::printf("[server] settings from %s\n", g_configPath.c_str());
    std::printf("[server] \"%s\" listening on UDP %u \xC2\xB7 up to %d players \xC2\xB7 tick %.0f Hz%s%s%s%s%s\n",
                opts.name.c_str(), (unsigned)net->ServerPort(), opts.maxPlayers, opts.tickRate,
                opts.fixedTick ? " (fixed)" : "",
                net->authoritativeMovement ? ", authoritative movement" : "",
                opts.requireAuth ? " \xC2\xB7 sign-in required" : "",
                opts.password.empty() ? "" : " \xC2\xB7 password",
                opts.encryption ? " \xC2\xB7 encrypted" : "");
    if (!opts.anticheatFile.empty())
        std::printf("[server] anti-cheat %s from %s\n", net->anticheat.settings.enabled ? "on" : "OFF (enabled false)",
                    opts.anticheatFile.c_str());
    if (net->anticheat.settings.enabled) {
        const AntiCheatSettings& as = net->anticheat.settings;
        std::printf("[server] anti-cheat bans: %s \xC2\xB7 audit log: %s \xC2\xB7 evidence log: %s \xC2\xB7 rule pack: %s \xC2\xB7 enforcement: %s\n",
                    as.banFile.empty() ? "kept until restart" : as.banFile.c_str(), as.auditLog.empty() ? "off" : as.auditLog.c_str(),
                    as.incidentLog.empty() ? "off" : as.incidentLog.c_str(), as.rulePack.empty() ? "built-in rules" : as.rulePack.c_str(),
                    as.enforceLines.empty() ? "off (log only)" : "on (enforce.* in the rules)");
    }
    if (kickReporter)
        std::printf("[server] anti-cheat kicks of signed-in players are reported for admin review as %s (nothing is banned automatically)\n",
                    Account::Username().c_str());
    if (!opts.hostKeySeed.empty())
        std::printf("[server] host key from %s; clients can pin %s%s\n", opts.hostKeyFile.c_str(),
                    net->HostIdentityPublicKey().c_str(), opts.encryption ? "" : " (needs encryption on)");
    std::fflush(stdout);

    // Server browser listing: register, heartbeat the player count, unlist on stop.
    std::unique_ptr<BackgroundJobs> web;
    auto listingId = std::make_shared<std::string>();
    if (opts.advertise) {
        if (!Account::IsLoggedIn()) {
            std::fprintf(stderr, "[server] advertise: not signed in to OkaySpace on this machine, so not listed (sign in once with --login NAME)\n");
        } else {
            web = std::make_unique<BackgroundJobs>();
            GameSession gs;
            gs.name = opts.name; gs.hostAddr = opts.publicAddr; gs.port = net->ServerPort();
            gs.maxPlayers = opts.maxPlayers; gs.region = opts.region; gs.game = net->gameId;
            gs.map = net->mapName; gs.hasPassword = !opts.password.empty(); gs.dedicated = true;
            web->Post([gs, listingId] {
                *listingId = Matchmaking::Advertise(gs);
                if (listingId->empty()) std::fprintf(stderr, "[server] couldn't list the server (is game_sessions set up?)\n");
                else std::printf("[server] listed in the server browser as %s:%d\n", gs.hostAddr.c_str(), gs.port);
                std::fflush(stdout);
            });
        }
    }
    double lastBeat = 0.0;

    using clock = std::chrono::steady_clock;
    const float dt = 1.0f / opts.tickRate;
    const auto started = clock::now();
    // The pacing arithmetic this loop always had (a tick is due a tick after the last one was
    // due; a tick more than 4 late is not caught up), as Core/TickPacer so it is tested with a
    // made-up clock. The game advances one `dt` per tick, never the real elapsed time.
    TickPacer pacer(opts.tickRate);
    pacer.Start(0);
    const auto sinceStartNs = [&started] {
        return (std::int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - started).count();
    };
    double lastStatus = 0.0, busySum = 0.0; long busyTicks = 0;
    std::map<std::uint32_t, std::string> known;   // roster last tick (for join/leave lines)
    int reportsSeen = FinishedMatchReports();

    while (!g_stop && !Game::QuitRequested()) {
        const auto t0 = clock::now();
        Time::Step(dt);
        scene.Update(Time::DeltaTime());
        busySum += std::chrono::duration<double, std::milli>(clock::now() - t0).count(); ++busyTicks;

        // Join / leave lines from the roster.
        std::map<std::uint32_t, std::string> now;
        for (const auto& p : net->Peers()) now[p.id] = p.name;
        for (const auto& [id, nm] : now)
            if (!known.count(id)) {
                const std::string uid = net->PeerUserId(id);
                std::printf("[server] + %s joined (id %u%s%s) \xC2\xB7 %lu online\n", nm.c_str(), id,
                            uid.empty() ? "" : ", account ", uid.c_str(), (unsigned long)now.size());
            }
        for (const auto& [id, nm] : known)
            if (!now.count(id)) std::printf("[server] - %s left (id %u) \xC2\xB7 %lu online\n", nm.c_str(), id, (unsigned long)now.size());
        if (now.size() != known.size() || now != known) std::fflush(stdout);
        known.swap(now);
        if (const int done = FinishedMatchReports(); done != reportsSeen) {   // net_match_end() results
            reportsSeen = done;
            const std::string st = LastMatchReportStatus();
            if (st == "ok") std::printf("[server] match results saved\n");
            else std::fprintf(stderr, "[server] match results not saved: %s\n", st.c_str());
            std::fflush(stdout);
        }

        const double up = std::chrono::duration<double>(clock::now() - started).count();
        if (opts.statusEvery > 0.0f && up - lastStatus >= opts.statusEvery) {
            lastStatus = up;
            std::printf("[server] %lu/%d players \xC2\xB7 up %s \xC2\xB7 tick %.2f ms avg\n",
                        (unsigned long)known.size(), opts.maxPlayers, Uptime(up).c_str(), busyTicks ? busySum / busyTicks : 0.0);
            std::fflush(stdout);
            busySum = 0.0; busyTicks = 0;
        }
        if (web && up - lastBeat >= 30.0 && web->Idle()) {   // keep the listing fresh
            lastBeat = up;
            const int players = (int)known.size();
            web->Post([listingId, players] { if (!listingId->empty()) Matchmaking::Heartbeat(*listingId, players); });
        }
        if (opts.maxRuntime > 0.0f && up >= opts.maxRuntime) break;

        // Fixed rate: sleep to the next tick (catch up without a spiral if we fall behind).
        const auto wait = std::chrono::nanoseconds(pacer.FinishTick(sinceStartNs()));
        if (wait > std::chrono::nanoseconds::zero()) {
#if defined(_WIN32)
            Sleep((DWORD)std::chrono::duration_cast<std::chrono::milliseconds>(wait).count());
#else
            std::this_thread::sleep_for(wait);
#endif
        }
    }
    std::printf("[server] stopping\n");
    std::fflush(stdout);
    if (web) {   // unlist, then let the worker finish
        web->Post([listingId] { if (!listingId->empty()) Matchmaking::Unregister(*listingId); });
        web.reset();
    }
    if (PendingMatchReports() > 0) {   // a match that just ended: let its results reach the database
        WaitForMatchReports(8000);
        const std::string st = LastMatchReportStatus();
        if (!st.empty() && st != "ok") std::fprintf(stderr, "[server] match report: %s\n", st.c_str());
    }
    net->Stop();
    return 0;
}

} // namespace okay
