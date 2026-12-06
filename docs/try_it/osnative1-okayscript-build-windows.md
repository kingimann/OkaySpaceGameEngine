---
id: osnative1
row: | osnative1 | Compiled OkayScript in the release: `Tools\okayscript.exe build hello.okay` makes `hello.exe` | `Tools\okayscript.exe` with `examples\okayscript_native` | New on `claude2/okayscript-build-windows`, not merged or released; the compiler is checked on a real Windows machine by GitHub's okaycodegen-run job; the release packaging was not run end to end |
---
## osnative1. Compiled OkayScript in the release: `okayscript build` on Windows (branch `claude2/okayscript-build-windows`, not merged or released yet)

Until now the release's `Tools\okayscript.exe` could only run scripts. `okayscript build` (which turns an OkayScript
file into a real Windows program, a `.exe` that runs without OkayScript installed) answered "`build` is not here".
Now the release ships the `okayscript.exe` that has the compiler in it. It still runs scripts exactly as before.
OkayScript's standard library is built into the program; a copy of its files is in `Tools\okay\` to read.

Open a Command Prompt (or PowerShell) in the folder where you unpacked the release (the one with `OkaySpace.exe`), then
go to the example folder: `cd examples\okayscript_native`.

1. Build the hello program: `..\..\Tools\okayscript.exe build hello.okay`
   You should see no message, and a new file `hello.exe` in the folder.
2. Run it: `hello.exe`. You should see exactly:
   ```text
   Hello from compiled OkayScript!
   1 + 2 + ... + 100 = 5050
   ```
   (the same as `hello.expected.txt`). `hello.exe` is a normal program: copy it anywhere and it runs on its own.
3. Build and run in one step: `..\..\Tools\okayscript.exe run hello.okay`. The same two lines.
4. A small benchmark (prime numbers below 5,000,000 with a sieve, 20 times):
   `..\..\Tools\okayscript.exe build primes.okay -o primes-debug.exe` and
   `..\..\Tools\okayscript.exe build --release primes.okay -o primes.exe`.
   Both print
   ```text
   primes below 5000000: 348513
   done
   ```
   In PowerShell, `Measure-Command { .\primes.exe }` against `Measure-Command { .\primes-debug.exe }`: the `--release`
   one should take about half the time (on the Linux machine these were made on: 0.63 s against 1.17 s of CPU time).
5. Mistakes are reported with the line: change `total` to `totl` in one line of `hello.okay` and build again. You should
   see `hello.okay:<line>:<column>: error ...` and no new `hello.exe`.
6. Scripts still run as before: `..\..\Tools\okayscript.exe --version`, or any script from `examples\okayscript_bytecode`.

What is verified: the compiler is built for Windows by MinGW exactly as `scripts/build-windows-dist.sh` builds it, and
GitHub's `okaycodegen-run` workflow runs steps 1 to 4 on a real Windows machine (`windows-latest`) and compares the
output with the `.expected.txt` files. On Linux: the examples built and ran with the Linux build of the same compiler,
and the Windows `okayscript.exe` was checked to be a Windows program that needs only `KERNEL32.dll` and `msvcrt.dll`.
Unverified: a whole release built with this change (the release job was not run), the installer, step 5 and 6 on
Windows, and Windows Defender's view of a freshly made `.exe` (unsigned programs can be held for a scan the first time).
If the compiler ever fails to build for a release, the release keeps the script-only `okayscript.exe`, which says
"`build` is not here" (the build log shows a warning "OkayScript compiler not shipped").
