# Player accounts

> **What this is:** OkaySpace has a small account system for signing players in and out.
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (the file paths and links it names exist on main; the text itself was not re-checked against the code).

OkaySpace has a small account system for signing players in and out. It is used
in two places that share the same code:

* the **launcher** — the **Account** tab (sign in / create account / sign out);
* the **engine** — a process-wide `okay::Account` plus `account_*` OkayScript
  builtins, so a game can sign players in from script.

It picks a backend automatically at runtime from what's configured:

| Backend | When | Identifier | Where credentials live |
| --- | --- | --- | --- |
| **Supabase** (managed) | a server URL **and** an API key are set | email | your Supabase project |
| **Custom** | a server URL is set (no API key) | username | your own auth server |
| **Local** (dev fallback) | nothing configured | username | a salted+hashed file on the device (`accounts.db`) |

The **local** backend is a development fallback only — it works offline and out
of the box, but accounts live on one device. For real accounts that follow the
player, point the client at a server. The recommended path is **Supabase** (a
hosted auth backend — nothing to run yourself).

> Building cloud saves, leaderboards, matchmaking, or authenticated multiplayer on
> top of accounts? See **[supabase-backend.md](supabase-backend.md)** for the table
> SQL, RLS policies, and wiring.

## Connecting to Supabase (recommended)

