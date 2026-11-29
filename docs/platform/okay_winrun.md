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
g++ -std=c++17 -O2 -pthread -I engine/include tools/okaywinrun/*.cpp -o okay-winrun
./okay-winrun program.exe            # runs it; the exit code is the program's
./okay-winrun --info program.exe     # sections, imports, and which imports okay-winrun does not have
OKAY_WINRUN_STRICT=1 ./okay-winrun program.exe    # refuse before start when an import is missing (as Windows does)
OKAY_WINRUN_RELOCATE=1 ./okay-winrun program.exe  # never use the preferred address (tests the relocation path)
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
| Exceptions | `seh.cpp` | `RaiseException` with the documented two-phase dispatch through the program's unwind tables, `RtlUnwindEx`, `RtlVirtualUnwind` (every unwind code, chained info, frame registers, prolog and epilog rules), `RtlLookupFunctionEntry`, `RtlCaptureContext`, `RtlRestoreContext`, `SetUnhandledExceptionFilter`. An unhandled exception ends the program with its code. |
| Text | `text.cpp` | UTF-16 and UTF-8, for every wide-character function. |

## Results (2026-11-29)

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
2. **Done (my part) / in progress:** what okay-ms's tests import: threads, locks, waits, DLLs, memory, exceptions
   (done); files, time, text conversion, environment, sockets, `bcrypt` (being written, `claude2/okay-winrun-crt`).
3. **In progress:** programs built by MinGW's g++: the C runtime `msvcrt.dll` (`claude2/okay-winrun-crt`). Then the
   whole okay-ms suite runs without Wine.
4. The engine's Windows test programs, so the Windows test run can also run on Linux.
5. Windows, input and OpenGL (`user32`, `gdi32`, `opengl32`) on our own X11 platform layer: the player, then the editor.
6. Sound (WASAPI through COM) and the rest.

## Not done / unverified

- **Unverified:** the exception dispatch (`seh.cpp`) has not yet run a MinGW C++ program (that needs `msvcrt.dll`).
  okay-ms's own programs use okay-ms's own exception runtime, which does not go through it.
- A DLL loaded by `LoadLibrary` while other threads already run: only the calling thread gets that DLL's TLS copy.
- `FreeLibrary` does not unload (no reference counts).
- Hardware exceptions (an access violation inside the program) are not turned into Windows exceptions yet: the
  program ends with a one-line crash message and exit code 128 + the signal number.
- Only x64 programs; no 32-bit, no ARM64.
- Nothing graphical, no sound, no COM, no registry.
