// OkayGuard's server checks on what clients send (engine/src/AntiCheat/AntiCheat.cpp: okay::AntiCheat and
// AntiCheatSettings) against the OkayScript port (okayscript/engine/okayguard/server_checks.okay through
// server_checks_c.okay, compiled with `okayscript build --emit obj` and linked here).
// The .okayac settings: texts made of every key with right and wrong values (numbers in many forms, whole numbers past an
// int, base64url ticket keys right and wrong, detect.* and enforce.* lines, comments, \r, padding, unknown keys,
// damaged bytes), each read by both to the same settings text or the same error. The "__spawn" message as a receiver
// reads it, on its own. Then random sessions: settings with the detection engine on and off, the game's hooks there or
// not, and messages from several peers (spawns right and wrong, despawns, transforms near and far, malformed and unknown
// objects, SyncVar writes to game-wide, server-only and object keys, RPCs and named events of every size and rate), the
// per-second and per-minute windows, peers leaving, being parked and coming back, reports, resets: every answer, every
// warning the C++ logs, every callback, the detector's responses, and at checkpoints the counts, owners, violations and
// risks. Our own code.
#include "c_abi.hpp"

#include "okay/AntiCheat/AntiCheat.hpp"
#include "../../../engine/src/AntiCheat/AntiCheat.cpp"
#include "../../../engine/src/AntiCheat/CheatDetect.cpp"
#include "../../../engine/src/Net/SessionTicket.cpp"

#include "okay/Core/Base64.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

typedef const uint8_t* (OKAY_C* HookFn)(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len);

