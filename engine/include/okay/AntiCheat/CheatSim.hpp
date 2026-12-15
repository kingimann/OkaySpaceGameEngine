#pragma once
// ---------------------------------------------------------------------------
// CheatSim.hpp : a cheat simulator you can run on purpose.
//
// RunCheatSim starts a headless server on this machine (loopback, nothing leaves
// it) and points a "rogue client" at it. The rogue is raw network packets, so it
// can do what a modified game would: move at 60 units a second, jump 500 units,
// send NaN, write a server-only variable, flood messages, claim a hit with a
// weapon that doesn't exist, press a button on a perfect timer. Each cheat gets
// a fresh server with the anti-cheat rules on; the report says whether the server
// caught it and how. A normal client plays next to the cheat and must be left
// alone. A last scenario shows the ban list: a cheater is banned, the server is
// restarted, and the cheater is still refused. The "bans" scenario bans by
// account, by address range and by device (fuzzy: a new disk doesn't help), lifts
// each ban again, kicks a player banned mid-game and lets a timed ban run out.
// The ban list and audit log it writes are real files you can open. Six more steps show OkayAntiCheat's rules database
// (signed packs, rollback refused), the client detectors run for real in this process where the platform allows (own
// code patched in memory, executable memory outside modules, a helper process holding the memory open) and the
// enforcement levels: a client finding disconnects at most, a developer tool only ever warns, a replayed macro is warned.
//
// Run it from the dedicated server: `OkaySpacePlayer.exe --server --cheat-sim`
// (docs/try_it.md has the steps). The tests (tests/test_anticheat_hard.cpp) run it
// too. Written from docs/online/anticheat.md; no outside code.
// ---------------------------------------------------------------------------
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace okay {

struct CheatSimOptions {
    /// .okayac rules text for the servers ("" = the built-in rules, listed in docs/online/anticheat.md).
    std::string rules;
    /// Which cheats to run, comma separated ("" = all): speed, teleport, garbage, servervar, flood,
    /// hitclaim, macro, ban, bans, spoof, and OkayAntiCheat's rule-pack, detector and enforcement steps: rulepack, memory, inject,
    /// handle, automation, devtool. (Aliases: OKAY_CHEAT_SIM in the environment fills this in the dedicated server.)
    std::string only;
    /// Folder for the ban list and audit log files ("" = a new folder in the system temp folder).
    std::string dir;
    /// Print a line per step here (nullptr = quiet).
    std::FILE* out = nullptr;
};

struct CheatSimResult {
    std::string name;      ///< "speed", "teleport", ...
    std::string what;      ///< what the rogue did, in plain words
    bool caught = false;   ///< the server flagged, refused or kicked it
    std::string how;       ///< what the server did (log style)
    bool honestHarmed = false;   ///< the normal client was flagged or kicked (always a failure)
};

struct CheatSimReport {
    std::vector<CheatSimResult> results;
    std::string banFile, auditFile;   ///< where the last scenario wrote them
    std::string auditText;            ///< the audit log's lines
    bool Ok() const {
        for (const auto& r : results) if (!r.caught || r.honestHarmed) return false;
        return !results.empty();
    }
};

CheatSimReport RunCheatSim(const CheatSimOptions& opts);

/// The simulator's memory patch: flips one byte of a function in this program's own code (a function nothing calls), or
/// flips it back on the next call. False when the operating system refuses. The tests use it too.
bool CheatSimFlipCodeByte();

/// The built-in rules the simulator's servers use.
const char* CheatSimDefaultRules();

// ---- The bot simulator (anti-bot, okay/AntiCheat/AntiBot.hpp; docs/status/anti_bot.md part D) ----------------------
// Isolated and in-process: simulated accounts (automated farming, combat bots, macros and autoclickers, coordinated farms,
// account factories, direct API abuse, market snipers) play next to simulated legitimate players (repetitive grinders,
// switch-access players with and without a declared accessibility tool, key repeat, idle and offline income, fast skilled
// players, marathon days, a family sharing one PC, a LAN party, fair traders, a school class making accounts together)
// over simulated hours, all fed into ONE AntiBot in time order, as a server would. Nothing leaves the process; no network.
// The report is a confusion table: per kind, how many accounts were only watched, warned or more, restricted or more, and
// temporarily banned. A legitimate account warned or more is a false positive.
struct BotSimOptions {
    std::uint64_t seed = 20261214;   ///< every run with the same seed gives the same table
    int perKind = 8;                 ///< accounts of each kind (farms and factories make groups of this size)
    double hours = 26.0;             ///< simulated time
    std::string rules;               ///< extra ".okayac" bot.* / enforce.* lines on top of the simulator's own
    std::FILE* out = nullptr;        ///< print the table here (nullptr = quiet)
};
struct BotSimRow {
    std::string kind;       ///< "farm_bot", "grinder", ...
    bool bot = false;       ///< true: an automated account (a hit is a true positive)
    int accounts = 0;
    int watched = 0;        ///< reached at least "watch" (logged only)
    int warned = 0;         ///< reached at least "warn" (the player is told): a detection
    int restricted = 0;     ///< reached at least "restrict"
    int banned = 0;         ///< a temporary ban was decided
    double firstDetectHours = -1.0;   ///< the earliest time an account of this kind was warned (-1 = never)
    std::string example;    ///< one account's evidence record (JSON), for the report
};
struct BotSimReport {
    std::vector<BotSimRow> rows;
    std::uint64_t events = 0;           ///< simulated events fed in
    int legitFlagged = 0, legitAccounts = 0, botsDetected = 0, botAccounts = 0;
    bool booksBalanced = true;          ///< AssetLedger::Audit at the end
    std::string Table() const;          ///< the confusion table as text
};
BotSimReport RunBotSim(const BotSimOptions& opts);

} // namespace okay
