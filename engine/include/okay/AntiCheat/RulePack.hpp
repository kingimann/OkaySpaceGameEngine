#pragma once
// ---------------------------------------------------------------------------
// RulePack.hpp : OkayAntiCheat's detection rules database (docs/online/okay_anticheat.md, section 12, round D1).
//
// A rule pack is DATA, not code: a small text file that names detection rules (what a detector should look for: module
// or driver hashes and names, which of the game's own code sections to hash, behaviour thresholds) and, per rule, its
// category, severity, enforcement level and whether it describes a developer / debugging / automation tool. New rules
// are added by publishing a new pack, without rebuilding the game or the anti-cheat.
//
//   okayac-rules/1
//   version 7                       a whole number; a pack is only taken over one with a LOWER version (rollback guard)
//   game *                          the game id it is for ("*" = any game)
//   rule inject.speedhack_dll       one block per rule, ids are [a-z0-9._-], at most 64 characters
//   category injection              injection | memory | process | file | automation | driver | debugger | gameplay | other
//   severity 4                      1 (a hint) .. 5 (proof)
//   action disconnect               log | warn | block | disconnect | ban (the most this rule may do; see Enforcement.hpp)
//   devtool false                   true for debuggers, profilers, overlays, accessibility and input tools: never more than warn
//   repeat 2                        findings within `window` seconds before the action applies (default 1)
//   window 300
//   cooldown 60                     seconds before the same rule acts on the same player again
//   desc A known speed hack module  ASCII, shown to admins (never to players)
//   match module_sha256 <64 hex>    the detectors' match kinds, see MatchKind below (repeatable)
//   end
//   signature <key id: 16 hex> <signature: 128 hex>
//
// The signature is Ed25519 (RFC 8032) through okayac::ed25519 (AntiCheatCrypto.hpp: libsodium in every release, rule 18)
// over the bytes "okayac-rules-sig/1\n" followed by every byte of the file before the "signature" line. The prefix keeps
// a pack signature from ever being valid as a manifest or update signature and the reverse.
//
// Trust: a pack is taken only when its signature verifies under one of the rule keys built into the program
// (-DOKAY_AC_RULES_KEYS, public keys). A build with none built in (a developer build) takes OKAY_AC_RULES_KEY from the
// environment instead, the same rule AntiCheatIntegrity.hpp's TrustedKeys uses. With no key at all every pack is refused
// and the built-in rules (BuiltInRules) stay in force.
//
// Fail safe (RulePackStore): a candidate (fetched or shipped) replaces the last good pack only if it parses, its
// signature verifies, it is for this game, and its version is HIGHER than the highest version this machine ever
// accepted (kept in a small state file). Anything else keeps the last good pack, and the reason is logged.
//
// Written for OkayAntiCheat from the design document and RFC 8032; no outside code.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "AntiCheatIntegrity.hpp"   // ed25519, ParseSeed, ParseKeyList, EnvFn, og helpers
#include "okay/Core/NumberParse.hpp"
#include "okay/Crypto/Sha256.hpp"

#ifndef OKAY_AC_RULES_KEYS
#define OKAY_AC_RULES_KEYS ""
#endif

namespace okayac {

// SHA-256 as lower-case hex (the engine's one SHA-256).
inline std::string Sha256Hex(const std::string& s) {
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
    return ToHex(d, 32);
}
inline std::string Sha256Hex(const std::uint8_t* p, std::size_t n) {
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, p, n);
    return ToHex(d, 32);
}

// ---- Enforcement levels and categories -------------------------------------------------------
// In order: each level includes what the ones before it do.
enum class Level : std::uint8_t {
    Log = 0,          // recorded in the evidence log; nothing visible
    Warn = 1,         // the player sees a short message; the match goes on
    Block = 2,        // refused at the next join or ticket (for a while); the current match goes on
    Disconnect = 3,   // removed from this match now
    Ban = 4,          // an automatic TEMPORARY ban (24 hours at most, queued for an admin); permanent bans are people's
};
inline const char* LevelName(Level l) {
    switch (l) {
        case Level::Log: return "log";
        case Level::Warn: return "warn";
        case Level::Block: return "block";
        case Level::Disconnect: return "disconnect";
        case Level::Ban: return "ban";
    }
    return "log";
}
inline bool ParseLevel(const std::string& s, Level& out) {
    static const char* names[] = {"log", "warn", "block", "disconnect", "ban"};
    for (int i = 0; i < 5; ++i)
        if (s == names[i]) { out = (Level)i; return true; }
    return false;
}
inline Level MinLevel(Level a, Level b) { return (int)a <= (int)b ? a : b; }

