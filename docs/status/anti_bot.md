# Anti-bot protection: tracker

Owner request 2026-12-14: anti-bot protection inside the existing anti-cheat (OkayAntiCheat), not a separate product.
This page is the internal record: for each requested item, the code, a true status, the gap and what is next.
Status words: **Done** (built, and a test checks the real result), **Partial** (some of it is built or tested),
**Missing**. "Unverified" means it was not run.

## What it is built on

The anti-bot is part of OkayAntiCheat's engine-independent core (`engine/include/okay/AntiCheat/`, checked by the
`anticheat_deps` test): it uses the existing enforcement policy (`Enforcement.hpp` `EnforcementPolicy::Decide`: client
findings never ban, temporary bans only, developer mode), the existing rule database (`RulePack.hpp` `BuiltInRules`, now
with twelve `bot.<family>` rules), the evidence log (`IncidentLog.hpp`), the ban list and kicks of the dedicated server
(`engine/src/Net/NetworkManagerEnforce.cpp`), signing through the anti-cheat crypto wrapper `AntiCheatCrypto.hpp` (new `mac::` part: HMAC-SHA-256, random
bytes, constant-time compare; libsodium wherever the build has it, as its Ed25519 already does; no new cryptography) and the `.okayac` settings file (`AntiCheat.hpp`, new `bot.*` lines).

| File | What |
|---|---|
| `engine/include/okay/AntiCheat/ActionGuard.hpp` | server-side rules: actions (cooldown, rate, burst, required earlier step), adaptive rate limits, signed requests with replay prevention, idempotent transactions, currency and item ledgers with a conservation audit, progression rules with intended offline income |
| `engine/include/okay/AntiCheat/BotSignals.hpp` | behavioural profiles and signals, coordinated-account links, the risk score |
| `engine/include/okay/AntiCheat/AntiBot.hpp` | the anti-bot itself: the ladder, its protections, measures, evidence records, the JSON contract |
| `engine/include/okay/AntiCheat/Enforcement.hpp` | (extended) `ReviewQueue`: review cases, decisions, appeals |
| `engine/include/okay/AntiCheat/okay_anticheat.h`, `engine/src/AntiCheat/AntiCheatSdk.cpp` | the C interface, library `okay_anticheat_sdk` (links libsodium when the build has it, as the engine does, and `okay::crypto`) |
| `engine/src/AntiCheat/BotSim.cpp` | the bot simulator (`RunBotSim`, declared in `CheatSim.hpp`) |
| `docs/sql/anticheat_bots.sql` | backend table of review cases, admin decisions |
| `launcher/AntiCheatPages.cpp` | Admin > Anti-cheat > Bots |

## Detection

| Item | Code | Status | Gap / plan |
|---|---|---|---|
| Automated mouse/keyboard activity | `BotSignals.hpp` `BehaviourProfile::Timing`, `Sustained` | Done (simulator: farm bots, autoclickers; unit test of timing) | Only action times reach the server; raw mouse paths are a client matter (existing `CheatDetect` `InputRegularity`) |
| Repetitive gameplay patterns | `BehaviourProfile::Repeat` (loops of 2-40 actions and their timing) | Done (simulator, unit test) | |
| Macros and autoclickers | `Timing` + `Sustained` (fast even runs kept up for minutes) | Done (simulator: 8/8 autoclickers; key repeat and switch scanners not flagged) | Existing client `MacroPattern` stays evidence only |
| Automated combat and farming | `Reaction` (reaction-time distribution), `Repeat`, `Endurance` | Done (simulator: farm, humanized farm, combat bots) | |
| Unnatural reaction times / frequencies | `Reaction`, `Rate`, `Sustained` | Done (unit test: 60 ms flagged strong, 250 ms not) | Thresholds are general human-reaction values, not measured on our players |
| Browser automation and direct API abuse | `RequestGuard` (MAC, replay, staleness), flow rules (`after=`), transaction conflicts; `api` signal | Done for the server side (simulator: api_abuser; unit tests) | Detecting a browser driver inside a page needs the web client: Missing, and cannot be verified here |
| Coordinated bot farms | `AccountLinks` (shared device and network, account bursts, sessions starting and ending together), synchronized-action check, value flow (funnel) | Done (simulator: two farms of 8 and their receivers) | Device ids are whatever the game passes (the engine passes none yet: Partial in the engine) |
| Automated account creation | `AccountLinks::Created`/`BurstOf`, `link` signal | Done (simulator: account factory; a school class making accounts together is not flagged) | Sign-up itself happens on the backend (Supabase), which does not call the anti-bot: Missing there |

