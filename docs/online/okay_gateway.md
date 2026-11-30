# OkayGateway: our own API gateway in front of Supabase

> **What this is:** The checked door to OkaySpace's online backend: who may call what, how often, with how much data,
> and a log of every refusal. Route groups, permissions, API keys, logging, the database lock-down and the rollout order.
>
> **Status:** Built and tested on Linux against a local Postgres (branch `claude2/okay-gateway-1`). **Not deployed.**
> Nothing here has run against the real Supabase project.
>
> **Last checked:** 2026-11-30 (written with the code).

Feature map: [39.15](../feature_map/39-security-anticheat.md#3915-okaygateway-our-own-api-gateway-in-front-of-the-supabase-backend).
Related: [supabase-backend.md](supabase-backend.md), [security.md](security.md), [anticheat.md](anticheat.md),
[okay_backend_admin.md](../platform/okay_backend_admin.md) (the admin roles and permissions this reuses).

## 1. The short version

- `supabase/functions/okay-gateway` is a Supabase Edge Function in our own TypeScript (no SDK, no npm package). Its
  address is `https://<project>.supabase.co/functions/v1/okay-gateway/v1/...`.
- It has five route groups, each with its own check: **public**, **auth**, **developer**, **internal** and **admin**
  (section 3). One table, `routes.ts`, lists every route's group, required role or scope, rate limits and largest body.
  A path or method that is not in the table is refused.
- Around every route: versioned paths, strict methods and content types, body limits checked before reading, field checks
  that refuse unknown fields, rate limits per address, account, key and service stored in Postgres with a growing block
  time, and a security log whose suspicious patterns become incidents.
- `docs/sql/gateway.sql` adds the gateway's tables (only the service role reaches them), the checked admin functions,
  storage rules and an audit function. `docs/sql/gateway_lockdown.sql` is the last rollout step: it removes the direct
  table writes that admin actions used.
- The service-role key lives only in the function's environment. `scripts/check_shipped_secrets.py` fails precheck and the
  Windows build if a privileged secret is in anything that ships. Only the public URL and the publishable key ship.
- Release downloads and update checks do **not** go through the gateway: the launcher keeps reading `versions.json` and
  the files straight from the public `releases` bucket. `/v1/public/downloads` only answers with those addresses.

## 2. Why, and what it does not replace

Row-level security (RLS) in Postgres is still the main protection for player data: chat, friends, saves and so on go
straight to Supabase with the player's own token, and the policies in `docs/sql/` decide. The gateway adds what RLS
cannot do well:

- one place for rate limits, payload limits and request validation, with backoff and incidents;
- API keys for outside developers, which Supabase does not have (scoped, revocable, stored as a hash);
- signed calls between our own services, without giving them the service-role key;
- admin actions that are checked twice (rank at the gateway, permission and rank again in the database) and always
  logged, instead of direct table writes that RLS allows for staff.

## 3. Route groups

All routes start with `/v1`. Another version (`/v2/...`) or no version answers 404 `unsupported_version` with the list of
supported versions. Every answer carries `x-okay-api-version: v1` and `x-request-id`. Every refusal names the gateway
(`"api":"okay-gateway"`), so a client can tell it from Supabase's own 404 for a function that is not deployed.

| Group | Who | How it is checked |
|---|---|---|
| public | anyone | nothing but the per-address limits. GET only. Answers may be cached (`cache-control: public`) and read from a web page (`access-control-allow-origin: *`) |
| auth | a signed-in player | `Authorization: Bearer <session token>`. First the token's shape (three parts, a signing algorithm, not expired, role `authenticated`, an account id), then Supabase Auth (`GET /auth/v1/user`) must answer the same account id, then `gw_user_state` (the account exists, no site ban), then session-ticket's own `checkBans` (anti-cheat account and address bans). An API key is refused here |
| developer | an outside developer's program | `x-okay-api-key: okk_<id>_<secret>` (or `Authorization: Bearer okk_...`). The key's HMAC must match, it must not be revoked or expired, its owner must still be allowed keys, and it must hold the route's scope. A session token is refused here |
| internal | our own services | `x-okay-caller`, `x-okay-timestamp`, `x-okay-nonce`, `x-okay-signature` (section 6). The caller must be listed in `OKAY_GATEWAY_CALLERS` and hold the route's scope |
| admin | staff | a session token as for auth, then a role rank at the gateway, then (optional) the address list and second factor, then the database function re-checks the permission with `admin_gate_as` (its own per-admin rate limit and refusal log) and the rank, and writes `admin_log`. Never an API key |

### The routes (routes.ts is the source; this is a copy for reading)

| Route | Group | Needs | Limit (address / caller per window) | Body |
|---|---|---|---|---|
| GET /v1/public/status | public | - | 120 / - per minute | none |
| GET /v1/public/version | public | - | 60 per minute | none |
| GET /v1/public/downloads | public | - | 60 per minute | none |
| GET /v1/auth/session | auth | session | 60 / 60 per minute | none |
| GET /v1/auth/keys | auth | session | 60 / 30 per minute | none |
| POST /v1/auth/keys | auth | session, developer badge or admin | 20 / 5 per hour | 1 KB: name, scopes, days |
| POST /v1/auth/keys/revoke | auth | session, own key | 60 / 30 per hour | 512 B: key_id, reason |
| POST /v1/auth/keys/rotate | auth | session, own key | 20 / 10 per hour | 256 B: key_id |
| GET /v1/dev/whoami | developer | any valid key | 120 / 60 per minute | none |
| GET /v1/dev/leaderboard | developer | `leaderboards.read` | 300 / 120 per minute | query: board, limit |
| GET /v1/dev/servers | developer | `servers.read` | 300 / 120 per minute | query: game, limit |
| GET /v1/dev/profile | developer | `profile.read` | 120 / 60 per minute | none |
| POST /v1/internal/users/state | internal | `users.read` | 1200 / 1200 per minute | 256 B: user_id |
| POST /v1/internal/security/report | internal | `security.report` | 600 / 600 per minute | 1 KB: subject, kind, detail |
| GET /v1/admin/whoami | admin | rank 0 with `dashboard.view` | 60 / 60 per minute | none |
| POST /v1/admin/users/ban | admin | rank 1 (moderator), `users.ban` | 60 / 30 per minute | 1 KB: user_id, reason, hours |
| POST /v1/admin/users/unban | admin | rank 1, `users.ban` | 60 / 30 per minute | 256 B: user_id |
| POST /v1/admin/users/badge | admin | rank 2 (staff), `roles.manage` | 60 / 30 per minute | 256 B: user_id, badge, on |
| POST /v1/admin/users/verify | admin | rank 2, `users.verify` | 60 / 30 per minute | 256 B: user_id, on |
| POST /v1/admin/config | admin | rank 3 (admin), `config.write` | 60 / 30 per minute | 4 KB: key, value, confirm |
| POST /v1/admin/keys/revoke | admin | rank 3, `gateway.keys` | 60 / 30 per minute | 512 B: key_id, reason |
| GET /v1/admin/security/log | admin | rank 3, `gateway.security` | 60 / 60 per minute | query: limit |
| GET /v1/admin/security/incidents | admin | rank 3, `gateway.security` | 60 / 60 per minute | query: limit |
| POST /v1/admin/security/incidents/close | admin | rank 3, `gateway.security` | 60 / 30 per minute | 128 B: id |

Across all routes: 600 requests a minute per address and 1,200 per account, key or service (the `*` buckets). Ranks
come from `admin.sql`'s `role_rank` (4 owner, 3 admin, 2 staff, 1 moderator, 0 support and players). Permissions are
`admin.sql`'s `admin_permissions` / `admin_role_permissions`; `gateway.sql` adds `gateway.keys` and `gateway.security`
(owner and admin).

Changing a **controlled** setting (maintenance, minimum versions, feature switches) through `/v1/admin/config` also
needs a session with a second factor (`aal2`) and goes through `app_config.sql`'s own `admin_set_config` (typed
confirmation for "danger" permissions). Free settings (`voice_relay` and the like) go through `gw_admin_set_config`.