enum class Category : std::uint8_t { Injection, Memory, Process, File, Automation, Driver, Debugger, Gameplay, Other };
inline const char* CategoryName(Category c) {
    static const char* n[] = {"injection", "memory", "process", "file", "automation", "driver", "debugger", "gameplay", "other"};
    return n[(int)c];
}
inline bool ParseCategory(const std::string& s, Category& out) {
    for (int i = 0; i <= (int)Category::Other; ++i)
        if (s == CategoryName((Category)i)) { out = (Category)i; return true; }
    return false;
}

// ---- Match kinds: what a detector compares ----------------------------------------------------
// The value's form is checked when the pack is parsed, so a detector never sees a malformed one.
enum class MatchKind : std::uint8_t {
    ModuleSha256,     // value: 64 hex. A module loaded in the game whose file hashes to this.
    ModuleName,       // value: a file name (lower case). A module loaded in the game with this name (with another signal only)
    DriverName,       // value: a driver file name (lower case), e.g. "badcheat.sys" / a Linux kernel module name
    DriverSha256,     // value: 64 hex. A loaded driver whose file hashes to this (Windows)
    HolderSha256,     // value: 64 hex. SHA-256 of the lower-case FILE NAME of a program holding a memory handle to the game
    AccessMask,       // value: hex. Process rights that count as "memory access" (default 0x0038: VM_OPERATION|VM_READ|VM_WRITE)
    CodeSection,      // value: a section name (".text"). Hash this section of the game's own program against the file
    ExecPrivateKib,   // value: a number. Executable memory outside every module, at least this many KiB in total
    ThreadOutside,    // value: "1". A thread of the game starting outside every module
    Tracer,           // value: "1". A debugger / tracer attached to the game
    FileChanged,      // value: "1". A game file differs from the signed manifest at a runtime re-check
    Threshold,        // value: "<detect key> <number>". A server behaviour threshold (detect.<key>), e.g. "regularityMaxCv 0.03"
    Count
};
inline const char* MatchKindName(MatchKind k) {
    static const char* n[] = {"module_sha256", "module_name", "driver_name", "driver_sha256", "holder_sha256", "access_mask",
                              "code_section", "exec_private_kib", "thread_outside", "tracer", "file_changed", "threshold"};
    return (std::size_t)k < sizeof(n) / sizeof(n[0]) ? n[(int)k] : "?";
}

struct Match {
    MatchKind kind = MatchKind::Tracer;
    std::string value;
};

struct Rule {
    std::string id;
    Category category = Category::Other;
    int severity = 1;
    Level action = Level::Log;
    bool devtool = false;
    int repeat = 1;
    double window = 300.0;
    double cooldown = 60.0;
    std::string desc;
    std::vector<Match> matches;
    bool builtIn = false;   // from BuiltInRules (not from a pack)
};

struct RulePack {
    static constexpr const char* kFormat = "okayac-rules/1";
    static constexpr const char* kSigContext = "okayac-rules-sig/1\n";
    static constexpr std::size_t kMaxBytes = 256 * 1024;
    static constexpr std::size_t kMaxRules = 2000;
    static constexpr std::size_t kMaxMatchesPerRule = 200;
    std::uint64_t version = 0;
    std::string game = "*";
    std::vector<Rule> rules;
    // From the file (empty when built in code):
    std::string body;        // every byte before the signature line (what is signed, after the context prefix)
    std::string keyId;       // 16 hex of the signing key, as the file says
    std::string signature;   // 128 hex

    const Rule* Find(const std::string& id) const {
        for (const Rule& r : rules) if (r.id == id) return &r;
        return nullptr;
    }
    // Every rule with a match of this kind and value (value compared exactly; the parser lower-cases names and hashes).
    std::vector<const Rule*> Matching(MatchKind k, const std::string& value) const {
        std::vector<const Rule*> out;
        for (const Rule& r : rules)
            for (const Match& m : r.matches)
                if (m.kind == k && m.value == value) { out.push_back(&r); break; }
        return out;
    }
    std::vector<std::pair<const Rule*, const Match*>> OfKind(MatchKind k) const {
        std::vector<std::pair<const Rule*, const Match*>> out;
        for (const Rule& r : rules)
            for (const Match& m : r.matches)
                if (m.kind == k) out.push_back({&r, &m});
        return out;
    }
    bool ForGame(const std::string& gameId) const { return game == "*" || game == gameId; }
};

