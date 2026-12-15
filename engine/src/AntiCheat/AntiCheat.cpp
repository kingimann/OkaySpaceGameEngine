#include "okay/AntiCheat/AntiCheat.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Net/SessionTicket.hpp"
#include "okay/AntiCheat/AntiBot.hpp"       // AntiBotConfig::ParseLine (bot.* keys)
#include "okay/AntiCheat/Enforcement.hpp"   // EnforcementConfig::ParseLine (enforce.* keys)
#include "okay/Core/NumberParse.hpp"         // numbers read the same on every platform (not the C runtime's strtof)
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <fstream>
#include <sstream>

namespace okay {

const char* CheatKindName(CheatKind k) {
    switch (k) {
        case CheatKind::ForgedTransform: return "forged transform";
        case CheatKind::ForgedDespawn:   return "forged despawn";
        case CheatKind::ForgedSpawnId:   return "forged spawn id";
        case CheatKind::SpawnNotAllowed: return "spawn not allowed";
        case CheatKind::ForgedSyncVar:   return "forged sync var";
        case CheatKind::SyncVarFlood:    return "sync var flood";
        case CheatKind::SpeedHack:       return "speed hack";
        case CheatKind::RpcRejected:     return "rpc rejected";
        case CheatKind::RpcFlood:        return "rpc flood";
        case CheatKind::ClockDrift:      return "clock drift";
        case CheatKind::HitRejected:     return "hit rejected";
        case CheatKind::UnclaimedObject: return "unclaimed object";
    }
    return "cheat";
}

namespace {
std::string Trim(const std::string& s) {
    const std::size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
bool ParseBool(const std::string& v, bool& out) {
    if (v == "true" || v == "1" || v == "on" || v == "yes") { out = true; return true; }
    if (v == "false" || v == "0" || v == "off" || v == "no") { out = false; return true; }
    return false;
}
bool ParseFloat(const std::string& v, float& out) {   // the whole value: "5abc" is not 5 (strtof's rules, our own reader)
    if (v.empty()) return false;
    float f = 0.0f;
    if (numparse::ReadFloat(v, f) != v.size() || !std::isfinite(f) || f < 0.0f) return false;
    out = f; return true;
}
bool ParseInt(const std::string& v, int& out) {
    int i = 0; auto r = std::from_chars(v.data(), v.data() + v.size(), i);
    if (r.ec != std::errc() || r.ptr != v.data() + v.size() || i < 0) return false;
    out = i; return true;
}
// "a\\b" and "a/b" name the same prefab.
std::string NormPath(std::string p) {
    std::replace(p.begin(), p.end(), '\\', '/');
    while (p.rfind("./", 0) == 0) p.erase(0, 2);
    return p;
}
// A SpawnOwned id "sp/<peer>/<n>": the peer that minted it (-1 if not that form).
long long SpawnIdPeer(const std::string& id) {
    if (id.rfind("sp/", 0) != 0) return -1;
    const std::size_t slash = id.find('/', 3);
    if (slash == std::string::npos) return -1;
    unsigned long long p = 0;
    auto r = std::from_chars(id.data() + 3, id.data() + slash, p);
    if (r.ec != std::errc() || r.ptr != id.data() + slash || p > 0xFFFFFFFFull) return -1;
    return (long long)p;
}
} // namespace

SpawnMessage ParseSpawnMessage(const std::string& data) {
    // Kept byte-for-byte with what Deliver always did: path up to the first '|',
    // three numbers with any one-char separators, then an optional "|<netId>"
    // read to the end of the line. Read as libstdc++'s stream reads it, by our own
    // reader (numparse::StreamReader), so every platform reads the same message.
    SpawnMessage m;
    numparse::StreamReader ss(data);
    char sep = 0;
    ss.Line(m.path, '|');
    ss.Float(m.pos.x); ss.Char(sep); ss.Float(m.pos.y); ss.Char(sep); ss.Float(m.pos.z);
    char bar = 0;
    if (ss.Get(bar) && bar == '|') ss.Line(m.netId);
    return m;
}

bool AntiCheatSettings::Parse(const std::string& text, AntiCheatSettings& out, std::string* error) {
    AntiCheatSettings s;
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;
    auto fail = [&](const std::string& m) { if (error) *error = "line " + std::to_string(lineNo) + ": " + m; return false; };
    while (std::getline(in, line)) {
        ++lineNo;
        if (const std::size_t h = line.find('#'); h != std::string::npos) line.erase(h);
        line = Trim(line);
        if (line.empty()) continue;
        const std::size_t sp = line.find_first_of(" \t");
        const std::string key = line.substr(0, sp), val = sp == std::string::npos ? std::string() : Trim(line.substr(sp));
        if (key == "enabled") { if (!ParseBool(val, s.enabled)) return fail("enabled needs true or false"); }
        else if (key == "spawn") { if (val.empty()) return fail("spawn needs a prefab path"); s.spawnAllowlist.push_back(NormPath(val)); }
        else if (key == "maxSyncSpeed") { if (!ParseFloat(val, s.maxSyncSpeed)) return fail("maxSyncSpeed needs a number >= 0"); }
        else if (key == "maxSyncVarsPerSecond") { if (!ParseInt(val, s.maxSyncVarsPerSecond)) return fail("maxSyncVarsPerSecond needs a whole number >= 0"); }
        else if (key == "kickAfterViolations") { if (!ParseInt(val, s.kickAfterViolations)) return fail("kickAfterViolations needs a whole number >= 0"); }
        else if (key == "ownerOnlySyncVars") { if (!ParseBool(val, s.ownerOnlySyncVars)) return fail("ownerOnlySyncVars needs true or false"); }
        else if (key == "requireEncryption") { if (!ParseBool(val, s.requireEncryption)) return fail("requireEncryption needs true or false"); }
        else if (key == "ticketKey") {
            std::vector<std::uint8_t> k;
            if (!net::SessionTicket::Base64UrlDecode(val, k) || k.size() != net::SessionTicket::kPublicKeyBytes)
                return fail("ticketKey needs a 32-byte ed25519 public key in base64url");
            s.ticketKey = val;
        }
        else if (key == "ticketAudience") { s.ticketAudience = val; }
        else if (key == "ticketAnyAudience") { if (!ParseBool(val, s.ticketAnyAudience)) return fail("ticketAnyAudience needs true or false"); }
        else if (key == "hitOriginTolerance") { if (!ParseFloat(val, s.hitOriginTolerance)) return fail("hitOriginTolerance needs a number >= 0"); }
        else if (key == "hitTolerance") { if (!ParseFloat(val, s.hitTolerance)) return fail("hitTolerance needs a number >= 0"); }
        else if (key == "maxHitRange") { if (!ParseFloat(val, s.maxHitRange)) return fail("maxHitRange needs a number >= 0"); }
        else if (key == "hitDamage") { if (!ParseFloat(val, s.hitDamage)) return fail("hitDamage needs a number >= 0"); }
        else if (key == "hitLineOfSight") { if (!ParseBool(val, s.hitLineOfSight)) return fail("hitLineOfSight needs true or false"); }
        else if (key == "weapon") { if (val.empty()) return fail("weapon needs a name"); s.weapons.push_back(val); }
        else if (key == "hitsNeedMoveCheck") { if (!ParseBool(val, s.hitsNeedMoveCheck)) return fail("hitsNeedMoveCheck needs true or false"); }
        else if (key == "maxPacketsPerSecond") { if (!ParseInt(val, s.maxPacketsPerSecond)) return fail("maxPacketsPerSecond needs a whole number >= 0 (0 = unlimited)"); }
        else if (key == "banFile") { s.banFile = val; }
        else if (key == "auditLog") { s.auditLog = val; }
        else if (key == "banAfterKicks") { if (!ParseInt(val, s.banAfterKicks)) return fail("banAfterKicks needs a whole number >= 0"); }
        else if (key == "banHours") { if (!ParseFloat(val, s.banHours)) return fail("banHours needs a number of hours >= 0 (0 = until removed)"); }
        else if (key == "banOnRequest") { if (!ParseBool(val, s.banOnRequest)) return fail("banOnRequest needs true or false"); }
        else if (key.rfind("detect.", 0) == 0) {
            std::string e;
            if (!s.detect.ParseLine(key.substr(7), val, &e)) return fail(e);
        }
        else if (key.rfind("enforce.", 0) == 0) {
            okayac::EnforcementConfig check;
            std::string e;
            if (!check.ParseLine(key.substr(8), val, &e)) return fail(e);
            s.enforceLines.push_back(key.substr(8) + " " + val);
        }
        else if (key.rfind("bot.", 0) == 0) {
            okayac::AntiBotConfig check;
            std::string e;
            if (!check.ParseLine(key.substr(4), val, &e)) return fail(e);
            s.botLines.push_back(key.substr(4) + " " + val);
        }
        else if (key == "rulePack") { if (val.empty()) return fail("rulePack needs a file"); s.rulePack = val; }
        else if (key == "incidentLog") { s.incidentLog = val; }
        else if (key == "incidentDays") { if (!ParseInt(val, s.incidentDays)) return fail("incidentDays needs a whole number of days >= 0"); }
        else if (key == "maxRewindRtt") { if (!ParseFloat(val, s.maxRewindRtt)) return fail("maxRewindRtt needs seconds >= 0"); }
        else if (key == "clientVar") { if (val.empty()) return fail("clientVar needs a key prefix"); s.clientVars.push_back(val); }
        else if (key == "maxSpawnsPerSecond") { if (!ParseInt(val, s.maxSpawnsPerSecond)) return fail("maxSpawnsPerSecond needs a whole number >= 0"); }
        else if (key == "maxLiveSpawnsPerPeer") { if (!ParseInt(val, s.maxLiveSpawnsPerPeer)) return fail("maxLiveSpawnsPerPeer needs a whole number >= 0"); }
        else if (key == "spawnRadius") { if (!ParseFloat(val, s.spawnRadius)) return fail("spawnRadius needs a number >= 0"); }
        else if (key == "serverVar") { if (val.empty()) return fail("serverVar needs a key prefix"); s.serverVars.push_back(val); }
        else if (key == "maxRpcsPerSecond") { if (!ParseInt(val, s.maxRpcsPerSecond)) return fail("maxRpcsPerSecond needs a whole number >= 0"); }
        else if (key == "maxRpcBytes") { if (!ParseInt(val, s.maxRpcBytes)) return fail("maxRpcBytes needs a whole number >= 0"); }
        else if (key == "maxClockDrift") {
            if (!ParseFloat(val, s.maxClockDrift) || s.maxClockDrift > 1.0f) return fail("maxClockDrift needs a fraction from 0 to 1 (0.05 = 5%)");
        }
        else return fail("unknown setting '" + key + "'");
    }
    out = std::move(s);
    return true;
}

bool AntiCheatSettings::LoadFile(const std::string& path, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (error) *error = "can't open " + path; return false; }
    std::stringstream ss; ss << f.rdbuf();
    return Parse(ss.str(), *this, error);
}

std::string AntiCheatSettings::ToText() const {
    std::ostringstream o;
    o << "# OkaySpace anti-cheat settings (.okayac)\n";
    o << "enabled " << (enabled ? "true" : "false") << "\n";
    for (const auto& p : spawnAllowlist) o << "spawn " << p << "\n";
    o << "maxSyncSpeed " << maxSyncSpeed << "\n";
    o << "maxSyncVarsPerSecond " << maxSyncVarsPerSecond << "\n";
    o << "kickAfterViolations " << kickAfterViolations << "\n";
    o << "ownerOnlySyncVars " << (ownerOnlySyncVars ? "true" : "false") << "\n";
    for (const auto& v : serverVars) o << "serverVar " << v << "\n";
    for (const auto& v : clientVars) o << "clientVar " << v << "\n";
    {
        const AntiCheatSettings d;   // the spawn limits, when they aren't the default
        if (maxSpawnsPerSecond != d.maxSpawnsPerSecond) o << "maxSpawnsPerSecond " << maxSpawnsPerSecond << "\n";
        if (maxLiveSpawnsPerPeer != d.maxLiveSpawnsPerPeer) o << "maxLiveSpawnsPerPeer " << maxLiveSpawnsPerPeer << "\n";
        if (spawnRadius != d.spawnRadius) o << "spawnRadius " << spawnRadius << "\n";
    }
    if (requireEncryption) o << "requireEncryption true\n";
    if (!ticketKey.empty()) o << "ticketKey " << ticketKey << "\n";
    if (!ticketAudience.empty()) o << "ticketAudience " << ticketAudience << "\n";
    if (ticketAnyAudience) o << "ticketAnyAudience true\n";
    o << "maxRpcsPerSecond " << maxRpcsPerSecond << "\n";
    o << "maxRpcBytes " << maxRpcBytes << "\n";
    if (maxClockDrift > 0.0f) o << "maxClockDrift " << maxClockDrift << "\n";
    {   // bans and the audit log, when they aren't the default
        const AntiCheatSettings bd;
        if (maxPacketsPerSecond != bd.maxPacketsPerSecond) o << "maxPacketsPerSecond " << maxPacketsPerSecond << "\n";
        if (!banFile.empty()) o << "banFile " << banFile << "\n";
        if (!auditLog.empty()) o << "auditLog " << auditLog << "\n";
        if (banAfterKicks != bd.banAfterKicks) o << "banAfterKicks " << banAfterKicks << "\n";
        if (banHours != bd.banHours) o << "banHours " << banHours << "\n";
        if (banOnRequest != bd.banOnRequest) o << "banOnRequest " << (banOnRequest ? "true" : "false") << "\n";
        for (const auto& l : enforceLines) o << "enforce." << l << "\n";
        for (const auto& l : botLines) o << "bot." << l << "\n";
        if (!rulePack.empty()) o << "rulePack " << rulePack << "\n";
        if (!incidentLog.empty()) o << "incidentLog " << incidentLog << "\n";
        if (incidentDays != bd.incidentDays) o << "incidentDays " << incidentDays << "\n";
    }
    const AntiCheatSettings d;   // the hit-claim tuning, when it isn't the default
    if (hitOriginTolerance != d.hitOriginTolerance) o << "hitOriginTolerance " << hitOriginTolerance << "\n";
    if (hitTolerance != d.hitTolerance) o << "hitTolerance " << hitTolerance << "\n";
    if (maxHitRange != d.maxHitRange) o << "maxHitRange " << maxHitRange << "\n";
    if (hitDamage != d.hitDamage) o << "hitDamage " << hitDamage << "\n";
    if (hitLineOfSight != d.hitLineOfSight) o << "hitLineOfSight " << (hitLineOfSight ? "true" : "false") << "\n";
    for (const auto& w : weapons) o << "weapon " << w << "\n";
    if (hitsNeedMoveCheck != d.hitsNeedMoveCheck) o << "hitsNeedMoveCheck " << (hitsNeedMoveCheck ? "true" : "false") << "\n";
    if (maxRewindRtt != d.maxRewindRtt) o << "maxRewindRtt " << maxRewindRtt << "\n";
    o << detect.ToText();
    return o.str();
}

std::uint32_t AntiCheat::OwnerOf(const std::string& netId) const {
    auto it = m_owner.find(netId);
    return it != m_owner.end() ? it->second : 0;
}

int AntiCheat::Violations(std::uint32_t peer) const {
    auto it = m_peers.find(peer);
    return it != m_peers.end() ? it->second.violations : 0;
}

void AntiCheat::ApplyDetectSettings() {
    detector.settings = settings.detect;
    if (detector.settings.maxSpeed <= 0.0f && settings.maxSyncSpeed > 0.0f) detector.settings.maxSpeed = settings.maxSyncSpeed;
    m_detectApplied = true;
    detector.onResponse = [this](const DetectResponse& r) { if (onDetectAudit) onDetectAudit(r); if (onDetectResponse) onDetectResponse(r); };
}
void AntiCheat::EnsureDetect() { if (!m_detectApplied) ApplyDetectSettings(); }

void AntiCheat::Tick(float dt) {
    m_clock += dt;
    if (DetectOn()) { EnsureDetect(); detector.Advance(m_clock); }
    for (auto& [id, p] : m_peers) {
        if ((p.syncVarTimer += dt) >= 1.0f) { p.syncVarTimer = 0.0f; p.syncVars = 0; p.spawns = 0; p.rpcCalls.clear(); }
        if ((p.violationTimer += dt) >= 60.0f) { p.violationTimer = 0.0f; p.violations = 0; }
    }
}

void AntiCheat::ForgetPeer(std::uint32_t peer) {
    m_peers.erase(peer);
    detector.ForgetPeer(peer);
    if (onForgetPeer) onForgetPeer(peer);
    for (auto it = m_owner.begin(); it != m_owner.end();)
        it = it->second == peer ? m_owner.erase(it) : std::next(it);
    for (auto it = m_track.begin(); it != m_track.end();)
        it = it->second.peer == peer ? m_track.erase(it) : std::next(it);
}

void AntiCheat::ParkPeer(std::uint32_t peer, const std::string& ident) {
    if (!settings.enabled || ident.empty()) return;
    for (auto it = m_parked.begin(); it != m_parked.end();)
        it = m_clock - it->second.at > kParkSeconds ? m_parked.erase(it) : std::next(it);
    const float risk = DetectOn() ? detector.Risk(peer) : 0.0f;
    if (auto p = m_peers.find(peer); (p != m_peers.end() && p->second.violations > 0) || risk > 0.0f) {
        Parked k;
        k.at = m_clock; k.risk = risk;
        if (p != m_peers.end()) { k.violations = p->second.violations; k.violationTimer = p->second.violationTimer; }
        m_parked[ident] = k;
    }
    if (onParkPeer) onParkPeer(peer, ident);
}

void AntiCheat::RestorePeer(std::uint32_t peer, const std::string& ident) {
    if (!settings.enabled) return;
    if (DetectOn()) { EnsureDetect(); detector.NoteJoin(peer, m_clock); }
    if (ident.empty()) return;
    if (auto it = m_parked.find(ident); it != m_parked.end()) {
        if (m_clock - it->second.at <= kParkSeconds) {
            PeerInfo& p = m_peers[peer];
            p.violations = it->second.violations;
            p.violationTimer = it->second.violationTimer;
            if (DetectOn()) detector.SeedRisk(peer, it->second.risk, m_clock);
        }
        m_parked.erase(it);
    }
    if (onRestorePeer) onRestorePeer(peer, ident);
}

void AntiCheat::Reset() {
    m_peers.clear(); m_owner.clear(); m_track.clear(); m_parked.clear();
    m_unclaimedLogged.clear();
    detector.Reset(); m_detectApplied = false;
    m_total = 0; m_unclaimed = 0; m_clock = 0.0;
}

bool AntiCheat::UnownedUnclaimable(const std::string& netId) const {
    if (serverOwns && serverOwns(netId)) return false;          // the server drives it
    if (SpawnIdPeer(netId) >= 0) return false;                  // a player's spawn
    if (m_owner.count(netId)) return false;                     // someone already owns it
    if (!exists || !exists(netId)) return false;                // not in the world
    if (claimable && claimable(netId)) return false;            // a player may take it
    return true;
}

bool AntiCheat::NoteUnclaimed(std::uint32_t peer, const std::string& netId) {
    ++m_total;
    ++m_unclaimed;
    if (m_unclaimedLogged.insert(netId).second)
        OKAY_WARN("anti-cheat: \"", netId, "\" is a scene object nobody owns, so players can't move it or write its variables. "
                  "Turn on \"Players can claim it\" (clientClaimable) on its Network Sync if they should. "
                  "Refused from peer ", peer, "; not counted toward a kick.");
    if (onCheat) onCheat(CheatReport{peer, CheatKind::UnclaimedObject, netId});
    return false;
}

bool AntiCheat::Refuse(std::uint32_t peer, CheatKind k, const std::string& detail) {
    const int n = ++m_peers[peer].violations;
    ++m_total;
    // A flood of refusals mustn't flood the log: a few per peer per minute.
    if (n <= kLoggedPerMinute)
        OKAY_WARN("anti-cheat: refused ", CheatKindName(k), " from peer ", peer, detail.empty() ? "" : (" (" + detail + ")"));
    else if (n == kLoggedPerMinute + 1)
        OKAY_WARN("anti-cheat: more refusals from peer ", peer, " this minute (counted, not logged)");
    if (DetectOn() && k != CheatKind::HitRejected) {   // (hit claims reach the detector as shots)
        EnsureDetect();
        const bool forgery = k == CheatKind::ForgedTransform || k == CheatKind::ForgedDespawn || k == CheatKind::ForgedSpawnId || k == CheatKind::ForgedSyncVar;
        detector.OnViolation(peer, CheatKindName(k), detail, m_clock, forgery ? 2.0f : 1.0f);
    }
    if (onCheat) onCheat(CheatReport{peer, k, detail});
    return false;
}

bool AntiCheat::MayDrive(std::uint32_t peer, const std::string& netId, bool claim) {
    if (serverOwns && serverOwns(netId)) return false;           // the server drives it
    const long long minted = SpawnIdPeer(netId);
    if (minted >= 0) return (std::uint32_t)minted == peer;      // SpawnOwned: the id names its owner
    auto it = m_owner.find(netId);
    if (it != m_owner.end()) return it->second == peer;
    // An object nobody owns is the server's, unless it's marked claimable: then
    // the first peer to drive it (it must exist here: an id the server doesn't
    // have can't be claimed ahead of time) owns it.
    if (claim && (!exists || exists(netId)) && claimable && claimable(netId)) { m_owner[netId] = peer; return true; }
    return false;
}

bool AntiCheat::SpawnAllowed(const std::string& path) const {
    const std::string p = NormPath(path);
    for (const auto& a : settings.spawnAllowlist) if (a == p) return true;
    return false;
}

void AntiCheat::DetectFeedMove(std::uint32_t peer, const std::string& data) {
    const std::size_t bar = data.find('|');
    if (bar == std::string::npos) return;
    numparse::StreamReader ss(std::string_view(data).substr(bar + 1));
    Vec3 p; ss.Float(p.x); ss.Float(p.y); ss.Float(p.z);
    if (ss.failed) { detector.OnMalformed(peer, "xform: unreadable position", m_clock); return; }
    detector.OnMove(peer, data.substr(0, bar), p, m_clock);
}

bool AntiCheat::ValidateMessage(std::uint32_t peer, const std::string& channel, const std::string& data) {
    if (!settings.enabled || peer == 0) return true;   // off, or the host itself
    if (DetectOn()) {
        EnsureDetect();
        if (rttOf) { const float r = rttOf(peer); if (r >= 0.0f) detector.SetPing(peer, r); }
        if (!detector.OnMessage(peer, m_clock, channel.size() + data.size())) return false;   // rate-limited and over budget
        if (detector.KickRequested(peer)) return false;                                      // the caller kicks
    }
    if (channel == "__spawn") {
        // Checked as parsed by the receiver (ParseSpawnMessage), never by a
        // second reading of its own; one line only.
        if (data.find_first_of("\r\n") != std::string::npos) return Refuse(peer, CheatKind::ForgedSpawnId, "multi-line spawn");
        const SpawnMessage m = ParseSpawnMessage(data);
        if (!SpawnAllowed(m.path)) return Refuse(peer, CheatKind::SpawnNotAllowed, m.path);
        if (settings.maxSpawnsPerSecond > 0 && ++m_peers[peer].spawns > settings.maxSpawnsPerSecond)
            return Refuse(peer, CheatKind::SpawnNotAllowed, "too many spawns: " + m.path);
        if (settings.spawnRadius > 0.0f && positionOf) {
            Vec3 at;
            if (positionOf(peer, at) && (m.pos - at).Magnitude() > settings.spawnRadius)
                return Refuse(peer, CheatKind::SpawnNotAllowed, "too far away: " + m.path);
        }
        if (!m.netId.empty()) {
            const long long minted = SpawnIdPeer(m.netId);
            if (minted < 0 || (std::uint32_t)minted != peer) return Refuse(peer, CheatKind::ForgedSpawnId, m.netId);
            if (settings.maxLiveSpawnsPerPeer > 0) {
                int live = 0;
                for (const auto& [id, owner] : m_owner) if (owner == peer && SpawnIdPeer(id) >= 0) ++live;
                if (live >= settings.maxLiveSpawnsPerPeer) return Refuse(peer, CheatKind::SpawnNotAllowed, "too many at once: " + m.path);
            }
            m_owner[m.netId] = peer;
        }
        return true;
    }
    if (channel == "__despawn") {
        if (!MayDrive(peer, data, /*claim=*/false)) return Refuse(peer, CheatKind::ForgedDespawn, data);
        m_owner.erase(data); m_track.erase(data);
        return true;
    }
    if (channel == "__xform") {
        const std::size_t bar = data.find('|');
        if (bar == std::string::npos) return true;   // malformed: the normal path ignores it
        const std::string id = data.substr(0, bar);
        // Nobody can apply a transform for an object the server doesn't have, so
        // it's dropped without counting and leaves no state behind.
        if (exists && !exists(id)) return false;
        if (!MayDrive(peer, id, /*claim=*/true)) {
            if (UnownedUnclaimable(id)) return NoteUnclaimed(peer, id);
            return Refuse(peer, CheatKind::ForgedTransform, id);
        }
        if (DetectOn()) DetectFeedMove(peer, data);
        if (settings.maxSyncSpeed > 0.0f) {
            numparse::StreamReader ss(std::string_view(data).substr(bar + 1));
            Vec3 p; ss.Float(p.x); ss.Float(p.y); ss.Float(p.z);
            if (ss.failed || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                return Refuse(peer, CheatKind::SpeedHack, id + " (bad position)");
            const float rate = settings.maxSyncSpeed * 1.25f;          // 25% slack, like the avatar check
            const float cap = rate * 0.5f + 0.25f;
            auto it = m_track.find(id);
            if (it == m_track.end()) {
                m_track[id] = Track{p, m_clock, cap, peer};
                return true;
            }
            Track& t = it->second;
            t.budget = std::min(cap, t.budget + rate * (float)std::max(0.0, m_clock - t.t));
            t.t = m_clock;
            const Vec3 d = p - t.pos;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            t.pos = p;
            if (dist > t.budget) {
                // The jump is refused (not applied, not relayed, counted), but the
                // track re-anchors on it: one lag burst or respawn mustn't lock the
                // object out for good. Jumping again is another violation.
                t.budget = 0.0f;
                return Refuse(peer, CheatKind::SpeedHack, id);
            }
            t.budget -= dist;
        }
        return true;
    }
    // An RPC, or a named network event (the easy layer's "__ev": "[@<player>|]<name>\n<data>"):
    // the same rules by name, so a Net Validator for "hit" covers the RPC "hit" and the event "hit".
    std::string name, payload;
    if (channel.size() > 6 && channel.compare(0, 6, "__rpc/") == 0) { name = channel.substr(6); payload = data; }
    else if (channel == "__ev") {
        std::size_t from = 0;
        if (!data.empty() && data[0] == '@') {
            const std::size_t bar = data.find('|');
            if (bar == std::string::npos) return true;   // malformed: the event layer drops it
            from = bar + 1;
        }
        const std::size_t nl = data.find('\n', from);
        if (nl == std::string::npos) return true;
        name = data.substr(from, nl - from);
        payload = data.substr(nl + 1);
    }
    else return true;
    bool ownRate = false, ownSize = false;
    if (settings.maxRpcBytes > 0 && rpcRulesFor) rpcRulesFor(name, ownRate, ownSize);
    if (settings.maxRpcBytes > 0 && !ownSize && payload.size() > (std::size_t)settings.maxRpcBytes)
        return Refuse(peer, CheatKind::RpcRejected, name + " (too long)");
    if (!CountRpc(peer, name)) return false;
    if (validateRpc && !validateRpc(peer, name, payload)) return Refuse(peer, CheatKind::RpcRejected, name);
    return true;
}

bool AntiCheat::CountRpc(std::uint32_t peer, const std::string& name) {
    if (settings.maxRpcsPerSecond <= 0) return true;
    bool ownRate = false, ownSize = false;
    if (rpcRulesFor) rpcRulesFor(name, ownRate, ownSize);
    if (ownRate) return true;
    // Counted per RPC name; a client inventing names gets one shared count
    // past the first few dozen, so it can't grow this map.
    auto& calls = m_peers[peer].rpcCalls;
    auto it = calls.find(name);
    if (it == calls.end()) it = calls.size() < kMaxRpcNamesPerPeer ? calls.emplace(name, 0).first : calls.emplace("", 0).first;
    if (++it->second > settings.maxRpcsPerSecond) return Refuse(peer, CheatKind::RpcFlood, name);
    return true;
}

bool AntiCheat::KnownWeapon(const std::string& weapon) const {
    for (const auto& w : settings.weapons) if (w == weapon) return true;
    return coversRpc && coversRpc("hit/" + weapon);
}

bool AntiCheat::IsServerVar(const std::string& key) const {
    if (key.rfind(kServerVarPrefix, 0) == 0) return true;
    for (const auto& prefix : settings.serverVars)
        if (!prefix.empty() && key.rfind(prefix, 0) == 0) return true;
    return false;
}

bool AntiCheat::ValidateSyncVar(std::uint32_t peer, const std::string& key) {
    if (!settings.enabled || peer == 0) return true;
    PeerInfo& p = m_peers[peer];
    if (settings.maxSyncVarsPerSecond > 0 && ++p.syncVars > settings.maxSyncVarsPerSecond)
        return Refuse(peer, CheatKind::SyncVarFlood, key);
    if (IsServerVar(key)) return Refuse(peer, CheatKind::ForgedSyncVar, key);
    if (!settings.clientVars.empty()) {
        bool listed = false;
        for (const auto& prefix : settings.clientVars) if (!prefix.empty() && key.rfind(prefix, 0) == 0) { listed = true; break; }
        if (!listed) return Refuse(peer, CheatKind::ForgedSyncVar, key);
    }
    if (settings.ownerOnlySyncVars) {
        // Every prefix ending at a '.' or '/' may name an object ("car.hp",
        // "car.stats.hp", "sp/3/1.hp"): if any of them is a networked object
        // this peer doesn't own, the write is refused. Plain game-wide keys
        // ("round", "score") stay writable.
        for (std::size_t cut = key.find_first_of("./"); cut != std::string::npos; cut = key.find_first_of("./", cut + 1)) {
            if (cut == 0) continue;
            const std::string netId = key.substr(0, cut);
            bool mine = true;   // a key prefix that isn't an object stays writable
            if (serverOwns && serverOwns(netId)) mine = false;
            else if (const long long minted = SpawnIdPeer(netId); minted >= 0) mine = (std::uint32_t)minted == peer;
            else if (auto o = m_owner.find(netId); o != m_owner.end()) mine = o->second == peer;
            else if (exists && exists(netId)) mine = claimable && claimable(netId);   // unowned: the server's unless claimable
            if (!mine) {
                if (UnownedUnclaimable(netId)) return NoteUnclaimed(peer, netId);
                return Refuse(peer, CheatKind::ForgedSyncVar, key);
            }
        }
    }
    return true;
}

} // namespace okay