1. Create a free project at [supabase.com](https://supabase.com). In
   **Authentication → Providers → Email**, turn **"Confirm email" off** if you
   want instant sign-in during development (otherwise new users must confirm by
   email before they can sign in).
2. From **Project Settings → API**, copy the **Project URL** and the **anon
   public** key.
3. Point the client at it (first source found wins):

   - **Environment variables** (engine and launcher):
     ```bash
     export OKAY_ACCOUNT_SERVER=https://YOUR-PROJECT.supabase.co
     export OKAY_ACCOUNT_API_KEY=YOUR-ANON-PUBLIC-KEY
     ```
   - **Files next to the launcher**: `account_server.txt` (the project URL) and
     `account_apikey.txt` (the anon key), one line each. Handy for shipping a
     configured launcher.
   - **From engine code**, before first use:
     ```cpp
     okay::Account::Configure("/config-dir",
         "https://YOUR-PROJECT.supabase.co", "YOUR-ANON-PUBLIC-KEY");
     ```
   - **Baked into the build** so a shipped build is online by default:
     ```
     cmake ... -DOKAY_DEFAULT_ACCOUNT_URL=https://YOUR-PROJECT.supabase.co \
               -DOKAY_DEFAULT_ACCOUNT_KEY=YOUR-ANON-PUBLIC-KEY
     ```

### Where the server address and key come from

They live in ONE plain file in the repository: **`config/public-account.json`** (`url` and `key`; see
`config/README.md`). The key is the Supabase *publishable* (anon) key: public by design, it ends up inside every
program. Supabase row-level security is what protects the data, so keep those policies correct.

| Who | Where it reads the values |
|---|---|
| CMake (every build, including CI releases and test builds) | `cmake -DOKAY_DEFAULT_ACCOUNT_URL=... -DOKAY_DEFAULT_ACCOUNT_KEY=...` wins, then the environment variables of the same names, then `config/public-account.json` |
| `scripts/build-windows-dist.sh`, the publish scripts, `crash_to_issue.py`, the numbering step of `dev-build.yml`, the Pages workflow | the same variables if set, else the file |
| GitHub repository variables `OKAY_DEFAULT_ACCOUNT_URL`, `OKAY_DEFAULT_ACCOUNT_KEY` | **optional** override only; leave them unset to use the file |

To change the server or rotate the key: edit `config/public-account.json` and commit. If the file is missing or empty (and
nothing overrides it) the build still works, with no online features until `OKAY_ACCOUNT_SERVER` / `OKAY_ACCOUNT_API_KEY` or
`account_server.txt` / `account_apikey.txt` give it a server; the launcher prints a line saying so. Release and test builds in CI
stop with a clear error in that case, so nothing ships offline by mistake. The configure output says "Account server baked
in: yes (from ...)" and never prints a value; in GitHub Actions the key is masked in logs.

With Supabase the identifier is the player's **email**. The anon key is meant to
be public (it's safe to ship); real protection comes from Supabase's Row Level
Security on your tables. The client uses Supabase's `auth/v1` REST API
(`/signup`, `/token`, `/user`) and stores only the returned access token.

## Security: the key is public — protect data with RLS

The Supabase **publishable / anon key ships inside your game** and can be
extracted from the binary (this is true of any client app — a key in a shipped
program can always be read out with `strings`). That's by design: the
publishable key is meant to be public. What actually protects your data is
**Row Level Security (RLS)** on your tables, *not* hiding the key.

* **Never ship the `secret` key.** It bypasses RLS. Only the publishable/anon
  key belongs in the client (the build bakes in only that one).
* **Enable RLS on every table you create.** In the Supabase dashboard:
  *Table editor → your table → enable Row Level Security*, then add policies so
  each player only touches their own rows. Example for a `cloud_saves` table
  with a `user_id uuid` column:

  ```sql
  alter table cloud_saves enable row level security;

  create policy "own saves: read"   on cloud_saves
    for select using (auth.uid() = user_id);
  create policy "own saves: write"  on cloud_saves
    for insert with check (auth.uid() = user_id);
  create policy "own saves: update" on cloud_saves
    for update using (auth.uid() = user_id);
  ```

* Auth itself (sign-up / sign-in) lives in Supabase's managed `auth` schema and
  is already protected — the publishable key can only create sessions, not read
  other users.

With RLS on, a user holding the publishable key can do nothing they're not
already allowed to do as themselves, so it being extractable is harmless.

## Your own server (custom backend)

If you'd rather run your own auth server, set just the server URL (no API key)
and implement the contract below. A runnable reference server lives at
[`examples/account-server/server.py`](../../examples/account-server/server.py). Use
**HTTPS** in production — the password is sent in the request body.

```
POST <server>/register     {"username": "...", "password": "..."}
POST <server>/login        {"username": "...", "password": "..."}
```

The server must respond:

* **Success** — HTTP `200` with a JSON body containing a session token:

  ```json
  {"token": "<opaque session token>"}
  ```

* **Failure** — any non-2xx status with a JSON `error` the client shows to the
  player:

  ```json
  {"error": "Invalid username or password."}
  ```

The client stores the returned token (not the password) and stays signed in
across launches until the player signs out.

### Where the sign-in is saved (`session.txt`)

The saved sign-in is `session.txt` in the per-user config folder (`%APPDATA%\OkaySpace` on Windows). The launcher and
the editor share it. It holds the account name, the access token and the refresh token, so whoever can read it can use
the account. It is protected on disk:

* **Windows:** the contents are protected with DPAPI, the data protection built into Windows (`CryptProtectData` in
  crypt32.dll, current-user scope). Only the same Windows user on the same PC can open it; the file is no longer plain
  text. The file starts with the line `okay-protected-session 1`, then the protected bytes as hex.
* **Linux and macOS:** the file stays plain text but is owner-only (mode `0600`). It is created that way before anything
  is written, and an older file with wider permissions is fixed the next time it is read.
* **Older files** (plain text from earlier versions) still load, and are saved protected the next time the session is
  saved (sign-in or token refresh).
* **A protected file that cannot be opened** (another Windows user's, a damaged one, or one copied to another PC) counts
  as signed out. The program never crashes on it and never logs the token.

Code: `detail::WriteSecretFile` / `ReadSecretFile` in `engine/include/okay/Platform/Account/AccountDetail.hpp`, used by
`AccountService::SaveSession` and `ReadSessionFile`. This is the operating system's protection, not our own
cryptography. Tests: `account` (`tests/test_account.cpp`).

### Other saved secrets

Two more secrets used to be plain lines in settings files. They now use the same protection (`WriteSecretFile` /
`ReadSecretFile`, through `shared/SavedSecret.hpp`): DPAPI on Windows, owner-only mode `0600` on Linux and macOS.

* **The game server password** (Build Settings > Server > Password). It was `srvPassword=` in the project's
  `build_profiles.cfg` and `.okay/build_live.cfg`, and project folders get shared and committed. It now lives in the
  editor's per-user folder (`%APPDATA%\OkaySpace\config\editor` on Windows), one file per project:
  `project_secrets/<first 32 hex digits of the SHA-256 of the project path>.txt`. Each profile keeps its own password.
  Exported `.okaybuild` profile files no longer carry it either. The dedicated server export still writes the password
  into the exported `server.cfg`, exactly as before (it needs it there). A moved or renamed project folder gets a new
  file, so its password has to be typed again. Code: `editor/BuildSecrets.hpp`.
* **The Tenor GIF key** (chat > GIFs). It was `tenor_key=` in `launcher.cfg`, which sits beside the launcher and is
  shared by everyone who uses that install. It is now `tenor_key.txt` in the per-user config folder, beside
  `session.txt`. "Remove key" deletes the file. Code: `launcher/main.cpp` (`LoadPrefs` / `SavePrefs`).
* **Older files move by themselves.** When the editor opens a project whose files still have `srvPassword=`, or the
  launcher starts with a `tenor_key=` line, the value is saved to the protected file first, and only then is the old
  line removed (the editor rewrites the two build files; the launcher removes just that line). If the protected file
  cannot be saved, the old line stays, so nothing is lost. The editor says so once in the Console when it moves a password.
* **Not a secret: the anti-cheat `ticketKey`.** The `ticketKey` line in a server's `.okayac` rules is the ticket
  service's ed25519 **public** key (`docs/online/anticheat.md`, "Session tickets"). Servers use it only to check
  signatures, so it is meant to be shared and needs no protection. The private signing key lives only in the ticket
  service (`OKAY_TICKET_SEED`, a secret of that service), never in a game, server or project file.

Tests: `saved_secrets` (`tests/test_saved_secrets.cpp`, with a fake protector in place of DPAPI) and `project_state`.

### Authenticated requests and session validation

Once signed in, the client can make **authenticated requests** to your server:
it attaches the session token as an `Authorization: Bearer <token>` header (sent
through the one HTTP seam: WinHTTP on Windows; when curl is the fallback, the header goes in a file only the user can
read, so the token never appears in the process list). Use
this to build server features on top of accounts — cloud saves, profiles,
leaderboards, and so on. Your server returns `401`/`403` for an
invalid/expired token.

One endpoint is special (this is the custom-server path; with Supabase the
client checks `auth/v1/user` automatically):

```
GET <server>/verify        (Authorization: Bearer <token>)
```

* valid token → `200` (body optional, e.g. `{"username": "..."}`)
* invalid/expired/revoked → `401` or `403`

The launcher calls this on startup (and games can call it via
`account_verify()` / `okay::Account::VerifySession()`): a definitive rejection
signs the player out, while a network error leaves the session intact so being
offline doesn't log players out.

## Try it locally

A tiny reference server (Python standard library only) lives at
[`examples/account-server/server.py`](../../examples/account-server/server.py). It
implements the contract above so you can exercise the online backend end to end:

```bash
python3 examples/account-server/server.py        # listens on :8080

export OKAY_ACCOUNT_SERVER=http://localhost:8080
./build/bin/OkaySpace                             # Account tab is now "online"
```

It stores accounts in a local `accounts.json` and issues random tokens — fine
for development, not for production. Put a real database, TLS, rate limiting,
and token validation in front of it before shipping.

## Cloud saves

Built on authenticated requests, cloud saves give each signed-in player
per-account key/value storage on the server, so progress follows them across
devices. A "key" names a save slot (`"save1"`, `"settings"`); the data is any
text you choose (your serialized save). It needs the online backend and a
signed-in player; on the local backend these no-op (`save`/`delete` return
false, `load` returns `""`, `list` is empty).

> Cloud saves and leaderboards use the `/cloud` and `/leaderboard` endpoints
> below. They work against the **custom** server out of the box; with
> **Supabase** you'd expose the same routes (a table + a small Edge Function, or
> PostgREST) — auth itself works either way.

```javascript
function save_game() {
  cloud_save("slot1", "level=3;coins=120");
}
function load_game() {
  if (cloud_has("slot1")) { progress = cloud_load("slot1"); }
}
```

The reference server stores slots per account; sign in on another machine and
`cloud_load` returns the same data. The wire protocol (see
`okay/Platform/Account/AccountService.hpp`) is:

```
POST   <server>/cloud/<key>   {"data": "..."}   -> 200
GET    <server>/cloud/<key>                       -> 200 {"data": "..."} | 404
DELETE <server>/cloud/<key>                       -> 200
GET    <server>/cloud                             -> 200 {"keys": [...]}
```

Save-slot keys are limited to letters, digits, `_`, `-`, `.` (they live in a
URL path). From C++ the same is available as `okay::Account::CloudSave/
CloudLoad/CloudHas/CloudDelete/CloudList`.

## Leaderboards

Also built on authenticated requests: global high-score tables keyed by a board
name. Submitting keeps each player's best score. Like cloud saves, leaderboards
need the online backend and a signed-in player; on the local backend
`leaderboard_submit` returns false and `leaderboard_top` is empty.

```javascript
function game_over(score) {
  leaderboard_submit("high", score);
  // Each entry is "rank,name,score" (same shape as steam_leaderboard_top).
  for (e in leaderboard_top("high", 10)) { print(e); }
}
```

Wire protocol (see `okay/Platform/Account/AccountService.hpp`):

```
POST <server>/leaderboard/<board>          {"score": N}   -> 200
GET  <server>/leaderboard/<board>?count=N                 -> 200
     {"entries": ["1,alice,500", "2,bob,300", ...]}
```

From C++: `okay::Account::LeaderboardSubmit(board, score)` and
`okay::Account::LeaderboardTop(board, count)` (returns `account::ScoreEntry`
rows with `name`, `score`, `rank`).

## Using accounts from a game (OkayScript)

The engine exposes these builtins, backed by the shared `okay::Account` service:

| Builtin | Returns | Notes |
| --- | --- | --- |
| `account_register(user, pass)` | `1` / `0` | create account + sign in |
| `account_login(user, pass)` | `1` / `0` | sign in |
| `account_logout()` | — | sign out, forget saved session |
| `account_is_logged_in()` | `1` / `0` | |
| `account_is_online()` | `1` / `0` | whether a server is configured |
| `account_username()` | string | empty when signed out |
| `account_token()` | string | current session token |
| `account_error()` | string | reason for the last failed register/login |
| `account_verify()` | `1` / `0` | re-check the session with the server (signs out if rejected) |
| `account_get(path)` | string | authenticated GET; response body, or `""` if not 2xx |
| `account_post(path, json)` | string | authenticated POST; response body, or `""` if not 2xx |
| `cloud_save(key, data)` | `1` / `0` | store a save slot on the server |
| `cloud_load(key)` | string | read a save slot (`""` if missing / offline) |
| `cloud_has(key)` | `1` / `0` | whether a save slot exists |
| `cloud_delete(key)` | `1` / `0` | delete a save slot |
| `cloud_list()` | array | the player's save slot names |
| `leaderboard_submit(board, score)` | `1` / `0` | submit a score (server keeps the best) |
| `leaderboard_top(board, count)` | array | top entries as `"rank,name,score"` strings |

```javascript
function start() {
  if (!account_is_logged_in()) {
    if (!account_login("player1", "s3cret!")) {
      print("Sign-in failed: " + account_error());
    }
  }
}
```

From C++ the same thing is available through `okay::Account` (see
`engine/include/okay/Platform/Account/Account.hpp`):

```cpp
auto r = okay::Account::Login("player1", "s3cret!");
if (!r.ok) std::cerr << okay::Account::LastError() << "\n";

// Validate a resumed session on launch, then call a protected endpoint.
if (okay::Account::VerifySession()) {
    auto resp = okay::Account::Api("/profile");          // GET by default
    if (resp.ok) std::cout << resp.body << "\n";
    // POST JSON: okay::Account::Api("/save", "POST", "{\"slot\":1}");
}
```