namespace rules_detail {
inline bool ValidId(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
    return true;
}
inline bool IsHex(const std::string& s, std::size_t len) {
    if (len && s.size() != len) return false;
    if (s.empty()) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}
inline bool ValidFileName(const std::string& s) {
    if (s.empty() || s.size() > 128 || s == "." || s == "..") return false;
    for (char c : s) {
        const unsigned char u = (unsigned char)c;
        if (u < 0x21 || u > 0x7e || c == '/' || c == '\\' || c == ':') return false;
        if (c >= 'A' && c <= 'Z') return false;   // names are lower case (compare after lower-casing)
    }
    return true;
}
inline bool ParseUint(const std::string& s, std::uint64_t& out, std::uint64_t max) {
    if (s.empty() || s.size() > 19) return false;
    std::uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (std::uint64_t)(c - '0');
    }
    if (v > max) return false;
    out = v;
    return true;
}
inline bool ParseNumber(const std::string& s, double& out, double lo, double hi) {
    if (s.empty() || s.size() > 24) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E')) return false;
    // C's strtod rules, read by the engine's own reader so every C runtime reads the same text as the same number.
    double v = 0;
    if (okay::numparse::ReadDouble(s, v) != s.size() || !(v >= lo && v <= hi)) return false;   // (NaN fails both)
    out = v;
    return true;
}
inline bool PrintableAscii(const std::string& s, std::size_t cap) {
    if (s.size() > cap) return false;
    for (char c : s) if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e) return false;
    return true;
}
inline bool ValidMatchValue(MatchKind k, std::string& v) {
    switch (k) {
        case MatchKind::ModuleSha256:
        case MatchKind::DriverSha256:
        case MatchKind::HolderSha256: v = og::Lower(v); return IsHex(v, 64);
        case MatchKind::ModuleName:
        case MatchKind::DriverName: v = og::Lower(v); return ValidFileName(v);
        case MatchKind::AccessMask: v = og::Lower(v); if (v.rfind("0x", 0) == 0) v = v.substr(2); return IsHex(v, 0) && v.size() <= 8;
        case MatchKind::CodeSection: return !v.empty() && v.size() <= 8 && PrintableAscii(v, 8) && v.find(' ') == std::string::npos;
        case MatchKind::ExecPrivateKib: { std::uint64_t n = 0; return ParseUint(v, n, 1u << 24); }
        case MatchKind::ThreadOutside:
        case MatchKind::Tracer:
        case MatchKind::FileChanged: return v == "1";
        case MatchKind::Threshold: {
            const std::size_t sp = v.find(' ');
            if (sp == std::string::npos) return false;
            const std::string key = v.substr(0, sp), num = v.substr(sp + 1);
            double d = 0;
            if (key.empty() || key.size() > 48 || !PrintableAscii(key, 48) || key.find(' ') != std::string::npos) return false;
            return ParseNumber(num, d, -1e9, 1e9);
        }
        default: return false;
    }
}
inline bool MatchKindFromName(const std::string& s, MatchKind& out) {
    for (int i = 0; i < (int)MatchKind::Count; ++i)
        if (s == MatchKindName((MatchKind)i)) { out = (MatchKind)i; return true; }
    return false;
}
} // namespace rules_detail

