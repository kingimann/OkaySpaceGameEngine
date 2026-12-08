// OkayGuard's server-side detection engine (engine/include/okay/AntiCheat/CheatDetect.hpp, engine/src/AntiCheat/
// CheatDetect.cpp) and the inspector's settings text (DetectInspector.hpp) against the OkayScript port
// (okayscript/engine/okayguard/detect_settings.okay, detect_inspector.okay, evidence_bundle.okay and cheat_detect.okay,
// through cheat_detect_c.okay, compiled with `okayscript build --emit obj` and linked here).
// The settings: ".okayac" detect.* lines for every key with right and wrong values (numbers in many forms: decimal,
// hexadecimal, inf, nan, signs, white space, junk after them; whole numbers with signs and past an int; weapons,
// abilities and counters right and wrong; damaged keys), the error texts and the settings' text; the number readers on
// their own. The inspector: its field table, each field's value text, setting a field, observe mode on and off, the
// settings as text and back (with comments, \r, blank lines, damaged lines). The detector: random sessions of several
// players (movement honest and cheating, jumps, flight, ground and wall hooks, inputs, aim snaps, button presses by hand,
// by a metronome and by a recorded macro, shots with every flag, counters, items, abilities, message bursts, sequence
// numbers near 2^64, malformed packets, corrections, client ticks, clocks, violations, grace notes, joins, leaves,
// time going back), each call's answer and every callback line (each response and each scored record with its bits),
// and at checkpoints every player's risk, rung, counts, records, snapshots and evidence bundle (JSON with random
// options and size caps). The bundle reader: the bundles written above, damaged, and random hostile JSON. Scrub on
// random text. Our own code.
#include "c_abi.hpp"

#include "okay/AntiCheat/DetectInspector.hpp"
#include "../../../engine/src/AntiCheat/CheatDetect.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

typedef bool (OKAY_C* GroundFn)(uint64_t user, float x, float y, float z, float* groundY);
typedef bool (OKAY_C* BlockedFn)(uint64_t user, float ax, float ay, float az, float bx, float by, float bz);

