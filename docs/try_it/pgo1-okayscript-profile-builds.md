---
id: pgo1
row: | pgo1 | Compiled OkayScript: profile-guided builds (`--profile-generate`, `--profile-use`) and whole-program removal in `--release` | `Tools\okayscript.exe build` with `examples\okayscript_native` | New on `claude2/okayscript-pgo-lto`, not merged or released; tested on Linux (x64, arm64 in the simulator, windows-x64 through the kernel32 stand-ins); not run on a real Windows machine |
---
## pgo1. Compiled OkayScript: profile-guided builds and whole-program removal (branch `claude2/okayscript-pgo-lto`, not merged or released yet)

A profile-guided build is two builds with a run in between. The first build makes a program that counts how often
each part of its code runs. You run it once on typical input; at the end it writes the counts to a file (the
"profile"). The second build reads the file and uses the counts: the common path of each `if` falls straight through,
calls that run often are inlined, values used in hot loops get registers first, and functions that call each other
are put next to each other. The program does the same thing; it is only laid out better. `--release` also leaves out
every function and table the program never reaches.

This needs the release's `Tools\okayscript.exe` with the compiler in it (entry osnative1, merged as #1581) and this
branch. Open a Command Prompt in the folder where you unpacked the release (the one with `OkaySpace.exe`) and go to
`examples\okayscript_native`.

1. Build with counters: `..\..\Tools\okayscript.exe build --release --profile-generate primes.okay -o primes-gen.exe`
   No message.
2. Run it once: `primes-gen.exe`. You should see
   ```text
   primes below 5000000: 348513
   done
   ```
   and a new file `primes-gen.exe.profile` beside it. Open it in Notepad: the first line starts with `okayprof 1`,
   the next lines start with `f ` and a function name (the rest is the counts, as binary).
3. Build with the profile: `..\..\Tools\okayscript.exe build --release --profile-use primes-gen.exe.profile primes.okay -o primes-pgo.exe`
   No message means every function matched. `primes-pgo.exe` prints the same two lines.
4. Compare the speed with a plain `--release` build:
   `..\..\Tools\okayscript.exe build --release primes.okay -o primes.exe`, then in PowerShell
   `Measure-Command { .\primes.exe }` and `Measure-Command { .\primes-pgo.exe }` (repeat each a few times). For this
   small sieve expect about the same time: it has one hot loop and little branching. Programs that branch a lot gain
   more (the JSON benchmarks about 12%, see the wiki page Performance and Benchmarks); some are a little slower
   (particles about 6%).
5. A stale profile: change every `5000000` in `primes.okay` to `4000000` and repeat step 3 with the old profile. You
   should see `okayscript: warning: profile primes-gen.exe.profile: 174 functions match, 1 changed since the training
   run and are built without it (main)` (`main` is the file's top-level code; the count of matching functions may
   differ a little between versions), and the program still builds and prints `primes below 4000000: 283146` and
   `done`.
6. A missing profile: `--profile-use nothing.profile` prints
   `okayscript: warning: profile nothing.profile is not used: it can't be read` and builds as without one.

Verified here (Linux): steps 1 to 3, 5 and 6 with the Linux compiler (the same file names and messages), and on windows-x64 through the kernel32 stand-ins
(`okayscript/native/tests/profile.sh`, 25 checks: the profile written by CreateFileW and WriteFile, read back, the
same output). Unverified: all of the above on a real Windows machine; that Notepad shows the head as described.
Guide: `docs/wiki/okayscript/Compiler-Commands-and-Options.md` ("Profile-guided builds"); design note P in
`docs/scripting/okayscript_systems_design.md`.