// Parse a pack's text. Strict: an unknown key, a malformed value, a duplicate rule id, a missing "end", anything after the
// signature line, or a size past the caps is an error (a pack is the owner's file, so a mistake is caught, never guessed).
// The signature is read but NOT checked here (VerifyRulePack does that).
inline bool ParseRulePack(const std::string& text, RulePack& out, std::string* err = nullptr) {
    using namespace rules_detail;
    auto fail = [&](std::size_t line, const std::string& why) {
        if (err) *err = "rule pack line " + std::to_string(line) + ": " + why;
        return false;
    };
    if (text.size() > RulePack::kMaxBytes) return fail(0, "the file is larger than 256 KiB");
    if (text.find('\0') != std::string::npos) return fail(0, "the file has a NUL byte");
    RulePack p;
    std::size_t pos = 0, lineNo = 0;
    bool haveFormat = false, haveVersion = false, inRule = false, signedSeen = false;
    Rule cur;
    while (pos < text.size()) {
        const std::size_t lineStart = pos;
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (signedSeen) {
            if (og::Trim(line).empty()) continue;
            return fail(lineNo, "text after the signature line");
        }
        const std::string t = og::Trim(line);
        if (t.empty() || t[0] == '#') continue;
        if (!PrintableAscii(t, 512)) return fail(lineNo, "only printable ASCII, at most 512 characters a line");
        const std::size_t sp = t.find(' ');
        const std::string key = t.substr(0, sp);
        const std::string val = sp == std::string::npos ? std::string() : og::Trim(t.substr(sp + 1));
        if (!haveFormat) {
            if (t != RulePack::kFormat) return fail(lineNo, std::string("the first line must be ") + RulePack::kFormat);
            haveFormat = true;
            continue;
        }
        if (key == "signature") {
            if (inRule) return fail(lineNo, "signature inside a rule (missing end)");
            std::istringstream ss(val);
            std::string kid, sig, extra;
            ss >> kid >> sig >> extra;
            kid = og::Lower(kid); sig = og::Lower(sig);
            if (!IsHex(kid, 16) || !IsHex(sig, 128) || !extra.empty()) return fail(lineNo, "signature <16 hex key id> <128 hex>");
            p.body = text.substr(0, lineStart);
            p.keyId = kid; p.signature = sig;
            signedSeen = true;
            continue;
        }
        if (!inRule) {
            if (key == "version") {
                if (haveVersion || !ParseUint(val, p.version, 1ull << 53) || p.version == 0) return fail(lineNo, "version must be one whole number above 0");
                haveVersion = true;
            } else if (key == "game") {
                if (val != "*" && !ValidId(val)) return fail(lineNo, "game must be * or an id of a-z 0-9 . _ -");
                p.game = val;
            } else if (key == "rule") {
                if (!ValidId(val)) return fail(lineNo, "a rule id is 1-64 characters of a-z 0-9 . _ -");
                for (const Rule& r : p.rules) if (r.id == val) return fail(lineNo, "rule " + val + " appears twice");
                if (p.rules.size() >= RulePack::kMaxRules) return fail(lineNo, "too many rules");
                cur = Rule{};
                cur.id = val;
                inRule = true;
            } else {
                return fail(lineNo, "unknown key '" + key + "' outside a rule");
            }
            continue;
        }
        double d = 0;
        std::uint64_t n = 0;
        if (key == "end") {
            if (!val.empty()) return fail(lineNo, "end takes no value");
            p.rules.push_back(cur);
            inRule = false;
        } else if (key == "category") {
            if (!ParseCategory(val, cur.category)) return fail(lineNo, "unknown category '" + val + "'");
        } else if (key == "severity") {
            if (!ParseUint(val, n, 5) || n < 1) return fail(lineNo, "severity is 1 to 5");
            cur.severity = (int)n;
        } else if (key == "action") {
            if (!ParseLevel(val, cur.action)) return fail(lineNo, "action is log, warn, block, disconnect or ban");
        } else if (key == "devtool") {
            if (val != "true" && val != "false") return fail(lineNo, "devtool is true or false");
            cur.devtool = val == "true";
        } else if (key == "repeat") {
            if (!ParseUint(val, n, 1000) || n < 1) return fail(lineNo, "repeat is 1 to 1000");
            cur.repeat = (int)n;
        } else if (key == "window") {
            if (!ParseNumber(val, d, 1.0, 86400.0 * 7)) return fail(lineNo, "window is 1 to 604800 seconds");
            cur.window = d;
        } else if (key == "cooldown") {
            if (!ParseNumber(val, d, 0.0, 86400.0 * 7)) return fail(lineNo, "cooldown is 0 to 604800 seconds");
            cur.cooldown = d;
        } else if (key == "desc") {
            if (!PrintableAscii(val, 200)) return fail(lineNo, "desc is printable ASCII, at most 200 characters");
            cur.desc = val;
        } else if (key == "match") {
            const std::size_t s2 = val.find(' ');
            MatchKind mk{};
            if (!MatchKindFromName(val.substr(0, s2), mk)) return fail(lineNo, "unknown match kind '" + val.substr(0, s2) + "'");
            std::string mv = s2 == std::string::npos ? std::string() : og::Trim(val.substr(s2 + 1));
            if (!ValidMatchValue(mk, mv)) return fail(lineNo, std::string("bad value for match ") + MatchKindName(mk));
            if (cur.matches.size() >= RulePack::kMaxMatchesPerRule) return fail(lineNo, "too many matches in one rule");
            cur.matches.push_back({mk, mv});
        } else {
            return fail(lineNo, "unknown key '" + key + "' in rule " + cur.id);
        }
    }
    if (!haveFormat) return fail(lineNo, "empty file");
    if (inRule) return fail(lineNo, "rule " + cur.id + " has no end");
    if (!haveVersion) return fail(lineNo, "no version line");
    if (!signedSeen) p.body = text;
    out = std::move(p);
    return true;
}