## Server-side protection

| Item | Code | Status | Gap / plan |
|---|---|---|---|
| Server-authoritative validation | `AntiBot::Act` (`ActionGate`), ledgers, `ProgressGuard` | Done (unit tests) | The game must route its actions through it (`NetworkManager::BotAction`, `net_bot_action`, the C SDK or JSON) |
| Request validation and replay prevention | `RequestGuard`: per-session key = HMAC(server secret, subject and session), 64-wide sequence window, timestamp window, refused requests change nothing | Done (unit tests) | The engine's own messages use the existing encrypted channel; signed requests are for HTTP/JSON clients |
| Adaptive rate limiting | `ActionGate`: token bucket per player and action; refusals shrink the bucket down to 1/8; the throttle step halves it | Done (unit test) | |
| Cooldown enforcement | `ActionRule::cooldown` | Done (unit test) | |
| Impossible progression | `ProgressGuard` (online rate, step limit, offline income with a cap) | Done (unit test) | |
| Currency and inventory manipulation | `AssetLedger` (no overdraw, unique items have one holder, `Reconcile`, `Audit` conservation) | Done (unit test; simulator books balanced) | |
| Duplicate transactions | `TxLedger` (idempotency key; same content = first answer, other content = conflict) | Done (unit tests, JSON and C) | Memory only: a restarted server forgets ids (24 h window) |
| Suspicious trading and marketplace activity | `market` signal (purchases within 0.3 s of a listing), gift/funnel flow, value moved for nothing | Done (simulator: market snipers; fair traders not flagged) | No price-manipulation model (wash trading at chosen prices): Missing |
| Automated property purchasing and bidding | the same: `bid`/`buy` actions with `market=true`, flow rules, snipe timing | Partial (simulated as purchases; bidding wars not simulated) | |
| Works with no client-side anti-cheat | everything above is server-side | Done (the simulator has no client at all) | |

## Behavioural analysis and risk

| Item | Code | Status | Gap / plan |
|---|---|---|---|
| Per-player profiles | `BehaviourProfile` (bounded rings; at most 50,000 players) | Done | Memory only; not saved between server runs |
| Timing, frequency, repetition, variation | as above | Done | |
| Coordinated activity between accounts | `AccountLinks`, `sync` and `flow` signals | Done (simulator) | |
| Configurable risk score | `CombineRisk`: per-family weights (`bot.weight.<family>`), noisy-OR; ladder thresholds (`bot.watchAt` ... `bot.banAt`) | Done (unit tests) | |
| Repetitive legitimate play is not automation | evenness, repetition and refused requests count as ONE family and never as strong evidence; reactions, API abuse, economy, market and lockstep are the strong families | Done (simulator: grinders, marathon days, switch users, key repeat: 0 warned) | |
| Accessibility tools are not cheats | `DeclareAssist` (the player or game says so): timing, repetition and rate do not count; undeclared switch users are still only watched | Done (simulator: 24 switch-access accounts, 0 warned) | Only tools that look like the simulated ones were tested |
| Passive and offline income is never botting | `ProgressRule::passive`, `offlineCap`; an offline claim on return is allowed whole | Done (unit test; simulator idle players) | |

## Enforcement and administration

