# okay-winrun: our own runner for Windows programs on Linux (replaces Wine)

Last checked: 2026-11-29 (branch `claude2/okay-winrun`).

The owner asked on 2026-11-29: "Can we create our own wine or tool chain", then "Keep going then, no limits".
`okay-winrun` (`tools/okaywinrun/`) loads a 64-bit Windows program and runs it on Linux x86-64 with our own code in
place of Windows' DLLs. It is a developer tool: it is not shipped and not part of the CMake build.

**Written from:** Microsoft's public documentation only: "PE Format", "x64 calling convention", "x64 exception
handling", the documented layouts of CONTEXT, EXCEPTION_RECORD, DISPATCHER_CONTEXT, NT_TIB / TEB fields and
MEMORY_BASIC_INFORMATION, and each function's own documentation page. Nothing was taken from Wine, ReactOS or any other
project. Wine is used only as a black box to compare program output with. Each source file says what it was written
from.

## Use it

```
sh tools/okaywinrun/build.sh okay-winrun   # its own files plus our engine's platform layer (windows, OpenGL)
./okay-winrun program.exe            # runs it; the exit code is the program's
./okay-winrun --info program.exe     # sections, imports, and which imports okay-winrun does not have
OKAY_WINRUN_STRICT=1 ./okay-winrun program.exe    # refuse before start when an import is missing (as Windows does)
OKAY_WINRUN_RELOCATE=1 ./okay-winrun program.exe  # never use the preferred address (tests the relocation path)
OKAY_WINRUN_TRACE_SEH=1 ./okay-winrun program.exe # print every frame the exception dispatch and unwind visit
DISPLAY=:0 ./okay-winrun game.exe                 # a program with windows needs an X display (Xvfb works)
```

okay-ms's suite runs its programs with it instead of Wine: `OKAYMS_RUNNER=own sh tools/okayms/build.sh`
(`build.sh` always builds `okay-winrun`; with that setting it is put first on PATH under the command name the tests
call, so no test file changes).

A missing function does not stop a program from starting (MinGW programs import many functions they never call): its
import points at a small trap, and if the program calls it, okay-winrun prints
`the program called kernel32.dll!Name, which okay-winrun does not have yet` and ends it with exit code 127.

## How it works