// The canonical text of a pack (no signature line). The build tool writes this, so a pack's layout never depends on how
// its author typed it.
inline std::string RulePackText(const RulePack& p) {
    std::ostringstream o;
    o << RulePack::kFormat << "\nversion " << p.version << "\ngame " << p.game << "\n";
    for (const Rule& r : p.rules) {
        if (r.builtIn) continue;
        o << "rule " << r.id << "\ncategory " << CategoryName(r.category) << "\nseverity " << r.severity << "\naction "
          << LevelName(r.action) << "\ndevtool " << (r.devtool ? "true" : "false") << "\nrepeat " << r.repeat << "\nwindow "
          << r.window << "\ncooldown " << r.cooldown << "\n";
        if (!r.desc.empty()) o << "desc " << r.desc << "\n";
        for (const Match& m : r.matches) o << "match " << MatchKindName(m.kind) << " " << m.value << "\n";
        o << "end\n";
    }
    return o.str();
}

inline std::string RuleSignedBytes(const std::string& body) { return std::string(RulePack::kSigContext) + body; }

// Sign `body` (canonical text, see RulePackText) and return the whole file.
inline std::string SignRulePack(const std::string& body, const ed25519::Seed& seed) {
    std::string b = body;
    if (!b.empty() && b.back() != '\n') b += '\n';
    const ed25519::Signature sig = ed25519::Sign(RuleSignedBytes(b), seed);
    const ed25519::PublicKey pk = ed25519::PublicKeyFromSeed(seed);
    return b + "signature " + KeyId(pk) + " " + ToHex(sig.data(), sig.size()) + "\n";
}

// True when the pack carries a signature that verifies under one of `keys`.
inline bool VerifyRulePack(const RulePack& p, const std::vector<ed25519::PublicKey>& keys, std::string* why = nullptr) {
    auto fail = [&](const char* w) { if (why) *why = w; return false; };
    if (p.signature.empty()) return fail("the pack is not signed");
    std::vector<std::uint8_t> sb;
    if (!FromHex(p.signature, sb) || sb.size() != 64) return fail("the signature is malformed");
    ed25519::Signature sig{};
    std::copy(sb.begin(), sb.end(), sig.begin());
    if (keys.empty()) return fail("no rule-pack key is trusted by this program (OKAY_AC_RULES_KEYS)");
    const std::string msg = RuleSignedBytes(p.body);
    for (const ed25519::PublicKey& k : keys)
        if (KeyId(k) == p.keyId && ed25519::Verify(msg, sig, k)) return true;
    return fail("the signature does not verify under a trusted rule-pack key");
}

// The public keys rule packs must be signed with: the built-in list when one is built in (then ONLY those); otherwise,
// in a developer build, OKAY_AC_RULES_KEY from the environment. Same rule as TrustedKeys (AntiCheatIntegrity.hpp).
struct RuleKeySet {
    std::vector<ed25519::PublicKey> keys;
    std::string source;   // "built in", "OKAY_AC_RULES_KEY" or "" (none)
    std::string error;
};
inline RuleKeySet RuleKeys(const EnvFn& envIn = nullptr, const std::string& builtIn = OKAY_AC_RULES_KEYS) {
    RuleKeySet r;
    if (!og::Trim(builtIn).empty()) {
        r.source = "built in";
        if (!ParseBuiltInKeys(builtIn, r.keys)) { r.keys.clear(); r.error = "the rule-pack keys built into this program are malformed"; }
        return r;
    }
    const EnvFn env = envIn ? envIn : EnvFn([](const char* k) -> const char* { return std::getenv(k); });
    if (const char* e = env("OKAY_AC_RULES_KEY"); e && !og::Trim(e).empty()) {
        r.source = "OKAY_AC_RULES_KEY";
        if (!ParseKeyList(e, r.keys) || r.keys.empty()) { r.keys.clear(); r.error = "OKAY_AC_RULES_KEY is malformed"; }
    }
    return r;
}

// The private key for the build tool: OKAY_AC_RULES_SIGNING_KEY_FILE (a file with the hex seed) or OKAY_AC_RULES_SIGNING_KEY
// (the hex seed itself, e.g. a GitHub secret). Error text never contains key material.
inline SigningKey LoadRulesSigningKey(const EnvFn& envIn = nullptr) {
    const EnvFn env = envIn ? envIn : EnvFn([](const char* k) -> const char* { return std::getenv(k); });
    return LoadSigningKey([&](const char* k) -> const char* {
        if (std::string(k) == "OKAY_AC_SIGNING_KEY_FILE") return env("OKAY_AC_RULES_SIGNING_KEY_FILE");
        if (std::string(k) == "OKAY_AC_SIGNING_KEY") return env("OKAY_AC_RULES_SIGNING_KEY");
        return nullptr;
    });
}

