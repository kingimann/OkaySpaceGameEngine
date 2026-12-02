---
id: okaylink
group: switches
row: | okaylink | OkayLink, our own linker (`okay-link`): links MinGW and MSVC objects into Windows EXEs and DLLs; g++ can use it, and `-DOKAY_USE_OKAYLINK=ON` links a MinGW build with it | **not in the release** (a developer tool; releases refuse the switch); from a checkout on Linux, see below | Verified here on Linux under Wine and okay-winrun (round 3: the player, launcher, editor, Script Editor, Visual Script, Browser and 125 engine tests); the link.exe comparison job has not run yet; never run on real Windows |
---
## okaylink. OkayLink, our own linker

OkayLink (`okay-link`, part of okay-ms in `tools/okayms/`) is our own linker: it turns object files and libraries
into Windows x64 programs and DLLs. Nothing in the release uses it: the release is still linked by MinGW's linker, and
nothing changes for players. The guide, with what it can and cannot do yet: `docs/platform/okaylink.md`.

**You cannot try it in the Windows release.** It is a developer tool, like the rest of okay-ms, and is not shipped, and
a release build refuses the switch that would use it (`OKAY_USE_OKAYLINK`). What is missing before a release could use
it: the whole engine test suite run with an OkayLink build, the link.exe job, and your approval (the guide's "Switch only
when"). Until then it is tried from a checkout on Linux with MinGW and Wine:

1. `sh tools/okayms/build.sh` (round 3: the tools are built with `-O2` now). Among its tests, `test_okaylink` links
   programs (C, C++ exceptions, thread_local, static constructors, weak symbols, a big object, a static library, a DLL
   with an EXE that uses it, Windows SDK imports, a DLL variable used without dllimport, resources, and in round 3
   `--allow-multiple-definition`, a delay-loaded DLL and debug information) with both MinGW's linker and OkayLink and
   runs each under Wine and okay-winrun. You should see lines like
   `cxx_exceptions under Wine: GNU ld exit 22, okay-link exit 22, output same`,
   `delay-load under Wine: GNU ld exit 48, okay-link exit 48, output same`,
   `dbghelp names under Wine: GNU ld exit 7, okay-link exit 7, output same`,
   `C++ with -g under Wine: GNU ld exit 22, okay-link exit 22, output same`, and at the end
   `tests 22, checks passed 290, failed 0`.
2. g++ with OkayLink as its linker: make a folder with a link named `collect2` to `tools/okayms/build/okay-link`, then
   `x86_64-w64-mingw32-gcc -B<that folder>/ -o hi.exe hi.c` and `wine hi.exe`. Add `-Wl,--verbose` to see what OkayLink
   did (which library members it pulled and why). The exact commands are in the guide's "How to try it", with a
   round 3 example of `/DELAYLOAD` (a DLL that is loaded only when the program first calls it: the program prints
   `before: 0000000000000000`, `twice: 42`, then the DLL's address).
3. A whole MinGW build linked by OkayLink: after step 1, configure the MinGW cross build with
   `-DOKAY_USE_OKAYLINK=ON` (cmake prints a warning that it is a developer build), build a program with `ninja -j2`
   and run it with Wine. Expected: it behaves like the GNU-ld build; `x86_64-w64-mingw32-objdump -p` on it shows linker
   version 0.1 (GNU ld writes 2.41), which is how you can tell which linker made it. Done here in round 3: the player
   (`--help`, `--server --cheat-sim`, and the physics toys scene on a virtual display), the launcher (its sign-in
   screen), the Script Editor, Visual Script and the Browser give the same output and the same screenshots as the
   GNU-ld builds; so does the editor (`--version`, `--selftest`, a forced crash report with `OKAY_TEST_CRASH=1`, and
   its window with `--dev`); and 125 of the engine's tests run with both linkers: the same 122 pass and the same 3 fail.
4. On Windows with Visual Studio: `pwsh -File tools/okayms/linkcompat/run_linkexe_compat.ps1` links the same programs
   with link.exe and with OkayLink and compares them. The CI job "OkayLink vs link.exe (not required)" runs this on
   main. **Not run yet** (no Windows machine here); its first results will be in that job's log.