| Part | File | What it does |
|---|---|---|
| Loader | `winrun.cpp` | Checks the headers (bounds-checked; a damaged file is refused, never read past its end), maps each image at its preferred address or elsewhere with its base relocations, fills imports, gives sections their page protection, registers TLS, and starts: TLS callbacks, each DLL's `DllMain` (dependencies first), then the entry point. The program's own DLLs are read from next to the program or the current folder, with their own imports; exports by name, ordinal and forwarder. |
| Thread block | `winrun.cpp` (`NewThreadBlock`) | Each thread's TEB, reached through GS as on Windows: stack bounds, `Self`, `ClientId`, the TLS array with this thread's copy of every image's TLS template, the PEB, `LastErrorValue` and the 64 `TlsSlots`. |
| Exports | every `*.cpp` file | Each DLL file registers its own table (`RegisterExports`); there is no central list. Functions use the Microsoft x64 calling convention (`__attribute__((ms_abi))`). |
| Handles and waits | `handles.cpp` | One handle table for every kind of object; all waits under one lock and condition variable (no lost wake-ups); `CloseHandle`; the per-thread last error. |
| kernel32: base | `kernel32.cpp` | `ExitProcess`, console handles and `WriteFile`, the process heap, `GetEnvironmentVariableA`. |
| kernel32: threads | `kernel32_threads.cpp` | `CreateThread` (with `CREATE_SUSPENDED`), exit codes, thread ids, `Sleep`, TLS slots, critical sections, SRW locks and condition variables on futexes (zero-initialised ones work), events, `WaitForSingleObject` / `WaitForMultipleObjects`. |
| kernel32: modules | `kernel32_modules.cpp` | `LoadLibrary*`, `GetProcAddress` (names and ordinals), `GetModuleHandle*`, `FreeLibrary`. Our own DLLs get fake handles. |
| kernel32: memory | `kernel32_memory.cpp` | `VirtualAlloc`, `VirtualFree`, `VirtualProtect`, `VirtualQuery`. |
| kernel32: files and system | `kernel32_files.cpp`, `files.hpp` | Files on the handle table (`CreateFileW`, `ReadFile`, `SetFilePointer(Ex)`, `SetEndOfFile`, sizes, types, attributes, `GetFileInformationByHandle`, delete, move, hard links, directories, `FindFirstFileW`, `GetFullPathNameW`, `GetTempPathW`, disk space, the one volume); `MultiByteToWideChar` / `WideCharToMultiByte`; environment; `FormatMessage`; system time, local time, time zone, performance counter, tick counts; `GetSystemInfo`, `GlobalMemoryStatusEx`, `GetProcessTimes`; `GlobalAlloc` / `LocalAlloc`; heap lock and walk; `GetLastError` / `SetLastError`. |
| C runtime (`msvcrt.dll`) | `msvcrt_*.cpp`, `msvcrt.hpp` | What MinGW programs import: start-up (`__getmainargs`, `_initterm`, `_onexit`, `exit`, the `_fmode` / `_commode` data), `FILE` streams in Microsoft's layout with text mode (LF written as CR LF), our own `printf` / `wprintf` formatter reading Microsoft's `va_list`, `scanf`, `setjmp` / `longjmp`, file descriptors, `_stat64`, `_findfirst64`, directories, strings, character classes, wide characters (16-bit), number parsing, `qsort`, `rand`, math, time and `strftime`, `signal` / `raise`, `_beginthreadex`, the "C" locale. |
| Sockets, random | `ws2_32.cpp`, `bcrypt.cpp` | Windows Sockets on Linux sockets (address families, option numbers, `fd_set` and error codes translated); `BCryptGenRandom` on `getrandom`. |
| Paths, code pages | `paths.cpp`, `codepage.cpp` | The path rule (below); code pages 1252 and 437 (from the engine's tables plus our own rows), UTF-8 for `CP_ACP`. |
| Exceptions | `seh.cpp` | `RaiseException` with the documented two-phase dispatch through the program's unwind tables, `RtlUnwindEx`, `RtlVirtualUnwind` (every unwind code in order, `SET_FPREG` resetting RSP from the frame register, chained info, prolog and epilog rules), `RtlLookupFunctionEntry`, `RtlCaptureContext`, `RtlRestoreContext`, `__C_specific_handler` (C's `__try` / `__except` / `__finally` scope tables), `SetUnhandledExceptionFilter`. Our dispatcher is Linux code without Windows unwind tables, so each call of a language handler records where a walk continues when it reaches our code (the exception's own context, or the frame an outer unwind is on: Windows' collided unwind), innermost first. An unhandled exception ends the program with its code. |
| Text | `text.cpp` | UTF-16 and UTF-8, for every wide-character function. |
| Windows and messages | `user32.cpp`, `gui.hpp` | A Windows window is one of our engine's own platform windows (`okay::platform`: X11 and GLX, opened at run time), so okay-winrun writes no X11 code. Window classes, `CreateWindowEx` (`WM_NCCREATE`, `WM_CREATE`, the first `WM_SIZE` when first shown), `DefWindowProc`, the message queue (`Peek`/`Get`/`Translate`/`DispatchMessage`, `Post`/`SendMessage`, `WM_QUIT`, `MsgWaitForMultipleObjectsEx`), platform events as `WM_*` messages (keys with virtual-key and scan codes from the engine's `Win32Keys.hpp`, text as `WM_CHAR`, mouse buttons and wheel, size, focus, close), window geometry with Windows 10's frame sizes (8-pixel sizing border, 23-pixel caption), window longs, DCs, key and cursor state, `GetSystemMetrics`, message boxes on stderr. |
| Pixel formats | `gdi32.cpp` | One pixel format (RGBA8, depth 24, stencil 8, double-buffered), `SwapBuffers`, `GetDeviceCaps`. |
| OpenGL | `opengl32.cpp`, `opengl_functions.inc` | wgl contexts (also `WGL_ARB_create_context`, swap control, `WGL_ARB_pixel_format`) and 507 OpenGL functions: each an adapter whose type comes from the system's `<GL/gl.h>` / `<GL/glext.h>` prototype, so the compiler converts between the Microsoft and System V calling conventions (they pass floating-point arguments differently). |
| Tool help, WinHTTP | `kernel32_modules.cpp`, `winhttp.cpp` | `CreateToolhelp32Snapshot` of modules with `Module32FirstW` / `Module32NextW`; `GetModuleFileNameW` / `A`; `WinHttpCrackUrl` (RFC 3986 parts). |