// ---- The built-in rules ------------------------------------------------------------------------
// Always present, so every detector has a rule id to report even with no pack. A pack may change any of them by using
// the same id (its block replaces the built-in one) and may add matches. Defaults are deliberately mild: nothing here
// bans, and the dev-tool rules can at most warn (Enforcement.hpp).
inline std::vector<Rule> BuiltInRules() {
    auto R = [](const std::string& id, Category c, int sev, Level a, bool dev, int rep, double cool, const char* desc,
                std::vector<Match> m) {
        Rule r;
        r.id = id; r.category = c; r.severity = sev; r.action = a; r.devtool = dev; r.repeat = rep; r.cooldown = cool;
        r.desc = desc; r.matches = std::move(m); r.builtIn = true;
        return r;
    };
    std::vector<Rule> rules = {
        R("ac.process.memory_handle", Category::Process, 2, Level::Log, false, 2, 300,
          "another program holds a handle to the game that can read or write its memory",
          {{MatchKind::AccessMask, "0038"}}),
        R("ac.debugger.attached", Category::Debugger, 1, Level::Warn, true, 1, 600,
          "a debugger or tracer is attached to the game (developers do this)", {{MatchKind::Tracer, "1"}}),
        R("ac.memory.code_patched", Category::Memory, 4, Level::Disconnect, false, 2, 120,
          "the game's own code in memory differs from the program file", {{MatchKind::CodeSection, ".text"}}),
        R("ac.inject.unknown_module", Category::Injection, 1, Level::Log, false, 1, 3600,
          "a module that is not part of the game or the system is loaded (overlays and tools do this)", {}),
        R("ac.inject.exec_private", Category::Injection, 1, Level::Log, false, 3, 600,
          "executable memory outside every module (just-in-time compilers and overlays do this)",
          {{MatchKind::ExecPrivateKib, "64"}}),
        R("ac.inject.thread_outside", Category::Injection, 2, Level::Log, false, 2, 600,
          "a thread of the game started outside every module", {{MatchKind::ThreadOutside, "1"}}),
        R("ac.file.changed", Category::File, 3, Level::Block, false, 1, 600,
          "a game file changed while the game was running", {{MatchKind::FileChanged, "1"}}),
        R("ac.driver.listed", Category::Driver, 3, Level::Warn, false, 1, 3600,
          "a loaded driver is on the rule pack's list (the list itself comes from a pack)", {}),
    };
    // The server's own detectors (CheatDetect's kinds, by their frozen names): "srv.<kind>". All log by default (the risk
    // ladder in CheatDetect keeps doing what it did); a game raises one with "enforce.srv.<kind> <level>", or a pack does.
    struct K { const char* kind; Category c; int sev; const char* desc; };
    static const K kinds[] = {
        {"speed_window", Category::Gameplay, 3, "moving faster than the game allows (server)"},
        {"speed_burst", Category::Gameplay, 3, "a burst of speed the game does not allow (server)"},
        {"teleport", Category::Gameplay, 4, "a jump in position no movement explains (server)"},
        {"fly", Category::Gameplay, 3, "staying in the air (server)"},
        {"noclip", Category::Gameplay, 4, "moving through solid walls (server)"},
        {"wall_climb", Category::Gameplay, 3, "climbing slopes steeper than allowed (server)"},
        {"input_mismatch", Category::Gameplay, 2, "moving without input (server)"},
        {"jump_rate", Category::Gameplay, 2, "jumping faster than possible (server)"},
        {"fire_rate", Category::Gameplay, 3, "firing faster than the weapon allows (server)"},
        {"accuracy", Category::Gameplay, 1, "accuracy above the game's limit (server; a statistic)"},
        {"headshot", Category::Gameplay, 1, "headshot ratio above the game's limit (server; a statistic)"},
        {"aim_snap", Category::Gameplay, 2, "snap-and-shoot aim (server)"},
        {"through_wall", Category::Gameplay, 4, "hits through walls (server)"},
        {"damage_exceeds", Category::Gameplay, 5, "more damage than the weapon can do (server)"},
        {"hit_out_of_reach", Category::Gameplay, 3, "hits beyond reach (server)"},
        {"economy_delta", Category::Gameplay, 4, "a resource rose with no cause (server)"},
        {"duplicate_item", Category::Gameplay, 5, "the same unique item held twice (server)"},
        {"cooldown_bypass", Category::Gameplay, 3, "an ability used before its cooldown (server)"},
        {"message_burst", Category::Other, 2, "too many messages (server)"},
        {"replay", Category::Other, 3, "replayed packets (server)"},
        {"malformed", Category::Other, 2, "malformed packets (server)"},
        {"desync_force", Category::Gameplay, 2, "constant server corrections (server)"},
        {"time_manipulation", Category::Gameplay, 3, "a game clock that runs too fast or slow (server)"},
        {"violation", Category::Gameplay, 2, "a refused message: forged ownership, spawn or variable (server)"},
        {"input_regularity", Category::Automation, 2, "button presses far too regular for a hand (server)"},
        {"macro_pattern", Category::Automation, 3, "the same press sequence replayed with identical timing (server)"},
    };
    for (const K& k : kinds) {
        const bool autom = k.c == Category::Automation;
        rules.push_back(R((std::string("srv.") + k.kind).c_str(), k.c, k.sev, autom ? Level::Warn : Level::Log, false,
                          autom ? 2 : 1, 120, k.desc, {}));
    }
    // The anti-bot's signal families (AntiBot.hpp, BotSignals.hpp): "bot.<family>". AntiBot only reports one when its own
    // ladder already asks for a warning or a ban, and takes the LOWER of its step and this policy's decision, so these rules
    // are a ceiling a game or a pack can lower ("enforce.bot.timing warn"). Timing and client reports are dev tools here:
    // an accessibility tool, key repeat or an input program is never enough for more than a warning.
    struct B { const char* fam; Category c; int sev; bool dev; const char* desc; };
    static const B bots[] = {
        {"timing", Category::Automation, 2, true, "actions far too evenly timed for a hand (anti-bot; accessibility tools can do this)"},
        {"reaction", Category::Automation, 3, false, "reactions far too fast or too even for a person (anti-bot)"},
        {"repeat", Category::Automation, 2, false, "the same loop of actions with near-identical loop times (anti-bot)"},
        {"endurance", Category::Automation, 2, false, "active far longer than people play without breaks (anti-bot)"},
        {"rate", Category::Automation, 2, false, "keeps hitting the game's rate limits and cooldowns (anti-bot)"},
        {"api", Category::Other, 3, false, "requests a game client never sends: bad signatures, replays, skipped screens (anti-bot)"},
        {"economy", Category::Gameplay, 3, false, "progress or spending the game's rules cannot explain (anti-bot)"},
        {"market", Category::Automation, 3, false, "buying or bidding faster than a person can see the offer (anti-bot)"},
        {"sync", Category::Automation, 3, false, "several accounts acting in lock-step (anti-bot)"},
        {"flow", Category::Gameplay, 2, false, "value funnelled one way from several accounts into one (anti-bot)"},
        {"link", Category::Other, 1, false, "many accounts on one device or address range, or made together (anti-bot; a lead)"},
        {"client", Category::Automation, 1, true, "the player's own game reported automation (anti-bot; evidence only)"},
    };
    for (const B& b : bots)
        rules.push_back(R((std::string("bot.") + b.fam).c_str(), b.c, b.sev, b.dev ? Level::Warn : Level::Ban, b.dev, 1, 600, b.desc, {}));
    return rules;
}

