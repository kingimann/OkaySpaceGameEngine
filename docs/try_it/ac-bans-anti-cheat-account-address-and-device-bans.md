---
id: ac-bans
row: | ac-bans | Anti-cheat: account, address (IP, CIDR) and device bans, with reason and end time; ban and unban tool | `OkaySpacePlayer.exe --server --cheat-sim-only bans --log bans.txt`, and `--server --ban` / `--unban` / `--bans` (Tools folder) | New 2026-11-29; tested headless on Linux over loopback; Windows, a real network and the Supabase part unverified |
---
## ac-bans. Anti-cheat: account, address and device bans

What this is: a game server can now ban an **account**, an **address or address range** (IPv4 or IPv6, like
`198.51.100.0/24`) and a **device** (a machine, found again even after a new disk, on any account). Each ban has a
reason, who made it and an end time (or none). A banned player is refused with the kind, the reason and the end. The
device id is made of salted one-way hashes on the player's PC (never the raw serial numbers) and travels only inside the
encrypted join. Details: `docs/online/anticheat.md`, "Bans: account, address, device".

**1. Watch every kind of ban work (about 30 seconds, nothing leaves your PC).**

1. Open a Command Prompt in the release's `Tools` folder (next to `OkaySpacePlayer.exe`).
2. Run: `OkaySpacePlayer.exe --server --cheat-sim-only bans --log bans.txt`
3. Open `bans.txt`. Under `[bans]` you should see these lines, each starting with `ok`:
   - `account ban refuses the banned account: banned from this server (account ban: aimbot seen by an admin; until ...)`
   - `another account on the same machine still gets in`, `after the unban the account gets in`
   - `address range ban refuses everyone from that range, signed in or not: ... (address ban: cheat farm on this network; until ...)`
   - `device ban refuses the machine even on a new account`, `...and after a new disk (the machine id is the same)`,
     `another machine with the same CPU model gets in`, `after the unban the machine gets in`
   - `a ban made during play kicks the player with the reason: ... caught on replay ...`
   - `a timed ban refuses while it runs`, `...and lets the player in once it has ended`
   and then `CAUGHT: 12 ban step(s) behaved` and `Result: 1 of 1 cheats caught ... YES`.
4. The ban file it wrote is named on that line (`.../bans/okay_bans.txt` in a new folder in your temp folder): open it
   to see what a ban line looks like (identity, made, ends, reason, by).

**2. Ban and unban with the tool (a real server's ban file).**

In the `Tools` folder (or wherever your dedicated server runs; the file is `okay_bans.txt` there):

1. `OkaySpacePlayer.exe --server --ban ip:198.51.100.0/24 --reason "cheat farm" --by me --log out.txt`
   `out.txt` says `[bans] address ban ip:198.51.100.0/24: until <a week from now>, reason "cheat farm", by me (okay_bans.txt)`.
   An address ban is timed (7 days) unless you add `--hours 0`; ranges wider than /8 (IPv4) or /16 (IPv6) are refused.
2. `OkaySpacePlayer.exe --server --ban u:some-account-id --hours 2 --reason "aimbot" --log out.txt` (an account ban for 2 hours).
3. `OkaySpacePlayer.exe --server --bans --log out.txt` lists both, with their kind, end, who made them and why.
4. `OkaySpacePlayer.exe --server --unban ip:198.51.100.0/24 --log out.txt` lifts one; `--bans` again shows it gone.
5. On a running dedicated server with the anti-cheat on (`--anticheat rules.okayac`), every player who joins is printed
   in its log as `anti-cheat: client 3 can be banned by: u:<account>  ip:<address>  hw:<device id>`. Copy one of those
   into `--ban` from a second Command Prompt in the same folder: within about 2 seconds the player is kicked with
   `banned from this server (... ban: <reason>; until ...)`, and is refused if they join again. (The `hw:` part appears
   only when the game joined with encryption on.)

**3. Platform-wide bans (the owner's step first).** For bans the session-ticket service enforces across every server,
the owner runs `docs/sql/anticheat_bans.sql` in the Supabase SQL editor (after `anticheat.sql`), then deploys the
`session-ticket` function again. Admins then add address bans to `ac_ip_bans` and device bans (`hw_parts`) to `ac_bans`
in the SQL editor; the launcher has no form for those yet.

**What is verified.** `anticheat_hard` (every kind blocks, ends and lifts; IPv4 and IPv6 ranges; the fuzzy device match;
the `--ban` tool; a live server rereading the file and kicking), `anticheat_backend` (no raw hardware value in a device
id or in the request to the ticket service; ids differ per game), the simulator's `bans` step, `anticheat_sql`
(`anticheat_bans.sql` on a local Postgres 16) and `bans_test.ts` (Node 22). All on Linux over loopback.
**Unverified:** nothing ran on Windows (the Windows machine id and volume serial reading is the existing code, not run
here); no real network; the SQL never ran on the real Supabase project and the updated Edge function was not deployed or
run on Deno (only its plain helpers were tested on Node). The game server speaks IPv4, so IPv6 bans matter at the
ticket service.