extern "C" {
OKAY_C uint64_t okay_guard_server_new();
OKAY_C void okay_guard_server_free(uint64_t h);
OKAY_C void okay_guard_server_hooks(uint64_t h, uint32_t have, HookFn fn, uint64_t user);
OKAY_C uint64_t okay_guard_server_parse(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_server_settings(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C uint64_t okay_guard_server_text(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_server_spawn(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_server_kind_name(int32_t k, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_server_validate(uint64_t h, uint32_t peer, const uint8_t* c, uint64_t nc, const uint8_t* d, uint64_t nd);
OKAY_C bool okay_guard_server_sync_var(uint64_t h, uint32_t peer, const uint8_t* k, uint64_t nk);
OKAY_C bool okay_guard_server_count_rpc(uint64_t h, uint32_t peer, const uint8_t* k, uint64_t nk);
OKAY_C bool okay_guard_server_known_weapon(uint64_t h, const uint8_t* k, uint64_t nk);
OKAY_C bool okay_guard_server_server_var(uint64_t h, const uint8_t* k, uint64_t nk);
OKAY_C void okay_guard_server_tick(uint64_t h, float dt);
OKAY_C void okay_guard_server_forget(uint64_t h, uint32_t peer);
OKAY_C void okay_guard_server_park(uint64_t h, uint32_t peer, const uint8_t* k, uint64_t nk);
OKAY_C void okay_guard_server_restore(uint64_t h, uint32_t peer, const uint8_t* k, uint64_t nk);
OKAY_C void okay_guard_server_reset(uint64_t h);
OKAY_C void okay_guard_server_allow_teleport(uint64_t h, const uint8_t* k, uint64_t nk);
OKAY_C void okay_guard_server_set_owner(uint64_t h, const uint8_t* k, uint64_t nk, uint32_t peer);
OKAY_C bool okay_guard_server_report(uint64_t h, uint32_t peer, int32_t kind, const uint8_t* k, uint64_t nk);
OKAY_C uint32_t okay_guard_server_owner_of(uint64_t h, const uint8_t* k, uint64_t nk);
OKAY_C int32_t okay_guard_server_violations(uint64_t h, uint32_t peer);
OKAY_C uint64_t okay_guard_server_state(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_server_risk(uint64_t h, uint32_t peer, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_server_log(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_server_responses(uint64_t h, uint8_t* out, uint64_t room);
}

namespace {

using namespace okay;

template <class F>
std::string Out(F f) {
    std::string b(4096, '\0');
    const uint64_t n = f(reinterpret_cast<uint8_t*>(&b[0]), b.size());
    if (n > b.size()) {
        b.assign(n, '\0');
        f(reinterpret_cast<uint8_t*>(&b[0]), b.size());
    }
    b.resize(n);
    return b;
}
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

int compared = 0, bad = 0;
bool Check(const std::string& a, const std::string& b, const char* what, int i) {
    ++compared;
    if (SameTextShown(a, b, what, i)) return true;
    ++bad;
    return false;
}

// ---- the game's hooks: answers that depend only on the question, so both sides get the same ones

bool ServerOwns(const std::string& id) { return id.rfind("srv", 0) == 0; }
bool Exists(const std::string& id) { return id.rfind("gone", 0) != 0; }
bool Claimable(const std::string& id) { return id.find('c') != std::string::npos; }
bool PositionOf(uint32_t peer, Vec3& at) {
    if (peer % 3 == 0) return false;
    at = Vec3(1.5f * (float)peer, 0.25f * (float)peer, -(float)peer);
    return true;
}
bool ValidRpc(uint32_t, const std::string& name, const std::string& data) { return name != "bad" && data.find("evil") == std::string::npos; }
float Rtt(uint32_t peer) { return peer % 4 == 0 ? -1.0f : 0.01f * (float)peer; }
void Rules(const std::string& name, bool& ownRate, bool& ownSize) {
    ownRate = name.rfind("own", 0) == 0;
    ownSize = name.rfind("big", 0) == 0;
}
bool Covers(const std::string& rpc) { return rpc == "hit/laser"; }

std::string hookText;
const uint8_t* OKAY_C Hook(uint64_t, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len) {
    const std::string q(reinterpret_cast<const char*>(in), n);
    switch (kind) {
    case 1: hookText = ServerOwns(q) ? "1" : "0"; break;
    case 2: {
        Vec3 at;
        hookText = PositionOf((uint32_t)std::stoul(q), at) ? "1 " + Hex32(at.x) + " " + Hex32(at.y) + " " + Hex32(at.z) : "0";
        break;
    }
    case 3: hookText = Exists(q) ? "1" : "0"; break;
    case 4: hookText = Claimable(q) ? "1" : "0"; break;
    case 5: {
        const size_t a = q.find(' '), b = q.find(' ', a + 1);
        const uint32_t peer = (uint32_t)std::stoul(q.substr(0, a));
        const size_t nl = (size_t)std::stoull(q.substr(a + 1, b - a - 1));
        hookText = ValidRpc(peer, q.substr(b + 1, nl), q.substr(b + 1 + nl)) ? "1" : "0";
        break;
    }
    case 6: hookText = Hex32(Rtt((uint32_t)std::stoul(q))); break;
    case 7: {
        bool r = false, s = false;
        Rules(q, r, s);
        hookText = std::string(r ? "1" : "0") + " " + (s ? "1" : "0");
        break;
    }
    case 8: hookText = Covers(q) ? "1" : "0"; break;
    default: hookText.clear();
    }
    *len = hookText.size();
    return CBytes(hookText);
}
void SetHooks(AntiCheat& ac, uint32_t have) {
    if (have & 1) ac.serverOwns = ServerOwns;
    if (have & 2) ac.positionOf = PositionOf;
    if (have & 4) ac.exists = Exists;
    if (have & 8) ac.claimable = Claimable;
    if (have & 16) ac.validateRpc = ValidRpc;
    if (have & 32) ac.rttOf = Rtt;
    if (have & 64) ac.rpcRulesFor = Rules;
    if (have & 128) ac.coversRpc = Covers;
}

// ---- settings texts

std::string FloatText(InputRandom& r) {
    static const char* fixed[] = {"0", "1", "2.5", "12", "0.05", "1e2", "-0", "-1", "inf", "nan", "0x1p3", " 3", "5abc", "", "1e40",
                                  "1e-50", "0.3", "168", "3.40282347e38", "+4", ".5", "5.", "1,5", "0.999999", "1.0000001"};
    if (r.Below(3)) return fixed[r.Below(sizeof fixed / sizeof fixed[0])];
    const std::string whole = std::to_string(r.Below(1000));
    return whole + (r.Below(2) ? "." + std::to_string(r.Below(100000)) : std::string());
}
std::string IntText(InputRandom& r) {
    static const char* fixed[] = {"0", "1", "5", "50", "-1", "-0", "+3", "2147483647", "2147483648", "99999999999", "4x", "", " 7", "007"};
    if (r.Below(3)) return fixed[r.Below(sizeof fixed / sizeof fixed[0])];
    return std::to_string(r.Below(100));
}
std::string BoolText(InputRandom& r) {
    static const char* fixed[] = {"true", "false", "1", "0", "on", "off", "yes", "no", "True", "maybe", ""};
    return fixed[r.Below(11)];
}
std::string TicketKey(InputRandom& r) {
    std::vector<std::uint8_t> k(r.Below(6) == 0 ? 31 + r.Below(3) : 32);
    for (auto& b : k) b = (std::uint8_t)r.Next();
    std::string s = net::SessionTicket::Base64UrlEncode(k);
    const uint32_t odd = r.Below(8);
    if (odd == 0) s += "=";
    if (odd == 1 && !s.empty()) s[s.size() - 1] = 'B';   // unused low bits set (refused unless it was the right letter)
    if (odd == 2) s = DamagedText(r, s, "-_+/=", 5, false);
    return s;
}
const char* kPrefabs[] = {"prefabs/crate.okayprefab", "prefabs\\barrel.okayprefab", "./prefabs/car.okayprefab", "fx/spark", "x"};
std::string LineFor(InputRandom& r, bool good) {
    const uint32_t k = r.Below(46);
    auto num = [&](const char* key) {
        if (!good) return std::string(key) + " " + FloatText(r);
        const std::string whole = std::to_string(r.Below(20));
        return std::string(key) + " " + whole + "." + std::to_string(r.Below(10));
    };
    auto whole = [&](const char* key) { return std::string(key) + " " + (good ? std::to_string(r.Below(8)) : IntText(r)); };
    auto flag = [&](const char* key) { return std::string(key) + " " + (good ? std::string(r.Below(2) ? "true" : "false") : BoolText(r)); };
    switch (k) {
    case 0: return flag("enabled");
    case 1: return "spawn " + std::string(good || r.Below(3) ? kPrefabs[r.Below(5)] : "");
    case 2: return num("maxSyncSpeed");
    case 3: return whole("maxSyncVarsPerSecond");
    case 4: return whole("kickAfterViolations");
    case 5: return flag("ownerOnlySyncVars");
    case 6: return flag("requireEncryption");
    case 7: return "ticketKey " + TicketKey(r);
    case 8: return "ticketAudience " + std::string(r.Below(2) ? "arena-1" : "");
    case 9: return flag("ticketAnyAudience");
    case 10: return num("hitOriginTolerance");
    case 11: return num("hitTolerance");
    case 12: return num("maxHitRange");
    case 13: return num("hitDamage");
    case 14: return flag("hitLineOfSight");
    case 15: return "weapon " + std::string(good || r.Below(3) ? (r.Below(2) ? "rifle" : "laser beam") : "");
    case 16: return flag("hitsNeedMoveCheck");
    case 17: return whole("maxPacketsPerSecond");
    case 18: return "banFile " + std::string(r.Below(2) ? "bans.txt" : "");
    case 19: return "auditLog audit.log";
    case 20: return whole("banAfterKicks");
    case 21: return num("banHours");
    case 22: return flag("banOnRequest");
    case 23: return std::string("detect.enabled ") + (good ? "true" : BoolText(r).c_str());
    case 24: return "detect.maxMessagesPerSecond " + (good ? std::to_string(2 + r.Below(10)) : FloatText(r));
    case 25: return "detect.logAt " + (good ? std::string("0.5") : FloatText(r));
    case 26: return std::string("detect.") + (r.Below(2) ? "kickAt 3" : "nosuch 1");
    case 27: return std::string("enforce.") + PickFrom(r, std::vector<std::string>{"enabled true", "clientCap warn", "banHours 24", "srv.fly ban",
                                                                                    "devMode maybe", "category.memory log", "bad key", "enabled"});
    case 28: return "rulePack " + std::string(good || r.Below(2) ? "rules.okaypack" : "");
    case 29: return "incidentLog incidents.log";
    case 30: return whole("incidentDays");
    case 31: return num("maxRewindRtt");
    case 32: return "clientVar " + std::string(good || r.Below(2) ? (r.Below(2) ? "player." : "chat.") : "");
    case 33: return whole("maxSpawnsPerSecond");
    case 34: return whole("maxLiveSpawnsPerPeer");
    case 35: return num("spawnRadius");
    case 36: return "serverVar " + std::string(good || r.Below(2) ? (r.Below(2) ? "score" : "match.") : "");
    case 37: return whole("maxRpcsPerSecond");
    case 38: return whole("maxRpcBytes");
    case 39: return std::string("maxClockDrift ") + (good ? "0.05" : FloatText(r).c_str());
    case 40: return "# a comment";
    case 41: return "";
    case 42: return good ? "enabled true # on" : "nosuch 3";
    case 43: return good ? "\t maxSyncSpeed\t 4.5 \r" : "maxSyncSpeed";
    case 44: return good ? "detect.maxSpeed 6" : "detect.weapon rifle x";
    default: return good ? "spawn  fx/smoke  " : "=";
    }
}
std::string SettingsText(InputRandom& r, bool good) {
    std::string s;
    const uint32_t lines = r.Below(25);
    for (uint32_t i = 0; i < lines; ++i) {
        std::string l = LineFor(r, good || r.Below(4) != 0);
        if (!good && r.Below(20) == 0) l = DamagedText(r, l, " \t#.\r", 5, true);
        s += l + (r.Below(10) == 0 ? "\r\n" : "\n");
    }
    if (r.Below(4) == 0 && !s.empty()) s.pop_back();
    return s;
}

void Settings(InputRandom& r) {
    int taken = 0;
    for (int i = 0; i < 15000; ++i) {
        const std::string t = SettingsText(r, r.Below(3) == 0);
        AntiCheatSettings s;
        std::string err;
        const bool ok = AntiCheatSettings::Parse(t, s, &err);
        taken += ok;
        Check(ok ? "1" + s.ToText() : "0" + err, Out([&](uint8_t* o, uint64_t n) { return okay_guard_server_parse(CBytes(t), t.size(), o, n); }),
              "settings", i);
    }
    std::printf("settings texts taken: %d of 15000\n", taken);
    for (int k = -1; k < 13; ++k)
        Check(CheatKindName((CheatKind)k), Out([&](uint8_t* o, uint64_t n) { return okay_guard_server_kind_name(k, o, n); }), "kind name", k);
}

// ---- spawn messages

std::string NumText(InputRandom& r) {
    static const char* fixed[] = {"0", "1.5", "-2", "1e3", "-0", "nan", "inf", "", " 4", "1e40", "-1e40", "0x10", "+3", ".", "1e", "7.25e-1",
                                  "00012", "1e-45", "-"};
    if (r.Below(2)) return fixed[r.Below(sizeof fixed / sizeof fixed[0])];
    const std::string whole = std::to_string((int)r.Below(200) - 100);
    return whole + "." + std::to_string(r.Below(1000));
}
std::string SpawnText(InputRandom& r, uint32_t peer) {
    std::string s = r.Below(8) == 0 ? std::string("odd/path") : std::string(kPrefabs[r.Below(5)]);
    s += "|" + NumText(r);
    for (int k = 0; k < 2; ++k) {
        s += "|,| ;x"[r.Below(6)];
        s += NumText(r);
    }
    const uint32_t id = r.Below(8);
    if (id == 1) s += "|sp/" + std::to_string(peer) + "/" + std::to_string(r.Below(6));
    if (id == 2) s += "|sp/" + std::to_string(r.Below(5)) + "/1";
    if (id == 3) s += "|car";
    if (id == 4) s += "|";
    if (id == 5) s += "x|sp/" + std::to_string(peer) + "/9";
    if (id == 6) s += "\nsp/1/1";
    if (r.Below(30) == 0) s = DamagedText(r, s, "|. -\n", 5, true);
    return s;
}
void Spawns(InputRandom& r) {
    for (int i = 0; i < 30000; ++i) {
        const std::string t = SpawnText(r, r.Below(5));
        const SpawnMessage m = ParseSpawnMessage(t);
        Check(m.path + "|" + Hex32(m.pos.x) + " " + Hex32(m.pos.y) + " " + Hex32(m.pos.z) + "|" + m.netId,
              Out([&](uint8_t* o, uint64_t n) { return okay_guard_server_spawn(CBytes(t), t.size(), o, n); }), "spawn message", i);
    }
}

// ---- sessions

const char* kIds[] = {"car", "c1", "box", "srvdoor", "gone1", "cart", "sp/1/1", "sp/2/1", "sp/3/5", "sp/x/1", "sp//1", "sp/4294967296/1",
                      "sp/1", "door", "crate7"};
const char* kKeys[] = {"score", "srv.money", "car.hp", "sp/2/1.hp", "c1/x.y", "player.name", "box.stats.hp", ".x", "match.round",
                       "chat.say", "cart.speed", "sp/1/1/ammo", "gone1.hp", "door/open", "round"};
const char* kRpcs[] = {"fire", "bad", "ownMove", "bigUpload", "jump", "hit/laser", "emote", "", "chat"};

std::string GoodSessionSettings(InputRandom& r) {
    std::string s = r.Below(10) ? "enabled true\n" : "enabled false\n";
    const uint32_t spawns = r.Below(4);
    for (uint32_t i = 0; i < spawns; ++i) s += std::string("spawn ") + kPrefabs[r.Below(5)] + "\n";
    if (r.Below(2)) s += "maxSyncSpeed " + std::to_string(1 + r.Below(15)) + "\n";
    if (r.Below(2)) s += "maxSyncVarsPerSecond " + std::to_string(r.Below(6)) + "\n";
    if (r.Below(2)) s += "maxSpawnsPerSecond " + std::to_string(r.Below(4)) + "\n";
    if (r.Below(2)) s += "maxLiveSpawnsPerPeer " + std::to_string(r.Below(4)) + "\n";
    if (r.Below(2)) s += "spawnRadius " + std::to_string(r.Below(12)) + "\n";
    if (r.Below(3) == 0) s += "ownerOnlySyncVars false\n";
    if (r.Below(2)) s += "serverVar score\nserverVar match.\n";
    if (r.Below(3) == 0) s += "clientVar player.\nclientVar car.\nclientVar sp/\n";
    if (r.Below(2)) s += "maxRpcsPerSecond " + std::to_string(r.Below(5)) + "\n";
    if (r.Below(2)) s += "maxRpcBytes " + std::to_string(r.Below(30)) + "\n";
    if (r.Below(2)) s += "weapon rifle\n";
    if (r.Below(2)) {
        s += "detect.enabled true\n";
        if (r.Below(2)) s += "detect.maxMessagesPerSecond " + std::to_string(2 + r.Below(8)) + "\n";
        if (r.Below(2)) s += "detect.logAt 0.5\ndetect.flagAt 2\ndetect.rateLimitAt 4\ndetect.kickAt 8\n";
        if (r.Below(3) == 0) s += "detect.maxSpeed 3\n";
    }
    return s;
}

std::string XformText(InputRandom& r, const std::string& id, float& x, float& z) {
    const uint32_t k = r.Below(12);
    if (k == 0) return id;   // no '|'
    if (k == 1) return id + "|1 2";
    if (k == 2) return id + "|nan 0 0";
    if (k == 3) return id + "|1e40 0 0";
    if (k == 4) { x += 40.0f; return id + "|" + std::to_string(x) + " 0 " + std::to_string(z); }
    const float dx = RandomRange(r, -1.5f, 1.5f);
    const float dz = RandomRange(r, -1.5f, 1.5f);
    x += dx;
    z += dz;
    char b[96];
    std::snprintf(b, sizeof b, "%s|%.3f %.2f %.3f", id.c_str(), x, 0.5f, z);
    return b;
}
std::string RpcData(InputRandom& r) {
    const uint32_t n = r.Below(40);
    std::string s(n, 'a');
    if (r.Below(6) == 0) s += "evil";
    return s;
}

void Sessions(InputRandom& r) {
    int ops = 0, refused = 0, lines = 0, responses = 0;
    const uint64_t h = okay_guard_server_new();
    for (int session = 0; session < 500; ++session) {
        AntiCheat ac;
        std::string log, rlog;
        Log::sink = [&log](Log::Level, const std::string& m) { log += "W " + m + "\n"; };
        ac.onCheat = [&log](const CheatReport& c) { log += "C " + std::to_string(c.peer) + " " + std::to_string((int)c.kind) + " " + c.detail + "\n"; };
        ac.onForgetPeer = [&log](uint32_t p) { log += "F " + std::to_string(p) + "\n"; };
        ac.onParkPeer = [&log](uint32_t p, const std::string& id) { log += "P " + std::to_string(p) + (id.empty() ? "" : " " + id) + "\n"; };
        ac.onRestorePeer = [&log](uint32_t p, const std::string& id) { log += "S " + std::to_string(p) + (id.empty() ? "" : " " + id) + "\n"; };
        ac.onDetectResponse = [&rlog](const DetectResponse& x) {
            rlog += "R " + std::to_string(x.peer) + " " + std::to_string((int)x.action) + " " + Hex32(x.risk) + " " + Hex64(x.t) + "\n";
        };
        const uint32_t have = r.Below(4) == 0 ? 255 : r.Below(256);
        SetHooks(ac, have);
        okay_guard_server_reset(h);
        okay_guard_server_hooks(h, have, Hook, 0);
        const std::string st = GoodSessionSettings(r);
        std::string err;
        if (!AntiCheatSettings::Parse(st, ac.settings, &err) || !okay_guard_server_settings(h, CBytes(st), st.size())) {
            std::printf("  a session's settings did not parse: %s\n", err.c_str());
            ++bad;
            continue;
        }
        Check(ac.settings.ToText(), Out([&](uint8_t* o, uint64_t n) { return okay_guard_server_text(h, o, n); }), "session settings", session);
        float px[8] = {0}, pz[8] = {0};
        const int count = 100 + (int)r.Below(500);
        for (int k = 0; k < count; ++k, ++ops) {
            const uint32_t peer = r.Below(10) == 0 ? 0 : 1 + r.Below(5);
            const uint32_t what = r.Below(100);
            bool x = true, y = true;
            if (what < 12) {
                const std::string d = SpawnText(r, peer);
                x = ac.ValidateMessage(peer, "__spawn", d);
                y = okay_guard_server_validate(h, peer, CBytes(std::string("__spawn")), 7, CBytes(d), d.size());
            } else if (what < 17) {
                const std::string d = kIds[r.Below(15)];
                x = ac.ValidateMessage(peer, "__despawn", d);
                y = okay_guard_server_validate(h, peer, CBytes(std::string("__despawn")), 9, CBytes(d), d.size());
            } else if (what < 42) {
                const uint32_t which = r.Below(15);
                const std::string d = XformText(r, kIds[which], px[which % 8], pz[which % 8]);
                x = ac.ValidateMessage(peer, "__xform", d);
                y = okay_guard_server_validate(h, peer, CBytes(std::string("__xform")), 7, CBytes(d), d.size());
            } else if (what < 55) {
                const std::string key = kKeys[r.Below(15)];
                x = ac.ValidateSyncVar(peer, key);
                y = okay_guard_server_sync_var(h, peer, CBytes(key), key.size());
            } else if (what < 70) {
                const std::string ch = std::string("__rpc/") + kRpcs[r.Below(9)];
                const std::string d = RpcData(r);
                x = ac.ValidateMessage(peer, ch, d);
                y = okay_guard_server_validate(h, peer, CBytes(ch), ch.size(), CBytes(d), d.size());
            } else if (what < 78) {
                std::string d;
                if (r.Below(3) == 0) {
                    d = "@" + std::to_string(r.Below(4));
                    if (r.Below(5)) d += "|";
                }
                d += kRpcs[r.Below(9)];
                if (r.Below(6)) d += "\n" + RpcData(r);
                const std::string ch = r.Below(10) ? "__ev" : "chat";
                x = ac.ValidateMessage(peer, ch, d);
                y = okay_guard_server_validate(h, peer, CBytes(ch), ch.size(), CBytes(d), d.size());
            } else if (what < 81) {
                std::string name = kRpcs[r.Below(9)];
                if (r.Below(3) == 0) name += std::to_string(r.Below(100));
                x = ac.CountRpc(peer, name);
                y = okay_guard_server_count_rpc(h, peer, CBytes(name), name.size());
            } else if (what < 90) {
                const uint32_t big = r.Below(30);
                const float dt = big == 0 ? 61.0f : big == 1 ? 1.2f : RandomRange(r, 0.0f, 0.4f);
                ac.Tick(dt);
                okay_guard_server_tick(h, dt);
            } else if (what < 92) {
                ac.ForgetPeer(peer);
                okay_guard_server_forget(h, peer);
            } else if (what < 94) {
                const std::string id = r.Below(4) ? "acct" + std::to_string(r.Below(3)) : std::string();
                ac.ParkPeer(peer, id);
                okay_guard_server_park(h, peer, CBytes(id), id.size());
            } else if (what < 96) {
                const std::string id = r.Below(4) ? "acct" + std::to_string(r.Below(3)) : std::string();
                ac.RestorePeer(peer, id);
                okay_guard_server_restore(h, peer, CBytes(id), id.size());
            } else if (what < 97) {
                const int kind = (int)r.Below(12);
                const std::string d = r.Below(2) ? "clock" : "";
                x = ac.Report(peer, (CheatKind)kind, d);
                y = okay_guard_server_report(h, peer, kind, CBytes(d), d.size());
            } else if (what < 98) {
                const std::string id = kIds[r.Below(15)];
                if (r.Below(2)) { ac.AllowTeleport(id); okay_guard_server_allow_teleport(h, CBytes(id), id.size()); }
                else { ac.SetOwner(id, peer); okay_guard_server_set_owner(h, CBytes(id), id.size(), peer); }
            } else if (what < 99) {
                const std::string w = PickFrom(r, std::vector<std::string>{"rifle", "laser", "bow", ""});
                const std::string key = kKeys[r.Below(15)];
                Check(std::string(ac.KnownWeapon(w) ? "1" : "0") + (ac.IsServerVar(key) ? "1" : "0"),
                      std::string(okay_guard_server_known_weapon(h, CBytes(w), w.size()) ? "1" : "0") +
                          (okay_guard_server_server_var(h, CBytes(key), key.size()) ? "1" : "0"), "weapon and server var", ops);
            } else {
                ac.Reset();
                okay_guard_server_reset(h);
            }
            refused += !x;
            Check(x ? "1" : "0", y ? "1" : "0", "answer", ops);
            if (k % 25 == 24 || k + 1 == count) {
                lines += (int)std::count(log.begin(), log.end(), '\n');
                responses += (int)std::count(rlog.begin(), rlog.end(), '\n');
                Check(log, Out([&](uint8_t* o, uint64_t n) { return okay_guard_server_log(h, o, n); }), "log", ops);
                Check(rlog, Out([&](uint8_t* o, uint64_t n) { return okay_guard_server_responses(h, o, n); }), "responses", ops);
                log.clear();
                rlog.clear();
                std::string a = std::to_string(ac.TotalReports()) + " " + std::to_string(ac.UnclaimedWrites()) + " " +
                                std::to_string(ac.TrackedObjects()) + " " + Hex64(ac.Clock());
                for (uint32_t p = 0; p <= 6; ++p) {
                    a += " " + std::to_string(ac.Violations(p)) + ":" + Hex32(ac.detector.Risk(p)) + ":" + std::to_string((int)ac.detector.Action(p));
                }
                for (const char* id : kIds) a += " " + std::to_string(ac.OwnerOf(id));
                std::string b = Out([&](uint8_t* o, uint64_t n) { return okay_guard_server_state(h, o, n); });
                for (uint32_t p = 0; p <= 6; ++p) {
                    b += " " + std::to_string(okay_guard_server_violations(h, p)) + ":";
                    const std::string rk = Out([&](uint8_t* o, uint64_t n) { return okay_guard_server_risk(h, p, o, n); });
                    b += rk.substr(0, 8) + ":" + rk.substr(9);
                }
                for (const char* id : kIds) b += " " + std::to_string(okay_guard_server_owner_of(h, CBytes(std::string(id)), std::strlen(id)));
                Check(a, b, "state", ops);
            }
        }
    }
    Log::sink = nullptr;
    okay_guard_server_free(h);
    std::printf("sessions: %d operations, %d refused, %d log lines, %d detector responses\n", ops, refused, lines, responses);
}

// Edges the random sessions seldom reach: moves close to the travel budget, more than 64 RPC names in a second, the
// per-minute window ending exactly at 60 s.
void Edges(InputRandom& r) {
    const uint64_t h = okay_guard_server_new();
    okay_guard_server_hooks(h, 0, Hook, 0);
    int n = 0;
    for (int session = 0; session < 200; ++session) {
        AntiCheat ac;
        std::string log;
        Log::sink = [&log](Log::Level, const std::string& m) { log += "W " + m + "\n"; };
        ac.onCheat = [&log](const CheatReport& c) { log += "C " + std::to_string(c.peer) + " " + std::to_string((int)c.kind) + " " + c.detail + "\n"; };
        okay_guard_server_reset(h);
        const uint32_t speed = 1 + r.Below(12);
        const std::string st = "enabled true\nmaxSyncSpeed " + std::to_string(speed) + "\nmaxRpcsPerSecond " + std::to_string(1 + r.Below(2)) + "\n";
        AntiCheatSettings::Parse(st, ac.settings, nullptr);
        okay_guard_server_settings(h, CBytes(st), st.size());
        // a burst of more than 64 RPC names inside one second (past 64 they share one count)
        for (int k = 0; k < 90; ++k, ++n) {
            const std::string name = "burst" + std::to_string(k < 80 ? k : 60 + k % 10);
            const bool a = ac.CountRpc(3, name);
            const bool b = okay_guard_server_count_rpc(h, 3, CBytes(name), name.size());
            Check(a ? "1" : "0", b ? "1" : "0", "rpc burst", n);
        }
        // the per-minute window in steps of exactly 0.5 s (it ends when the timer reaches 60 s exactly)
        for (int k = 0; k < 300; ++k, ++n) {
            ac.Tick(0.5f);
            okay_guard_server_tick(h, 0.5f);
            if (k % 7 == 0) {
                for (int c = 0; c < 3; ++c) {
                    ac.CountRpc(4, "flood");
                    okay_guard_server_count_rpc(h, 4, CBytes(std::string("flood")), 5);
                }
            }
            Check(std::to_string(ac.Violations(4)), std::to_string(okay_guard_server_violations(h, 4)), "minute window", n);
        }
        float x = 0.0f;
        for (int k = 0; k < 150; ++k, ++n) {
            const uint32_t what = r.Below(4);
            bool a = true, b = true;
            if (what == 0) {
                const float dt = r.Below(3) == 0 ? 0.5f : RandomRange(r, 0.0f, 0.6f);
                ac.Tick(dt);
                okay_guard_server_tick(h, dt);
            } else if (what == 1) {
                // a step of 0.9 .. 1.1 times what 1.25 x speed covers in a short gap
                const float gap = RandomRange(r, 0.05f, 0.3f);
                x += (float)speed * 1.25f * gap * RandomRange(r, 0.9f, 1.1f);
                char d[64];
                std::snprintf(d, sizeof d, "sp/1/1|%.6f 0 0", x);
                a = ac.ValidateMessage(1, "__xform", d);
                b = okay_guard_server_validate(h, 1, CBytes(std::string("__xform")), 7, CBytes(std::string(d)), std::strlen(d));
            } else {
                const std::string name = "n" + std::to_string(r.Below(80));
                a = ac.CountRpc(2, name);
                b = okay_guard_server_count_rpc(h, 2, CBytes(name), name.size());
            }
            Check(a ? "1" : "0", b ? "1" : "0", "edge answer", n);
            Check(std::to_string(ac.Violations(1)) + " " + std::to_string(ac.Violations(2)),
                  std::to_string(okay_guard_server_violations(h, 1)) + " " + std::to_string(okay_guard_server_violations(h, 2)), "edge violations", n);
        }
        Check(log, Out([&](uint8_t* o, uint64_t m) { return okay_guard_server_log(h, o, m); }), "edge log", session);
    }
    Log::sink = nullptr;
    okay_guard_server_free(h);
}

void Timing(InputRandom& r) {
    const std::string st = "enabled true\nspawn prefabs/crate.okayprefab\nmaxSyncSpeed 8\nmaxRpcsPerSecond 1000\nmaxSyncVarsPerSecond 1000\n";
    AntiCheat ac;
    SetHooks(ac, 255);
    AntiCheatSettings::Parse(st, ac.settings, nullptr);
    const uint64_t h = okay_guard_server_new();
    okay_guard_server_hooks(h, 255, Hook, 0);
    okay_guard_server_settings(h, CBytes(st), st.size());
    std::vector<std::string> xf;
    float x = 0, z = 0;
    for (int i = 0; i < 4000; ++i) xf.push_back(XformText(r, "sp/1/1", x, z));
    size_t sink = 0;
    const std::string ch = "__xform";
    const double c = BestSeconds([&] { for (const auto& d : xf) sink += ac.ValidateMessage(1, ch, d); ac.Tick(1.0f); });
    const double o = BestSeconds([&] {
        for (const auto& d : xf) sink += okay_guard_server_validate(h, 1, CBytes(ch), ch.size(), CBytes(d), d.size());
        okay_guard_server_tick(h, 1.0f);
    });
    TimingLine("transform", c, o, 4000, "call");
    std::vector<std::string> texts;
    for (int i = 0; i < 300; ++i) texts.push_back(SettingsText(r, true));
    const double c2 = BestSeconds([&] { for (const auto& t : texts) { AntiCheatSettings s; sink += AntiCheatSettings::Parse(t, s, nullptr); } });
    const double o2 = BestSeconds([&] {
        for (const auto& t : texts) sink += Out([&](uint8_t* b, uint64_t n) { return okay_guard_server_parse(CBytes(t), t.size(), b, n); }).size();
    });
    TimingLine("settings text", c2, o2, 300, "text");
    okay_guard_server_free(h);
    if (sink == 1) std::fprintf(stderr, "-\n");
}

} // namespace

int main() {
    okay::Log::console = false;
    InputRandom r(0x5e4e4ull);
    Settings(r);
    ReportCount("settings", compared, bad);
    compared = bad = 0;
    Spawns(r);
    ReportCount("spawn messages", compared, bad);
    compared = bad = 0;
    Sessions(r);
    ReportCount("sessions", compared, bad);
    compared = bad = 0;
    Edges(r);
    ReportCount("edges", compared, bad);
    if (TimingWanted()) Timing(r);
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