// A pack merged over the built-in rules: the built-in rule with the same id is replaced, the rest are added.
inline RulePack WithBuiltIns(const RulePack& pack) {
    RulePack out = pack;
    out.rules.clear();
    for (Rule r : BuiltInRules()) {
        if (const Rule* o = pack.Find(r.id)) { Rule c = *o; c.builtIn = false; out.rules.push_back(c); }
        else out.rules.push_back(r);
    }
    for (const Rule& r : pack.rules)
        if (!out.Find(r.id)) out.rules.push_back(r);
    return out;
}

// ---- The store: last good pack, rollback guard, fail safe ---------------------------------------
// Files (in the game's save folder, or the server's folder):
//   <dir>/anticheat_rules.okayacrules   the last pack that was accepted, exactly as it arrived (signature included)
//   <dir>/anticheat_rules.state         "okayac-rules-state/1 <game> <highest version ever accepted>"
// A deleted state file only lets a pack of the SAME or higher version back in than the cached pack says: the cached pack's
// own version is the floor too. A cheater who deletes both gets the built-in rules and the shipped pack, nothing older.
class RulePackStore {
public:
    struct Offer {
        bool accepted = false;
        std::string why;          // why it was refused, or "accepted version N"
        std::uint64_t version = 0;
    };

    RulePackStore(std::string dir, std::string gameId, RuleKeySet keys)
        : dir_(std::move(dir)), game_(std::move(gameId)), keys_(std::move(keys)) {
        current_ = WithBuiltIns(RulePack{});
    }