| Item | Code | Status | Gap / plan |
|---|---|---|---|
| Warnings, throttling, challenges, temporary restrictions, bans | `AntiBot` ladder: watch, warn, throttle, challenge (type a 4-digit number), restrict (2 h), ban (through `EnforcementPolicy`: 24 h at most) | Done (unit tests) | The challenge is a simple typed number: it stops naive scripts, not a determined bot (no third-party captcha by rule 19a) |
| Never a permanent ban from one weak signal | ladder caps: one weak family = watch only; one family = no ban; a ban needs two families with a strong one, or three; automatic bans are temporary; only a person makes one permanent (`ReviewQueue::Decide`, SQL check) | Done (unit tests, SQL test) | |
| Detailed evidence | `AntiBot::EvidenceJson` (each signal with value, threshold, samples and a plain sentence; links; transactions; timeline; measures) | Done (unit test) | |
| Manual review and appeals | `ReviewQueue` (engine side), `ac_bot_cases` + `ac_bot_case_decide` (backend) | Done (unit tests, SQL test with 16 checks) | An admin's decision in the launcher is not yet sent back to the running game server (it lifts measures only when the server's own JSON `decide` is called): Partial |
| Extend existing ban infrastructure | engine: bot decisions go through `AcRecord` (evidence log, incident sink) and the existing warn/ban/kick path; a dismissed case removes the automatic ban | Done in code, compiled; not run in a live server (unverified) | |
| Admin views | Admin > Anti-cheat > Bots: list, risk, signals, account relationships, transactions, timeline, measures, appeal; Reviewing / Dismiss / Confirm (permanent) | Partial: compiles; demo data comes from a real simulator run; not seen on screen here | A per-account history across cases (all cases of one tag) is not a separate view yet |

## Developer integration and platforms

| Item | Code | Status | Gap / plan |
|---|---|---|---|
| Reusable C++ API | `okayac::AntiBot` (Register*, Act, Grant/Spend/Transfer, items, StartTx, Progress, Listing/Purchase, Report) | Done | |
| Usable outside OkayEngine | C interface `okay_anticheat.h` + library `okay_anticheat_sdk`; JSON contract (`AntiBot::HandleJson`, docs/online/okay_anticheat.md section 13) | Done (C test compiled as C, linked against the SDK only) | No HTTP listener is shipped: a server puts the JSON behind its own endpoint |
| Engine servers | `NetworkManager::Bots()`, `BotAction`, `BotSubject`; challenges on `__ac/challenge` / `__ac/answer`; `.okayac` `bot.*` | Partial: compiled (syntax checked); not run in a client-server test | Add a two-process test once the engine build is done |
| Scripts | `net_bot_action`, `net_bot_risk`, `net_bot_event` (OkayScript VM, visual scripting palette "Server Security") | Partial: compiled; not run from a script | Anti-cheat is not in `scripts/okay_api.json` today, so neither are these |
| Per-game modules | `.okayac` `bot.action/asset/progress/weight.*/...` lines; the rule pack's `bot.<family>` rules (severity, action, cooldown per game) | Done (parse and round-trip test) | |
| Windows, Linux, macOS, Android, iOS, web | all server-side, plain C++17 with no platform code | Linux only was built and run | Other platforms, real devices, browsers and app stores: not run (cannot be verified here) |

## The simulator (part D)

`okay::RunBotSim` (`engine/src/AntiCheat/BotSim.cpp`), run by `test_anticheat_bots`: 26 simulated hours, 8 accounts per
kind, all fed in time order into one `AntiBot`, about 10 million events. "warned+" = warned or a stronger measure. A
legitimate account warned+ is a false positive. Seed 20261214 (also checked with seeds 1, 2 and 3: same totals).

