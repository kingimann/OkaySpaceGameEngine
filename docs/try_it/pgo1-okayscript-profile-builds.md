---
id: pgo1
row: | pgo1 | Compiled OkayScript: profile-guided builds (`--profile-generate`, `--profile-use`) and whole-program removal in `--release` | Not in the Windows release: the native compiler `okayscript build` is built by the engine's build or `okayscript/native/build.sh` | New on `claude2/okayscript-pgo-lto`, not merged or released; tested on Linux (x64, arm64 in the simulator, windows-x64 through the stand-ins); nothing run on Windows |
---
## pgo1. Compiled OkayScript: profile-guided builds and whole-program removal (branch `claude2/okayscript-pgo-lto`, not merged or released yet)

A profile-guided build is two builds with a run in between. The first build makes a program that counts how often
each part of its code runs. You run it once on typical input; at the end it writes the counts to a file (the
"profile"). The second build reads the file and uses the counts: the common path of each `if` falls straight through,
calls that run often are inlined, values used in hot loops get registers first, and functions that call each other
are put next to each other. The program does the same thing; it is only laid out better. `--release` also leaves out
every function and table the program never reaches.

**Can you try it in the Windows release today?** No. The release ships `Tools\okayscript.exe`, which runs scripts
(`Tools\okayscript.exe build ...` answers that `build` is not here). The compiler that makes programs, `okayscript
build`, is built only as a Linux tool today (the engine's own build makes it to compile the engine's OkayScript
systems). What is missing: a Windows build of that compiler shipped in `Tools\`. Until then, on Windows use WSL
(Ubuntu) with a copy of the repository, or any Linux machine:

1. Build the compiler: `JOBS=2 bash okayscript/native/build.sh --compiler-only`.
2. Take any program, for example `okayscript/native/tests/compare/json_bench.okay`, and build it with counters:
   `okayscript/native/build/okayscript build --release --profile-generate json_bench.okay -o jb`
3. Run it once: `./jb`. You should see its normal output, and a new file `jb.profile` starting with `okayprof 1`.
4. Build it again with the profile:
   `okayscript/native/build/okayscript build --release --profile-use jb.profile json_bench.okay -o jb2`
   No message means every function matched. Run `./jb2`: the same output as step 3, and on this machine about 10%
   faster than a plain `--release` build (`time ./jb2`; best of several runs). Some programs gain nothing, and
   particles_bench is about 6% slower with its profile.
   To make a Windows program from the same profile: add `--target windows-x64` to step 4 (copy the `.exe` to Windows
   and run it there; not tried on a real Windows PC).
5. Change the program a little (for example a constant in one function) and repeat step 4 with the old profile. You
   should see `N functions match, M changed since the training run and are built without it (...)`, naming the changed
   functions; the program still builds and runs correctly.
6. A cut or missing profile: `--profile-use nothing.profile` prints `... is not used: ...` and builds as without one.
7. The side-by-side numbers against g++ (including g++'s own profile-guided build):
   `bash okayscript/native/tests/compare/run_compare.sh` (columns "okay PGO" and "g++ PGO").

Verified here (Linux): steps 2 to 6 by `okayscript/native/tests/profile.sh` (25 checks, also windows-x64 through the
kernel32 stand-ins and linux-arm64 in the simulator) and step 7 by hand. Unverified: a real Windows run.
Guide: `docs/wiki/okayscript/Compiler-Commands-and-Options.md` ("Profile-guided builds"); design note P in
`docs/scripting/okayscript_systems_design.md`.
