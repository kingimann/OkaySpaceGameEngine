#pragma once
// ---------------------------------------------------------------------------
// Dedicated (headless) game server: run a game scene with no window, renderer
// or audio, as the authoritative server players connect to. The shipped player
// does this with `okay-player --server ...`; the same code drives tests.
//
// What it does on top of NetworkManager:
//   - loads/uses the scene's NetworkManager (adds one if the scene has none),
//     puts it in dedicated mode (no host avatar, hears every room) and hosts;
//   - steps the scene at a fixed tick rate (simulation + networking);
//   - optionally only lets signed-in OkaySpace (Supabase) accounts join, with the
//     token checks running off the tick so a slow web request never stalls play;
//   - logs joins/leaves and a periodic status line, and stops cleanly on
//     Ctrl+C / SIGTERM (what container hosts send).
// ---------------------------------------------------------------------------
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include "okay/AntiCheat/AntiCheat.hpp"
#include "okay/Net/NetworkManager.hpp"

namespace okay {

class Scene;

struct DedicatedServerOptions {
    std::uint16_t port = 45000;      ///< UDP port to listen on
    std::string scenePath;           ///< scene to run ("" = the game's startup scene)
    int   maxPlayers = 16;           ///< joins beyond this are refused ("server is full")
    float tickRate = 30.0f;          ///< simulation + snapshot ticks per second
    std::string name = "OkaySpace Server";   ///< shown to clients on join
    std::string password;            ///< "" = open
    bool  requireAuth = false;       ///< only signed-in OkaySpace accounts may join
    bool  encryption = true;         ///< encrypt traffic when both ends support it
    float statusEvery = 60.0f;       ///< seconds between status lines (0 = never)
    float maxRuntime = 0.0f;         ///< stop after this many seconds (0 = run until stopped)
    std::string logPath;             ///< --log: also write everything printed to this file ("" = no)
    // Server browser: list this server in the launcher's Internet tab (needs the
    // OkaySpace account signed in on this machine, and an address players reach).
    bool  advertise = false;
    std::string publicAddr;          ///< address players connect to (IP or hostname)
    std::string region;              ///< e.g. "EU", "US East"
    std::string game;                ///< game title shown in the browser (the player fills it in)
    // Anti-cheat basics (NetworkManager::maxMoveSpeed / maxMessagesPerSecond / kickAfterViolations).
    float maxSpeed = 0.0f;           ///< --max-speed: units per second (0 = off)
    int   rateLimit = 0;             ///< --rate-limit: custom messages per second per player (0 = off)
    int   kickAfter = 0;             ///< --kick-after: rejected moves in a minute before a kick (0 = never)
    /// --anticheat FILE / anticheat = FILE: the .okayac rules to enforce (loaded
    /// while reading the options, so a bad file stops startup with its error).
    std::string anticheatFile;
    AntiCheatSettings anticheat;     ///< what anticheatFile holds (enabled only when one was given)
    /// --host-key FILE / host_key = FILE: the server's identity seed (base64url,
    /// 32 bytes, from FILE), read while parsing. Clients can pin the public key
    /// it prints at startup (NetworkManager::pinnedHostKey).
    std::string hostKeyFile;
    std::string hostKeySeed;
    /// --report-kicks / report_kicks = true: every anti-cheat kick of a
    /// signed-in player is filed to the backend (ac_reports) for admin review,
    /// as a report from the account this machine is signed in to. Nothing is
    /// banned automatically.
    bool reportKicks = false;
    /// --fixed-tick / fixed_tick = true: run the network on a fixed tick at
    /// tickRate (NetworkManager::netTickRate): snapshots carry the tick and
    /// clients send once a tick. Off: as before.
    bool fixedTick = false;
    /// --authoritative / authoritative = true: the server moves players from
    /// their inputs (NetworkManager::authoritativeMovement). Off: the scene's
    /// own setting is left as it is.
    bool authoritative = false;
    /// --no-ban-file / --no-audit-log (config: ban_file = off, audit_log = off): with the anti-cheat on, the
    /// server keeps a ban list ("okay_bans.txt") and an audit log ("okay_anticheat_audit.log") in its folder
    /// unless the rules name other files. These turn the defaults off.
    bool noBanFile = false, noAuditLog = false;
    /// --cheat-sim / OKAY_CHEAT_SIM: don't serve; run the cheat simulator (okay/AntiCheat/CheatSim.hpp) on this
    /// machine, print what the anti-cheat caught, and exit (0 = everything caught, 1 = something missed).
    bool cheatSim = false;
    std::string cheatSimOnly;        ///< --cheat-sim-only speed,flood: run just these (see CheatSimOptions::only)
    /// --cheat-sim-hold SECONDS: the cheat simulator's helper process (its "handle" step starts this program with it): do
    /// nothing for that long, holding the memory handle it inherited, then exit. Not a server run.
    int cheatSimHold = 0;
    /// The ban tool (not a server run: change the ban file and exit; a running server picks the change up within a few
    /// seconds and kicks anyone it now bans). --ban IDENT / --unban IDENT / --bans (list). IDENT is u:<account>,
    /// ip:<address or CIDR range> (IPv4 or IPv6) or hw:<device id>; the server prints each joining player's three.
    enum class BanTool { None, Ban, Unban, List } banTool = BanTool::None;
    std::string banIdent;
    double banHours = -1.0;          ///< --hours H (0 = until lifted); unset: 7 days for an address, else until lifted
    std::string banReason = "banned by the server admin";   ///< --reason TEXT
    std::string banBy = "admin";     ///< --by NAME (who made it)
    std::string banFilePath;         ///< --ban-file FILE (default: the rules' banFile, else okay_bans.txt here)
};

/// What --report-kicks files: an ac_reports "player" row from the server's
/// account about the kicked one (no new SQL; anticheat.sql allows it), with
/// what the anti-cheat caught. One per account per hour and 20 an hour in all
/// (the backend's own limit), so a flood of kicks can't flood the reports.
/// `send` does the request (Account::Api on a background thread in the server).
class KickReporter {
public:
    using Sender = std::function<void(const std::string& path, const std::string& method,
                                      const std::string& body, const std::string& header)>;
    KickReporter(std::string game, Sender send) : m_game(std::move(game)), m_send(std::move(send)) {}
    /// File `k` (at `nowSeconds`); false when it isn't (anonymous, throttled, malformed).
    bool File(const NetworkManager::AntiCheatKick& k, double nowSeconds);
    static constexpr int kPerHour = 20;
    /// The kick's evidence bundle (k.evidence) rides on the report, re-written with its
    /// account and address cleared unless this is true (it is off: the bundle's own
    /// BundleOptions already leave them out; this is the second lock). At most 16 KiB;
    /// a bundle that doesn't parse is left off and the report is still filed.
    bool includeIdentifiers = false;
    /// The evidence JSON File() would attach for `k` ("" = none).
    std::string EvidenceFor(const NetworkManager::AntiCheatKick& k) const;
    /// Send any other request with this reporter's sender (OkayAntiCheat's evidence-log rows).
    void Send(const std::string& path, const std::string& method, const std::string& body, const std::string& header) const {
        if (m_send) m_send(path, method, body, header);
    }
private:
    std::string m_game;
    Sender m_send;
    std::map<std::string, double> m_lastByUser;
    std::deque<double> m_sent;
};

/// Read `--server` and its flags (plus OKAY_SERVER_* environment variables, which
/// container hosts use) into `out`. Returns true when `--server` was given.
/// Flags: --port N, --scene PATH, --max-players N, --tick HZ, --name TEXT,
/// --password TEXT, --auth, --no-encryption, --status SECONDS, --run-for SECONDS, --log FILE,
/// --advertise, --public-addr HOST, --region TEXT.
/// Environment: OKAY_SERVER_PORT, OKAY_SERVER_MAX_PLAYERS, OKAY_SERVER_TICK,
/// OKAY_SERVER_NAME, OKAY_SERVER_PASSWORD, OKAY_SERVER_AUTH=1,
/// OKAY_SERVER_ADVERTISE=1, OKAY_SERVER_PUBLIC_ADDR, OKAY_SERVER_REGION. Flags win.
/// On a bad value, returns true with `error` set.
bool ParseDedicatedServerArgs(int argc, char** argv, DedicatedServerOptions& out, std::string* error = nullptr);
/// Read a server.cfg ("key = value" lines, # comments) into `out`: port, name,
/// max_players, tick, password, auth, encryption, status, scene, advertise,
/// public_addr, region, max_speed, rate_limit, kick_after. False with `error`
/// set on a bad value. ParseDedicatedServerArgs loads one automatically: the
/// file given with --config, else server.cfg in the working folder or beside the
/// executable. Precedence: config file < environment < flags.
bool LoadDedicatedServerConfig(const std::string& path, DedicatedServerOptions& out, std::string* error = nullptr);
/// Where the config came from ("" = none) after ParseDedicatedServerArgs.
const std::string& DedicatedServerConfigPath();
/// The usage text for --help.
const char* DedicatedServerUsage();

/// Token checks that never block the caller: the first Check() for a token
/// queues it for a background worker and returns -1 (pending); later calls
/// return the cached answer (1 accept with the user id, 0 reject). Answers are
/// cached for `cacheSeconds`. Plugs straight into NetworkManager::SetJoinCheck.
class AsyncTokenCheck {
public:
    using Verify = std::function<bool(const std::string& token, std::string& outUserId)>;
    explicit AsyncTokenCheck(Verify verify, float cacheSeconds = 300.0f);
    ~AsyncTokenCheck();
    AsyncTokenCheck(const AsyncTokenCheck&) = delete;
    AsyncTokenCheck& operator=(const AsyncTokenCheck&) = delete;

    /// 1 = valid (outUserId set), 0 = invalid / empty token, -1 = still checking,
    /// -2 = kMaxQueued checks already waiting (busy: the join is refused).
    int Check(const std::string& token, std::string& outUserId);
    static constexpr std::size_t kMaxQueued = 64;
    /// Number of checks waiting for the worker (diagnostics / tests).
    std::size_t Pending() const;

private:
    struct Impl;   // the worker thread + cache (native threads on Windows, std::thread elsewhere)
    std::unique_ptr<Impl> m;
};

/// Run `scene` as a dedicated server until stopped. Returns a process exit code
/// (0 = clean stop, 2 = couldn't open the port).
/// The ban tool behind --ban / --unban / --bans: changes (or lists) the ban file, prints what it did to `out`, returns
/// the exit code. RunDedicatedServer calls it when opts.banTool is set.
int RunBanTool(const DedicatedServerOptions& opts, std::FILE* out);
int RunDedicatedServer(Scene& scene, const DedicatedServerOptions& opts);
/// Ask a running RunDedicatedServer loop to stop (also what SIGINT/SIGTERM do).
void RequestDedicatedServerStop();

} // namespace okay
