# 39. Security & anti-cheat (OkayGuard, OkayCrypto)

A cross-cutting area: every place where the engine, launcher or backend defends itself against cheaters, forged data, unsafe
paths or tampered files. It pulls together the anti-cheat in the network layer (details in 16.6), the five `shared/AntiCheat*`
headers, session tickets and their Edge function, trusted-key checks at build time, relay and account hardening, script path
safety and data obfuscation. It is big enough to stand alone (about 3,000 lines in `shared/`, 1,000 in `AntiCheat/AntiCheat`,
`SessionTicket`, `ClockCheck`, 770 lines of `docs/online/anticheat.md`, 443 of SQL). The anti-cheat plan (phases 1 to 5) and all 14
hardening items are merged. The opt-in detection engine (39.12) was added afterwards. On 2026-11-26 the owner asked for all of it as one module, OkayAntiCheat: the audit and the plan in rounds are
`docs/online/okay_anticheat.md`.

## 39. Security & anti-cheat (OkayGuard, OkayCrypto)

### 39.1 Server authority checks and gameplay validation
- **System:** OkayGuard
- **What:** What the server refuses from a client: moving, despawning or writing something it doesn't own, spawning prefabs off a list, flooding SyncVars or RPCs, speed hacks, forged hit claims, and writing server-only variables. Opt-in per scene; a new Anti-Cheat Config starts safe.
- **Parts:**
  - 39.1.1 Rules and kicks - `AntiCheat/AntiCheat` - `AntiCheatSettings`, the `.okayac` text format, refusal counts, kick after N in a minute, a rejoin cooldown that doubles up to an hour, budgets that survive a reconnect for 5 minutes
  - 39.1.2 Scene component - `Components/AntiCheatConfig` - inline rules or a `.okayac` file; On Cheat Detected and On Validate Rpc events; fails closed (a rules file that won't load refuses every join)
  - 39.1.3 Per-RPC validators - `Components/NetValidator` - size, calls per second, cooldown, ammo-style budget, host-only
  - 39.1.4 Hit claims and lag compensation - `Net/NetworkManager` - six server checks before any damage; the server alone applies damage (16.6.4)
  - 39.1.5 Unowned world objects - `AntiCheat/AntiCheat` - objects nobody owns belong to the server; "Players can claim it" opts in; refusals there are logged once and don't count as violations
  - 39.1.6 Kick filing - `Net/DedicatedServer` - `KickReporter` files `ac_reports` rows, nothing is banned automatically (16.5.4)
  - 39.1.7 Easy setup - `editor/AntiCheatSetup.hpp`, `editor/AntiCheatSetupUi.cpp` - three presets (Casual co-op, Competitive, Economy game), one-click Add Anti-Cheat (Add Component and the Network Manager), spawn list filled from the project's networked prefabs, and the Anti-cheat checklist (Inspector and Build Settings) with safe fix buttons
  - 39.1.8 Bans, audit log and packet ceiling - `AntiCheat/AntiCheatLog`, `Net/NetworkManager` - `banFile` (a ban request or `banAfterKicks` kicks writes a ban; refused at the join, survives a restart, hand-editable, read again within 2 s of a change), `auditLog` (local, players as a salted one-way tag), `maxPacketsPerSecond` (every packet type from a joined client counts); a dedicated server with the anti-cheat on keeps `okay_bans.txt` and `okay_anticheat_audit.log`
  - 39.1.9 Account, address and device bans - `AntiCheat/AntiCheatLog`, `engine/include/okay/AntiCheat/BanMatch.hpp`, `engine/include/okay/AntiCheat/AntiCheatHardware.hpp`, `Net/NetworkManager`, `Net/DedicatedServer` - ban file kinds `u:` (account), `ip:` (an IPv4 or IPv6 address or CIDR range, for everyone; the tool's default is 7 days because addresses are shared) and `hw:` (a device id: three per-game salted HMAC-SHA256 hashes of machine id, system volume serial and CPU name, matched when the machine part or two of three parts agree); each ban has a reason, `by` and an end; the device id travels only in the sealed join; a banned player is told the kind, reason and end; `AddBan` / `RemoveBan` / `BanPeer` / `BanIdentsOf` for game code; `--ban` / `--unban` / `--bans` for admins; a ban made during play kicks
- **Code:** `AntiCheat/AntiCheat`, `AntiCheat/AntiCheatLog`, `engine/include/okay/AntiCheat/BanMatch.hpp`, `Components/AntiCheatConfig`, `Components/NetValidator`, `Net/NetworkManager`, `Net/DedicatedServer`
- **API:** `BanList`, `BanList::Check`, `BanQuery`, `NetworkManager::AddBan`, `RemoveBan`, `BanPeer`, `BanIdentsOf`, `deviceId`, `SetDefaultDeviceId`, `okayac::DeviceId`, `okay::banmatch`, server flags `--ban`, `--unban`, `--bans`, `--hours`, `--reason`, `--by`, `--ban-file`, `AuditLog`, `.okayac` keys `banFile`, `auditLog`, `banAfterKicks`, `banHours`, `banOnRequest`, `maxPacketsPerSecond`, flags `--no-ban-file`, `--no-audit-log`, `AntiCheatSettings`, `NetworkManager::anticheat`, `SetCheatHandler`, `ClaimHit`, `ValidateHit`, `NetValidator`, scripts `net_anticheat`, `net_anticheat_load`, `net_violations`, `net_hit`, `net_budget`, server flags `--anticheat`, `--report-kicks`
- **Editor:** Inspector: Anti-Cheat Config (preset picker, checklist) and Net Validator; Add Component > Anti-Cheat (one click); Network Manager > Add Anti-Cheat; File > Build Settings > Anti-cheat checklist; File > Build Settings > Server page
- **Docs:** `docs/online/anticheat.md`, `docs/online/anticheat.md` (P1, Network hardening, Bans and the audit log, Gameplay validation, Exporting), `docs/online/anticheat.md` (audit table), `docs/online/multiplayer.md`
- **Tests:** `net_anticheat`, `net_anticheat_ph1`, `net_anticheat_ph4`, `net_anticheat_components`, `net_authority`, `net_lagcomp`, `anticheat_setup` (presets, checklist, export round trip), `anticheat_hard` (ban list, every ban kind, CIDR v4 / v6, fuzzy device match, the ban tool, a live server rereading the file, audit log, packet ceiling, identity binding, hostile-field fuzz), `anticheat_backend` (device ids: per game, no raw value sent)
- **Status:** Works - one test file per plan phase; every item of the 2026-10-26 hardening audit is on main (#351 to #394 per `git log`)
- **Open:** respawns are not replicated; checks only apply when `enabled`; defaults for scenes saved before the safe defaults keep encryption off; the easy-setup windows (presets, checklist) have unit tests but have not been run in the real editor; behavioural detection (speed over time, fly, accuracy, economy) is the opt-in detection engine in 39.12
- **Related:** 16.6, 16.11, 39.2, 39.12
- **Words:** anti-cheat, cheat, authority, allowlist, forged syncvar, hit claim, NetValidator, .okayac, violation, kick, speed hack, fire rate, ammo budget, ban, ip ban, cidr, hardware ban, device ban, account ban, unban
- **Seen as:** "forged syncvar", "rpc rejected", "hit rejected" in the log; players kicked for speed; clients can't spawn a prefab
- **Ask me like:** "which messages does the anti-cheat refuse?", "allow clients to spawn only crates", "ban this address range for a day", "ban a cheater's PC"

### 39.2 Transport security: encryption, replay protection, sealed join, host keys
- **System:** Network Security - Encrypts game traffic, blocks replayed packets and gives players signed passes to join servers.
  Home: `engine/include/okay/Net/SecureChannel.hpp`, `engine/include/okay/Net/SessionTicket.hpp`. Entry: `engine/include/okay/Net/SecureChannel.hpp`. Also called: SecureChannel, encryption, session tickets, sealed join.
- **What:** Making the network trustworthy even on an open connection: every packet sealed and numbered, replays refused, the join (name, password, token) sealed behind a key exchange, and a server that can prove its identity to pinned clients.
- **Parts:**
  - 39.2.1 Authenticated encryption - `Net/SecureChannel` - X25519 plus XChaCha20-Poly1305 (libsodium); a host with `encryption` on in a build without libsodium refuses to start
  - 39.2.2 Require encryption and replay window - `Net/NetworkManager` - `requireEncryption`: plaintext join refused, 8-byte sequence inside the ciphertext, 64-packet window, plaintext from joined clients dropped
  - 39.2.3 Sealed join - `Net/NetworkManager` - key hello (padded so it can't amplify), `JoinKey`, sealed Join; envelope byte and protocol version are authenticated data; an old server just gets a plaintext join after 2 s
  - 39.2.4 Pinned host keys - `Net/NetworkManager` - `SetHostIdentity(seed)` / `--host-key FILE`; a client with `pinnedHostKey` joins only a server signing with it and never falls back to plaintext
  - 39.2.5 Session cookie without encryption - `Net/NetworkManager` - a random 64-bit cookie on every client packet (Leave, State, Message, SyncVar, snapshots, channels, and now inputs, reliable and direct messages, Ready, receipts, ClockPong, Pong); a client that says so in its Join (`kJoinCapCookieAll`) must send it on all of them, so a forged address can't walk a player's pawn, chat as it or kick it; refusals counted in `CookieDrops()`; older clients keep working (their inputs and reliable messages stay unchecked)
  - 39.2.6 Join gating - `Net/NetworkManager` - encryption first, rate-limited password and sign-in checks (#365)
  - 39.2.7 Account token policy - `Net/NetworkManager` - the token goes only to hosts that say they check sign-ins (`authTokenToAnyHost` false by default, #320)
- **Code:** `Net/SecureChannel`, `Net/Packet`, `Net/NetworkManager`
- **API:** `NetworkManager::encryption`, `requireEncryption`, `pinnedHostKey`, `SetHostIdentity`, `authTokenToAnyHost`, `CookieDrops`, scripts `net_encrypt`, `net_pin_host`, `net_encrypted`, flags `--no-encryption`, `--host-key`
- **Editor:** Inspector: Anti-Cheat Config (Require encryption); the Network Manager inspector has no encryption field
- **Docs:** `docs/online/anticheat.md` (P2, Network hardening), `docs/online/dedicated-server.md`
- **Tests:** `net_crypto`, `net_anticheat_p2`, `net_anticheat_ph3`, `net_token_policy`, `net_auth`, `net_hardening`, `net_cookie_spoof`
- **Status:** Works - phases 2 and 3 have dedicated tests; throwaway keys are made at test time
- **Open:** the main Ubuntu job still installs no libsodium-dev (unchanged: it is an existing job); the new `anticheat-crypto` CI job installs it, fails if configure does not enable it, runs these tests and fails if any prints its "built without libsodium" branch (written here, not yet run on a GitHub runner); without a pinned key a sealed join stops listeners but not a man in the middle (documented)
- **Related:** 16.1, 39.3, 18.3
- **Words:** encryption, libsodium, sealed, replay, sequence number, key exchange, pinned host key, man in the middle, session cookie, requireEncryption, join gating
- **Seen as:** "encryption required"; a join refused with "no encryption" or a pinned-key mismatch; an old client can't join a server with replay protection
- **Ask me like:** "make the server require encryption", "pin my server's key in the client"

### 39.3 Session tickets and the ticket service
- **System:** Network Security
- **What:** A short-lived signed "this account may join this server" pass. A Supabase Edge function signs it after checking the login and anti-cheat bans; the game server checks it with only a public key, so it needs no Supabase key and a banned player gets no ticket.
- **Parts:**
  - 39.3.1 Ticket format and verify - `Net/SessionTicket` - `okt1.<payload>.<signature>` (ed25519), `sub`, `aud`, `iat`, `exp` (at most 1 h, 60 s skew), optional `cnf` key binding; `SessionTicket::Sign` is for tests and tools only
  - 39.3.2 Server side policy - `AntiCheat/AntiCheat` - `ticketKey`, `ticketAudience` (required with a key), `ticketAnyAudience`; one connection per account (a second join replaces the first)
  - 39.3.3 Edge function - `supabase/functions/session-ticket/index.ts`, `supabase/functions/session-ticket/bans.ts` - checks login (`/auth/v1/user`), calls `ac_ban_check` (account, machine hash, fuzzy device parts, every address its proxies report; falls back to `ac_is_banned` without `anticheat_bans.sql`) with its own service key, answers 403 banned with the kind, reason and end, 503 if the ban check fails, else a ticket with `OKAY_TICKET_TTL` (600 s default, 3600 max) and the service clock (`iat`); records the machine hash with `ac_note_device` (best effort)
  - 39.3.4 Signing code - `supabase/functions/session-ticket/ticket.ts` - Web Crypto only; must match `SessionTicket::Verify` byte for byte
  - 39.3.5 Key maker and self-test - `supabase/functions/session-ticket/make_key.ts`, `supabase/functions/session-ticket/ticket_test.ts` - the owner runs `make_key.ts`; the seed is the private key and never goes in git, a build or chat
  - 39.3.6 Client request - `engine/include/okay/AntiCheat/AntiCheatBackend.hpp`, `engine/include/okay/AntiCheat/TicketClient.hpp`, `engine/include/okay/AntiCheat/TicketJoin.hpp` - the checked POST (`SessionTicket`) and `ParseTicket`; `Client::Acquire` (retries, 401 renew, banned is final, clock skew from `iat`, expiry, cache of unbound tickets); `Decide` (`mode off/optional/required`, `okay_tickets.cfg`); `NetworkManager::SetJoinGate` runs it before every `StartClient` / `JoinViaRelay`; the player installs it and the launcher checks before it starts a game to join
- **Code:** `Net/SessionTicket`, `supabase/functions/session-ticket/index.ts`, `supabase/functions/session-ticket/ticket.ts`, `supabase/functions/session-ticket/bans.ts`, `supabase/functions/session-ticket/make_key.ts`, `supabase/functions/session-ticket/ticket_test.ts`, `engine/include/okay/AntiCheat/AntiCheatBackend.hpp`, `engine/include/okay/AntiCheat/TicketClient.hpp`, `engine/include/okay/AntiCheat/TicketJoin.hpp`
- **API:** `SessionTicket::Verify`, `NetworkManager::SetAuthToken`, `TicketBinding`, `SetJoinGate`, `LastJoinRefusal`, `okayac::ticket::Client`, `Decide`, `okay_tickets.cfg`, `.okayac` keys `ticketKey`, `ticketAudience`, `ticketAnyAudience`, env `OKAY_TICKET_SEED`, `OKAY_TICKET_PUBLIC_KEY`, `OKAY_TICKET_TTL`
- **Editor:** none
- **Docs:** `docs/online/anticheat.md` (P2: session tickets, The ticket service)
- **Tests:** `net_anticheat_p2` (verifies tickets the TypeScript signer made, per docs), `anticheat_backend`, `ticket_client` (scripted service plus a real local HTTP service, a real ticket-requiring server and the join gate), CI job `ticket-and-script-tests` (`ticket_test.ts` on Node 22)
- **Status:** Partial - the whole flow is wired and tested against a fake local service (player and launcher call the ticket request before joining; banned answers refresh `ac_my_bans`); the function is not deployed, so it has never run against the real service
- **Open:** deploy the function and create the key pair (the owner's step, ROADMAP "Waiting on the owner"), then put an `okay_tickets.cfg` with `mode required` next to each game that joins ticket servers; the join waits for the ticket request (up to about 12 s, no repaint meanwhile); a server does not announce that it needs tickets, so the client goes by its own config (without the file a game joins without a ticket and the server refuses it); the launcher's early ban check runs only when the config is beside the launcher or the scene; the Windows native HTTP path has no per-request timeout of its own
- **Related:** 39.6, 39.7, 17.2, 41.6
- **Words:** session ticket, okt1, ed25519, ticket service, Edge function, Supabase, ticketKey, ticketAudience, cnf, key binding, ban at ticket issue, OKAY_TICKET_SEED
- **Seen as:** "server misconfigured: ticketKey without ticketAudience"; a banned player can still join a server that doesn't require tickets; a ticket rejected as expired
- **Ask me like:** "set up the ticket service", "why can't I join a ticket server?"

### 39.4 Client integrity: signed manifest and launch check
- **System:** OkayGuard
- **What:** Builds carry `Data/manifest.json` listing every shipped file's size and SHA-256, signed with ed25519 when the owner has a key. The launcher and the player check the install against it before a game starts. Off by default; Report logs, Enforce refuses.
- **Parts:**
  - 39.4.1 Manifest writer - `engine/include/okay/AntiCheat/AntiCheatIntegrity.hpp` - `WriteBuildManifest` (called by the editor's Build Game), `SignIntegrity`, `LoadSigningKey` from `OKAY_AC_SIGNING_KEY_FILE` or `OKAY_AC_SIGNING_KEY`
  - 39.4.2 Verifier - `engine/include/okay/AntiCheat/AntiCheatIntegrity.hpp` - `VerifyInstall` fails on a missing or changed file, an unlisted program file (`.exe`, `.dll`, `.asi`, hidden ones too), a linked file or folder, a bad signature, or an untrusted signer
  - 39.4.3 Start decision - `engine/include/okay/AntiCheat/AntiCheatIntegrity.hpp` - `DecideStart` and `CheckLaunch`: Off, Report or Enforce from the build (`anticheat=` in `game.okayconfig`), `OKAY_ANTICHEAT` (stricter only) and trusted keys
  - 39.4.4 Ed25519 and SHA-512 - `engine/include/okay/AntiCheat/AntiCheatCrypto.hpp` - libsodium when present, otherwise our own `okay::crypto` (the TweetNaCl-derived port is deleted) with libsodium's extra checks (canonical S, no small-order R or key); `okay::crypto` is not yet reviewed from outside; tested against RFC 8032 vectors and a recorded transcript of the old port's answers
  - 39.4.5 File hashing and safe paths - `shared/OfficialGame.hpp` - `okayofficial::Verify` (size plus SHA-256) and path checks shared with the official-game updater
  - 39.4.6 Launcher and player hooks - `launcher/main.cpp` (L1181), `player/PlayerRun.cpp` (L1405) - launcher checks the official game and library games with a `game.okayconfig`; the player checks before anything loads; a player built with trusted keys needs a valid signed manifest and takes its mode from it
  - 39.4.7 Build Settings option - `editor/main.cpp` (Output > Anti-cheat) - Off, Report, Enforce; writes `anticheat=`
- **Code:** `engine/include/okay/AntiCheat/AntiCheatIntegrity.hpp`, `engine/include/okay/AntiCheat/AntiCheatCrypto.hpp`, `shared/OfficialGame.hpp`, `launcher/main.cpp`, `player/PlayerRun.cpp`
- **API:** `okayac::Mode`, `VerifyInstall`, `CheckLaunch`, `DecideStart`, `WriteBuildManifest`, `ed25519::Verify`, env `OKAY_ANTICHEAT`, `OKAY_AC_TRUSTED_KEY` (local test builds only)
- **Editor:** File > Build Settings > Output > Anti-cheat
- **Docs:** `docs/online/anticheat.md` (P3: client integrity, The manifest, Keys, Crypto, Limits)
- **Tests:** `anticheat_integrity`, `official_game`
- **Status:** Partial - the code and its tests are complete; whether the released launcher trusts any key depends on the repository variable `OKAY_AC_TRUSTED_KEYS` (the release only warns when it is empty), so by default this is telemetry; client-side checks can always be patched out (docs "Limits")
- **Open:** set `OKAY_AC_TRUSTED_KEYS` so the check becomes a failure (planned in `release.yml`); hashing every file costs time on big games; a build without libsodium uses `okay::crypto`, which has not had its outside review
- **Related:** 17.13, 17.14, 18.6, 39.7
- **Words:** integrity, manifest.json, signed manifest, ed25519, SHA-256, tampered build, launch check, Report, Enforce, trusted keys, game.okayconfig, anticheat=
- **Seen as:** "The game refuses to start" after editing a file; a launcher warning in report mode; a proxy `version.dll` next to the exe is flagged
- **Ask me like:** "sign my build and enforce the check in the launcher", "why does the launcher refuse my modded game?"

### 39.5 Runtime checks and the clock heartbeat
- **System:** OkayGuard
- **What:** Checks that run while a game plays on Windows: a debugger, an unknown loaded module, and a game clock that runs fast or slow (speed hacks). The decision logic is plain code tested everywhere; the probes are Windows-only.
- **Parts:**
  - 39.5.1 Debugger check - `engine/include/okay/AntiCheat/AntiCheatChecks.hpp` - `IsDebuggerPresent` and `CheckRemoteDebuggerPresent` every 5 s
  - 39.5.2 Module allowlist - `engine/include/okay/AntiCheat/AntiCheatChecks.hpp` - Windows folder, the game's own manifest-listed files and the Steam and Discord overlays are allowed; anything else is reported once (false positives from overlays and recorders, so Report first)
  - 39.5.3 Local clock heartbeat - `engine/include/okay/AntiCheat/AntiCheatChecks.hpp` - `ClockHeartbeat` with an HMAC challenge against a clock NTP can't step; 5 s windows, flagged past 5%, three in a row
  - 39.5.4 Runtime guard - `engine/include/okay/AntiCheat/AntiCheatChecks.hpp` - `RuntimeGuard` runs the probes from the player's frame loop
  - 39.5.5 Server-verified heartbeat - `AntiCheat/ClockCheck` - the server as verifier over the network (`maxClockDrift`); a client that never answers is flagged after 10 s
- **Code:** `engine/include/okay/AntiCheat/AntiCheatChecks.hpp`, `AntiCheat/ClockCheck`
- **API:** `okayac::ClockHeartbeat`, `AnswerChallenge`, `RuntimeGuard`, `ModuleAllowlist`, `.okayac` key `maxClockDrift`
- **Editor:** Build Settings tooltip warns about false positives
- **Docs:** `docs/online/anticheat.md` (The runtime checks, Limits)
- **Tests:** `anticheat_checks`, `net_anticheat_ph3`
- **Status:** Partial - logic tested on every platform; the Windows probes themselves can't run in CI; local checks are bypassable, the server-verified version is the strong one
- **Open:** no kernel driver, memory scanning or obfuscation (by design); older clients never answer the heartbeat, so turn `maxClockDrift` on only when every player has the update
- **Related:** 16.6.6, 39.4, 39.6
- **Words:** debugger, loaded module, DLL injection, speedhack, clock drift, heartbeat, RuntimeGuard, allowlist, ClockHeartbeat, challenge response
- **Seen as:** the game closes in Enforce mode with "debugger detected"; an overlay is reported as an unknown module; "clock drift +50%" for a player
- **Ask me like:** "why was RTSS flagged?", "turn on the server clock check"

### 39.6 Reports, bans, appeals and the hardware hash
- **System:** OkayGuard
- **What:** The human side of anti-cheat: players report cheaters, games report what their checks found, admins ban an account or a machine, players see and appeal their bans. Everything is enforced by Supabase row-level security and logged to `admin_log`.
- **Parts:**
  - 39.6.1 Backend calls - `engine/include/okay/AntiCheat/AntiCheatBackend.hpp` - every call is built as a `Request` and its answer parsed by a plain function, so both are unit tested without a server
  - 39.6.2 SQL schema - `docs/sql/anticheat.sql` - `ac_reports`, `ac_report_servers`, `ac_bans`, `ac_appeals`; `ac_is_banned` (ticket service and admins only), `ac_my_bans`, `ac_file_appeal` (one waiting, 3 per ban), `ac_purge_old()` (90-day retention, `pg_cron` job if available); abuse limits (`ac_rate_hit`: reports 20/h and 60/day, duplicates, dismissed-report pause, appeals 1/h and 5/day, lookups 120/h); ban evasion (`ac_devices`, `ac_note_device`, `ac_linked_accounts`, `ac_ban_with_devices`); an append-only `ac_audit` of every ban, appeal and review change including SQL-editor ones, trimmed by `ac_purge_audit()` after a year
  - 39.6.3 Hardware hash - `engine/include/okay/AntiCheat/AntiCheatHardware.hpp` - HMAC-SHA256 of machine id, volume serial and CPU brand with a salt (`OKAY_AC_HW_SALT`); no machine id means no hash, so such a player is banned by account only
  - 39.6.4 Launcher admin pages - `launcher/main.cpp` (L12335-12860) - Admin > Anti-cheat: Reports, Bans (Ban, Unban with a reason), Appeals (Accept, Reject with a note)
  - 39.6.5 Player side - `launcher/main.cpp` (L12724-12860) - ban banner on every page, Appeal box, Report cheating in a chat's menu; a game with anti-cheat on files one `client_check` report per run
  - 39.6.6 Local SQL test - `tests/scripts/test_anticheat_sql.sh`, `tests/sql/test_anticheat.sql`, `tests/sql/test_anticheat_bans.sql`, `tests/sql/supabase_stub.sql` - runs `anticheat.sql` and `anticheat_bans.sql` on a throwaway local Postgres with a stand-in for Supabase's `auth` schema; never point it at a live database
  - 39.6.7 Address and device-part bans - `docs/sql/anticheat_bans.sql` - `ac_ip_bans` (CIDR, IPv4 and IPv6, 7 days by default, admins only by row-level security, audited), `ac_bans.hw_parts` and `ac_device_match` (fuzzy), `ac_ban_check` (kind, reason, end) for the ticket function; the owner runs it after `anticheat.sql`
- **Code:** `engine/include/okay/AntiCheat/AntiCheatBackend.hpp`, `engine/include/okay/AntiCheat/AntiCheatHardware.hpp`, `docs/sql/anticheat.sql`, `docs/sql/anticheat_bans.sql`, `launcher/main.cpp`, `tests/scripts/test_anticheat_sql.sh`, `tests/sql/test_anticheat.sql`, `tests/sql/supabase_stub.sql`
- **API:** `okayac::backend::Request`, `okayac::HardwareHash`, SQL `ac_is_banned`, `ac_my_bans`, `ac_file_appeal`, `ac_purge_old`, env `OKAY_SQL_TEST_PGHOST`, demo hooks `OKAY_UI_DEMO_ACVIEW`, `OKAY_UI_DEMO_ACBAN`
- **Editor:** none (launcher: Admin > Anti-cheat, ban banner, Report cheating...)
- **Docs:** `docs/online/anticheat.md` (The backend, In the launcher, Hardware hash, Retention, Setting it up)
- **Tests:** `anticheat_backend`, `anticheat_sql` (83 checks incl. audit, rate limits, spam guards, evasion, plus 25 for `anticheat_bans.sql`; CI job `sql-tests` runs it against a Postgres service container), `bans_test.ts` (Node 22, CI job `ticket-and-script-tests`)
- **Status:** Works - request and parse code is tested; the SQL is tested on a local Postgres (run here against Postgres 16) and, once the new `sql-tests` job has run on GitHub, in CI
- **Open:** the `sql-tests` CI job is new and has not run on a GitHub runner yet; the SQL has not been run on a real Supabase project (the stand-in is `tests/sql/supabase_stub.sql`); device links work only for players who send the hash and a new machine is a new identity, so evasion resistance is partial by nature; limits live in the database, so a game server calling PostgREST directly shares them; `anticheat_bans.sql` (address and device-part bans) has not been run on Supabase (the owner's step) and the launcher has no form for address or device-part bans yet (SQL editor or the server's `--ban`); the launcher admin and appeal UI still has no automated test and the admin pages do not yet call `ac_linked_accounts` / `ac_ban_with_devices` (SQL only); a "server_check" report kind is a one-word SQL change waiting on the owner (ROADMAP)
- **Related:** 17.9, 39.3, 16.5.4, 41.6
- **Words:** report, ban, unban, appeal, ac_reports, ac_bans, hardware hash, hw_hash, machine ban, admin_log, ban banner, Report cheating, retention
- **Seen as:** a ban banner on the launcher with an Appeal button; a new account on the same PC still banned; reports never appear for admins
- **Ask me like:** "ban this machine for a week", "what does an appeal look like for an admin?"

### 39.7 Trusted keys and signing keys at build time
- **System:** OkayGuard
- **What:** How public keys get into binaries and how private ones stay out. The launcher is built with the owner's trusted public keys; the editor signs with a private key from the environment; the CMake check refuses a malformed key list.
- **Parts:**
  - 39.7.1 Key list check - `cmake/OkayAntiCheatKeys.cmake` - `okay_ac_check_trusted_keys()` needs exactly 64 hex digits per key, comma separated, no empty entries; a bad list stops the configure instead of building a program that trusts nothing
  - 39.7.2 CMake options - `CMakeLists.txt` - `OKAY_AC_TRUSTED_KEYS` (launcher, official game only), `OKAY_AC_PLAYER_TRUSTED_KEYS` (a player of your own signed games), `OKAY_AC_HW_SALT`
  - 39.7.3 CI check of the check - `tests/anticheat_keys_check.cmake`, `tests/CMakeLists.txt` - `anticheat_keys_ok`, `anticheat_keys_two_ok` and five `anticheat_keys_bad_*` tests that must fail (`WILL_FAIL`)
  - 39.7.4 Release warning - `.github/workflows/release.yml` - warns in the log and job summary when the repository variable `OKAY_AC_TRUSTED_KEYS` is empty
  - 39.7.5 Key hygiene - `docs/online/anticheat.md` - two key pairs (dev and release), private halves outside the repo, `OKAY_AC_SIGNING_KEY_FILE`; small-order keys are refused
- **Code:** `cmake/OkayAntiCheatKeys.cmake`, `tests/anticheat_keys_check.cmake`, `CMakeLists.txt`, `.github/workflows/release.yml`
- **API:** `-DOKAY_AC_TRUSTED_KEYS=<hex>,<hex>`, `-DOKAY_AC_PLAYER_TRUSTED_KEYS`, `-DOKAY_AC_HW_SALT`, `OKAY_AC_SIGNING_KEY_FILE`, repository variable `OKAY_AC_TRUSTED_KEYS`
- **Editor:** none (the editor signs at Build Game when a key is in the environment)
- **Docs:** `docs/online/anticheat.md` (Keys: setup for the owner)
- **Tests:** `anticheat_keys_ok`, `anticheat_keys_two_ok`, `anticheat_keys_bad_*` (five generated names)
- **Status:** Works - the check and its tests are small and complete
- **Open:** the release only warns on an empty variable ("a warning for now; once the variable is set this becomes a failure"); no key has been created in the repo by design, so whether the owner set one is outside the repo
- **Related:** 39.4, 18.4, 41.2
- **Words:** trusted keys, OKAY_AC_TRUSTED_KEYS, public key, signing key, ed25519, hex, CMake check, key rotation, salt
- **Seen as:** CMake configure fails with "isn't an ed25519 public key"; the release log warns "No trusted anti-cheat keys"
- **Ask me like:** "add a second trusted key for rotation", "why does my configure fail on the key list?"

### 39.8 Relay hardening
- **System:** Relay Server
- **What:** The relay is reachable from the internet, so it trusts nothing: it forwards only host to client within one session, hands out unguessable slots, makes a spoofed hello useless, and caps everything.
- **Parts:**
  - 39.8.1 Session isolation - `Net/RelayServer` - data flows only between a session's host and its other peers, never peer to peer or across sessions (#254)
  - 39.8.2 Host secret - `Net/RelayProtocol` - a version-2 host gets a secret key; only a hello carrying it can host the code; version-1 keeps the old rule (voice calls)
  - 39.8.3 Address cookie - `Net/RelayServer` - a version-3 new peer first gets an HMAC cookie of its address and the minute and gets a slot only when it echoes it, so a spoofed source can't fill quotas
  - 39.8.4 Caps and rate limits - `Net/RelayServer` - 4,096 peers, 2,048 sessions, 32 peers per session, 64 peers and 16 sessions per address, 1,000 packets and 1 MB per second per peer, hellos 10 per second per address, random slots
  - 39.8.5 Legacy hellos - `relay/main.cpp` - `--legacy-hello=off` refuses version-1 and -2 hellos; now the default, `=on` re-allows them
  - 39.8.6 Welcome nonce - `Net/RelayProtocol` - a version-4 game puts a random nonce in its hellos and ignores any welcome that doesn't echo it, so a forged welcome can't pair, redirect or end a session; an older relay needs `allowUnverifiedRelay`
  - 39.8.7 Flow caps and hello-table protection (SEC1) - `Net/RelayServer` - 8 MiB/s forwarded per IP address and 16 MiB/s per session (two-second burst; loopback exempt from the address cap), and a hello table that is pruned exactly and falls back to one shared allowance (2,000/s) when forged sources fill it, so new players can still join
- **Code:** `Net/RelayServer`, `Net/RelayProtocol`, `relay/main.cpp`
- **API:** `RelayServer::SetLegacyHello`, `kMaxPeers`, `kPacketsPerSecond`, `RelayRefused`, flag `--legacy-hello`
- **Editor:** none
- **Docs:** `docs/online/relay.md` (What the relay enforces), `docs/online/anticheat.md` (relay hosted games)
- **Tests:** `relay_security`, `net_relay_hardening`, `net_anticheat_ph2`, `net_relay`
- **Status:** Works - flood, isolation, cookie and slot cases are in `relay_security`; limits read in the header
- **Open:** whether the live relay runs the cookie version can't be told from the repo (ROADMAP item 7); launcher voice calls now send v3 hellos with a fallback to v1 (read in `VoiceChat.hpp`), so `--legacy-hello=off` is now the default
- **Related:** 16.14, 16.7
- **Words:** relay, hardening, cookie, hello, slot, flood, rate limit, session isolation, legacy hello, spoofed source
- **Seen as:** "relay refused"; a flood fills the relay; a stranger can't take over a code
- **Ask me like:** "turn legacy hellos off on the relay", "what limits does the relay enforce?"

### 39.9 Script and file path safety
- **System:** Game File Safety - Stops scripts, visual scripts and network spawns touching files outside the game. (The signed manifest and trusted keys, 39.4 and 39.7, moved to OkayAntiCheat in its round 2.)
  Home: `engine/include/okay/Core/SaveData.hpp`. Entry: `engine/include/okay/Core/SaveData.hpp`. Also called: PathSafety, path safety.
- **What:** Scripts and visual scripts come with downloaded game content, so every file name they pass to save, prefs, data, build or scene calls must stay inside the game's folders: no absolute paths, no `..`; saves land in the game's save folder. Prefabs that the network can spawn must be safe and registered.
- **Parts:**
  - 39.9.1 Safe relative path - `Core/SaveData` - `Save::IsSafeRelative(name)`
  - 39.9.2 OkayScript builtins - `Scripting/OkayScriptVM` - file-taking builtins call the check (L144)
  - 39.9.3 Visual script nodes - `VisualScript/NodesExtra` - the load-scene node refuses unsafe names; `Components/ActionList` does the same for `save_prefs` and scene actions
  - 39.9.4 Safe network spawns - `AntiCheat/AntiCheat` - only registered prefabs may be network-spawned (#351)
  - 39.9.5 Launcher shell guard - `launcher/main.cpp` (L233) - `ShellSafeUrl` allows only plain http(s) URL characters before a URL reaches the browser or cmd (downloads no longer start curl, wget or PowerShell)
- **Code:** `Core/SaveData`, `Scripting/OkayScriptVM`, `VisualScript/NodesExtra`, `Components/ActionList`, `launcher/main.cpp`
- **API:** `Save::IsSafeRelative`, `ShellSafeUrl`
- **Editor:** none
- **Docs:** `docs/online/anticheat.md` (spawn allowlist)
- **Tests:** `script_paths`, `net_anticheat`
- **Status:** Works - `script_paths` runs scripts against absolute and `..` names in a temp folder
- **Open:** no test names `ShellSafeUrl` (launcher code, no unit test); paths inside built-in components other than scripts and actions were not audited here
- **Related:** 17.11, 13.1, 1.7
- **Words:** path traversal, absolute path, .., IsSafeRelative, script safety, sandbox, save folder, safe path, ShellSafeUrl
- **Seen as:** a script's file call returns false or does nothing for an absolute path; a downloaded game tries to write outside its folder
- **Ask me like:** "can a script read my home folder?", "add the path check to the new node"

### 39.10 Data packs and obfuscation
- **System:** Data Assets
- **What:** An optional light obfuscation of shipped scenes and config so players can't casually read or edit them in a text editor. Explicitly not DRM: the key is in the binary.
- **Parts:**
  - 39.10.1 Pack format - `Core/DataPack` - `OKP1` magic, nonce, FNV-1a 64-bit checksum, splitmix64 keystream XOR; the key is baked into the engine (`DefaultKey`)
  - 39.10.2 Use in Build Game - `editor/main.cpp` (`builder::Build`) - optional pack step; the player unpacks transparently at load
- **Code:** `Core/DataPack`, `editor/main.cpp`
- **API:** `DataPack::Pack`, `Unpack`, `DefaultKey`
- **Editor:** File > Build Settings (obfuscate data option)
- **Docs:** `docs/engine/save_games.md` (data packs are listed with saves in the old map)
- **Tests:** `datapack`
- **Status:** Basic - works as obfuscation only; the header says so
- **Open:** the key is the same in every build and the checksum is not cryptographic; do not describe this as encryption to users
- **Related:** 1.7, 18.6
- **Words:** data pack, DataPack, obfuscation, OKP1, scrambled scenes, tamper, xor, not DRM
- **Seen as:** scene files in a built game aren't readable as text; a modified pack fails its checksum
- **Ask me like:** "is the data pack encrypted?", "turn on data obfuscation for the build"

### 39.11 Account, backend and updater hardening
- **System:** Accounts
- **What:** The smaller defences around sign-in, Supabase and downloads, and the places where they are weak.
- **Parts:**
  - 39.11.1 Row-level security first - `docs/online/accounts.md`, `docs/sql/social.sql` - the Supabase key in builds is public, so every table is protected by RLS and SECURITY DEFINER functions; reactions are gated by `can_see_reaction_target`
  - 39.11.2 Never give a server the service key - `docs/online/anticheat.md` - servers hold only the ticket service's public key; `ac_is_banned` is callable by the ticket service and admins only
  - 39.11.3 Local account passwords - `Platform/Account/AccountService` - local backend stores PBKDF2-HMAC-SHA256 (600,000 rounds, `$pbkdf2-sha256$<rounds>$<hash>`, 16-byte salt from the OS CSPRNG, record file owner-only) and compares in constant time; accounts made by older versions (a chain of 50,000 SHA-256 rounds) still sign in and are re-hashed on that sign-in, as are records made with fewer rounds; remote auth sends secrets to curl through files, not argv
  - 39.11.4 Official game downloads - `shared/OfficialGame.hpp` - manifest is untrusted input, every path checked before joining to the install folder, size and SHA-256 verified, journaled swap
  - 39.11.5 Safe project delete - `shared/ProjectDelete.hpp` - never a drive root, home, launcher or projects folder
  - 39.11.6 Reference account server - `examples/account-server/server.py` - PBKDF2-HMAC-SHA256 with 600,000 rounds (older records upgraded at login), body cap (413 before reading), read timeout, per-IP rate limits and a username lock-out (429 with Retry-After), tokens that expire and are stored only as hashes (optional owner-only persistence), loopback by default; still says "not production-ready"
  - 39.11.7 Updater trust - `launcher/VersionsManager.cpp`, `shared/UpdateSignature.hpp`, `scripts/sign_index.py` - an ed25519 signature of `versions.json` (`versions.json.sig`) verified against `OKAY_UPDATE_TRUSTED_KEYS` built into the launcher and editor, two keys for rotation, a clear refuse-to-update error; off until the owner creates a key (a build without keys still accepts an unsigned feed); downloads still need the checksums the index lists
- **Code:** `Platform/Account/AccountService`, `shared/OfficialGame.hpp`, `shared/ProjectDelete.hpp`, `examples/account-server/server.py`, `shared/UpdateSignature.hpp`, `scripts/sign_index.py`, `docs/sql/social.sql`, `docs/sql/admin.sql`
- **API:** `okayofficial::Verify`, `AccountService::VerifyToken`, `SecureEquals`
- **Editor:** none
- **Docs:** `docs/online/accounts.md` (Security: the key is public), `docs/online/supabase-backend.md`
- **Tests:** `account` (PBKDF2 vectors, legacy upgrade), `official_game`, `project_delete`, `update_signature`, `sign_index_script`, `account_server_hardening`
- **Status:** Partial - the local password hash, the reference server and the signed-update code are fixed and tested; the update path is protected only once the owner creates a signing key and ships a launcher that trusts it (17.11); some weak spots remain
- **Open:** no signing key exists yet, so today's feed is unsigned and every shipped launcher accepts it (signing protects only builds that carry the key); a signed feed can still be replayed (no timestamp or expiry); the executables are not code-signed; the local account backend is a development fallback and 600,000 rounds costs about half a second per sign-in; `server.py` is still a reference server (JSON file, no TLS); the default Supabase URL and key sit in `CMakeLists.txt` (public by design, RLS protects the tables)
- **Related:** 17.2, 17.11, 17.14, 42.4
- **Words:** RLS, row level security, service_role, password hash, PBKDF2, SHA-256, constant time, updater signing, SECURITY DEFINER, secrets, curl
- **Seen as:** a token or key in a log; a download from a hostile server being trusted; weak local passwords
- **Ask me like:** "list the weak spots in the account code", "sign the updater with the anti-cheat key"

### 39.12 Detection engine: behavioural detectors, risk score, evidence export
- **System:** OkayGuard
- **What:** An opt-in server-side layer that watches what clients claim over time (positions, aim, shots, counters, packets), keeps a decaying risk score per player and escalates through log, flag, rate-limit, shadow-restrict, kick and ban request. It uses only what the server saw and its own physics, so it cannot be patched out of a client; it cannot see anything the server never receives. Off unless `detect.enabled`.
- **Parts:**
  - 39.12.1 Movement detectors - `AntiCheat/CheatDetect` - speed over 0.5 / 2 / 6 s windows plus a lag-tolerant travel budget, teleport, fly and hover (gravity violation), wall climb, no-clip (server linecast against static colliders), ghost movement (moving with no input), jump rate
  - 39.12.2 Combat detectors - `AntiCheat/CheatDetect`, `Net/NetworkManager` - fire rate per weapon definition, accuracy and headshot ratio over a sliding window, aim snap then hit, shots through walls, damage above the weapon maximum, hits outside lag-compensated reach
  - 39.12.3 Economy and state detectors - `AntiCheat/CheatDetect` - counters claimed above what server-known grants explain (client SyncVar writes of watched keys are checked automatically), duplicated unique items and acquisition bursts, ability use before its cooldown
  - 39.12.4 Network detectors - `AntiCheat/CheatDetect`, `Net/NetworkManager` - message-rate bursts, replayed packets (the secure channel's window feeds it), malformed input, repeated corrections and a tick going backwards, a game clock off the server's
  - 39.12.5 Suspicion model - `AntiCheat/CheatDetect` - evidence records (kind, value, threshold, tick, state snapshots), per-kind weights, decay by half-life, confirmations for soft detectors, a response ladder with release and latched kick / ban request, risk kept for 5 minutes across a rejoin
  - 39.12.6 False-positive protection - `AntiCheat/CheatDetect` - grace after teleport, respawn, lag spike, host migration and join; ping-scaled tolerance; stale-input tolerance; `NoteSpeedBoost`, `NoteExternalForce`, `NoteFlightAllowed`
  - 39.12.7 Evidence bundle - `AntiCheat/CheatDetect` - `EvidenceBundle` JSON (size capped, tokens redacted, no account or address unless opted in) and a parser for hostile input; `AntiCheatKick` carries `risk`, `banRequested` and `evidence`
  - 39.12.8 Cheat simulation harness - `tests/test_anticheat_sim.cpp` - scripted cheating and honest players against the engine (seeded, fake time) and against a real server; prints detection and false-positive rates
  - 39.12.9 Evidence on kick reports - `Net/DedicatedServer`, `engine/include/okay/AntiCheat/AntiCheatBackend.hpp`, `docs/sql/anticheat.sql` - `KickReporter` attaches the kick's bundle (re-written without account / address unless `includeIdentifiers`, 16 KiB cap, must be a JSON object) to the `server_kick` report for a kick or a ban request; `ac_reports.evidence jsonb` (size check, kept only from `ac_report_servers` accounts, frozen on review, admins read only)
  - 39.12.10 Admin views: linked accounts, ban with devices, evidence - `engine/include/okay/AntiCheat/AntiCheatAdminTools.hpp`, `launcher/main.cpp` - Admin > Anti-cheat: "Linked accounts" (`ac_linked_accounts`), the Ban dialog's "every machine this account used" (`ac_ban_with_devices`, shows how many bans it made), "Evidence" on a server-kick report; requests and row parsing are plain functions
  - 39.12.11 Editor inspector - `AntiCheat/DetectInspector.hpp`, `editor/main.cpp` - Anti-Cheat Config > Detection engine: master switch, Observe mode (kickAt, banAt, shadowAt, rateLimitAt to 0; restores on untick), about 30 grouped numbers with tooltips from the docs, and a text box of every `detect.*` line (Apply text checks all of it)
  - 39.12.12 Bot / macro heuristic - `AntiCheat/CheatDetect`, `Net/NetworkManager` - `input_regularity`: one button pressed 20 times at a steady gap (spread under 4%), timed on the player's own input tick; Fire and Alt Fire off by default (auto-fire is regular on purpose); `detect.regularity*` keys
- **Code:** `AntiCheat/CheatDetect`, `AntiCheat/AntiCheat`, `Net/NetworkManager`, `Net/DedicatedServer`, `AntiCheat/DetectInspector`, `Scene/SceneSerializer`, `engine/include/okay/AntiCheat/AntiCheatBackend.hpp`, `engine/include/okay/AntiCheat/AntiCheatAdminTools.hpp`, `docs/sql/anticheat.sql`, `launcher/main.cpp`, `editor/main.cpp`
- **API:** `DetectSettings`, `CheatDetector`, `AntiCheatSettings::detect`, `AntiCheat::detector`, `onDetectResponse`, `EvidenceBundle`, `BundleOptions`, `NetworkManager::AntiCheatKick`, `KickReporter::includeIdentifiers`, `okayac::backend::FileServerKick` (evidence), `LinkedAccounts`, `BanWithDevices`, `okay::detectui`, `.okayac` keys `detect.*` (`detect.enabled`, `detect.maxSpeed`, `detect.weapon`, `detect.ability`, `detect.economy`, `detect.kickAt`, `detect.weight.<detector>` ...)
- **Editor:** Anti-Cheat Config > Detection engine (switch, Observe mode, grouped numbers with tooltips, a text box of the `detect.*` lines); a rules file replaces the inline settings when it loads. Launcher: Admin > Anti-cheat (linked accounts, ban with devices, evidence)
- **Docs:** `docs/online/anticheat.md` (Detection engine)
- **Tests:** `cheat_detect`, `anticheat_sim`, `anticheat_wiring`, `anticheat_hard` (input regularity), `anticheat_sql` (needs a local Postgres)
- **Status:** Works - every detector has a unit test and a simulated cheat; in the harness all 880 cheating runs are flagged and none of 410 honest runs (high ping, loss, lag spikes, respawns, skilled shooters, traders) are; not run against real networks or a shipped game
- **Open:** thresholds are tuned on a network model and loopback, not on real players (use observe mode first); the headshot flag, economy grants, item acquisition and cooldown uses must be reported by game code (`OnShot`, `OnGrant`, `OnItemAcquire`, `OnAbility`); the editor inspector covers about 30 of the numbers and a text box for the rest (no per-weapon / per-weight widgets); a bundle is only attached to kick reports from `--report-kicks` (not to player reports); the launcher's linked-accounts and ban-with-devices screens were compile-checked, not run against a live backend; a cheat that stays inside the tolerances, or only reads data (wall-hack, radar), is invisible
- **Related:** 39.1, 39.5, 39.6, 16.6
- **Words:** observe mode, linked accounts, ban with devices, evidence column, detection engine, risk score, evidence bundle, suspicion, behavioural anti-cheat, speed hack, fly hack, no-clip, aimbot, rapid fire, teleport hack, wall hack, duplication, false positive, shadow restrict, ban request, detect.enabled
- **Seen as:** a player kicked with a risk score and evidence in the kick report; "speed window", "teleport", "through wall" evidence in the log; honest players with bad ping flagged when the thresholds are too tight
- **Ask me like:** "turn on behavioural anti-cheat for my shooter", "why was this player flagged?", "export the evidence for a report", "what is the false-positive rate?"

### 39.13 Cheat simulator and hardening audit
- **System:** OkayGuard
- **What:** A self-test the owner can run: a server on the same machine with the anti-cheat on, and a rogue client made of raw packets that cheats on purpose (speed, teleport, NaN and huge numbers, a server-only variable, a message flood, a fake weapon, a perfectly timed button, a ban that survives a restart, inputs forged from a real player's address), next to a normal client that must be left alone. It prints what was caught, the ban list and the audit log it wrote. The audit of the 2026-10-26 hardening list and the server-side topics is `docs/online/anticheat.md`.
- **Parts:**
  - 39.13.1 The simulator - `AntiCheat/CheatSim` - `RunCheatSim`, ten server steps (plus OkayAntiCheat's six rule-pack, detector and enforcement steps), a fresh server each, the rogue is raw UDP, the normal client is a real `NetworkManager`; plain (not encrypted) packets, except the `bans` step (account, address-range and device bans through sealed joins of real clients)
  - 39.13.2 Where to run it - `Net/DedicatedServer`, `player/PlayerRun.cpp` - `OkaySpacePlayer.exe --server --cheat-sim [--log FILE]`, `--cheat-sim-only LIST`, env `OKAY_CHEAT_SIM`; needs no game, window or scene; exit code 0 when everything was caught
  - 39.13.3 Status table - `docs/online/anticheat.md` - every audit item and topic with its status and proof
- **Code:** `AntiCheat/CheatSim`, `Net/DedicatedServer`, `player/PlayerRun.cpp`
- **API:** `okay::RunCheatSim`, `CheatSimOptions`, `CheatSimReport`, flags `--cheat-sim`, `--cheat-sim-only`, env `OKAY_CHEAT_SIM`
- **Editor:** none
- **Docs:** `docs/online/anticheat.md` (The cheat simulator), `docs/online/anticheat.md`, `docs/try_it.md`
- **Tests:** `anticheat_hard` (runs all eight steps and checks the files)
- **Status:** Partial - works headless on Linux over loopback; never run on Windows or a real network
- **Open:** the cheating steps' packets are not encrypted, so the encryption path is exercised only by the `bans` step's sealed joins; the thresholds of the new checks are tuned only on the simulator
- **Related:** 39.1, 39.12, 16.5
- **Words:** cheat simulator, rogue client, self-test, --cheat-sim, OKAY_CHEAT_SIM, ban list, audit log, hardening audit, try it
- **Seen as:** lines marked CAUGHT or MISSED in a log; `Result: 8 of 8 cheats caught`
- **Ask me like:** "how do I see the anti-cheat catch a cheater?", "which hardening items are done?"

### 39.14 Rules database, client detectors, enforcement levels and evidence log
- **System:** OkayGuard
- **What:** A signed rule pack (data, not code) that can be updated without rebuilding the game, user-mode client detectors driven by it (memory handles held by other programs, the game's own code patched in memory, injected code, files changed at run time, listed drivers), a server-side recorded-macro check, per-rule and per-game enforcement levels (log, warn, block, disconnect, ban) with false-positive protection (client findings never ban, developer tools only warn, repeats and cooldowns, bans only temporary and only on two server rules, developer mode), and a hash-chained evidence log stored locally and in OkayBackend.
- **Parts:**
  - 39.14.1 Rule packs - `engine/include/okay/AntiCheat/RulePack.hpp`, `tools/okayac-rules/main.cpp` - `okayac-rules/1` text format, Ed25519 signature through `okayac::ed25519` (libsodium in releases), rule keys built in with `-DOKAY_AC_RULES_KEYS` (dev builds: `OKAY_AC_RULES_KEY`), `RulePackStore` keeps the last good pack and refuses older versions, built-in rules for every detector and `srv.<kind>` for the server's detectors, the `okayac-rules` build / sign / verify tool
  - 39.14.2 Client detectors - `engine/include/okay/AntiCheat/ClientDetectors.hpp` - `CheckProcessAccess`, `CodeIntegrity` (PE sections with relocations on Windows, r-x mappings on Linux), `CheckInjectedModules`, `CheckExecPrivate`, `CheckThreads`, `FileRecheck`, `CheckDrivers`, `SystemClientProbes`, `ClientScanner`; findings carry a rule id and minimal evidence only
  - 39.14.3 Enforcement - `engine/include/okay/AntiCheat/Enforcement.hpp`, `Net/NetworkManagerEnforce.cpp` - `EnforcementPolicy::Decide`, `.okayac` `enforce.*` keys, client findings on `__ac/sig`, warnings on `__ac/warn` (a toast in the player), block = refused at the next join, disconnect = kick, ban = a temporary ban on the server's list (24 h at most)
  - 39.14.4 Evidence log - `engine/include/okay/AntiCheat/IncidentLog.hpp`, `docs/sql/anticheat_incidents.sql` - one hash-chained (optionally HMAC-signed) record per decision, size caps, rotation, retention; `ac_incidents` table (report servers insert, admins read, 90-day purge)
  - 39.14.5 Server validation - `AntiCheat/CheatDetect` - `macro_pattern` (a replayed recording of several buttons), `detect.economy <key> <rate> <maxStep>`; behaviour thresholds can come from the rule pack
  - 39.14.6 The player - `player/PlayerRun.cpp` - loads the cached, shipped (`Data/anticheat_rules.okayacrules`) or fetched (`releases/anticheat/rules/<game>.okayacrules`) pack, runs the scanner, logs findings in `anticheat.log` and sends them to the match's server
- **Code:** `AntiCheat/RulePack`, `AntiCheat/ClientDetectors`, `AntiCheat/Enforcement`, `AntiCheat/IncidentLog`, `AntiCheat/CheatDetect`, `Net/NetworkManagerEnforce.cpp`, `tools/okayac-rules/main.cpp`
- **API:** `okayac::RulePack`, `ParseRulePack`, `SignRulePack`, `VerifyRulePack`, `RulePackStore`, `RuleKeys`, `BuiltInRules`, `okayac::ClientScanner`, `SystemClientProbes`, `okayac::EnforcementPolicy`, `EnforcementConfig`, `okayac::IncidentLog`, `NetworkManager::ReportAntiCheatSignal`, `SetAntiCheatDecisionHandler`, `SetAntiCheatRuleKeys`, `SetAntiCheatIncidentSink`, `AntiCheatWarning`, `.okayac` keys `enforce.*`, `rulePack`, `incidentLog`, `incidentDays`, `detect.macroPatternRepeats`, CMake `OKAY_AC_RULES_KEYS`, env `OKAY_AC_RULES_KEY`, `OKAY_AC_RULES_SIGNING_KEY`, `OKAY_AC_INCIDENT_KEY`, `OKAY_AC_NO_RULES_FETCH`
- **Editor:** none yet (the settings are `.okayac` keys; the Build Settings section is round 8, Claude 3's lane)
- **Docs:** `docs/online/okay_anticheat.md` (section 12), `docs/online/anticheat_rules_example.txt`, `docs/try_it/ac-detect-okayac-rules-detectors-enforcement.md`
- **Tests:** `anticheat_rules`, `anticheat_detectors`, `anticheat_rules_tool`, `anticheat_hard` (the simulator's six new steps), `anticheat_sql` (evidence-log checks), `anticheat_deps` (the engine-independent core)
- **Status:** Partial - built and tested on Linux (real probes against the test process); the Windows probes are compile-checked with MinGW only, never run on Windows
- **Open:** Windows probes unverified; newer Windows 11 hides handle owners from programs without admin rights (the handle detector then says nothing); no thread-start or driver detection on Linux; no Build Settings section; the C SDK does not expose the detectors yet; signing key and rule keys are owner steps
- **Related:** 39.1, 39.4, 39.5, 39.12, 39.13
- **Words:** rule pack, detection rules, signed rules, remote update, rollback, handle, memory patch, code injection, exec memory, driver, macro, enforcement level, warn, block, disconnect, temporary ban, dev tool, developer mode, evidence log, incident
- **Seen as:** `[anti-cheat] rules: accepted version N` and `[anti-cheat] finding: <rule> ...` in `anticheat.log`; `enforce who=<tag> rule=...` in the server audit log; `okay_anticheat_incidents.log` next to a dedicated server
- **Ask me like:** "add a new cheat to the detection rules without a rebuild", "warn instead of kicking for debuggers", "what does the anti-cheat collect?"

### 39.15 OkayGateway: our own API gateway in front of the Supabase backend
- **System:** OkayGateway - one checked door to the online backend: who may call what, how often and with how much data, and a log of every refusal.
  Home: `supabase/functions/okay-gateway/gateway.ts`. Entry: `supabase/functions/okay-gateway/routes.ts`. Also called: API gateway, okay-gateway, gateway.
- **What:** A Supabase Edge Function (our TypeScript, no SDK) with versioned routes (`/v1/...`) in five separate groups: public (status, version, pointers to the downloads; the files themselves are read straight from the public bucket), auth (a signed-in session checked by Supabase Auth, plus site and anti-cheat bans), developer (scoped, revocable API keys stored only as an HMAC), internal (our own services, HMAC-signed with a timestamp and a single-use nonce) and admin (a role rank here, the permission re-checked in the database, every action in `admin_log`). One table lists every route's group, role or scope, rate limits and largest body. Rate limits per address, account, key and service live in Postgres with a growing block time; a security log turns bursts, failed sign-ins, key misuse, replays and admin probing into incidents that block the subject for 15 minutes. The SQL also locks down storage (players write and list only their own folder; release buckets are public read, no client writes) and, in rollout step 3, removes the direct table writes admin actions used.
- **Parts:**
  - 39.15.1 The route table - `supabase/functions/okay-gateway/routes.ts` - every route: group, rank, permission, scope, per-address and per-caller limits, max body, fields
  - 39.15.2 The gateway - `supabase/functions/okay-gateway/gateway.ts`, `supabase/functions/okay-gateway/index.ts` - versions, groups, session check (shape, then `/auth/v1/user`, then `gw_user_state` and session-ticket's `checkBans`), API keys, signed service calls, admin gate, rate limits, the security log
  - 39.15.3 Validation and crypto - `supabase/functions/okay-gateway/validate.ts`, `supabase/functions/okay-gateway/gwcrypto.ts` - strict content types, size limits before reading, unknown fields refused, control characters refused; Web Crypto HMAC-SHA256, key format `okk_<id>_<secret>`, the signing canonical form
  - 39.15.4 Database - `docs/sql/gateway.sql` - `gw_api_keys`, `gw_scopes`, `gw_rate_buckets`, `gw_nonces`, `gw_security_log` (append-only), `gw_incidents`, the checked `gw_admin_*` functions, the two permissions `gateway.keys` and `gateway.security`, storage rules, `gw_rls_audit()`; service role only
  - 39.15.5 Lockdown (rollout step 3) - `docs/sql/gateway_lockdown.sql` - drops the client write rules on `site_bans`, `profile_badges`, `profiles` (staff verify) and `app_config`
  - 39.15.6 Clients - `engine/include/okay/Platform/Admin.hpp`, `engine/include/okay/Platform/Forums.hpp`, `engine/include/okay/Backend/SupabaseRoutes.hpp` - ban, unban, roles, verify and settings go to the gateway first; the old direct write only when Supabase says the gateway is not deployed; never after a refusal
  - 39.15.7 Secrets stay on the server - `scripts/check_shipped_secrets.py` - fails precheck and the Windows build when a service-role key, management token, gateway key or private key is in anything that ships
  - 39.15.8 Tools - `scripts/deploy-gateway.sh` (dry run unless `--apply`), `scripts/gateway_sign.py` (signs internal calls)
- **Code:** `supabase/functions/okay-gateway/gateway.ts`, `supabase/functions/okay-gateway/routes.ts`, `supabase/functions/okay-gateway/validate.ts`, `supabase/functions/okay-gateway/gwcrypto.ts`, `supabase/functions/okay-gateway/index.ts`, `docs/sql/gateway.sql`, `docs/sql/gateway_lockdown.sql`, `scripts/check_shipped_secrets.py`, `scripts/deploy-gateway.sh`, `scripts/gateway_sign.py`
- **API:** `/functions/v1/okay-gateway/v1/{public,auth,dev,internal,admin}/...`, `okay::backend::supabase::routes::Gateway`, `GatewayMissing`, `okay::Admin::LastGatewayError`, settings `OKAY_GATEWAY_KEY_PEPPER`, `OKAY_GATEWAY_CALLERS`, `OKAY_GATEWAY_ADMIN_IPS`, `OKAY_GATEWAY_ADMIN_MFA`, `OKAY_GATEWAY_CLIENT_IP`, `OKAY_GATEWAY_PUBLIC_URL`
- **Editor:** none (the launcher's Admin page uses it for its writes)
- **Docs:** `docs/online/okay_gateway.md`
- **Tests:** `okay_gateway_function` (`gateway_test.ts`, 26 tests, Node and Deno), `gateway_sql` (`tests/scripts/test_gateway_sql.sh`: 239 + 15 checks), `gateway_pg` (`tests/scripts/test_gateway_pg.sh`: the TypeScript against the real SQL, 6 tests), `gateway_client` (44 checks), `check_shipped_secrets.py --self-test`, `gateway_sign.py --self-test`
- **Status:** Partial - built and tested on Linux against a local Postgres; NOT deployed: the function, the SQL and the secrets are the owner's steps in `docs/online/okay_gateway.md`
- **Open:** not deployed; which header carries the caller's address on Supabase's hosting is unverified (`OKAY_GATEWAY_CLIENT_IP`); the deploy script's function upload through the Management API is unverified; no launcher page for developer keys yet (the routes exist); our services (relay, dedicated server) do not call the internal routes yet; most player data still goes straight to Supabase under row-level security, which stays the protection
- **Related:** 39.3, 39.6, 39.11, 17.2
- **Words:** api gateway, gateway, api key, developer key, scope, revoke, rotate, rate limit, backoff, payload limit, validation, hmac, signed request, replay, nonce, service to service, admin route, security log, incident, brute force, row level security, rls, storage policy, service role, lockdown
- **Seen as:** `{"error":"rate_limited"}` with `Retry-After`; `{"error":"revoked_api_key"}`; `security_incident` rows in the admin log
- **Ask me like:** "give a website read access to the leaderboard", "revoke a leaked API key", "who is brute-forcing sign-ins?", "make sure players can't write the releases bucket"

### 39.16 Anti-bot: server-side rules, behaviour signals, risk ladder, reviews
- **System:** OkayGuard
- **What:** Anti-bot protection inside OkayAntiCheat (owner request 2026-12-14), all on the game server, so it works with no client anti-cheat and for games made outside OkayEngine. Server-side rules: actions with cooldowns, adaptive rate limits and required earlier steps; signed requests with replay prevention; transactions with idempotency keys; currency and item ledgers that conserve value; progression limits that allow intended offline income. Behaviour signals per player (evenness, reaction times, repeated loops, hours played, refused requests, API abuse, economy, market sniping, accounts acting in lockstep, value funnels, account bursts) combine into a configurable risk score; a ladder (watch, warn, throttle, verification challenge, restriction, temporary ban) with protections: evenness, repetition and refused requests count as one kind of evidence and never as strong evidence (assistive tools make them too), one weak kind only watches, a ban needs two kinds with a strong one or three, only a person makes a ban permanent. Every step has an evidence record; cases go to a review queue with appeals.
- **Parts:**
  - 39.16.1 Server-side rules - `engine/include/okay/AntiCheat/ActionGuard.hpp` - `ActionGate`, `RequestGuard`, `TxLedger`, `AssetLedger`, `ProgressGuard`; `.okayac` `bot.action`, `bot.asset`, `bot.progress`
  - 39.16.2 Signals and risk - `engine/include/okay/AntiCheat/BotSignals.hpp` - `BehaviourProfile`, `AccountLinks`, `CombineRisk`, `bot.weight.<family>`, thresholds as `bot.<key>`
  - 39.16.3 The anti-bot - `engine/include/okay/AntiCheat/AntiBot.hpp` - `AntiBot`, the ladder and its measures, `EvidenceJson`, `HandleJson` (the JSON contract, docs/online/okay_anticheat.md section 13); findings are the rule pack's `bot.<family>` rules through `EnforcementPolicy`
  - 39.16.4 Reviews and appeals - `engine/include/okay/AntiCheat/Enforcement.hpp`, `docs/sql/anticheat_bots.sql` - `ReviewQueue`; backend table `ac_bot_cases` (report servers file with salted tags only, admins decide through `ac_bot_case_decide`)
  - 39.16.5 Engine servers and scripts - `Net/NetworkManagerEnforce.cpp` - `NetworkManager::Bots`, `BotAction`, challenges on `__ac/challenge` / `__ac/answer`; scripts `net_bot_action`, `net_bot_risk`, `net_bot_event`
  - 39.16.6 Outside OkayEngine - `engine/include/okay/AntiCheat/okay_anticheat.h`, `engine/src/AntiCheat/AntiCheatSdk.cpp` - the C interface, library `okay_anticheat_sdk`; its HMAC and random bytes go through `AntiCheatCrypto.hpp` `mac::` (libsodium wherever the build has it, `okay::crypto` only without it; `okayac_crypto_backend()`; test `anticheat_sdk_mac`)
  - 39.16.7 Bot simulator - `engine/src/AntiCheat/BotSim.cpp` - `RunBotSim`: farm, humanized, combat, autoclicker, coordinated farm, account factory, API abuser and market-sniper bots next to grinders, switch-access players (declared and not), key repeat, idle income, fast players, marathon days, a shared family PC, a LAN party, fair traders and a school class; prints a confusion table
  - 39.16.8 Admin view - `launcher/AntiCheatPages.cpp` - Admin > Anti-cheat > Bots: cases with risk, signals, account relationships, transactions, timeline, measures and appeal; Reviewing, Dismiss, Confirm (permanent)
- **Code:** `AntiCheat/ActionGuard`, `AntiCheat/BotSignals`, `AntiCheat/AntiBot`, `AntiCheat/Enforcement`, `AntiCheat/AntiCheatSdk.cpp`, `AntiCheat/BotSim.cpp`, `Net/NetworkManagerEnforce.cpp`, `launcher/AntiCheatPages.cpp`, `docs/sql/anticheat_bots.sql`
- **API:** `okayac::AntiBot`, `AntiBotConfig`, `ActionRule`, `AssetRule`, `ProgressRule`, `ReviewQueue`, `RunBotSim`, `NetworkManager::Bots`, `BotAction`, `BotSubject`, `AntiCheatChallenge`, `AnswerAntiCheatChallenge`, `okayac_bot_create`, `okayac_bot_call`, `okayac_bot_act`, `okayac_bot_risk`, `okayac_bot_tick`, `okayac::backend::FileBotCase`, `ListBotCases`, `DecideBotCase`, `ParseBotEvidence`, `.okayac` keys `bot.*`, scripts `net_bot_action`, `net_bot_risk`, `net_bot_event`
- **Editor:** none (`.okayac` keys); launcher Admin > Anti-cheat > Bots
- **Docs:** `docs/status/anti_bot.md` (tracker, the simulator's table), `docs/online/okay_anticheat.md` (section 13)
- **Tests:** `anticheat_bots` (rules, signed requests, transactions, ledgers, progression, signals, ladder protections, reviews and appeals, JSON, admin tools, the simulator: 74 of 74 bots warned or more, 0 of 96 legitimate accounts), `anticheat_sdk` (the C interface, compiled as C), `anticheat_sql` (16 anti-bot case checks), `anticheat_deps`
- **Status:** Partial - the core, the C interface, the simulator and the SQL are built and tested on Linux; the engine wiring, the script functions and the launcher view are compiled but not run (no client-server or on-screen test); no live server
- **Open:** profiles, transaction ids and cases are memory only; an admin's backend decision does not reach the running game server yet; no HTTP endpoint for the JSON contract; browser-driver detection in the web client; sign-up on the backend does not call it; other platforms unverified; the simulator's models and thresholds are ours, not measured on real players
- **Related:** 39.1, 39.12, 39.13, 39.14, 39.15
- **Words:** bot, anti-bot, botting, macro, autoclicker, farming bot, bot farm, multi-accounting, account creation, rate limit, cooldown, replay, idempotency, duplicate transaction, duplication, economy exploit, market sniping, offline progress, idle income, accessibility, switch access, risk score, challenge, captcha, restriction, review queue, appeal
- **Seen as:** `bot.<family>` rules in the evidence log and audit log; `"refusal":"rate_limit"` (and the other refusal names) in JSON answers; "Please confirm you are playing: type the number N." on `__ac/challenge`
- **Ask me like:** "stop farming bots", "rate-limit buying in my game's shop", "make sure trades can't be duplicated", "is this player a bot or just grinding?", "use the anti-bot from my own (non-OkayEngine) server"
