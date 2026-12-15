/* okay_anticheat.h : OkayAntiCheat's C interface (docs/online/okay_anticheat.md section 7.1). This first part is the
 * anti-bot (okay/AntiCheat/AntiBot.hpp): a game server written in any language, with or without OkayEngine, links the
 * library okay_anticheat_sdk and gets the same server-side protection the engine's servers use: action rules, cooldowns
 * and rate limits, signed requests with replay prevention, idempotent transactions, currency and item ledgers,
 * impossible progression, behavioural profiles, coordinated-account links, the risk ladder, the review queue and appeals.
 *
 * Everything is reached through okayac_bot_call: one JSON request in, one JSON answer out (the contract in
 * docs/online/okay_anticheat.md section 13; the same text a server can accept over HTTP from its own front end). The
 * few calls a game makes on every action have plain C forms as well (okayac_bot_act, okayac_bot_risk).
 *
 * ABI rules (section 7.1): C only at the boundary, no exceptions cross it; every struct starts with struct_size and only
 * grows at the end; functions are only added; all symbols start with okayac_; the caller owns every buffer.
 * Not thread-safe: one okayac_bot is used by one thread at a time (the caller locks if it shares one).
 * Written for OkayAntiCheat from the design document; no outside code. */
#ifndef OKAY_ANTICHEAT_H
#define OKAY_ANTICHEAT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OKAYAC_API_VERSION_MAJOR 1
#define OKAYAC_API_VERSION_MINOR 0

/* Return codes. */
#define OKAYAC_OK 0
#define OKAYAC_E_ARGS 1        /* a null pointer, a bad struct_size or a bad name */
#define OKAYAC_E_CONFIG 2      /* the settings text has an error (the message is in the error buffer) */
#define OKAYAC_E_SPACE 3       /* the answer did not fit; *written says how many bytes it needs (with the 0) */
#define OKAYAC_E_INTERNAL 4    /* out of memory or another failure inside */

/* okayac_bot_act's answers: 0 allowed, else why not. */
#define OKAYAC_ACT_OK 0
#define OKAYAC_ACT_REFUSED 1       /* unknown action, cooldown, rate limit, skipped step, bad amount */
#define OKAYAC_ACT_RESTRICTED 2    /* the account is restricted for now */
#define OKAYAC_ACT_CHALLENGE 3     /* refused until the player answers the verification challenge */

typedef struct okayac_bot okayac_bot;   /* opaque */

typedef struct okayac_bot_config {
    uint32_t struct_size;          /* sizeof(okayac_bot_config) */
    const char* settings_text;     /* .okayac text: the "bot.*" and "enforce.*" lines are used, others ignored */
    const char* server_secret_hex; /* optional: 64+ hex characters shared by this game's server processes (session keys
                                      then match across them); NULL = a random secret for this process */
    /* Optional: called for every decision to carry out (level: 1 warn, 2 block, 3 disconnect, 4 ban; ban_hours for a
       temporary ban) with the evidence record (JSON). Never called with a permanent ban: only a person decides one. */
    void (*on_decision)(void* user, const char* subject, int level, double ban_hours, const char* evidence_json);
    /* Optional: show this verification challenge to the player (their answer goes to "answer"). */
    void (*on_challenge)(void* user, const char* subject, const char* text);
    void* user;
} okayac_bot_config;

uint32_t okayac_version(void);   /* (major << 16) | minor */

/* Make one. err (may be NULL) gets a message on OKAYAC_E_CONFIG. */
int okayac_bot_create(const okayac_bot_config* cfg, okayac_bot** out, char* err, size_t err_cap);
void okayac_bot_destroy(okayac_bot* b);

/* One JSON request (section 13), answered into buf. now: the server's clock in seconds (any origin, never going back). */
int okayac_bot_call(okayac_bot* b, const char* request_json, double now, char* buf, size_t cap, size_t* written);

/* The hot path without JSON: may `subject` do `action` now (records it in the profile). place: a coarse position cell or
   NULL; stimulus_age: seconds since the game showed what this answers (an enemy, a listing), or a negative number. */
int okayac_bot_act(okayac_bot* b, const char* subject, const char* action, double amount, double now, const char* place,
                   double stimulus_age);
double okayac_bot_risk(okayac_bot* b, const char* subject);   /* 0..100; 0 for an unknown subject */
int okayac_bot_tick(okayac_bot* b, double now);              /* evaluate players due; call every few seconds */

/* Cryptography (CLAUDE.md rule 18): the SDK writes none. Its HMAC-SHA256 and random bytes go through the anti-cheat's
   crypto wrapper (okay/AntiCheat/AntiCheatCrypto.hpp): libsodium wherever the build has it (every release build is made
   with libsodium), our own okay::crypto only in a build without libsodium. This names the one in use. */
const char* okayac_crypto_backend(void);   /* "libsodium" or "okay::crypto" */

/* For a client or front end outside OkayEngine: the MAC of a signed request ("op":"signed", section 13) with the session
   key "open_session" returned (hex). ts is the timestamp text exactly as sent; body the inner request's JSON text.
   mac_hex gets 64 hex characters and a 0. OKAYAC_E_ARGS for a null pointer or a key that is not hex. */
int okayac_sign_request(const char* session_key_hex, const char* subject, const char* session, uint64_t seq,
                        const char* ts, const char* op, const char* body, char mac_hex[65]);

#ifdef __cplusplus
}
#endif

#endif /* OKAY_ANTICHEAT_H */