## The path rule (`paths.hpp`)

- Program to Linux: `\\?\` in front is dropped; a drive letter with a colon is dropped, so the rest is an absolute
  Linux path (`C:\tmp\a.txt` and `Z:\tmp\a.txt` are both `/tmp/a.txt`); `C:name` (drive-relative) is relative;
  backslashes become slashes; a relative path stays relative to the current directory, so a program's own relative
  paths work unchanged.
- Linux to program: `/a/b` is `Z:\a\b` (Wine's drive for the whole Linux tree), so `argv[0]`, `_getcwd` and
  `GetFullPathNameW` look as they do under Wine.
- Names keep their case: Linux file names are case-sensitive, so a program must use a file's real case.

## On purpose different from Wine

- `printf("%n")` stores nothing (Microsoft's current runtime refuses it too; Wine stores the count).
- The ANSI code page (`CP_ACP`, `GetACP`) is UTF-8 (65001), not 1252: Linux names and our own programs' text are UTF-8.
- `setlocale` knows only the "C" locale (`setlocale(LC_ALL, "")` answers "C"; Wine answers
  "English_United States.1252" and accepts other names).
- `FormatMessage` uses the texts in Microsoft's "System Error Codes" page ("The system cannot find the file
  specified."); Wine's are shorter ("File not found.").
- `mktime` normalises the fields it is given, as Microsoft documents (Wine left them as given).

## Results (2026-11-29)

- **okay-ms's whole suite with `OKAYMS_RUNNER=own`, round 2 (last full run, on this branch with main merged):
  5,703 checks pass, 12 fail, in 86 test programs.** Of the 12: 3 are `com_wine_calls`, which calls Wine's own DirectX
  and audio DLLs on purpose (no COM here yet); the other 9 came from two MinGW-built programs that called
  `ExitThread`, added after that run. Run by hand afterwards, both give Wine's exact output and exit code
  (`eh_threads`, and `link_random_extras`: our engine's `RandomExtras.cpp` with `tests/test_random_extras.cpp` built
  by MinGW g++, 37,947 checks, 0 failures, output byte for byte the same as Wine). Not re-run as a whole after that.
- **C++ exceptions of MinGW programs:** 17 of 17 programs (the suite's g++ exception programs and our own tests) give
  Wine's output and exit code, an uncaught throw included (`std::terminate`, exit 3).
- **Windows and OpenGL:** a MinGW program (class, window, pixel format, context, clear, `glReadPixels`, `SwapBuffers`,
  messages, `DestroyWindow`, `WM_QUIT`) on Xvfb gives Wine's pixel (51 102 153 255) and exit code; a hidden window gets
  no `WM_SIZE` until shown, as under Wine; a shown 320x200 window's client area is 304x161, Windows 10's frame (Wine's
  own frame gives 312x166).

Earlier results, kept for the record:

- `test_winrun_crt` (okay-ms's suite): 13 programs built by MinGW (C three ways: msvcrt's printf, fully static,
  MinGW's own printf; one C++ program): 34 of 34 runs give the same stdout, stderr and exit code as Wine, byte for
  byte; 174 checks, 0 failures. Covered: printf (exact digits, Microsoft's infinity forms, 3-digit exponents), wprintf,
  scanf, setjmp, files and text mode, stat, find, strings, character classes, numbers, sorting, time and strftime,
  atexit, threads, signals, kernel32 files / text / time / system information, code pages 437 and 1252, UDP and TCP
  sockets, `BCryptGenRandom`, and iostream / fstream in C++.
- okay-ms's whole suite with `OKAYMS_RUNNER=own` after the C runtime (`claude2/okay-winrun-crt`): 5508 checks pass,
  31 fail (before: 4862 and 503); 12 of 85 test programs have a failure (before: 44 of 84); MinGW reference programs that could not start (exit 127): 2 (before: 320).

- `test_winrun` (okay-ms's suite): 26 checks, 0 failures: output, exit code, relocated load, exceptions through
  okay-ms's own runtime, a missing import, damaged files.
- **882 okay-ms-built test programs run with no crash and no hang.** Every program that failed called a function that
  is not written yet.
- okay-ms's whole suite with `OKAYMS_RUNNER=own`: 40 of 84 test programs pass completely (before the threads, modules,
  memory and exception parts). The rest fail on functions not written yet, mostly the C runtime (`msvcrt.dll`) that
  the MinGW-built reference programs need.
- Same output and exit code as Wine for: a program using text, lists, the heap, printing and exceptions; thread-local
  variables (with and without constructors); the relocated load; every okay-ms test program that uses its own DLLs
  (10); a 4-thread program with a critical section, TLS slots, `thread_local`, `LoadLibrary` and `GetProcAddress`
  (three runs).

## The plan ("no limits")

1. **Done:** okay-ms console programs.
2. **Done:** what okay-ms's tests import: threads, locks, waits, DLLs, memory, exceptions, files, time, text
   conversion, environment, sockets, `bcrypt`, tool help, `WinHttpCrackUrl`.
3. **Done:** programs built by MinGW's g++: our own C runtime `msvcrt.dll`, and their C++ exceptions.
4. Next: the engine's Windows test programs, so the Windows test run can also run on Linux.
5. **Started:** windows, input and OpenGL (`user32`, `gdi32`, `opengl32`) on our engine's own platform layer. A MinGW
   OpenGL program runs (window, context, clear, read-back, messages, quit); next the engine's player, then the editor.
6. Sound (WASAPI through COM), COM itself, Direct3D, and the rest.

## Not done / unverified

- The C runtime has no `system` or `_spawn*`, no wide `scanf` family, and no locales other than "C". A program that
  calls a missing function stops with the "does not have yet" message.
- `longjmp` puts the saved registers back but does not run the termination handlers or C++ destructors of the frames
  it leaves (Microsoft's own does).
- `HeapWalk` shows one region and one block standing for the heap: the host's allocator cannot be walked.
- `strftime`'s `%Z` / `%z` give "Greenwich Standard Time" under UTC (as Wine does) and the host's abbreviation in other
  zones; Windows would give its own long zone name.
- `_stat64` and friends report `st_ino` 0 and the Z: drive number, as msvcrt does; file names are not matched without
  regard to case.

- A DLL loaded by `LoadLibrary` while other threads already run: only the calling thread gets that DLL's TLS copy.
- `FreeLibrary` does not unload (no reference counts).
- Hardware exceptions (an access violation inside the program) are not turned into Windows exceptions yet: the
  program ends with a one-line crash message and exit code 128 + the signal number.
- Only x64 programs; no 32-bit, no ARM64.
- Windows: one message queue for the process (not one per thread); the frame is not drawn (the platform window is the
  client area, with Windows 10's frame sizes kept in every rectangle); child windows are not shown; no raw input, no
  clipboard, no menus, no GDI drawing (only what OpenGL programs need). The engine's player and editor have not been run
  on it yet.
- No sound (WASAPI through COM), no COM at all (`ole32`), no Direct3D, no registry. okay-ms's `com_wine_calls` test
  calls Wine's own DirectX and audio DLLs on purpose, so it cannot pass without them.
