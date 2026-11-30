// NetworkManagerEnforce.cpp : the server side of OkayAntiCheat's rules database, enforcement levels and evidence log
// (docs/online/okay_anticheat.md section 12). The decisions themselves are OkayAntiCheat's (okay/AntiCheat/Enforcement.hpp,
// engine-independent); this file only feeds them from the network layer and carries them out:
//   * the server's own detectors (CheatDetector, through onEnforce) as rule "srv.<kind>";
//   * what a client's detectors report on the "__ac/sig" channel ("<rule id>|<evidence>", rate-limited, cleaned);
//   * warn: a "__ac/warn" message to that player; block: refused at the next join for enforce.blockMinutes;
//     disconnect: a kick; ban: a temporary ban on the server's ban list (24 h at most), then a kick.
// Every decision is one record in the evidence log (okay/AntiCheat/IncidentLog.hpp) with the player's salted tag only.
// Written for OkayAntiCheat from the design document; no outside code.
#include "okay/Net/NetworkManager.hpp"
#include "okay/AntiCheat/Enforcement.hpp"
#include "okay/AntiCheat/IncidentLog.hpp"
#include "okay/AntiCheat/RulePack.hpp"
#include "okay/Core/Log.hpp"

#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <memory>

namespace okay {

struct NetworkManager::AcEnforceState {
    okayac::EnforcementPolicy policy;
    std::unique_ptr<okayac::RulePackStore> store;
    std::unique_ptr<okayac::IncidentLog> log;
    std::string configKey;
    struct Pending { std::uint32_t peer; std::string ident; okayac::Decision d; okayac::RuleFinding f; };
    std::vector<Pending> pending;
    struct Rate { double windowStart = -1e9; int n = 0; };
    std::unordered_map<std::uint32_t, Rate> sigRate;
    std::vector<std::string> appliedThresholds;   // the pack's behaviour thresholds applied to detect.* (for the log)
};

namespace {
constexpr int kSignalsPerMinute = 20;
constexpr std::size_t kMaxEvidence = 300;
std::string EnvOr(const char* k) { const char* v = std::getenv(k); return v ? std::string(v) : std::string(); }
} // namespace

NetworkManager::AcEnforceState& NetworkManager::AcEnforce() {
    if (!m_acEnforce) m_acEnforce = std::make_shared<AcEnforceState>();
    AcEnforceState& st = *m_acEnforce;
    const AntiCheatSettings& s = anticheat.settings;
    std::string key = s.rulePack + "\n" + s.incidentLog + "\n" + std::to_string(s.incidentDays) + "\n" + m_acRuleKeys + "\n";
    for (const auto& l : s.enforceLines) key += l + "\n";
    if (key == st.configKey && st.store) return st;
    st.configKey = key;
    // Enforcement settings (already checked when the .okayac file was read).
    okayac::EnforcementConfig cfg;
    cfg.enabled = !s.enforceLines.empty();   // any enforce.* line turns enforcement on ("enforce.enabled false" turns it off again)
    for (const auto& l : s.enforceLines) {
        const std::size_t sp = l.find(' ');
        std::string err;
        if (!cfg.ParseLine(l.substr(0, sp), sp == std::string::npos ? std::string() : l.substr(sp + 1), &err))
            OKAY_WARN("anti-cheat: ", err);
    }
    st.policy.config = cfg;
    // The rule pack: the built-in rules, plus the server's signed pack file when it verifies and is newer than the last
    // one this server accepted (the state file sits next to the pack).
    std::string dir;
    if (!s.rulePack.empty()) {
        const std::filesystem::path pp = std::filesystem::u8path(s.rulePack);
        dir = pp.has_parent_path() ? pp.parent_path().u8string() : std::string(".");
    }
    st.store = std::make_unique<okayac::RulePackStore>(dir, "*", m_acRuleKeys.empty() ? okayac::RuleKeys() : okayac::RuleKeys(nullptr, m_acRuleKeys));
    if (!s.rulePack.empty()) {
        st.store->Load();
        std::string text;
        if (okayofficial::ReadText(std::filesystem::u8path(s.rulePack), text, okayac::RulePack::kMaxBytes)) {
            const auto o = st.store->Take(text, s.rulePack);
            if (!o.accepted && st.store->Version() == 0) OKAY_WARN("anti-cheat: rule pack ", s.rulePack, " not used: ", o.why);
        } else {
            OKAY_WARN("anti-cheat: can't read the rule pack ", s.rulePack, " (the built-in rules are used)");
        }
        for (const auto& line : st.store->LogLines()) OKAY_INFO("anti-cheat: ", line);
    }
    st.policy.SetRules(st.store->Rules());
    // Behaviour thresholds the pack carries ("match threshold <detect key> <value>") tune the server's detectors.
    st.appliedThresholds.clear();
    for (const auto& rm : st.store->Rules().OfKind(okayac::MatchKind::Threshold)) {
        const std::string& v = rm.second->value;
        const std::size_t sp = v.find(' ');
        std::string err;
        if (anticheat.settings.detect.ParseLine(v.substr(0, sp), v.substr(sp + 1), &err)) st.appliedThresholds.push_back(v);
        else OKAY_WARN("anti-cheat: rule ", rm.first->id, ": threshold '", v, "' not applied: ", err);
    }
    if (!st.appliedThresholds.empty()) anticheat.ApplyDetectSettings();
    // The evidence log.
    if (!s.incidentLog.empty()) {
        okayac::IncidentLog::Limits lim;
        lim.retentionDays = s.incidentDays;
        st.log = std::make_unique<okayac::IncidentLog>(s.incidentLog, lim, EnvOr("OKAY_AC_INCIDENT_KEY"));
        st.log->Purge();
    } else {
        st.log.reset();
    }
    return st;
}

void NetworkManager::SetAntiCheatRuleKeys(const std::string& hexKeys) {
    m_acRuleKeys = hexKeys;
    if (m_acEnforce) m_acEnforce->configKey.clear();   // read the pack again with these keys
}

std::uint64_t NetworkManager::AntiCheatRulesVersion() const {
    return m_acEnforce && m_acEnforce->store ? m_acEnforce->store->Version() : 0;
}
std::string NetworkManager::AntiCheatIncidentLog() const {
    return m_acEnforce && m_acEnforce->log ? m_acEnforce->log->Path() : std::string();
}

void NetworkManager::AcEnforceFinding(std::uint32_t peer, const std::string& rule, bool fromClient, const std::string& evidence) {
    if (m_mode != Mode::Server || !anticheat.settings.enabled) return;
    const std::string ident = IdentOfPeer(peer);
    if (ident.empty()) return;
    AcEnforceState& st = AcEnforce();
    okayac::RuleFinding f;
    f.subject = ident;
    f.rule = rule;
    f.source = fromClient ? okayac::Source::Client : okayac::Source::Server;
    f.t = anticheat.Clock();
    f.evidence = evidence;
    f.serverConfirmed = anticheat.DetectOn() && anticheat.detector.Action(peer) >= DetectAction::Flag;
    const okayac::Decision d = st.policy.Decide(f);
    if (st.log || m_acIncidentSink) {
        AcFilesSync();
        okayac::Incident inc = okayac::MakeIncident(f, d, m_audit.Tag(ident));
        inc.unixTime = (std::int64_t)std::time(nullptr);
        inc.server = anticheat.settings.ticketAudience;
        inc.packVersion = st.store ? st.store->Version() : 0;
        okayac::Incident written = inc;
        if (st.log) st.log->Append(inc, &written);
        else written.hash = okayac::Sha256Hex(okayac::IncidentBody(written));
        if (m_acIncidentSink && d.level != okayac::Level::Log) {
            const okayac::backend::Request q = okayac::IncidentLog::InsertRequest(written);
            m_acIncidentSink(q.path, q.method, q.body, q.header);
        }
    }
    if (d.level != okayac::Level::Log)
        AcAudit("enforce", ident, std::string("rule=") + d.rule + " level=" + okayac::LevelName(d.level) + " source=" + okayac::SourceName(f.source));
    if (st.pending.size() < 1024) st.pending.push_back({peer, ident, d, f});
}

void NetworkManager::AcClientSignal(std::uint32_t peer, const std::string& data) {
    if (m_mode != Mode::Server || !anticheat.settings.enabled) return;
    AcEnforceState& st = AcEnforce();
    auto& r = st.sigRate[peer];
    const double now = anticheat.Clock();
    if (now - r.windowStart >= 60.0) { r.windowStart = now; r.n = 0; }
    if (++r.n > kSignalsPerMinute) return;   // a client cannot flood the evidence log
    if (st.sigRate.size() > 4096) st.sigRate.clear();
    const std::size_t bar = data.find('|');
    const std::string rule = data.substr(0, bar);
    if (!okayac::rules_detail::ValidId(rule)) return;
    std::string ev = bar == std::string::npos ? std::string() : data.substr(bar + 1, kMaxEvidence);
    for (char& c : ev) if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e) c = '?';
    AcEnforceFinding(peer, rule, true, ev);
}

