---
id: okaylink
group: switches
row: | okaylink | OkayLink, our own linker (`okay-link`): links MinGW and MSVC objects into Windows EXEs and DLLs | **not in the release** (a developer tool); from a checkout on Linux, see below | Verified here on Linux under Wine and okay-winrun; the link.exe comparison job has not run yet |
---
## okaylink. OkayLink, our own linker

OkayLink (`okay-link`, part of okay-ms in `tools/okayms/`) is our own linker: it turns object files and libraries
into Windows x64 programs and DLLs. Nothing in the release uses it: the release is still linked by MinGW's linker, and
nothing changes for players. The guide, with what it can and cannot do yet: `docs/platform/okaylink.md`.

**You cannot try it in the Windows release.** It is a developer tool, like the rest of okay-ms, and is not shipped. What
is missing for that: a front end that MinGW's g++ can call, and linking the engine's own programs (the gap list in the
guide). Until then it is tried from a checkout:

1. On Linux with MinGW and Wine installed: `sh tools/okayms/build.sh`. Among its tests, `test_okaylink` links nine
   programs (C, C++ exceptions, thread_local, static constructors, weak symbols, a big object, a static library, a DLL
   with an EXE that uses it, Windows SDK imports) with both MinGW's linker and OkayLink and runs each under Wine and
   okay-winrun. You should see lines like `cxx_exceptions under Wine: GNU ld exit 22, okay-link exit 22, output same`
   and at the end `tests 13, checks passed 152, failed 0`.
2. The "How to try it" section of `docs/platform/okaylink.md` links a hello-world by hand and shows `/VERBOSE`, `/MAP`
   and `okay-pedump`.
3. On Windows with Visual Studio: `pwsh -File tools/okayms/linkcompat/run_linkexe_compat.ps1` links the same programs
   with link.exe and with OkayLink and compares them. The CI job "OkayLink vs link.exe (not required)" runs this on
   main. **Not run yet** (no Windows machine here); its first results will be in that job's log.
