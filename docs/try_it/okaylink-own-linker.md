---
id: okaylink
group: switches
row: | okaylink | OkayLink, our own linker (`okay-link`): links MinGW and MSVC objects into Windows EXEs and DLLs; g++ can use it, and `-DOKAY_USE_OKAYLINK=ON` links a MinGW build with it | **not in the release** (a developer tool; releases refuse the switch); from a checkout on Linux, see below | Verified here on Linux under Wine and okay-winrun; the link.exe comparison job has not run yet; never run on real Windows |
---
## okaylink. OkayLink, our own linker

OkayLink (`okay-link`, part of okay-ms in `tools/okayms/`) is our own linker: it turns object files and libraries
into Windows x64 programs and DLLs. Nothing in the release uses it: the release is still linked by MinGW's linker, and
nothing changes for players. The guide, with what it can and cannot do yet: `docs/platform/okaylink.md`.

**You cannot try it in the Windows release.** It is a developer tool, like the rest of okay-ms, and is not shipped, and
a release build refuses the switch that would use it (`OKAY_USE_OKAYLINK`). What is missing before a release could use
it: the engine's Windows tests run with an OkayLink build, the link.exe job, and your approval (the guide's "Switch only
when"). Until then it is tried from a checkout on Linux with MinGW and Wine:

1. `sh tools/okayms/build.sh`. Among its tests, `test_okaylink` links programs (C, C++ exceptions, thread_local, static
   constructors, weak symbols, a big object, a static library, a DLL with an EXE that uses it, Windows SDK imports, a DLL
   variable used without dllimport, resources) with both MinGW's linker and OkayLink and runs each under Wine and
   okay-winrun. You should see lines like `cxx_exceptions under Wine: GNU ld exit 22, okay-link exit 22, output same`,
   `auto-import under Wine: GNU ld exit 42, okay-link exit 42 (with GNU's DLL 42), output same`,
   `resources under Wine: GNU ld exit 3, okay-link exit 3, output same`, and at the end
   `tests 18, checks passed 229, failed 0`.
2. g++ with OkayLink as its linker: make a folder with a link named `collect2` to `tools/okayms/build/okay-link`, then
   `x86_64-w64-mingw32-gcc -B<that folder>/ -o hi.exe hi.c` and `wine hi.exe`. Add `-Wl,--verbose` to see what OkayLink
   did (which library members it pulled and why). The exact commands are in the guide's "How to try it".
3. A whole MinGW build linked by OkayLink: after step 1, configure the MinGW cross build with
   `-DOKAY_USE_OKAYLINK=ON` (cmake prints a warning that it is a developer build), build a program with `ninja -j2`
   and run it with Wine. Expected: it behaves like the GNU-ld build; `x86_64-w64-mingw32-objdump -p` on it shows linker
   version 0.1 (GNU ld writes 2.41), which is how you can tell which linker made it. Done here (round 2):
   `OkaySpacePlayer.exe` linked this way gives the same output as the GNU-ld build for `--help`, for
   `OKAY_PRINT_STACK_AND_EXIT=1`, and for `game.okayscene --server --cheat-sim` ("8 of 8 cheats caught"), under Wine and
   okay-winrun.
4. On Windows with Visual Studio: `pwsh -File tools/okayms/linkcompat/run_linkexe_compat.ps1` links the same programs
   with link.exe and with OkayLink and compares them. The CI job "OkayLink vs link.exe (not required)" runs this on
   main. **Not run yet** (no Windows machine here); its first results will be in that job's log.