void NetworkManager::AcEnforceTick() {
    if (m_mode != Mode::Server || !anticheat.settings.enabled) return;
    AcEnforceState& st = AcEnforce();
    if (!anticheat.detector.onEnforce) {
        anticheat.detector.onEnforce = [this](std::uint32_t peer, const Evidence& e) {
            AcEnforceFinding(peer, std::string("srv.") + DetectKindName(e.kind), false, EvidenceBundle::Scrub(e.detail, 160));
        };
    }
    if (st.pending.empty()) return;
    std::vector<AcEnforceState::Pending> todo;
    todo.swap(st.pending);
    for (const auto& p : todo) {
        const okayac::Decision& d = p.d;
        switch (d.level) {
            case okayac::Level::Log: break;
            case okayac::Level::Warn:
                SendReliableTo(p.peer, "__ac/warn", std::string("The anti-cheat noticed something unusual (") + okayac::CategoryName(d.category) +
                                                        "). If this is a mistake, nothing will happen.");
                break;
            case okayac::Level::Block: {
                KickBan& b = m_kickBans[p.ident];
                b.until = std::max(b.until, m_serverTime + (float)(st.policy.config.blockMinutes * 60.0));
                SendReliableTo(p.peer, "__ac/warn", "The anti-cheat noticed something unusual. You can finish this match but cannot rejoin for a while.");
                break;
            }
            case okayac::Level::Disconnect:
                Kick(p.peer, std::string("anti-cheat (") + okayac::CategoryName(d.category) + ")");
                break;
            case okayac::Level::Ban: {
                AcFilesSync();
                const std::string reason = "automatic, rule " + d.rule + " (temporary, queued for review)";
                if (p.ident.size() > 2 && m_banList.Add(p.ident, (std::int64_t)std::time(nullptr), d.banHours, reason, "anti-cheat")) {
                    std::string err;
                    if (!m_banList.Save(&err)) OKAY_ERROR("anti-cheat: ", err);
                    char hrs[32];
                    std::snprintf(hrs, sizeof hrs, "%g", d.banHours);
                    AcAudit("ban", p.ident, std::string("hours=") + hrs + " reason=" + reason);
                }
                Kick(p.peer, "anti-cheat (banned for " + std::to_string((int)d.banHours) + " h)");
                break;
            }
        }
        if (m_acDecisionHandler) {
            AntiCheatDecision a;
            a.peer = p.peer;
            a.rule = d.rule;
            a.level = okayac::LevelName(d.level);
            a.source = okayac::SourceName(p.f.source);
            a.why = d.WhyText();
            a.evidence = p.f.evidence;
            a.banHours = d.banHours;
            m_acDecisionHandler(a);
        }
    }
}

void NetworkManager::ReportAntiCheatSignal(const std::string& rule, const std::string& evidence) {
    if (m_mode != Mode::Client || !m_joined || !okayac::rules_detail::ValidId(rule)) return;
    SendReliable("__ac/sig", rule + "|" + evidence.substr(0, kMaxEvidence));
}

} // namespace okay