| Kind | Bot | Accounts | Watched | Warned+ | Restricted+ | Banned (temp) |
|---|---|---|---|---|---|---|
| farm_bot | yes | 8 | 8 | 8 | 0 | 0 |
| humanized_farm_bot | yes | 8 | 8 | 8 | 4 | 0 |
| combat_bot | yes | 8 | 8 | 8 | 8 | 7 |
| autoclicker_macro | yes | 8 | 8 | 8 | 8 | 0 |
| coordinated_farm_account | yes | 16 | 16 | 16 | 16 | 16 |
| farm_receiver | yes | 2 | 2 | 2 | 2 | 2 |
| account_factory | yes | 8 | 8 | 8 | 8 | 8 |
| api_abuser | yes | 8 | 8 | 8 | 8 | 8 |
| market_sniper | yes | 8 | 8 | 8 | 8 | 8 |
| grinder | no | 8 | 0 | 0 | 0 | 0 |
| switch_access_declared | no | 8 | 0 | 0 | 0 | 0 |
| switch_access_undeclared | no | 8 | 0 | 0 | 0 | 0 |
| switch_autoscan_steady | no | 8 | 8 | 0 | 0 | 0 |
| key_repeat | no | 8 | 8 | 0 | 0 | 0 |
| idle_offline_income | no | 8 | 0 | 0 | 0 | 0 |
| skilled_fast | no | 8 | 0 | 0 | 0 | 0 |
| marathon_day | no | 8 | 0 | 0 | 0 | 0 |
| family_shared_pc | no | 8 | 0 | 0 | 0 | 0 |
| lan_party | no | 8 | 0 | 0 | 0 | 0 |
| fair_trader | no | 8 | 0 | 0 | 0 | 0 |
| school_class_new_accounts | no | 8 | 8 | 0 | 0 | 0 |

Bots warned+: 74 of 74. Legitimate accounts warned+: 0 of 96 (24 were watched: logged, nothing done).

Honest notes:
- The bots and players are our own models, and the thresholds were tuned while looking at this table. A 0% false
  positive rate here says the rules separate these models; it does not say real players will never be flagged. Real
  data (logged at "watch") is needed to check the thresholds.
- The people models use rough general values (reaction times around a quarter second, gaps that spread by a third,
  breaks every hour or so); they are not measurements.
- Bots that copy human timing, reactions, breaks and sessions closely (the humanized bot only half does) are caught
  only by what they do to the economy or market, or by links between accounts. A single careful bot is not caught.
- Two tunings came from false positives seen in the table: refused requests from a held key (key repeat) and a steady
  switch scanner counted as two kinds of evidence; they now count as one family with evenness and repetition.

## Not done, and what cannot be verified here

- A live server with real players; real Android, iOS, macOS and Windows devices; browsers; app stores.
- An HTTP endpoint for the JSON contract (a server adds its own); browser-driver detection in the web client.
- Saving profiles, transaction ids and review cases across server restarts (memory only today).
- Sending an admin's backend decision back to the running game server; a per-account history view in the launcher.
- The engine wiring (`BotAction`, challenges, the `bot.*` evidence path) and the script functions were compiled but not
  run in a client-server test; the launcher Bots view was compiled, not seen on screen.
- The OkayScript port of the rule pack (`okayscript/engine/okayguard/rule_pack.okay`) got the same `bot.*` rules;
  its comparison test was not run.
- No new cryptography (rule 18). Signed requests, session keys, challenge codes and the C library's
  `okayac_sign_request` go through `AntiCheatCrypto.hpp` `mac::`: libsodium's `crypto_auth_hmacsha256`,
  `randombytes_buf` and `sodium_memcmp` wherever libsodium is built (every release: `OKAY_REQUIRE_SODIUM`), our own
  `okay::crypto` only in a build without it or with `OKAY_OWN_CRYPTO`. `okayac_crypto_backend()` names the one in use.
  `test_anticheat_sdk_mac` checks the SDK's MAC equals the wrapper's for the same key and message, RFC 4231's vectors,
  and (with libsodium) that libsodium and `okay::crypto` agree; it was run here both without libsodium and with the
  Ubuntu libsodium 1.0.18 static library (`OKAY_SODIUM_PREFIX`, `OKAY_REQUIRE_SODIUM=ON`).
- Not widened: the older anti-cheat HMAC users (`AntiCheatChecks.hpp` `detail::HmacSha256` for clock and hardware
  tags, `IncidentLog.hpp` for the evidence chain, `RelayServer.cpp`) still call `okay::crypto` directly, as before
  this change.