## 4. Request checks

- **Methods:** each route has one; another method answers 405. `OPTIONS` answers 204, with CORS headers only for public
  routes.
- **Content type:** a body must be `application/json` (optionally `; charset=utf-8`); anything else is 415. A route
  without a body refuses one (a `Content-Length` over 0 is 413).
- **Size:** a `Content-Length` over the route's limit is refused before anything is read; a body without one is read in
  pieces and cut off as soon as it passes the limit (never more than 64 KB).
- **Fields:** the body must be one JSON object, valid UTF-8, nested at most 4 deep. Every field is checked for type,
  length, range and format; a field the route does not list is refused (so a client cannot slip in `actor`, `role` or
  `user_id` where the gateway takes them from the session). Text with control characters or broken UTF-16 is refused.
  Query parameters follow the same rules, each at most once.
- **Who acts:** the acting account always comes from the verified session (or the key's owner), never from the body.

## 5. API keys for developers

- Format: `okk_<id>_<secret>`: `id` is 12 lower-case letters and digits (public, finds the row), `secret` is 32 random
  bytes in base64url. The key is shown **once**, in the answer to the create or rotate request.
- Only `HMAC-SHA256(OKAY_GATEWAY_KEY_PEPPER, "<id>.<secret>")` is stored (`gw_api_keys.secret_hash`). A copy of the table
  alone cannot be used to test guesses. Rotating the pepper ends every key.
- Who may make keys: accounts with the `developer` badge, and admins. At most 10 active keys each; 1 to 365 days (90 by
  default); scopes from `gw_scopes` (`leaderboards.read`, `servers.read`, `profile.read`).
- Every request re-reads the key: a revoked or expired key, or an owner who was banned or lost the badge, is refused at
  once. An unknown id and a wrong secret get the same answer and the same work. Each use updates `last_used_at`,
  `last_used_ip` and `use_count`.
- The owner revokes or rotates their own keys (`/v1/auth/keys/revoke`, `/rotate`); an admin with `gateway.keys` revokes
  any key (`/v1/admin/keys/revoke`, logged in `admin_log`). Deleting an account deletes its keys
  (`supabase/functions/delete-account`).

Try it once deployed (a developer account):

```bash
GW=https://<project>.supabase.co/functions/v1/okay-gateway
curl -s -X POST "$GW/v1/auth/keys" -H "Authorization: Bearer <your session token>" -H "Content-Type: application/json" \
     -d '{"name":"my site","scopes":["leaderboards.read"],"days":30}'
curl -s "$GW/v1/dev/leaderboard?board=arcade&limit=10" -H "x-okay-api-key: okk_..."
```

## 6. Service-to-service calls (internal)

Our own services sign each request with a shared secret (HMAC-SHA256, RFC 2104). The signed text is these lines joined
with `\n`:

```
OKAY-GW1-HMAC-SHA256
<caller id>
<METHOD>
<path from /v1/...>
<query parameters sorted by name then value, form-encoded>
<unix timestamp>
<nonce: 16-64 base64url characters>
<hex SHA-256 of the body>
```

The signature goes in `x-okay-signature` (hex), with `x-okay-caller`, `x-okay-timestamp` and `x-okay-nonce`. The gateway
refuses a timestamp more than 5 minutes from its clock, checks the signature in constant time (an unknown caller costs the
same as a wrong signature), checks the caller's scope, and only then spends the nonce (`gw_nonce_use`): the same nonce
again is a replay, refused and an incident. A signature covers the route, the query and the body, so a captured request
cannot be changed or sent to another route.

Callers and their scopes are the function secret `OKAY_GATEWAY_CALLERS`, for example
`{"relay": {"secret": "<base64url, 32+ bytes>", "scopes": ["security.report"]}}`. Several ids let a secret be rotated
without downtime. `scripts/gateway_sign.py` signs a request from the command line (the secret from
`OKAY_GATEWAY_CALLER_SECRET`); its self-test and `gateway_test.ts` check both languages give the same signature.

Not done: the relay and the dedicated server do not call these routes yet.

## 7. Security log and incidents

`gw_security_log` (append-only, the same trigger as `admin_log`) records every refused request (`auth_failed`,
`forbidden`, `banned`, `rate_limited`, `blocked`, `invalid_request`, `payload_too_large`, `key_invalid`, `key_revoked`,
`key_expired`, `key_scope`, `signature_invalid`, `replay`, `admin_denied`), every admin action (`admin_action`), every key
use (`key_use`) and every internal call. Each row has the route, group, status, account, key id, caller, address and a
short reason; never a token, key, secret or body. At most 30 rows of one kind from one address are kept per minute.
Rows older than 90 days go with `gw_purge_log()`.

`gw_log` looks at the last 10 minutes after each event and raises an incident (`gw_incidents`) when:

| Incident | When |
|---|---|
| auth_bruteforce | 10 failed sign-ins from one address |
| key_misuse | 5 refused uses of one key, or 10 refused keys from one address |
| signature_probe | 5 bad signatures from one address |
| replay | 1 replayed signed request |
| burst | a subject the rate limiter calls abusive (over its limit 3 times within an hour), or 20 rate-limited requests from one address |
| admin_probe | 5 refused admin requests from one account |
| reported | an internal service reported a subject (`/v1/internal/security/report`) |

A new incident (at most one per kind and subject an hour) writes an `admin_log` row (action `security_incident`,
permission `gateway.security`) and **blocks the subject at the gateway for 15 minutes**. Admins read and close incidents
through `/v1/admin/security/incidents` and `/close`.

## 8. Rate limits

`gw_rate_take` takes one request from up to 8 buckets in one call (each bucket a key, a limit and a window). A subject
over its limit gets a strike and is blocked for the window times 2 to the power of (strikes - 1), at most an hour; strikes
fade after an hour without one. The answer carries `Retry-After`. Addresses are stored in one spelling
(`2001:DB8:0::1` and `2001:db8::1` are one bucket). The gateway checks per-address limits before it reads the body or
calls Supabase Auth, and per-account, per-key and per-service limits after it knows who is calling. If the counter store
cannot be reached, public routes still answer and everything else answers 503 (closed, not open).

Which header carries the caller's address depends on the hosting: `OKAY_GATEWAY_CLIENT_IP` is `xff-first` (default),
`xff-last`, `cf-connecting-ip` or `x-real-ip`. **Unverified on Supabase's hosting**: check one request's headers after
deploying and set it.

## 9. The database lock-down

### What the audit found (all of `docs/sql/`, loaded into a local Postgres)

- Every table in `public` already had row-level security on (61 tables). `gw_rls_audit()` checks this and the rest below;
  `tests/sql/test_gateway.sql` runs it after loading every file.
- **Storage, workshop:** any signed-in player could upload anywhere in the `workshop` bucket, including into another
  player's folder (shown by a check that passed before `gateway.sql`). Now only into `<own id>/...`, which the launcher
  already does, and a player may replace, delete and list only their own files.
- **Storage, listing:** the `chat` and `workshop` "readable" rules let anyone, even without signing in, list every file of
  every player. Now a signed-in player lists only their own folder. Files stay readable by their public address (public
  buckets serve `/object/public/` without a rule), which is how chat and the marketplace show them.
- **Storage, releases and game-content:** public read by address; no client rule writes them (the release scripts use the
  service role; `official/` keeps its admin rules from `official_game_admin.sql`). Players cannot create or change
  buckets.
- **Admin writes:** bans, roles, verification and free settings were direct table writes that RLS allowed for staff. A
  banned moderator could lift their own ban (the unban rule had no rank or self check). The gateway's `gw_admin_*`
  functions re-check permission, rank and self, and log; `gateway_lockdown.sql` (step 3) removes the direct rules.
- Leaderboard scores are still written by the game client under RLS (a player can only write their own row, but can
  write any score). Moving score submission behind a server check is not part of this round.

### Tables the gateway adds

`gw_api_keys`, `gw_scopes`, `gw_rate_buckets`, `gw_nonces`, `gw_security_log`, `gw_incidents`: RLS on, **no policy**, no
grant to `anon` or `authenticated`. Every `gw_` function is `SECURITY DEFINER` and executable by `service_role` only. The
SQL tests show that an anonymous user, a player, the key's own developer and the owner with a session can neither read
nor write any of them, nor call any of the functions, when talking to the tables directly.

## 10. Secrets stay on the server

- The service-role key is read only in `supabase/functions/okay-gateway/index.ts` (and the existing `session-ticket` and
  `delete-account` functions), only for `/rest/v1/rpc` calls, and never put in an answer, a log line or a header to the
  client. The newer `sb_secret_` keys are sent in `apikey` only, the legacy JWT key in both headers.
- The programs ship only the project URL and the publishable key (`config/public-account.json`).
- `scripts/check_shipped_secrets.py` looks byte by byte for a JWT whose role is not `anon` or `authenticated`, an
  `sb_secret_` key, an `sbp_` management token, an `okk_` gateway key, a private key block, GitHub tokens, and the
  server-only settings with a value. It runs in `scripts/precheck.sh` (over the source folders that ship), in
  `scripts/build-windows-dist.sh` (over the built folder: a finding stops the build) and in CI. Run on 2026-11-30: 3,222
  source files and the built `OkaySpacePlayer.exe` of a dev build, no findings. Run it on an exported game's folder the
  same way: `python3 scripts/check_shipped_secrets.py <folder>`.
- The release scripts (`scripts/publish-supabase*.sh`) use the service key from CI secrets; it is never written into a
  program.

## 11. Clients

- The launcher's Admin page and the forum staff buttons (`okay::Admin`, `okay::Forums`) send ban, unban, roles, verify and
  settings to the gateway's admin routes with the player's own session. Only when Supabase itself says the gateway does
  not exist (a 404 without the gateway's mark) do they fall back to the old direct write, which RLS still checks. A
  refusal from the gateway (or no answer) is final: no fallback. `Admin::LastGatewayError()` holds its message.
- Reads (lists, the log, who is banned) still go straight to Supabase under RLS.
- Downloads and update checks are unchanged: direct from the public bucket.
- Not done: a launcher page to make and revoke developer keys (the routes exist; use the commands in section 5).

## 12. Rollout order (keeps every released launcher working)

1. **New routes first** (nothing taken away):
   1. `SUPABASE_ACCESS_TOKEN=... bash scripts/deploy-gateway.sh sql --apply` (runs `docs/sql/gateway.sql`; or paste it
      into the SQL Editor). Run it after the other files; if you run `social.sql` or `chat_media.sql` again later, run
      `gateway.sql` again after them (they put the old "anyone may list" rules back; `gw_rls_audit()` reports it).
   2. Make a pepper on your own computer: `python3 -c 'import secrets; print(secrets.token_urlsafe(32))'`, then
      `OKAY_GATEWAY_KEY_PEPPER=<it> bash scripts/deploy-gateway.sh secrets --apply` (add `OKAY_GATEWAY_CALLERS` when a
      service needs the internal routes). Never paste it in chat.
   3. `bash scripts/deploy-gateway.sh function --apply` (verify_jwt off: the gateway checks tokens itself).
   4. `bash scripts/deploy-gateway.sh check --apply` should print `HTTP 200` with `"service":"okay-gateway"`.
   5. `bash scripts/deploy-gateway.sh audit --apply` should print `0 finding(s)`.
2. **The client switch in a release:** merge this branch and release as usual. That launcher sends admin writes to the
   gateway. Older launchers keep using the direct writes, which still work.
3. **Last, tighten what old clients still use:** once players have updated (the launcher updates itself), run
   `bash scripts/deploy-gateway.sh lockdown --apply` (`docs/sql/gateway_lockdown.sql`). From then on only the gateway can
   ban, change roles, verify or change free settings; an older launcher's Admin page shows its usual "You can't ..."
   message for those. To undo it, run `admin.sql`, `forum_sections.sql` and `app_config.sql` again.

Without `--apply` each step only prints what it would do. The token comes from the environment only and goes to curl
through a private temp file. **Unverified:** the function upload through the Management API (`functions/deploy` with the
shared `session-ticket/bans.ts` and `ticket.ts`); if it is refused, `supabase functions deploy okay-gateway --no-verify-jwt` does the same.

## 13. How to try it

Nothing is deployed, so nothing can be tried in the Windows release yet. After step 1 of the rollout:

- `curl https://<project>.supabase.co/functions/v1/okay-gateway/v1/public/status` answers
  `{"ok":true,"service":"okay-gateway","api":"v1",...}`; `/v1/public/downloads` answers the `releases` addresses.
- Launcher > Admin (as a moderator or above): ban and unban a test account. It works as before; the Supabase dashboard >
  Edge Functions > okay-gateway > Logs shows the calls, and `admin_log` has the rows with `user_agent` `okay-gateway`.
- As a player, `curl -H "Authorization: Bearer <token>" .../v1/admin/users/ban ...` answers 403 and, after 5 tries, a
  `security_incident` row (`admin_probe`) appears in the admin log.

## 14. Tests (all run on Linux, 2026-11-30)

| Test | What | Result |
|---|---|---|
| `supabase/functions/okay-gateway/gateway_test.ts` (`okay_gateway_function`, CI's ticket job) | every group's rules, roles, scopes, key create / revoke / rotate / expiry, rate limits and blocks, payload limits, validation, internal signing and replay, the log events, version routing, no secret in any answer | 26 of 26 on Node 22 and on Deno 2.1.4 |
| `tests/scripts/test_gateway_sql.sh` (CI's SQL job) | all of `docs/sql/` loaded, `gateway.sql` twice; anon, a player, a player using another's id and the owner with a session against the gateway tables, functions, user tables and storage; keys, rate limits with backoff, nonces, detection and incidents, admin functions, the audit; then the lock-down twice and its checks; `admin.sql` again after it must show in the audit | 239 + 15 checks pass |
| `tests/scripts/test_gateway_pg.sh` (CI's SQL job) | the gateway's TypeScript with every database call going to that real SQL through psql: keys end to end, misuse becoming an incident, admin bans and refusals, signed calls and replay blocking the caller, rate limits and brute force against the real counters | 6 of 6 on Node 22 and on Deno |
| `tests/test_gateway_client.cpp` (`gateway_client`) | admin writes go to the gateway with the session, fall back only when it is not deployed, never after a refusal; cut to the gateway's limits | 44 checks pass |
| `supabase/functions/session-ticket/bans_test.ts` | the shared `checkBans` | passes |
| `supabase/functions/delete-account/delete_account_test.ts` | covers the gateway's tables | 12 of 12 |
| `scripts/check_shipped_secrets.py --self-test`, `scripts/gateway_sign.py --self-test` | the scanner and the signer | pass |

Not run: anything on Windows, anything against the real Supabase project, the deploy script with `--apply`.

## 15. Sources

Written for OkaySpace from: the Supabase documentation (Edge Functions, `GET /auth/v1/user`, PostgREST `/rest/v1/rpc`,
the API key kinds, Storage access control, the Management API's `database/query`, `secrets` and `functions/deploy`
routes), the PostgreSQL documentation (row security, `SECURITY DEFINER`, advisory locks, `INSERT ... ON CONFLICT`),
RFC 7519 (JWT), RFC 2104 (HMAC), RFC 4648 (base64url) and our own design. No outside code, no SDK, no npm package.
Web Crypto inside the function; libsodium stays where the engine uses crypto (CLAUDE.md rule 18).
