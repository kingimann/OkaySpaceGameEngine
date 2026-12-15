// AntiCheatSdk.cpp : the C interface (okay/AntiCheat/okay_anticheat.h) over the anti-bot (okay/AntiCheat/AntiBot.hpp).
// A wrapper, not a second implementation: every call goes to the same AntiBot the engine's servers use. Built as its own
// library (okay_anticheat_sdk), so a game server outside OkayEngine can use it. Its HMAC and random bytes go through
// AntiCheatCrypto.hpp: libsodium wherever the build has it (every release), okay::crypto only where it does not.
// Written for OkayAntiCheat from the design document (docs/online/okay_anticheat.md sections 7.1 and 13); no outside code.
#include "okay/AntiCheat/okay_anticheat.h"
#include "okay/AntiCheat/AntiBot.hpp"

#include <cstring>
#include <new>
#include <string>

struct okayac_bot {
    okayac::AntiBot bot;
    okayac_bot_config cfg{};
};

namespace {
void CopyOut(const std::string& s, char* buf, size_t cap) {
    if (!buf || cap == 0) return;
    const size_t n = s.size() < cap - 1 ? s.size() : cap - 1;
    std::memcpy(buf, s.data(), n);
    buf[n] = 0;
}
bool Name(const char* s) { return s && okayac::bot_detail::Subject(s); }
} // namespace

extern "C" {

uint32_t okayac_version(void) { return (OKAYAC_API_VERSION_MAJOR << 16) | OKAYAC_API_VERSION_MINOR; }

int okayac_bot_create(const okayac_bot_config* cfg, okayac_bot** out, char* err, size_t err_cap) {
    if (!cfg || !out || cfg->struct_size < sizeof(uint32_t) + sizeof(const char*)) return OKAYAC_E_ARGS;
    *out = nullptr;
    try {
        okayac_bot_config c{};
        std::memcpy(&c, cfg, cfg->struct_size < sizeof c ? cfg->struct_size : sizeof c);   // an older caller's smaller struct
        const std::string text = c.settings_text ? c.settings_text : "";
        okayac::AntiBotConfig bc;
        okayac::EnforcementConfig ec;
        std::string e;
        if (!bc.ParseText(text, &e)) { CopyOut(e, err, err_cap); return OKAYAC_E_CONFIG; }
        // The enforce.* lines, as the engine reads them ("enforce.<key> <value>"). The policy is on unless a line turns it
        // off ("enforce.enabled false"): the anti-bot's ladder goes through it.
        ec.enabled = true;
        std::size_t pos = 0;
        while (pos <= text.size()) {
            std::size_t nl = text.find('\n', pos);
            if (nl == std::string::npos) nl = text.size();
            const std::string l = okayac::og::Trim(text.substr(pos, nl - pos));
            pos = nl + 1;
            if (l.rfind("enforce.", 0) != 0) continue;
            const std::size_t sp = l.find_first_of(" \t");
            const std::string k = l.substr(8, sp == std::string::npos ? std::string::npos : sp - 8);
            if (!ec.ParseLine(k, sp == std::string::npos ? std::string() : okayac::og::Trim(l.substr(sp + 1)), &e)) { CopyOut(e, err, err_cap); return OKAYAC_E_CONFIG; }
        }
        okayac_bot* b = new (std::nothrow) okayac_bot;
        if (!b) return OKAYAC_E_INTERNAL;
        b->cfg = c;
        b->cfg.settings_text = nullptr;
        b->cfg.server_secret_hex = nullptr;
        b->bot.Configure(bc);
        b->bot.Policy().config = ec;
        if (c.server_secret_hex && !b->bot.Requests().SetSecretHex(c.server_secret_hex)) {
            delete b;
            CopyOut("server_secret_hex: at least 64 hex characters", err, err_cap);
            return OKAYAC_E_CONFIG;
        }
        if (b->cfg.on_decision) {
            b->bot.onDecision = [b](const okayac::BotDecision& d) {
                if (d.level == okayac::Level::Log) return;
                b->cfg.on_decision(b->cfg.user, d.subject.c_str(), (int)d.level, d.level == okayac::Level::Ban ? d.decision.banHours : 0.0,
                                   d.evidence.c_str());
            };
        }
        if (b->cfg.on_challenge)
            b->bot.onChallenge = [b](const std::string& s, const std::string& t) { b->cfg.on_challenge(b->cfg.user, s.c_str(), t.c_str()); };
        *out = b;
        return OKAYAC_OK;
    } catch (...) {
        return OKAYAC_E_INTERNAL;
    }
}

void okayac_bot_destroy(okayac_bot* b) { delete b; }

int okayac_bot_call(okayac_bot* b, const char* request_json, double now, char* buf, size_t cap, size_t* written) {
    if (!b || !request_json) return OKAYAC_E_ARGS;
    try {
        const std::string a = b->bot.HandleJson(request_json, now);
        if (written) *written = a.size() + 1;
        if (!buf || cap < a.size() + 1) return OKAYAC_E_SPACE;
        std::memcpy(buf, a.c_str(), a.size() + 1);
        return OKAYAC_OK;
    } catch (...) {
        return OKAYAC_E_INTERNAL;
    }
}

int okayac_bot_act(okayac_bot* b, const char* subject, const char* action, double amount, double now, const char* place,
                   double stimulus_age) {
    if (!b || !Name(subject) || !action) return OKAYAC_E_ARGS;
    try {
        const okayac::BotVerdict v = b->bot.Act(subject, action, amount, now, place ? place : "", stimulus_age >= 0.0 ? now - stimulus_age : -1.0);
        switch (v.refusal) {
            case okayac::Refusal::Ok: return OKAYAC_ACT_OK;
            case okayac::Refusal::Restricted: return OKAYAC_ACT_RESTRICTED;
            case okayac::Refusal::ChallengePending: return OKAYAC_ACT_CHALLENGE;
            default: return OKAYAC_ACT_REFUSED;
        }
    } catch (...) {
        return OKAYAC_ACT_REFUSED;
    }
}

double okayac_bot_risk(okayac_bot* b, const char* subject) {
    if (!b || !Name(subject)) return 0.0;
    return b->bot.RiskOf(subject);
}

int okayac_bot_tick(okayac_bot* b, double now) {
    if (!b) return OKAYAC_E_ARGS;
    try {
        b->bot.Tick(now);
        return OKAYAC_OK;
    } catch (...) {
        return OKAYAC_E_INTERNAL;
    }
}

const char* okayac_crypto_backend(void) { return okayac::mac::Backend(); }

int okayac_sign_request(const char* session_key_hex, const char* subject, const char* session, uint64_t seq,
                        const char* ts, const char* op, const char* body, char mac_hex[65]) {
    if (!session_key_hex || !subject || !session || !ts || !op || !body || !mac_hex) return OKAYAC_E_ARGS;
    try {
        okayac::SignedRequest r;
        r.subject = subject;
        r.session = session;
        r.seq = seq;
        r.ts = ts;
        r.op = op;
        r.body = body;
        const std::string m = okayac::SignRequest(r, session_key_hex);
        if (m.size() != 64) return OKAYAC_E_ARGS;
        std::memcpy(mac_hex, m.c_str(), 65);
        return OKAYAC_OK;
    } catch (...) {
        return OKAYAC_E_INTERNAL;
    }
}

} // extern "C"
