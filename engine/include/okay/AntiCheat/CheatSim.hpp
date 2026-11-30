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

} // namespace okay
