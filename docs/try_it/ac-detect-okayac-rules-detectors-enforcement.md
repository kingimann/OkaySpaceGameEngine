---
id: ac-detect
row: | ac-detect | OkayAntiCheat: signed rule packs, client detectors (memory patch, injection, memory handles), enforcement levels, developer tools only warned | `OkaySpacePlayer.exe --server --cheat-sim-only rulepack,memory,inject,handle,automation,devtool --log okayac.txt` (Tools folder), then open the log | New in this change; tested on Linux (real probes); the Windows probes are compile-checked only, never run on Windows |
---
## ac-detect. OkayAntiCheat: rule packs, detectors and enforcement levels

What this is: six more steps of the cheat simulator (see `ac-cheat-sim`). They show the new parts of OkayAntiCheat
(`docs/online/okay_anticheat.md`, section 12): a signed rules database that can be updated without a new build, the
detectors running for real inside the program, and what the server does with each finding (log, warn, block, disconnect,
ban), including the protections: a finding from the player's own computer never bans, and a developer tool is only warned.
Nothing leaves your computer.

**How to try it (Windows release).**

1. Open a Command Prompt in the `Tools` folder of the release (next to `OkaySpacePlayer.exe`).
2. Run: `OkaySpacePlayer.exe --server --cheat-sim-only rulepack,memory,inject,handle,automation,devtool --log okayac.txt`
3. Wait about half a minute and open `okayac.txt`. You should see six blocks, each ending in `CAUGHT` and
   `the normal client next to it: untouched`:
   - `[rulepack]`: six `ok` lines: a signed pack (version 2) is taken; a pack changed after signing, an older one and an
     unsigned one are refused and version 2 stays; after a restart version 2 is still there; version 3 is taken.
   - `[memory]`: `before the patch: the code in memory matches the program file`, then
     `detector (real: one byte of this program's own code was changed in memory, then put back): ac.memory.code_patched ...`,
     `after putting it back: clean again`, then two server lines: the first `-> log (seen 1 of 2 times ...)`, the second
     `-> disconnect (a client-only finding: capped at disconnect)`, and `the rogue was disconnected ...; never banned on a
     client finding alone`. If Windows refuses the patch, the line says `simulated` instead.
   - `[inject]`: `real: 128 KiB of executable memory outside every module`, a `simulated load of okay_sim_cheat.dll`
     found as `inject.sim_cheat_module`, `server rule pack version 2`, and `the rogue was disconnected`.
   - `[handle]`: `real: a helper process held this program's memory open` (a second copy of `OkaySpacePlayer.exe` runs for
     a few seconds), `detector: process.sim_memory_tool access=0x38 holder=<hash> (the holder is sent as a hash, never its
     name)` and `the rogue was disconnected`. On newer Windows 11 the line may say the handle was hidden and the step was
     `simulated instead`; that is expected without admin rights.
   - `[automation]`: `48 presses sent as input packets; macro_pattern x2`, a server line `srv.macro_pattern -> warn`, and
     `a human-like player pressing the same combo: left alone`.
   - `[devtool]`: five server lines `devtool.sim_debugger -> warn (a developer, debugging, overlay or input tool: at most a
     warning ...)` although the pack asks for `ban`, and `the rogue was only warned, 5 times out of 5`.
4. The last line: `Result: 6 of 6 cheats caught, normal players left alone: YES.` The full run (`--cheat-sim` without
   `-only`) now has 15 steps and ends `15 of 15`.
5. Each step's evidence log is a real file: `okay_anticheat_incidents.log` in the step's folder (the folder is named in
   the first line of the log). Each line is one decision with `"rule"`, `"level"`, `"why"`, the player only as a short
   `"subject"` tag, and a `"hash"` that chains to the line before.
6. The rule-pack tool: `okayac-rules.exe check <file>` lists a pack, `okayac-rules.exe verify <file> --key <public key>`
   checks its signature. Signing needs the owner's key (see `docs/online/okay_anticheat.md` 12.8); try
   `okayac-rules.exe check ..\docs\online\anticheat_rules_example.txt` on a source checkout.

**What is verified.** `anticheat_hard` runs all 15 steps on Linux (the memory, inject and handle steps use the real Linux
probes: `/proc/self/maps`, a real patch of the test's own code, a real child holding `/proc/<pid>/mem`), and
`anticheat_rules`, `anticheat_detectors`, `anticheat_rules_tool` and `anticheat_sql` test the parts. **Unverified:** nothing
was run on Windows; the Windows probes (handle table, PE section check, VirtualQuery, thread start addresses, driver list)
are only compile-checked with MinGW; the `inject` step does not load a real DLL and no thread is started on injected code.