extern "C" {
OKAY_C uint64_t okay_guard_detect_new(GroundFn ground, BlockedFn blocked);
OKAY_C void okay_guard_detect_free(uint64_t h);
OKAY_C void okay_guard_detect_world(uint64_t h, uint32_t present, uint64_t user);
OKAY_C uint64_t okay_guard_detect_line(uint64_t h, const uint8_t* k, uint64_t nk, const uint8_t* v, uint64_t nv, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_detect_text(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_detect_log(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_guard_detect_advance(uint64_t h, double now);
OKAY_C double okay_guard_detect_now(uint64_t h);
OKAY_C void okay_guard_detect_join(uint64_t h, uint32_t peer, double t);
OKAY_C void okay_guard_detect_forget(uint64_t h, uint32_t peer);
OKAY_C void okay_guard_detect_seed_risk(uint64_t h, uint32_t peer, float risk, double t);
OKAY_C void okay_guard_detect_ping(uint64_t h, uint32_t peer, float rtt);
OKAY_C void okay_guard_detect_teleport(uint64_t h, uint32_t peer, double t);
OKAY_C void okay_guard_detect_respawn(uint64_t h, uint32_t peer, double t);
OKAY_C void okay_guard_detect_migration(uint64_t h, double t);
OKAY_C void okay_guard_detect_boost(uint64_t h, uint32_t peer, float mult, double until);
OKAY_C void okay_guard_detect_force(uint64_t h, uint32_t peer, double until);
OKAY_C void okay_guard_detect_flight(uint64_t h, uint32_t peer, double until);
OKAY_C void okay_guard_detect_move(uint64_t h, uint32_t peer, const uint8_t* s, uint64_t ns, float x, float y, float z, double t);
OKAY_C void okay_guard_detect_input(uint64_t h, uint32_t peer, float mx, float my, double t);
OKAY_C void okay_guard_detect_aim(uint64_t h, uint32_t peer, float yaw, float pitch, double t);
OKAY_C void okay_guard_detect_jump(uint64_t h, uint32_t peer, double t);
OKAY_C void okay_guard_detect_press(uint64_t h, uint32_t peer, int32_t button, double pressTime, double t);
OKAY_C void okay_guard_detect_shot(uint64_t h, uint32_t peer, double t, const uint8_t* w, uint64_t nw, uint32_t flags, float damage,
                                   float distance, float offRay, float allowedOffRay);
OKAY_C void okay_guard_detect_balance(uint64_t h, uint32_t peer, const uint8_t* k, uint64_t nk, float value, double t);
OKAY_C void okay_guard_detect_grant(uint64_t h, uint32_t peer, const uint8_t* k, uint64_t nk, float amount, double t);
OKAY_C void okay_guard_detect_claim(uint64_t h, uint32_t peer, const uint8_t* k, uint64_t nk, float value, double t);
OKAY_C void okay_guard_detect_item(uint64_t h, uint32_t peer, const uint8_t* u, uint64_t nu, const uint8_t* n, uint64_t nn, double t);
OKAY_C void okay_guard_detect_release(uint64_t h, uint32_t peer, const uint8_t* u, uint64_t nu);
OKAY_C void okay_guard_detect_ability(uint64_t h, uint32_t peer, const uint8_t* n, uint64_t nn, double t);
OKAY_C bool okay_guard_detect_message(uint64_t h, uint32_t peer, double t);
OKAY_C bool okay_guard_detect_sequence(uint64_t h, uint32_t peer, uint64_t seq, double t);
OKAY_C void okay_guard_detect_malformed(uint64_t h, uint32_t peer, const uint8_t* w, uint64_t nw, double t);
OKAY_C void okay_guard_detect_replay(uint64_t h, uint32_t peer, double t);
OKAY_C void okay_guard_detect_correction(uint64_t h, uint32_t peer, double t);
OKAY_C void okay_guard_detect_tick(uint64_t h, uint32_t peer, uint64_t tick, double t);
OKAY_C void okay_guard_detect_clock(uint64_t h, uint32_t peer, double clientSeconds, double t);
OKAY_C void okay_guard_detect_violation(uint64_t h, uint32_t peer, const uint8_t* w, uint64_t nw, const uint8_t* d, uint64_t nd, double t,
                                        float scale);
OKAY_C float okay_guard_detect_risk(uint64_t h, uint32_t peer);
OKAY_C int32_t okay_guard_detect_action(uint64_t h, uint32_t peer);
OKAY_C int32_t okay_guard_detect_count(uint64_t h, uint32_t peer, int32_t k);
OKAY_C int32_t okay_guard_detect_suppressed(uint64_t h, uint32_t peer, int32_t k);
OKAY_C uint64_t okay_guard_detect_peers(uint64_t h);
OKAY_C uint64_t okay_guard_detect_evidence(uint64_t h, uint32_t peer, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_detect_snapshots(uint64_t h, uint32_t peer, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_detect_bundle(uint64_t h, uint32_t peer, uint32_t flags, int32_t maxEvidence, int32_t maxSnapshots,
                                         const uint8_t* server, uint64_t ns, const uint8_t* game, uint64_t ng, const uint8_t* account,
                                         uint64_t na, const uint8_t* address, uint64_t nad, uint64_t maxBytes, uint8_t* out, uint64_t room);
OKAY_C void okay_guard_detect_reset(uint64_t h);
OKAY_C uint64_t okay_guard_detect_field(int32_t i, uint8_t* out, uint64_t room);
OKAY_C int32_t okay_guard_detect_find_field(const uint8_t* k, uint64_t nk);
OKAY_C uint64_t okay_guard_detect_field_value(uint64_t h, int32_t i, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_detect_set_field(uint64_t h, const uint8_t* k, uint64_t nk, const uint8_t* v, uint64_t nv, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_detect_observe(uint64_t h);
OKAY_C void okay_guard_detect_set_observe(uint64_t h, bool on);
OKAY_C uint64_t okay_guard_detect_ui_text(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_detect_from_text(uint64_t h, const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_detect_scrub(const uint8_t* t, uint64_t nt, uint64_t maxLen, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_detect_parse_bundle(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_detect_parse_f(const uint8_t* t, uint64_t nt, float* out);
OKAY_C bool okay_guard_detect_parse_i(const uint8_t* t, uint64_t nt, int32_t* out);
OKAY_C uint64_t okay_guard_detect_read_f(const uint8_t* t, uint64_t nt, float* out);
OKAY_C float okay_guard_detect_remainder(float x);
}

// The world both sides ask: the ground is at 0, at 4 on a platform (100 < x < 150), unknown past x = 300; a wall stands at
// x = 50 for 0 <= z <= 30.
OKAY_C bool GroundHook(uint64_t user, float x, float y, float z, float* groundY) {
    (void)user; (void)y; (void)z;
    if (x > 300.0f) return false;
    *groundY = (x > 100.0f && x < 150.0f) ? 4.0f : 0.0f;
    return true;
}
OKAY_C bool BlockedHook(uint64_t user, float ax, float ay, float az, float bx, float by, float bz) {
    (void)user; (void)ay; (void)by;
    return ((ax < 50.0f) != (bx < 50.0f)) && az >= 0.0f && az <= 30.0f && bz >= 0.0f && bz <= 30.0f;
}

namespace {

using namespace okay;

std::string Hex32(float f) {
    char b[12];
    std::snprintf(b, sizeof b, "%08x", Bits(f));
    return b;
}
std::string Hex64(double d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    char b[20];
    std::snprintf(b, sizeof b, "%016llx", (unsigned long long)u);
    return b;
}
// cheat_detect.okay's SnapText and EvidenceText, written from the C++'s records.
std::string SnapText(const StateSnap& s) {
    return Hex64(s.t) + " " + Hex32(s.pos.x) + " " + Hex32(s.pos.y) + " " + Hex32(s.pos.z) + " " + Hex32(s.yaw) + " " + Hex32(s.pitch) + " " +
           Hex32(s.rtt);
}
std::string EvidenceText(const Evidence& e) {
    std::string o = std::string(DetectKindName(e.kind)) + " " + Hex64(e.t) + " " + std::to_string(e.tick) + " " + Hex32(e.value) + " " +
                    Hex32(e.threshold) + " " + Hex32(e.weight) + " |" + e.detail + "|";
    for (const StateSnap& s : e.snaps) o += " [" + SnapText(s) + "]";
    return o;
}
// cheat_detect_c.okay's BundleDump.
std::string BundleDump(const EvidenceBundle& b) {
    std::string s = std::to_string(b.version) + " " + std::to_string(b.peer) + " " + Hex32(b.risk) + " " + Hex64(b.t) + (b.truncated ? " 1|" : " 0|") +
                    b.game + "|" + b.server + "|" + b.account + "|" + b.address + "|" + b.action + "\n";
    for (const auto& c : b.counts) s += "c " + c.first + " " + std::to_string(c.second) + "\n";
    for (const auto& h : b.thresholds) s += "h " + h.first + " " + Hex32(h.second) + "\n";
    for (const auto& e : b.evidence) s += "e " + EvidenceText(e) + "\n";
    for (const auto& n : b.snaps) s += "s " + SnapText(n) + "\n";
    return s;
}

// A text from a C function called once with a large buffer (for calls that change state); the whole length it returns.
template <class F>
std::string OnceText(F f) {
    static std::vector<uint8_t> buf(4 << 20);
    const uint64_t n = f(buf.data(), (uint64_t)buf.size());
    return std::string(reinterpret_cast<const char*>(buf.data()), (size_t)std::min<uint64_t>(n, buf.size()));
}

// Both detectors, side by side.
struct Both {
    CheatDetector cpp;
    std::string log;   // the C++'s callbacks, written as the port's log
    uint64_t h;
    Both() : h(okay_guard_detect_new(GroundHook, BlockedHook)) {
        cpp.onResponse = [this](const DetectResponse& r) {
            log += "R " + std::to_string(r.peer) + " " + std::to_string((int)r.action) + " " + Hex32(r.risk) + " " + Hex64(r.t) + "\n";
        };
        cpp.onEvidence = [this](std::uint32_t peer, const Evidence& e) { log += "E " + std::to_string(peer) + " " + EvidenceText(e) + "\n"; };
    }
    ~Both() { okay_guard_detect_free(h); }
    Both(const Both&) = delete;
    Both& operator=(const Both&) = delete;
    void World(uint32_t present) {
        cpp.hooks = DetectHooks{};
        if (present & 1) cpp.hooks.groundAt = [](const Vec3& p, float& g) { return GroundHook(0, p.x, p.y, p.z, &g); };
        if (present & 2) cpp.hooks.staticBlocked = [](const Vec3& a, const Vec3& b) { return BlockedHook(0, a.x, a.y, a.z, b.x, b.y, b.z); };
        okay_guard_detect_world(h, present, 0);
    }
    std::string Log() { return OnceText([&](uint8_t* b, uint64_t n) { return okay_guard_detect_log(h, b, n); }); }
};

// The settings line on both, comparing the answer and the error text.
bool LineBoth(Both& b, const std::string& k, const std::string& v, int i, int& taken) {
    std::string err;
    const bool c = b.cpp.settings.ParseLine(k, v, &err);
    const std::string oerr = OnceText([&](uint8_t* buf, uint64_t n) { return okay_guard_detect_line(b.h, CBytes(k), k.size(), CBytes(v), v.size(), buf, n); });
    taken += c;
    return SameIntShown(c, oerr.empty(), "setting line", i) && SameTextShown(c ? std::string() : err, oerr, "setting error", i);
}

// ---- inputs

const char* kFloatKeys[] = {
    "maxSpeed", "speedTolerance", "speedToleranceMid", "speedToleranceLong", "speedWindowShort", "speedWindowMid", "speedWindowLong",
    "burstTolerance", "burstBankSeconds", "teleportDistance", "maxVerticalSpeed", "gravity", "maxJumpHeight", "stepHeight", "slopeLimit",
    "groundEpsilon", "hoverWindow", "noclipMinStep", "noclipMaxGap", "ghostSpeedFraction", "ghostWindow", "staleInputSeconds",
    "maxJumpsPerSecond", "regularityMaxCv", "regularityMinGap", "regularityMaxGap", "macroPatternTolerance", "fireRateTolerance",
    "fireBankSeconds", "maxAccuracy", "maxHeadshotRatio", "accuracyMinRange", "aimSnapDegrees", "aimSnapSpeed", "aimSnapShotWindow",
    "aimSnapWithin", "cooldownTolerance", "economyTolerance", "maxItemsPerSecond", "maxMessagesPerSecond", "messageBurstSeconds",
    "maxMalformedPerMinute", "maxCorrectionsPerMinute", "clockDrift", "clockWindow", "replayWindow", "riskHalfLife", "riskCap",
    "evidenceInterval", "severityCap", "confirmWindow", "snapshotSeconds", "logAt", "flagAt", "rateLimitAt", "shadowAt", "kickAt", "banAt",
    "releaseRatio", "rateLimitFactor", "graceTeleport", "graceRespawn", "graceMigration", "graceJoin", "lagSpikeGap", "graceLag",
    "pingTolerance", "maxToleratedRtt"};
const char* kIntKeys[] = {"accuracyWindow", "accuracyMinShots", "headshotMinHits", "aimSnapConfirm", "confirmations", "evidenceCap",
                          "snapshotCap", "evidenceSnapshots", "maxLagGracesPerMinute", "regularityPresses", "regularityButtons",
                          "macroPatternRepeats", "macroPatternMinPresses"};

std::string NumberText(InputRandom& r) {
    static const char* fixed[] = {"0", "1", "-0", "0.5", "1e9", "1000000000", "1000000000.00001", "1000000064", "1e9.", "1.5e-50",
                                  "-1e-50", "1e-46", "1e39", "inf", "-inf", "nan", "NaN(12)", "infinity", "0x10", "0x1p-3", "0X1.8P+2",
                                  "0x.8", "0x", "0xg", "0x1.fffffffffffffffffp0", "0x1.000001p0", "0x1.0000011p0", "0x1.0000008p0",
                                  "0x1.00000080000000001p0", "0x0.000002p-126", "0x1p-149", "0x1p-150", "0x1.8p-150", "0x1p130",
                                  " 5", "\t2.5", "\v7", "5 ", "5x", "+3", "--3", "1e", "1e+", ".", ".5", "5.", "",
                                  "0.1", "0.35", "3.4028235e38", "1.17549435e-38", "1.4e-45", "7.0064923e-46", "0.000000001",
                                  "123456789012345678901234567890", "2147483647", "2147483648", "-2147483648", "1000000", "1000001",
                                  "-5", "-", "00012", "12 3", "1,5", "0x7FFFFFCF", "2147483599"};
    const uint32_t k = r.Below(6);
    if (k < 3) return fixed[r.Below(sizeof fixed / sizeof fixed[0])];
    if (k == 3) {
        std::string s = std::to_string(r.Below(2000));
        if (r.Below(2)) s += "." + std::to_string(r.Below(100000));
        if (r.Below(5) == 0) s += "e" + std::to_string((int)r.Below(80) - 40);
        return s;
    }
    if (k == 4) {
        std::string s = "0x";
        const uint32_t n = 1 + r.Below(24);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t d = r.Below(17);
            s += d == 16 ? '.' : "0123456789abcdef"[d];
        }
        if (r.Below(2)) s += "p" + std::to_string((int)r.Below(300) - 150);
        return s;
    }
    std::string s;
    const uint32_t n = 1 + r.Below(12);
    for (uint32_t i = 0; i < n; ++i) s += "0123456789.+-eExp "[r.Below(18)];
    return s;
}
std::string Name(InputRandom& r) {
    static const char* names[] = {"rifle", "pistol", "sniper", "dash", "heal", "gold", "gems", "ammo", "x", "a|b", "", "smg"};
    const uint32_t k = r.Below(14);
    if (k < 12) return names[k];
    if (k == 12) return std::string(64, 'w');
    return std::string(65, 'w');
}
std::string ValueText(InputRandom& r, const std::string& key) {
    if (key == "enabled") {
        static const char* b[] = {"true", "1", "on", "yes", "false", "0", "off", "no", "True", "", "2"};
        return b[r.Below(11)];
    }
    if (key == "weapon" || key == "ability" || key == "economy") {
        const uint32_t words = r.Below(7);
        std::string s;
        for (uint32_t i = 0; i < words; ++i) {
            if (i) {
                const uint32_t sep = r.Below(6);
                s += sep == 0 ? "\t" : sep == 1 ? "  " : " ";
            }
            s += i == 0 ? Name(r) : NumberText(r);
        }
        return s;
    }
    return NumberText(r);
}
std::string KeyText(InputRandom& r) {
    const uint32_t k = r.Below(20);
    if (k < 8) return kFloatKeys[r.Below(68)];
    if (k < 11) return kIntKeys[r.Below(13)];
    if (k < 13) {
        const uint32_t kind = r.Below(28);
        return std::string("weight.") + (kind < 26 ? DetectKindName((DetectKind)kind) : kind == 26 ? "nope" : "");
    }
    if (k == 13) return "weapon";
    if (k == 14) return "ability";
    if (k == 15) return "economy";
    if (k == 16) return "enabled";
    if (k == 17) return "unknownKey";
    if (k == 18) return "weight";
    std::string key = kFloatKeys[r.Below(68)];
    return DamagedText(r, key, "aZ._ ", 5, false);
}

// ---- the session generator: one player's habits
struct Plan {
    uint32_t peer = 1;
    float speed = 5.0f;        // units / s
    int mode = 0;              // 0 honest, 1 fast, 2 teleports, 3 flies, 4 climbs, 5 ghost (moves with no input)
    float x = 0, y = 0, z = 0, dirX = 1, dirZ = 0;
    float vy = 0;
    float yaw = 0, pitch = 0;
    int pressStyle = 0;        // 0 hand, 1 metronome, 2 macro
    double pressClock = 0;
    std::vector<std::pair<int, double>> macro;
    size_t macroAt = 0;
    uint64_t seq = 0, tick = 0;
    double clientClock = 0;
    float clockRate = 1.0f;
    int accuracy = 50;         // percent hits
};

const char* kWeapons[] = {"rifle", "pistol", "sniper", "smg", "knife"};
const char* kItems[] = {"sword", "potion", "gem", "shield", ""};

std::string PeerSubject(InputRandom& r, uint32_t peer) {
    const uint32_t k = r.Below(20);
    if (k < 16) return "avatar" + std::to_string(peer);
    if (k == 16) return "vehicle";
    if (k == 17) return "pet" + std::to_string(r.Below(3));
    if (k == 18) return "";
    return "avatar" + std::to_string(peer + 1);
}

}  // namespace

int main() {
    InputRandom r(0x6465746563745f31ULL);
    int compared = 0, bad = 0;

    // ---- the number readers
    {
        int parsed = 0;
        for (int i = 0; i < 60000; ++i) {
            std::string t = NumberText(r);
            if (r.Below(6) == 0) t = DamagedText(r, t, "0.e+-xp ", 8, true);
            float cf = -7.0f, of = -7.0f;
            const bool cb = okay::ParseF(t, cf);
            const bool ob = okay_guard_detect_parse_f(CBytes(t), t.size(), &of);
            ++compared;
            bool same = SameIntShown(cb, ob, "parse f", i) && (!cb || SameBits(cf, of, "parse f value", i));
            parsed += cb;
            float rf = 0.0f, orf = 0.0f;
            const size_t cu = numparse::ReadFloat(t, rf);
            const uint64_t ou = okay_guard_detect_read_f(CBytes(t), t.size(), &orf);
            same = SameIntShown((long long)cu, (long long)ou, "read f used", i) && SameFloat(rf, orf, "read f", i, true) && same;
            int ci = -7, oi = -7;
            const bool cib = okay::ParseI(t, ci);
            const bool oib = okay_guard_detect_parse_i(CBytes(t), t.size(), &oi);
            same = SameIntShown(cib, oib, "parse i", i) && (!cib || SameIntShown(ci, oi, "parse i value", i)) && same;
            if (!same) ++bad;
        }
        std::printf("numbers taken: %d of 60000\n", parsed);
    }
    ReportCount("number readers", compared, bad);

    // ---- std::remainder(x, 360.0f), which the aim check takes of a turn: exact, ties to the even multiple
    compared = bad = 0;
    for (int i = 0; i < 200000; ++i) {
        float x = 0.0f;
        const uint32_t how = r.Below(5);
        if (how == 0) x = 180.0f * (float)((int)r.Below(4001) - 2000);   // every tie and every multiple
        else if (how == 1) x = RandomOdd(r, -1e6f, 1e6f, 3.4e38f, true);
        else if (how == 2) x = RandIn(r, -1000.0f, 1000.0f);
        else if (how == 3) {
            uint32_t bits = (uint32_t)(r.Next() >> 32);
            std::memcpy(&x, &bits, 4);
        } else {
            const int turns = (int)r.Below(201) - 100;  // one draw per statement: + does not order its operands
            x = 180.0f * (float)turns + (r.Below(2) ? 1e-5f : -1e-5f);
        }
        ++compared;
        if (!SameFloat(std::remainder(x, 360.0f), okay_guard_detect_remainder(x), "remainder", i, true)) ++bad;
    }
    ReportCount("remainder by 360", compared, bad);

    // ---- settings lines and their text
    compared = bad = 0;
    {
        int taken = 0, lines = 0;
        for (int s = 0; s < 400; ++s) {
            Both b;
            const int n = 1 + (int)r.Below(60);
            for (int i = 0; i < n; ++i) {
                const std::string k = KeyText(r);
                const std::string v = ValueText(r, k);
                ++compared;
                ++lines;
                if (!LineBoth(b, k, v, i, taken)) ++bad;
            }
            ++compared;
            if (!SameTextShown(b.cpp.settings.ToText(), CBufferText([&](uint8_t* o, uint64_t m) { return okay_guard_detect_text(b.h, o, m); }),
                               "settings text", s)) ++bad;
        }
        std::printf("setting lines taken: %d of %d\n", taken, lines);
    }
    ReportCount("settings", compared, bad);

    // ---- the inspector
    compared = bad = 0;
    int fromTexts = 0, fromTaken = 0, observeSessions = 0;
    {
        // the field table
        std::string c;
        for (int i = 0; i <= (int)detectui::Fields().size(); ++i) {
            if (i < (int)detectui::Fields().size()) {
                const detectui::Field& f = detectui::Fields()[(size_t)i];
                int index = -1;
                if (f.i) {
                    for (size_t k = 0; k < sizeof kInts / sizeof kInts[0]; ++k) if (kInts[k].p == f.i) index = (int)k;
                } else {
                    for (size_t k = 0; k < sizeof kFloats / sizeof kFloats[0]; ++k) if (kFloats[k].p == f.f) index = (int)k;
                }
                c += std::string(f.group) + "|" + f.key + "|" + f.label + "|" + f.tip + (f.i ? "|1 " : "|0 ") + std::to_string(index) + "|" + Hex32(f.lo) +
                     "|" + Hex32(f.hi) + "|" + Hex32(f.speed) + "|" + f.fmt;
            }
            c += "\n";
        }
        std::string o;
        for (int i = 0; i <= (int)detectui::Fields().size(); ++i)
            o += CBufferText([&](uint8_t* b, uint64_t n) { return okay_guard_detect_field(i, b, n); }) + "\n";
        ++compared;
        if (!SameTextShown(c, o, "field table", 0)) ++bad;

        for (int s = 0; s < 1500; ++s) {
            Both b;
            detectui::ObserveMemory mem;
            observeSessions += 1;
            const int n = 1 + (int)r.Below(30);
            int taken = 0;
            for (int i = 0; i < n; ++i) {
                const uint32_t op = r.Below(10);
                bool same = true;
                if (op < 3) {
                    // a field set as the inspector sets it
                    const std::string k = r.Below(5) == 0 ? KeyText(r) : detectui::Fields()[r.Below((uint32_t)detectui::Fields().size())].key;
                    const std::string v = ValueText(r, k);
                    std::string err;
                    const bool cb = detectui::SetField(b.cpp.settings, k, v, &err);
                    const std::string oe = OnceText([&](uint8_t* buf, uint64_t m) {
                        return okay_guard_detect_set_field(b.h, CBytes(k), k.size(), CBytes(v), v.size(), buf, m); });
                    taken += cb;
                    same = SameIntShown(cb, oe.empty(), "set field", i) && SameTextShown(cb ? std::string() : err, oe, "set field error", i);
                    const int fc = detectui::FindField(k) ? (int)(detectui::FindField(k) - &detectui::Fields()[0]) : -1;
                    same = SameIntShown(fc, okay_guard_detect_find_field(CBytes(k), k.size()), "find field", i) && same;
                } else if (op < 5) {
                    const bool on = r.Below(2) != 0;
                    detectui::SetObserveMode(b.cpp.settings, on, mem);
                    okay_guard_detect_set_observe(b.h, on);
                } else if (op < 6) {
                    const std::string k = KeyText(r);
                    const std::string v = ValueText(r, k);
                    same = LineBoth(b, k, v, i, taken);
                } else {
                    // the text, possibly changed, read back
                    std::string t = detectui::ToText(b.cpp.settings);
                    same = SameTextShown(t, CBufferText([&](uint8_t* buf, uint64_t m) { return okay_guard_detect_ui_text(b.h, buf, m); }), "ui text", i);
                    const uint32_t how = r.Below(8);
                    if (how == 0) t = DamagedText(r, t, "d.# \t\r\n1", 9, true);
                    else if (how == 1) t = "# comment\r\n\n  " + t + "detect.kickAt 0 # off\n   \t\n";
                    else if (how == 2) {
                        t += "detect." + KeyText(r);
                        t += r.Below(2) ? "\t" : " ";
                        t += NumberText(r);
                        t += r.Below(2) ? "\r\n" : "";
                    }
                    else if (how == 3) t = "maxSpeed 5\n" + t;
                    else if (how == 4) t += "detect.weapon  \t rifle 10 30\ndetect.\n";
                    std::string err;
                    const bool cb = detectui::FromText(b.cpp.settings, t, &err);
                    const std::string oe = OnceText([&](uint8_t* buf, uint64_t m) { return okay_guard_detect_from_text(b.h, CBytes(t), t.size(), buf, m); });
                    same = SameIntShown(cb, oe.empty(), "from text", i) && SameTextShown(cb ? std::string() : err, oe, "from text error", i) && same;
                    fromTexts += 1;
                    fromTaken += cb;
                }
                same = SameIntShown(detectui::IsObserveMode(b.cpp.settings), okay_guard_detect_observe(b.h), "observe", i) && same;
                for (int f = 0; f < (int)detectui::Fields().size(); ++f)
                    same = SameTextShown(detectui::FieldValueText(b.cpp.settings, detectui::Fields()[(size_t)f]),
                                         CBufferText([&](uint8_t* buf, uint64_t m) { return okay_guard_detect_field_value(b.h, f, buf, m); }),
                                         "field value", i) && same;
                same = SameTextShown(b.cpp.settings.ToText(), CBufferText([&](uint8_t* buf, uint64_t m) { return okay_guard_detect_text(b.h, buf, m); }),
                                     "inspector settings", i) && same;
                ++compared;
                if (!same) ++bad;
            }
        }
    }
    ReportCount("inspector", compared, bad);
    std::printf("inspector: %d sessions, settings texts read back: %d of %d\n", observeSessions, fromTaken, fromTexts);

    // ---- detector sessions
    compared = bad = 0;
    std::vector<std::string> bundles;
    long long events = 0, records = 0, responses = 0, checkpoints = 0;
    int counts[26] = {0};
    {
        for (int s = 0; s < 300; ++s) {
            Both b;
            int taken = 0;
            auto set = [&](const std::string& k, const std::string& v) {
                ++compared;
                if (!LineBoth(b, k, v, s, taken)) ++bad;
            };
            {
                const bool off = r.Below(25) == 0;
                set("enabled", off ? "false" : "true");
            }
            {
                static const char* sp[] = {"0", "5", "7.5", "10"};
                set("maxSpeed", sp[r.Below(4)]);
            }
            if (r.Below(3)) { set("gravity", "9.81"); set("maxJumpHeight", "1.2"); }
            if (r.Below(2)) set("weapon", "rifle 10 30 2 100");
            if (r.Below(2)) set("weapon", "pistol 3 40");
            if (r.Below(2)) set("weapon", "sniper 1 100 3 500");
            if (r.Below(2)) set("weapon", "smg 0 20 1.5");
            if (r.Below(2)) set("ability", "dash 2");
            if (r.Below(2)) set("ability", "heal 10");
            if (r.Below(2)) set("economy", "gold 5 100");
            if (r.Below(2)) set("economy", "gems");
            if (r.Below(2)) set("economy", "ammo 2");
            const uint32_t tweaks = r.Below(10);
            for (uint32_t i = 0; i < tweaks; ++i) {
                switch (r.Below(26)) {
                case 0: set("confirmations", std::to_string(r.Below(4))); break;
                case 1: set("evidenceInterval", std::to_string(r.Below(10) / 10.0)); break;
                case 2: set("riskHalfLife", std::to_string(r.Below(200))); break;
                case 3: set("evidenceCap", std::to_string(r.Below(60))); break;
                case 4: set("snapshotCap", std::to_string(r.Below(200))); break;
                case 5: set("evidenceSnapshots", std::to_string(r.Below(12))); break;
                case 6: set("kickAt", std::to_string(r.Below(150))); break;
                case 7: set("banAt", std::to_string(r.Below(300))); break;
                case 8: set("maxLagGracesPerMinute", std::to_string(r.Below(8))); break;
                case 9: set("regularityPresses", std::to_string(r.Below(26))); break;
                case 10: set("macroPatternRepeats", std::to_string(r.Below(6))); break;
                case 11: set("macroPatternMinPresses", std::to_string(r.Below(20))); break;
                case 12: set("regularityMaxCv", std::to_string(0.01 + r.Below(30) / 100.0)); break;
                case 13: set("accuracyWindow", std::to_string(r.Below(45))); break;
                case 14: set("accuracyMinShots", std::to_string(r.Below(35))); break;
                case 15: set("headshotMinHits", std::to_string(r.Below(25))); break;
                case 16: set("aimSnapConfirm", std::to_string(r.Below(5))); break;
                case 17: set("maxMessagesPerSecond", std::to_string(r.Below(100))); break;
                case 18: set("replayWindow", std::to_string(r.Below(300))); break;
                case 19: set("graceJoin", std::to_string(r.Below(4))); break;
                case 20: {
                    const std::string k = "weight." + std::string(DetectKindName((DetectKind)r.Below(26)));
                    set(k, std::to_string(r.Below(40)));
                    break;
                }
                case 21: set("severityCap", std::to_string(r.Below(6))); break;
                case 22: set("rateLimitAt", std::to_string(r.Below(60))); break;
                case 23: {
                    // three copies of a macro, and the fewest presses at the edge of what they make (3 x length + 1)
                    set("macroPatternRepeats", "3");
                    {
                        const uint32_t len = 2 + r.Below(5);  // one draw per statement
                        set("macroPatternMinPresses", std::to_string(3 * len + r.Below(2)));
                    }
                    break;
                }
                default: set("riskCap", std::to_string(r.Below(250))); break;
                }
            }
            b.World(r.Below(4));

            const int nPeers = 1 + (int)r.Below(4);
            std::vector<Plan> plans((size_t)nPeers);
            for (int i = 0; i < nPeers; ++i) {
                Plan& p = plans[(size_t)i];
                const uint32_t big = r.Below(6);
                p.peer = big == 0 ? 4294967295u - (uint32_t)i : 1 + (uint32_t)i * 7;
                p.mode = (int)r.Below(6);
                p.speed = 2.0f + (float)r.Below(12);
                p.x = (float)r.Below(200);
                p.z = (float)r.Below(40);
                p.y = (p.x > 100.0f && p.x < 150.0f) ? 4.0f : 0.0f;
                p.pressStyle = (int)r.Below(3);
                const uint32_t len = 2 + r.Below(5);
                for (uint32_t k = 0; k < len; ++k) {
                    const int button = (int)r.Below(8);
                    const double gap = 0.1 + r.Below(20) / 50.0;
                    p.macro.push_back({button, gap});
                }
                p.seq = r.Below(8) == 0 ? 18446744073709551600ull : r.Below(1000);
                p.tick = r.Below(5) == 0 ? 18446744073709551610ull : r.Below(100);
                p.clockRate = r.Below(3) == 0 ? 1.3f : 1.0f;
                p.accuracy = 30 + (int)r.Below(71);
            }
            double t = (double)r.Below(1000);
            t += r.Below(1000) / 1000.0;
            const int nEvents = 200 + (int)r.Below(500);
            for (int e = 0; e < nEvents; ++e) {
                const uint32_t step = r.Below(40);
                if (step < 30) t += 0.02 + r.Below(20) / 100.0;
                else if (step < 34) t += 0.0;
                else if (step < 37) t += 0.3 + r.Below(20) / 10.0;
                else if (step < 39) t -= r.Below(10) / 10.0;
                else t += 20.0 + r.Below(100);
                Plan& p = plans[r.Below((uint32_t)nPeers)];
                const uint32_t kind = r.Below(100);
                ++events;
                bool cret = true, oret = true;
                if (kind < 30) {
                    // a move
                    const float dt = 0.1f;
                    float sp = p.speed;
                    if (p.mode == 1) sp *= 3.0f;
                    p.x += p.dirX * sp * dt;
                    p.z += p.dirZ * sp * dt;
                    if (r.Below(10) == 0) { p.dirX = -p.dirX; }
                    if (r.Below(12) == 0) { p.dirZ = p.dirZ == 0.0f ? 1.0f : 0.0f; }
                    if (p.mode == 2 && r.Below(15) == 0) p.x += 60.0f;
                    if (p.mode == 3) p.y += 0.4f;
                    else if (p.mode == 4) { p.y += 0.5f; p.x += 0.01f; }
                    else {
                        if (p.vy == 0.0f && r.Below(8) == 0) p.vy = 4.5f;
                        p.y += p.vy * dt;
                        p.vy -= 9.81f * dt;
                        const float g = (p.x > 100.0f && p.x < 150.0f) ? 4.0f : 0.0f;
                        if (p.y <= g) { p.y = g; p.vy = 0.0f; }
                    }
                    float x = p.x, y = p.y, z = p.z;
                    const uint32_t odd = r.Below(60);
                    if (odd == 0) x = std::numeric_limits<float>::quiet_NaN();
                    else if (odd == 1) y = std::numeric_limits<float>::infinity();
                    else if (odd == 2) z = 2e7f;
                    else if (odd == 3) x = -9999999.0f;
                    const std::string subject = PeerSubject(r, p.peer);
                    b.cpp.OnMove(p.peer, subject, Vec3(x, y, z), t);
                    okay_guard_detect_move(b.h, p.peer, CBytes(subject), subject.size(), x, y, z, t);
                } else if (kind < 37) {
                    float mx = p.mode == 5 ? 0.0f : 1.0f, my = 0.0f;
                    const uint32_t odd = r.Below(30);
                    if (odd == 0) mx = std::numeric_limits<float>::quiet_NaN();
                    else if (odd == 1) my = 0.03f;
                    else if (odd == 2) mx = 0.7f;
                    b.cpp.OnInput(p.peer, mx, my, t);
                    okay_guard_detect_input(b.h, p.peer, mx, my, t);
                } else if (kind < 45) {
                    const uint32_t odd = r.Below(20);
                    if (odd < 3) {
                        // an aimbot's flick: a small turn, a snap 0.05 s later, a hit 0.05 s after that
                        b.cpp.OnAim(p.peer, p.yaw, p.pitch, t);
                        okay_guard_detect_aim(b.h, p.peer, p.yaw, p.pitch, t);
                        t += 0.05;
                        p.yaw += 60.0f + (float)r.Below(100);
                        b.cpp.OnAim(p.peer, p.yaw, p.pitch, t);
                        okay_guard_detect_aim(b.h, p.peer, p.yaw, p.pitch, t);
                        t += 0.05 + r.Below(3) / 20.0;
                        ShotEvent sh;
                        sh.t = t;
                        sh.weapon = "rifle";
                        sh.hit = r.Below(8) != 0;
                        sh.headshot = sh.hit;
                        sh.distance = 30.0f;
                        sh.damage = 20.0f;
                        b.cpp.OnShot(p.peer, sh);
                        okay_guard_detect_shot(b.h, p.peer, t, CBytes(sh.weapon), sh.weapon.size(), sh.hit ? 3u : 0u, sh.damage, sh.distance, 0.0f, 0.0f);
                    }
                    if (odd < 4) p.yaw += 40.0f + (float)r.Below(140);
                    else if (odd == 4) p.yaw = 1e6f + (float)r.Below(1000);
                    else if (odd == 5) p.yaw = -p.yaw;
                    else if (odd == 6) {
                        // turns of exactly 180, 540 or 900 degrees: std::remainder's ties
                        static const float ties[] = {180.0f, -180.0f, 540.0f, -540.0f, 900.0f, 360.0f};
                        p.yaw += ties[r.Below(6)];
                    }
                    else p.yaw += (float)r.Below(10) - 5.0f;
                    p.pitch = (float)r.Below(60) - 30.0f;
                    float yaw = p.yaw;
                    if (r.Below(50) == 0) yaw = std::numeric_limits<float>::infinity();
                    b.cpp.OnAim(p.peer, yaw, p.pitch, t);
                    okay_guard_detect_aim(b.h, p.peer, yaw, p.pitch, t);
                } else if (kind < 48) {
                    const uint32_t jumps = 1 + (r.Below(3) == 0 ? r.Below(8) : 0);
                    for (uint32_t j = 0; j < jumps; ++j) {
                        b.cpp.OnJump(p.peer, t);
                        okay_guard_detect_jump(b.h, p.peer, t);
                        t += 0.01;
                    }
                } else if (kind < 60) {
                    int button = 0;
                    if (p.pressStyle == 2) {
                        const auto& m = p.macro[p.macroAt % p.macro.size()];
                        ++p.macroAt;
                        button = m.first;
                        p.pressClock += m.second;
                    } else if (p.pressStyle == 1) {
                        button = 2;
                        p.pressClock += 0.125 + r.Below(3) / 10000.0;
                    } else {
                        button = (int)r.Below(9);
                        p.pressClock += 0.05 + r.Below(400) / 1000.0;
                    }
                    if (r.Below(40) == 0) button = (int)r.Below(40) - 4;
                    double pt = p.pressClock;
                    if (r.Below(80) == 0) pt -= 1.0;
                    b.cpp.OnPress(p.peer, button, pt, t);
                    okay_guard_detect_press(b.h, p.peer, button, pt, t);
                } else if (kind < 70) {
                    ShotEvent sh;
                    sh.t = t;
                    sh.weapon = kWeapons[r.Below(5)];
                    sh.hit = (int)r.Below(100) < p.accuracy;
                    sh.headshot = sh.hit && (p.accuracy > 85 ? r.Below(10) != 0 : r.Below(3) == 0);
                    sh.blockedByWall = r.Below(30) == 0;
                    sh.badOrigin = r.Below(30) == 0;
                    sh.outOfRange = r.Below(30) == 0;
                    const uint32_t dmg = r.Below(10);
                    sh.damage = dmg == 0 ? 1e30f : dmg == 1 ? std::numeric_limits<float>::quiet_NaN() : (float)r.Below(120);
                    sh.distance = (float)r.Below(600);
                    sh.offRay = r.Below(5) == 0 ? (float)r.Below(4) : 0.0f;
                    sh.allowedOffRay = r.Below(3) == 0 ? 1.0f : 0.0f;
                    const uint32_t flags = (sh.hit ? 1u : 0u) | (sh.headshot ? 2u : 0u) | (sh.blockedByWall ? 4u : 0u) | (sh.badOrigin ? 8u : 0u) |
                                           (sh.outOfRange ? 16u : 0u);
                    b.cpp.OnShot(p.peer, sh);
                    okay_guard_detect_shot(b.h, p.peer, t, CBytes(sh.weapon), sh.weapon.size(), flags, sh.damage, sh.distance, sh.offRay,
                                           sh.allowedOffRay);
                } else if (kind < 76) {
                    static const char* keys[] = {"gold", "gems", "ammo", "xp", "a|b", ""};
                    const std::string key = keys[r.Below(6)];
                    const uint32_t which = r.Below(3);
                    const uint32_t big = r.Below(12);
                    float v = big == 0 ? 3e38f : big == 1 ? std::numeric_limits<float>::infinity() : (float)r.Below(500) - 50.0f;
                    if (which == 0) {
                        b.cpp.SetBalance(p.peer, key, v, t);
                        okay_guard_detect_balance(b.h, p.peer, CBytes(key), key.size(), v, t);
                    } else if (which == 1) {
                        b.cpp.OnGrant(p.peer, key, v, t);
                        okay_guard_detect_grant(b.h, p.peer, CBytes(key), key.size(), v, t);
                    } else {
                        if (big == 2) v = -3e38f;
                        b.cpp.OnClaimedValue(p.peer, key, v, t);
                        okay_guard_detect_claim(b.h, p.peer, CBytes(key), key.size(), v, t);
                    }
                } else if (kind < 80) {
                    const std::string uid = r.Below(10) == 0 ? std::string() : "uid" + std::to_string(r.Below(12));
                    const std::string name = kItems[r.Below(5)];
                    if (r.Below(4) == 0) {
                        b.cpp.OnItemRelease(p.peer, uid);
                        okay_guard_detect_release(b.h, p.peer, CBytes(uid), uid.size());
                    } else {
                        b.cpp.OnItemAcquire(p.peer, uid, name, t);
                        okay_guard_detect_item(b.h, p.peer, CBytes(uid), uid.size(), CBytes(name), name.size(), t);
                    }
                } else if (kind < 83) {
                    static const char* ab[] = {"dash", "heal", "fly", ""};
                    const std::string a = ab[r.Below(4)];
                    const uint32_t n = 1 + r.Below(3);
                    for (uint32_t m = 0; m < n; ++m) {
                        b.cpp.OnAbility(p.peer, a, t);
                        okay_guard_detect_ability(b.h, p.peer, CBytes(a), a.size(), t);
                        t += 0.3;
                    }
                } else if (kind < 90) {
                    const uint32_t burst = 1 + (r.Below(4) == 0 ? r.Below(120) : 0);
                    for (uint32_t m = 0; m < burst && cret == oret; ++m) {
                        cret = b.cpp.OnMessage(p.peer, t);
                        oret = okay_guard_detect_message(b.h, p.peer, t);
                    }
                } else if (kind < 92) {
                    const uint32_t how = r.Below(6);
                    uint64_t seq = p.seq;
                    if (how < 3) seq = ++p.seq;
                    else if (how == 3) seq = p.seq - r.Below(300);
                    else if (how == 4) seq = p.seq + r.Below(5);
                    else {
                        // a jump ahead, then a number exactly a window (or one less, or one more) behind the newest
                        p.seq += 300;
                        const uint64_t win = 8 + r.Below(2) * 120;
                        seq = p.seq - win + r.Below(3) - 1;
                        cret = b.cpp.OnSequence(p.peer, p.seq, t);
                        oret = okay_guard_detect_sequence(b.h, p.peer, p.seq, t);
                    }
                    cret = b.cpp.OnSequence(p.peer, seq, t);
                    oret = okay_guard_detect_sequence(b.h, p.peer, seq, t);
                } else {
                    const uint32_t sw0 = r.Below(20);
                    switch (sw0 >= 16 ? 4 : sw0) {
                    case 0: {
                        const std::string w = r.Below(2) ? "bad packet" : std::string(40, 'k') + " token";
                        const uint32_t n = 1 + (r.Below(2) ? r.Below(20) : 0);
                        for (uint32_t m = 0; m < n; ++m) {
                            b.cpp.OnMalformed(p.peer, w, t);
                            okay_guard_detect_malformed(b.h, p.peer, CBytes(w), w.size(), t);
                        }
                        break;
                    }
                    case 1: b.cpp.OnReplay(p.peer, t); okay_guard_detect_replay(b.h, p.peer, t); break;
                    case 2: b.cpp.OnCorrection(p.peer, t); okay_guard_detect_correction(b.h, p.peer, t); break;
                    case 3: {
                        const uint32_t how = r.Below(5);
                        if (how < 3) p.tick += 1 + r.Below(3);
                        else if (how == 3) p.tick -= r.Below(20);
                        b.cpp.OnClientTick(p.peer, p.tick, t);
                        okay_guard_detect_tick(b.h, p.peer, p.tick, t);
                        break;
                    }
                    case 4: {
                        p.clientClock = t * p.clockRate;
                        double c = p.clientClock;
                        if (r.Below(30) == 0) c = std::numeric_limits<double>::quiet_NaN();
                        b.cpp.OnClock(p.peer, c, t);
                        okay_guard_detect_clock(b.h, p.peer, c, t);
                        break;
                    }
                    case 5: {
                        const std::string w = r.Below(2) ? "forged ownership" : "bad spawn";
                        const std::string d = r.Below(2) ? "" : "object " + std::to_string(r.Below(100)) + "\x01\xff";
                        const float scale = r.Below(3) == 0 ? 0.5f : 1.0f;
                        b.cpp.OnViolation(p.peer, w, d, t, scale);
                        okay_guard_detect_violation(b.h, p.peer, CBytes(w), w.size(), CBytes(d), d.size(), t, scale);
                        break;
                    }
                    case 6: b.cpp.NoteTeleport(p.peer, t); okay_guard_detect_teleport(b.h, p.peer, t); break;
                    case 7: b.cpp.NoteRespawn(p.peer, t); okay_guard_detect_respawn(b.h, p.peer, t); break;
                    case 8: if (r.Below(4) == 0) { b.cpp.NoteHostMigration(t); okay_guard_detect_migration(b.h, t); } break;
                    case 9: {
                        const float m = r.Below(8) == 0 ? std::numeric_limits<float>::quiet_NaN() : 0.5f + (float)r.Below(30) / 2.0f;
                        const double until = t + r.Below(5);
                        b.cpp.NoteSpeedBoost(p.peer, m, until);
                        okay_guard_detect_boost(b.h, p.peer, m, until);
                        break;
                    }
                    case 10: {
                        const double until = t + r.Below(3);
                        if (r.Below(2)) { b.cpp.NoteExternalForce(p.peer, until); okay_guard_detect_force(b.h, p.peer, until); }
                        else { b.cpp.NoteFlightAllowed(p.peer, until); okay_guard_detect_flight(b.h, p.peer, until); }
                        break;
                    }
                    case 11: b.cpp.NoteJoin(p.peer, t); okay_guard_detect_join(b.h, p.peer, t); break;
                    case 12: if (r.Below(5) == 0) { b.cpp.ForgetPeer(p.peer); okay_guard_detect_forget(b.h, p.peer); } break;
                    case 13: {
                        const float risk = r.Below(6) == 0 ? std::numeric_limits<float>::quiet_NaN() : (float)r.Below(200) - 20.0f;
                        b.cpp.SeedRisk(p.peer, risk, t);
                        okay_guard_detect_seed_risk(b.h, p.peer, risk, t);
                        break;
                    }
                    case 14: {
                        const float rtt = r.Below(6) == 0 ? 9.0f : (float)r.Below(500) / 1000.0f;
                        b.cpp.SetPing(p.peer, rtt);
                        okay_guard_detect_ping(b.h, p.peer, rtt);
                        break;
                    }
                    default: {
                        const double now = t + r.Below(3);
                        b.cpp.Advance(now);
                        okay_guard_detect_advance(b.h, now);
                        break;
                    }
                    }
                }
                const std::string clog = b.log;
                b.log.clear();
                for (size_t k = 0; k < clog.size(); ++k) {
                    if (k == 0 || clog[k - 1] == '\n') (clog[k] == 'E' ? records : responses) += 1;
                }
                ++compared;
                bool same = SameIntShown(cret, oret, "answer", e);
                same = SameTextShown(clog, b.Log(), "callbacks", e) && same;
                same = SameTextShown(Hex64(b.cpp.Now()), Hex64(okay_guard_detect_now(b.h)), "now", e) && same;
                if (!same) ++bad;

                if (e % 40 == 39 || e == nEvents - 1) {
                    // a checkpoint: every player's state, and a bundle
                    ++checkpoints;
                    ++compared;
                    same = SameIntShown((long long)b.cpp.Peers(), (long long)okay_guard_detect_peers(b.h), "peers", e);
                    for (int i = 0; i <= nPeers; ++i) {
                        const uint32_t peer = i < nPeers ? plans[(size_t)i].peer : 999u;
                        same = SameBits(b.cpp.Risk(peer), okay_guard_detect_risk(b.h, peer), "risk", e) && same;
                        same = SameIntShown((int)b.cpp.Action(peer), okay_guard_detect_action(b.h, peer), "action", e) && same;
                        for (int k = 0; k < 26; ++k) {
                            same = SameIntShown(b.cpp.Count(peer, (DetectKind)k), okay_guard_detect_count(b.h, peer, k), "count", e) && same;
                            same = SameIntShown(b.cpp.Suppressed(peer, (DetectKind)k), okay_guard_detect_suppressed(b.h, peer, k), "suppressed", e) && same;
                        }
                        std::string ce;
                        if (const auto* ev = b.cpp.EvidenceOf(peer)) for (const Evidence& x : *ev) ce += EvidenceText(x) + "\n";
                        else ce = "-";
                        same = SameTextShown(ce, CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_detect_evidence(b.h, peer, o, n); }),
                                             "evidence", e) && same;
                        std::string cs;
                        for (const StateSnap& x : b.cpp.SnapshotsOf(peer)) cs += SnapText(x) + "\n";
                        same = SameTextShown(cs, CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_detect_snapshots(b.h, peer, o, n); }),
                                             "snapshots", e) && same;
                        BundleOptions bo;
                        const uint32_t fl = r.Below(4);
                        bo.includeAccount = (fl & 1) != 0;
                        bo.includeAddress = (fl & 2) != 0;
                        bo.maxEvidence = (int)r.Below(40) - 2;
                        bo.maxSnapshots = (int)r.Below(60) - 2;
                        bo.server = r.Below(2) ? "server-eu-1" : "";
                        bo.game = r.Below(2) ? "game\x02one" : std::string(40, 'g');
                        const std::string account = r.Below(2) ? "u:12345" : "acct-" + std::string(35, 'a');
                        const std::string address = r.Below(2) ? "198.51.100.7:4000" : "";
                        const uint32_t cap = r.Below(4);
                        const uint64_t maxBytes = cap == 0 ? 0 : cap == 1 ? 200 + r.Below(3000) : 12 * 1024;
                        const EvidenceBundle cb = b.cpp.Bundle(peer, bo, account, address);
                        const std::string cj = cb.ToJson(maxBytes);
                        bundles.push_back(cj);
                        same = SameTextShown(cj + "\n" + BundleDump(cb), CBufferText([&](uint8_t* o, uint64_t n) {
                            return okay_guard_detect_bundle(b.h, peer, fl, bo.maxEvidence, bo.maxSnapshots, CBytes(bo.server), bo.server.size(),
                                                            CBytes(bo.game), bo.game.size(), CBytes(account), account.size(), CBytes(address),
                                                            address.size(), maxBytes, o, n); }), "bundle", e) && same;
                    }
                    if (!same) ++bad;
                }
            }
            for (const Plan& p : plans)
                for (int k = 0; k < 26; ++k) counts[k] += b.cpp.Count(p.peer, (DetectKind)k);
            if (r.Below(10) == 0) {
                b.cpp.Reset();
                okay_guard_detect_reset(b.h);
                ++compared;
                if (!SameIntShown((long long)b.cpp.Peers(), (long long)okay_guard_detect_peers(b.h), "reset", s)) ++bad;
            }
        }
    }
    ReportCount("detector", compared, bad);
    std::printf("detector: %lld events, %lld scored records, %lld responses, %lld checkpoints\n", events, records, responses, checkpoints);
    {
        std::string line = "scored by kind:";
        for (int k = 0; k < 26; ++k) line += " " + std::string(DetectKindName((DetectKind)k)) + " " + std::to_string(counts[k]);
        std::printf("%s\n", line.c_str());
    }

    // ---- the bundle reader
    compared = bad = 0;
    {
        int ok = 0, total = 0;
        auto parse = [&](const std::string& t, int i) {
            EvidenceBundle b;
            std::string err;
            const bool c = EvidenceBundle::Parse(t, b, &err);
            const std::string want = c ? "ok\n" + b.ToJson(0) + "\n" + BundleDump(b) : "error: " + err;
            const std::string got = CBufferText([&](uint8_t* buf, uint64_t n) { return okay_guard_detect_parse_bundle(CBytes(t), t.size(), buf, n); });
            ++compared;
            ++total;
            ok += c;
            if (!SameTextShown(want, got, "parsed", i)) ++bad;
        };
        for (size_t i = 0; i < bundles.size(); i += 5) {   // every fifth bundle written above, and damaged copies
            parse(bundles[i], (int)i);
            const uint32_t n = r.Below(3);
            for (uint32_t k = 0; k < n; ++k) parse(DamagedText(r, bundles[i], "{}[]\":,0.-e\\u ", 15, true), (int)i);
        }
        // hostile texts
        static const char* bits[] = {"{", "}", "[", "]", ",", ":", "\"v\"", "1", "\"peer\"", "7", "\"risk\"", "0.5", "\"t\"", "12.25", "\"ev\"",
                                     "\"k\"", "\"fly\"", "\"val\"", "\"s\"", "\"snap\"", "\"counts\"", "\"thr\"", "true", "false", "null", "-0",
                                     "1e15", "1e16", "-2.5e-3", "\"\\u0041\\u00ff\\n\"", "\"\\x\"", " ", "\n", "\"trunc\"", "\"action\"",
                                     "\"game\"", "\"acct\"", "\"tick\"", "\"d\"", "\"w\"", "4294967296", "1000001", "0.000001", "01"};
        for (int i = 0; i < 4000; ++i) {
            std::string t;
            const uint32_t how = r.Below(4);
            if (how == 0) {
                const uint32_t n = r.Below(60);
                for (uint32_t k = 0; k < n; ++k) t += bits[r.Below(sizeof bits / sizeof bits[0])];
            } else if (how == 1) {
                const uint32_t depth = r.Below(12);
                t = "{\"v\":1,\"peer\":1,\"risk\":1,\"t\":1,\"ev\":" + std::string(depth, '[') + std::string(depth, ']') + "}";
            } else if (how == 2) {
                t = "{\"v\":1,\"peer\":" + std::to_string(r.Below(10));
                t += ",\"risk\":2,\"t\":3,\"ev\":[{\"k\":\"" + std::string(DetectKindName((DetectKind)r.Below(27)));
                t += "\",\"t\":1,\"val\":" + std::to_string(r.Below(5));
                t += ",\"tick\":" + std::string(r.Below(2) ? "-1" : "5");
                t += ",\"d\":\"" + std::string(r.Below(600), 'x');
                t += "\",\"s\":[[1,2,3,4,5,6,7]" + std::string(r.Below(2) ? ",[1,2]" : "");
                t += "]}],\"counts\":{\"fly\":" + std::string(r.Below(2) ? "-3" : "2e9");
                t += "},\"snap\":[]}";
            } else {
                t = "{\"v\":1,\"peer\":1,\"risk\":1,\"t\":1,\"snap\":[" ;
                const uint32_t n = r.Below(700);
                for (uint32_t k = 0; k < n; ++k) t += (k ? ",[" : "[") + std::to_string(k) + ",1,2,3,4,5,6]";
                t += "]}";
            }
            if (r.Below(4) == 0) t = DamagedText(r, t, "{}[]\":,0", 8, true);
            parse(t, i);
        }
        std::printf("bundles read: %d of %d\n", ok, total);
    }
    ReportCount("bundle reader", compared, bad);

    // ---- Scrub
    compared = bad = 0;
    for (int i = 0; i < 40000; ++i) {
        std::string t;
        const uint32_t parts = r.Below(8);
        for (uint32_t k = 0; k < parts; ++k) {
            const uint32_t how = r.Below(5);
            if (how == 0) {
                const size_t len = 30 + r.Below(5);
                t += std::string(len, "aZ9_-+/=."[r.Below(9)]);
            }
            else if (how == 1) t += (char)(r.Next() >> 56);
            else if (how == 2) t += " key: ";
            else if (how == 3) t += std::to_string(r.Below(100000));
            else t += "\t\x7f\x80";
        }
        const uint64_t maxLen = r.Below(150);
        ++compared;
        if (!SameTextShown(EvidenceBundle::Scrub(t, maxLen),
                           CBufferText([&](uint8_t* o, uint64_t n) { return okay_guard_detect_scrub(CBytes(t), t.size(), maxLen, o, n); }), "scrub", i)) ++bad;
    }
    ReportCount("scrub", compared, bad);

    if (TimingWanted()) {
        // one fixed stream of movement, aim, shots and messages through both detectors
        auto stream = [](auto&& move, auto&& aim, auto&& shot, auto&& msg) {
            double t = 10.0;
            float x = 0.0f;
            for (int i = 0; i < 20000; ++i) {
                t += 0.05;
                x += 0.3f;
                const uint32_t peer = 1 + (uint32_t)(i % 4);
                move(peer, x, t);
                aim(peer, (float)(i % 360), t);
                if (i % 3 == 0) shot(peer, t);
                msg(peer, t);
            }
        };
        const std::string subject = "avatar";
        const double c = BestSeconds([&] {
            CheatDetector d;
            d.settings.ParseLine("enabled", "true", nullptr);
            d.settings.ParseLine("maxSpeed", "5", nullptr);
            d.settings.ParseLine("weapon", "rifle 10 30", nullptr);
            stream([&](uint32_t p, float x, double t) { d.OnMove(p, subject, Vec3(x, 0, 0), t); },
                   [&](uint32_t p, float y, double t) { d.OnAim(p, y, 0, t); },
                   [&](uint32_t p, double t) { ShotEvent s; s.t = t; s.weapon = "rifle"; s.hit = true; d.OnShot(p, s); },
                   [&](uint32_t p, double t) { d.OnMessage(p, t); });
        });
        const double o = BestSeconds([&] {
            const uint64_t h = okay_guard_detect_new(GroundHook, BlockedHook);
            okay_guard_detect_line(h, CBytes(std::string("enabled")), 7, CBytes(std::string("true")), 4, nullptr, 0);
            okay_guard_detect_line(h, CBytes(std::string("maxSpeed")), 8, CBytes(std::string("5")), 1, nullptr, 0);
            const std::string w = "rifle 10 30", rifle = "rifle";
            okay_guard_detect_line(h, CBytes(std::string("weapon")), 6, CBytes(w), w.size(), nullptr, 0);
            std::vector<uint8_t> buf(1 << 20);
            stream([&](uint32_t p, float x, double t) { okay_guard_detect_move(h, p, CBytes(subject), subject.size(), x, 0, 0, t); },
                   [&](uint32_t p, float y, double t) { okay_guard_detect_aim(h, p, y, 0, t); },
                   [&](uint32_t p, double t) { okay_guard_detect_shot(h, p, t, CBytes(rifle), rifle.size(), 1, 0, 0, 0, 0); },
                   [&](uint32_t p, double t) {
                       okay_guard_detect_message(h, p, t);
                       if (p == 4) okay_guard_detect_log(h, buf.data(), buf.size());
                   });
            okay_guard_detect_free(h);
        });
        TimingLine("detector event", c, o, 20000 * 3.33, "event");
        std::vector<std::string> texts(bundles.begin(), bundles.begin() + std::min<size_t>(bundles.size(), 400));
        const double cp = BestSeconds([&] {
            size_t k = 0;
            for (const auto& t : texts) { EvidenceBundle b; if (EvidenceBundle::Parse(t, b, nullptr)) k += b.ToJson(0).size(); }
            if (k == 1) std::printf("x");
        });
        const double op = BestSeconds([&] {
            std::vector<uint8_t> buf(1 << 20);
            for (const auto& t : texts) okay_guard_detect_parse_bundle(CBytes(t), t.size(), buf.data(), buf.size());
        });
        TimingLine("bundle read", cp, op, (double)texts.size(), "bundle");
    }

    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