    // Read the cached pack and the state file. A cached pack that no longer verifies (keys changed, file edited) is dropped.
    void Load() {
        std::string text;
        floor_ = ReadFloor();
        if (og::ReadText(fs::u8path(PackPath()), text, RulePack::kMaxBytes)) {
            RulePack p;
            std::string why;
            if (Check(text, p, why, /*rollback*/ false)) {
                current_ = WithBuiltIns(p);
                good_ = p.version;
                floor_ = std::max(floor_, p.version);
            } else {
                log_.push_back("the cached rule pack was ignored: " + why);
            }
        }
    }

    // A candidate pack (fetched over HTTPS, or the one shipped next to the game). Accepted only if it is valid, signed by a
    // trusted key, for this game and newer than everything accepted before; then it is cached and becomes the rules.
    Offer Take(const std::string& text, const std::string& source) {
        Offer o;
        RulePack p;
        std::string why;
        if (!Check(text, p, why, /*rollback*/ true)) {
            o.why = why;
            log_.push_back("rule pack from " + source + " refused, keeping version " + std::to_string(good_) + ": " + why);
            return o;
        }
        if (!dir_.empty()) {
            std::error_code ec;
            fs::create_directories(fs::u8path(dir_), ec);
            if (!og::detail::WriteFileSynced(fs::u8path(PackPath()), text) ||
                !og::detail::WriteFileSynced(fs::u8path(StatePath()), std::string("okayac-rules-state/1 ") + game_ + " " + std::to_string(p.version) + "\n")) {
                log_.push_back("rule pack version " + std::to_string(p.version) + " could not be saved in " + dir_ + " (used for this run only)");
            }
        }
        current_ = WithBuiltIns(p);
        good_ = p.version;
        floor_ = p.version;
        o.accepted = true;
        o.version = p.version;
        o.why = "accepted version " + std::to_string(p.version) + " from " + source;
        log_.push_back(o.why);
        return o;
    }

    const RulePack& Rules() const { return current_; }
    std::uint64_t Version() const { return good_; }   // 0 = only the built-in rules
    std::uint64_t Floor() const { return floor_; }
    const std::vector<std::string>& LogLines() const { return log_; }
    std::string PackPath() const { return dir_ + "/anticheat_rules.okayacrules"; }
    std::string StatePath() const { return dir_ + "/anticheat_rules.state"; }

private:
    bool Check(const std::string& text, RulePack& p, std::string& why, bool rollback) const {
        if (!keys_.error.empty()) { why = keys_.error; return false; }
        if (!ParseRulePack(text, p, &why)) return false;
        if (!VerifyRulePack(p, keys_.keys, &why)) return false;
        if (!p.ForGame(game_)) { why = "the pack is for game '" + p.game + "', not '" + game_ + "'"; return false; }
        if (rollback && p.version <= floor_) {
            why = p.version == floor_ ? "version " + std::to_string(p.version) + " is the one already in use"
                                      : "version " + std::to_string(p.version) + " is older than " + std::to_string(floor_) + " (rollback refused)";
            return false;
        }
        return true;
    }
    std::uint64_t ReadFloor() const {
        std::string text;
        if (dir_.empty() || !og::ReadText(fs::u8path(StatePath()), text, 512)) return 0;
        std::istringstream ss(text);
        std::string fmt, game, ver;
        ss >> fmt >> game >> ver;
        std::uint64_t v = 0;
        if (fmt != "okayac-rules-state/1" || game != game_ || !rules_detail::ParseUint(ver, v, 1ull << 53)) return 0;
        return v;
    }
    std::string dir_, game_;
    RuleKeySet keys_;
    RulePack current_;
    std::uint64_t good_ = 0, floor_ = 0;
    std::vector<std::string> log_;
};

// Where a game's pack is published in OkayBackend storage (public read, bucket "releases"): anticheat/rules/<game>.okayacrules.
// The player reads it with okay::backend::Storage::ReadPublic (HTTPS) and hands the bytes to RulePackStore::Take.
constexpr const char* kRulePackBucket = "releases";
inline std::string RulePackObjectPath(const std::string& gameId) {
    return "anticheat/rules/" + (rules_detail::ValidId(gameId) ? gameId : std::string("default")) + ".okayacrules";
}

} // namespace okayac
