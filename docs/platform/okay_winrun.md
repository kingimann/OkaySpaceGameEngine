# okay-winrun: our own runner for Windows programs on Linux (replaces Wine)

Last checked: 2026-11-30 (branch `claude2/okay-winrun-6`, round 6: the engine's Windows editor (`OkayEngine.exe`) runs on
okay-winrun and draws; fibers, mutexes, other processes, the wide `scanf` family; more of the engine's Windows test list.
Before it round 5, `claude2/okay-winrun-5`: the engine library built with MinGW and its Windows test list run on okay-winrun and Wine; shader model 5.0 / 5.1 and the rest of what the engine's shaders need in our HLSL compiler, every engine shader drawn under Wine's Direct3D 11; before it round 4, `claude2/okay-winrun-4`: our own HLSL compiler and root signatures).

The owner asked on 2026-11-29: "Can we create our own wine or tool chain", then "Keep going then, no limits".
`okay-winrun` (`tools/okaywinrun/`) loads a 64-bit Windows program and runs it on Linux x86-64 with our own code in
place of Windows' DLLs. It is a developer tool: it is not shipped and not part of the CMake build.

**Written from:** Microsoft's public documentation only: "PE Format", "x64 calling convention", "x64 exception
handling", the documented layouts of CONTEXT, EXCEPTION_RECORD, DISPATCHER_CONTEXT, NT_TIB / TEB fields and
MEMORY_BASIC_INFORMATION, and each function's own documentation page. Nothing was taken from Wine, ReactOS or any other
project. Wine is used only as a black box to compare program output with. Each source file says what it was written
from. Round 6 added, from the same kind of source: Microsoft's pages on
CreateProcess, STARTUPINFO and PROCESS_INFORMATION, "Parsing C command-line arguments", GetExitCodeProcess, job objects
(JOBOBJECT_EXTENDED_LIMIT_INFORMATION), anonymous pipes and PeekNamedPipe, _spawn / _cwait / system, fibers
(ConvertThreadToFiber, CreateFiberEx, SwitchToFiber and the NT_TIB fields), CreateMutex / ReleaseMutex, OpenThread,
RtlGetVersion and OSVERSIONINFOEXW, GetVolumePathName, GetDriveType, GetTempFileName, GetKeyState, VkKeyScanEx,
MapVirtualKeyEx and "Virtual-Key Codes", "Recognized environment variables", and "Format specification fields: scanf and
wscanf functions"; for the Linux side the man pages of fork, execve, waitpid, pipe2, close_range and process_vm_readv.
Round 7 added, from the same kind of source: Microsoft's pages "Creating and Opening Files" (the sharing table) and
CreateFileW's dwShareMode and FILE_FLAG_OPEN_REPARSE_POINT, DeleteFileW, MoveFileExW (MOVEFILE_COPY_ALLOWED,
MOVEFILE_DELAY_UNTIL_REBOOT, MOVEFILE_WRITE_THROUGH), ReplaceFileW and its ERROR_UNABLE_TO_* codes, _sopen / _wsopen and
the _SH_* share flags, LockFile, LockFileEx, UnlockFile, UnlockFileEx and OVERLAPPED, ReadFile / WriteFile ("Considerations
for working with synchronous file handles", "Testing for the End of a File"), CreateSymbolicLinkW, FILE_ATTRIBUTE_REPARSE_POINT,
IO_REPARSE_TAG_SYMLINK and WIN32_FIND_DATAW's dwReserved0, GetFinalPathNameByHandleW (FILE_NAME_* and VOLUME_NAME_*),
RmStartSession, RmRegisterResources, RmGetList, RM_PROCESS_INFO and RmEndSession, WinVerifyTrust, WINTRUST_DATA,
WINTRUST_FILE_INFO and the TRUST_E_* values, ShellExecuteExW and SHELLEXECUTEINFOW, WinHttpAddRequestHeaders, CreateMutex's
named objects, CREATE_SUSPENDED and ResumeThread, PeekNamedPipe; "PE Format" (the certificate table, data directory 4);
for the Linux side the man pages of fcntl (open file description locks), tee, readlink and symlink, and proc(5). Round 7, like
every round, was written from Microsoft's API pages, the PE Format spec and Linux man pages; nothing was copied from
Wine or any other project.

## Use it

```
sh tools/okaywinrun/build.sh okay-winrun   # its own files plus our engine's platform layer (windows, OpenGL)
./okay-winrun program.exe            # runs it; the exit code is the program's
./okay-winrun --info program.exe     # sections, imports, and which imports okay-winrun does not have
OKAY_WINRUN_STRICT=1 ./okay-winrun program.exe    # refuse before start when an import is missing (as Windows does)
OKAY_WINRUN_RELOCATE=1 ./okay-winrun program.exe  # never use the preferred address (tests the relocation path)
OKAY_WINRUN_TRACE_SEH=1 ./okay-winrun program.exe # print every frame the exception dispatch and unwind visit
OKAY_WINRUN_DEBUG_STRINGS=1 ./okay-winrun p.exe   # print OutputDebugString text on stderr (else it goes nowhere)
DISPLAY=:0 ./okay-winrun game.exe                 # a program with windows needs an X display (Xvfb works)
OKAY_WINRUN_AUDIO=null ./okay-winrun game.exe    # the program's sound plays into the engine's null device (no sound card)
OKAY_WINRUN_AUDIO=none ./okay-winrun game.exe    # no audio device at all (the program sees a Windows without sound)
```

Run our own Windows player on it (round 3; a developer check, not something the owner's Windows release needs):

```
cmake -S . -B build-winplayer -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.toolchain.cmake \
      -DCMAKE_BUILD_TYPE=Release -DOKAY_BUILD_TESTS=OFF -DOKAY_BUILD_SANDBOX=OFF -DOKAY_BUILD_LAUNCHER=OFF \
      -DOKAY_BUILD_PLAYER=ON -DOKAY_USE_SODIUM=OFF -DCMAKE_FIND_ROOT_PATH=/usr/x86_64-w64-mingw32
ninja -C build-winplayer -j2 okay-player            # about 40 minutes on 2 jobs
Xvfb :97 -screen 0 1280x800x24 +extension GLX +render &
mkdir run && cp build-winplayer/bin/OkaySpacePlayer.exe run/ && cp -r examples/lighting run/ && cd run
DISPLAY=:97 ../okay-winrun OkaySpacePlayer.exe --log player.log lighting/sunny_day.okayscene
```

Expect a 960x600 window with the sunny-day scene; F3 shows "renderer: OpenGL (GPU)". The log is in `player.log`.
With a sound card (ALSA's default device works), the player's sound comes out of the speakers, and `player.log` has
`okay-winrun: sound output opened (44100 Hz, 2 channels, float, platform audio)` (the player sends okay-winrun's
stderr into its log). Without one, the log says `okay-winrun: no sound output (...)` and the player runs silent.

Run our own Windows editor on it (round 6; a developer check, like the player):

```
cmake -S . -B build-wined -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.toolchain.cmake \
      -DCMAKE_BUILD_TYPE=Release -DOKAY_BUILD_TESTS=OFF -DOKAY_BUILD_SANDBOX=OFF -DOKAY_BUILD_LAUNCHER=OFF \
      -DOKAY_BUILD_PLAYER=OFF -DOKAY_BUILD_EDITOR=ON -DOKAY_USE_SODIUM=OFF -DCMAKE_FIND_ROOT_PATH=/usr/x86_64-w64-mingw32
ninja -C build-wined -j2 okay-editor               # about an hour on 2 jobs on a busy machine
Xvfb :96 -screen 0 1600x1000x24 +extension GLX +render &
mkdir run && cp build-wined/bin/OkayEngine.exe run/ && cp -r examples/lighting run/ && cd run
DISPLAY=:96 OKAY_DEV=1 OKAY_TEST_NO_SIGNIN=1 ../okay-winrun OkayEngine.exe --dev
```

`OKAY_DEV=1` / `--dev` skip the "open it from the launcher" check and `OKAY_TEST_NO_SIGNIN=1` the sign-in (both the
editor's own test switches). Expect the editor's window, 1280x800 in the screen, with an empty untitled scene (Main
Camera), the menus and panels, about 5 frames a second on Xvfb's software OpenGL. File > Open Scene..., type
`lighting/sunny_day.okayscene`, Open, Don't Save: the sunny-day scene in the Scene view; Play shows it in the Game view.
File > Exit ends it with exit code 0.

okay-winrun's own C runtime and kernel32 checks (round 6; programs in `tools/okaywinrun/tests/`, each built twice with
MinGW and compared with Wine byte for byte):

```
sh tools/okaywinrun/crt_tests.sh        # expect "6 passed, 0 failed" with Wine installed (OKAY_WINRUN=path uses a
                                        # built okay-winrun; KEEP=1 keeps the work folder)
```

okay-ms's suite runs its programs with it instead of Wine: `OKAYMS_RUNNER=own sh tools/okayms/build.sh`
(`build.sh` always builds `okay-winrun`; with that setting it is put first on PATH under the command name the tests
call, so no test file changes). Since round 4 that run has no failures.

Some of the engine's own unit tests, built for Windows by MinGW and run on it (round 4):

```
sh tools/okaywinrun/engine_tests.sh     # builds 23 tests (each with only the engine files it needs), runs each on
                                        # okay-winrun and, when installed, Wine; prints one line per test
```

Expect `23 passed, 0 failed`, one line per test such as `sib_reader: okay-winrun exit 0, 33307 checks, 0 failures;
same as Wine`. It takes about 20 minutes on 2 jobs and needs about 100 MB, deleted at the end (`KEEP=1` keeps it).

The whole Windows test list on it (round 5), from a MinGW build of the engine library:

```
cmake -S . -B bwt -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.toolchain.cmake -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG" -DCMAKE_C_FLAGS_RELEASE="-O1 -DNDEBUG" -DOKAY_BUILD_TESTS=ON \
      -DOKAY_BUILD_SANDBOX=OFF -DOKAY_BUILD_LAUNCHER=OFF -DOKAY_BUILD_PLAYER=OFF -DOKAY_BUILD_EDITOR=OFF \
      -DOKAY_USE_SODIUM=OFF -DCMAKE_FIND_ROOT_PATH=/usr/x86_64-w64-mingw32
ninja -C bwt -j2 okay_engine                      # the library only (about 100 MB of objects, hours on a busy machine)
WINEPREFIX=$PWD/my-wine python3 tools/okaywinrun/engine_ctest.py bwt ./okay-winrun --wine /usr/lib/wine/wine64
```

`engine_ctest.py` reads the test list from the build's `CTestTestfile.cmake` files, builds the programs eight at a time,
runs each under okay-winrun and under Wine (`--wine`; leave it out to run okay-winrun only), deletes it again, and
prints `name, okay-winrun exit code, seconds, Wine exit code, same output / output differs` per test (also into
`engine_ctest.tsv`; each run's output in `engine_ctest_logs/`). `--only REGEX` / `--skip REGEX` pick tests,
`--from N` / `--count N` a part of the list, `--skip-listed FILE` leaves out the tests an earlier `.tsv` names (round 6:
to go on where a run stopped); it stops when the disk has less than 3 GB free. Timings, local port numbers and the
temporary folder (Wine's prefix has its own) are left out of the comparison; `--recompare` compares the saved outputs
again after that rule changes.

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
| kernel32 and user32: resources | `kernel32_resources.cpp` | `FindResourceA` / `W` (and the `Ex` forms, which take the first language), `SizeofResource`, `LoadResource`, `LockResource`, `FreeResource`, `LoadStringA` / `W`: the resource tree of the mapped image ("PE Format", "The .rsrc Section"; added with OkayLink round 2, whose resource test now runs here too). |
| kernel32: memory | `kernel32_memory.cpp` | `VirtualAlloc`, `VirtualFree`, `VirtualProtect`, `VirtualQuery`. |
| kernel32: files and system | `kernel32_files.cpp`, `files.hpp` | Files on the handle table (`CreateFileW`, `ReadFile`, `SetFilePointer(Ex)`, `SetEndOfFile`, sizes, types, attributes, `GetFileInformationByHandle`, delete, move, hard links, directories, `FindFirstFileW`, `GetFullPathNameW`, `GetTempPathW`, disk space, the one volume; round 6: `GetVolumePathNameW`, `GetDriveTypeW` (`DRIVE_FIXED`), `GetVolumeNameForVolumeMountPointW`, `DeviceIoControl` (no devices: `ERROR_INVALID_FUNCTION`), `GetLongPathNameW`, `GetTempFileNameW`, `GetSystemDirectoryW`, `GetCurrentDirectoryA`); `MultiByteToWideChar` / `WideCharToMultiByte`; environment; `FormatMessage`; system time, local time, time zone, performance counter, tick counts; `GetSystemInfo`, `GlobalMemoryStatusEx`, `GetProcessTimes`; `GlobalAlloc` / `LocalAlloc`; heap lock and walk; `GetLastError` / `SetLastError`. |
| C runtime (`msvcrt.dll`) | `msvcrt_*.cpp`, `msvcrt.hpp` | What MinGW programs import: start-up (`__getmainargs`, `_initterm`, `_onexit`, `exit`, the `_fmode` / `_commode` data), `FILE` streams in Microsoft's layout with text mode (LF written as CR LF), our own `printf` / `wprintf` formatter reading Microsoft's `va_list`, `scanf` and (round 6) the wide `swscanf` / `fwscanf` / `wscanf` family, the `_environ` data, `setjmp` / `longjmp`, file descriptors, `_stat64`, `_findfirst64`, directories, strings, character classes, wide characters (16-bit), number parsing, `qsort`, `rand`, math, time and `strftime`, `signal` / `raise`, `_beginthreadex`, the "C" locale. |
| Sockets, random | `ws2_32.cpp`, `bcrypt.cpp` | Windows Sockets on Linux sockets (address families, option numbers, `fd_set` and error codes translated); `BCryptGenRandom` on `getrandom`. |
| Paths, code pages | `paths.cpp`, `codepage.cpp` | The path rule (below); code pages 1252 and 437 (from the engine's tables plus our own rows), UTF-8 for `CP_ACP`. |
| Exceptions | `seh.cpp` | `RaiseException` with the documented two-phase dispatch through the program's unwind tables, `RtlUnwindEx`, `RtlVirtualUnwind` (every unwind code in order, `SET_FPREG` resetting RSP from the frame register, chained info, prolog and epilog rules), `RtlLookupFunctionEntry`, `RtlCaptureContext`, `RtlRestoreContext`, `__C_specific_handler` (C's `__try` / `__except` / `__finally` scope tables), `SetUnhandledExceptionFilter`. Our dispatcher is Linux code without Windows unwind tables, so each call of a language handler records where a walk continues when it reaches our code (the exception's own context, or the frame an outer unwind is on: Windows' collided unwind), innermost first. An unhandled exception ends the program with its code. |
| Text | `text.cpp` | UTF-16 and UTF-8, for every wide-character function. |
| Windows and messages | `user32.cpp`, `gui.hpp` | A Windows window is one of our engine's own platform windows (`okay::platform`: X11 and GLX, opened at run time), so okay-winrun writes no X11 code. Window classes, `CreateWindowEx` (`WM_NCCREATE`, `WM_CREATE`, the first `WM_SIZE` when first shown), `DefWindowProc`, the message queue (`Peek`/`Get`/`Translate`/`DispatchMessage`, `Post`/`SendMessage`, `WM_QUIT`, `MsgWaitForMultipleObjectsEx`), platform events as `WM_*` messages (keys with virtual-key and scan codes from the engine's `Win32Keys.hpp`, text as `WM_CHAR`, mouse buttons and wheel, size, focus, close), window geometry with Windows 10's frame sizes (8-pixel sizing border, 23-pixel caption), window longs, DCs, key and cursor state (round 6: `GetKeyState` follows the key messages the program has read, as documented, and `GetAsyncKeyState` the keyboard), one keyboard layout (US English: `GetKeyboardLayout`, `VkKeyScanW` / `ExW`, `MapVirtualKeyExW` with `MAPVK_VK_TO_VSC_EX`), `GetSystemMetrics`, message boxes on stderr. |
| Pixel formats | `gdi32.cpp` | One pixel format (RGBA8, depth 24, stencil 8, double-buffered), `SwapBuffers`, `GetDeviceCaps`. |
| OpenGL | `opengl32.cpp`, `opengl_functions.inc` | wgl contexts (also `WGL_ARB_create_context`, swap control, `WGL_ARB_pixel_format`) and 507 OpenGL functions: each an adapter whose type comes from the system's `<GL/gl.h>` / `<GL/glext.h>` prototype, so the compiler converts between the Microsoft and System V calling conventions (they pass floating-point arguments differently). |
| Tool help, WinHTTP | `kernel32_modules.cpp`, `winhttp.cpp` | `CreateToolhelp32Snapshot` of modules with `Module32FirstW` / `Module32NextW`; `GetModuleFileNameW` / `A`; `WinHttpCrackUrl` (RFC 3986 parts); sessions, connections and requests of an offline machine (`WinHttpSendRequest` fails with `ERROR_WINHTTP_CANNOT_CONNECT`). |
| Processes (round 6) | `kernel32_process.cpp` | `CreateProcessW` / `A` (Microsoft's command-line parsing rules, ".exe" added, the documented search order, an environment block, a folder, `STARTF_USESTDHANDLES`): a Windows program (a file starting with "MZ") runs in a new okay-winrun process; anything else fails with `ERROR_BAD_EXE_FORMAT`. `GetExitCodeProcess` (`STILL_ACTIVE` while it runs), `TerminateProcess`, `GetProcessId`, waits on process handles, `CreatePipe`, `PeekNamedPipe`, `ReadFile` at the end of a pipe (`ERROR_BROKEN_PIPE`), `SetHandleInformation`, job objects (`AssignProcessToJobObject`, kill-on-close, `TerminateJobObject`), `STARTUPINFOEX` attribute lists (accepted, no effect), `ReadProcessMemory` of this process (a bad address fails instead of crashing); msvcrt's `_spawnv` / `_spawnvp` / `_spawnve` / `_spawnvpe` / `_spawnl` / `_spawnlp` / `_wspawnv` / `_wspawnvp`, `_cwait`, and `system` / `_wsystem` (through Linux's `/bin/sh -c`: there is no `cmd.exe`). |
| Fibers and mutexes (round 6) | `kernel32_threads.cpp` | `ConvertThreadToFiber(Ex)`, `CreateFiber(Ex)`, `SwitchToFiber` (our own assembly: the System V callee-saved registers, MXCSR and the x87 control word on the fiber's stack; the TEB's stack bounds and `FiberData` switched as documented, so `GetCurrentFiber` / `GetFiberData` work), `DeleteFiber`, `IsThreadAFiber`, `ConvertFiberToThread`; `CreateMutexA` / `W` (names shared inside the process, `ERROR_ALREADY_EXISTS`), `OpenMutexA` / `W`, `ReleaseMutex` (`ERROR_NOT_OWNER`); `OpenThread` by thread id. |
| kernel32: thread control and system | `kernel32_threads.cpp`, `kernel32_system.cpp` | `GetCurrentThread`'s pseudo handle; `SuspendThread` / `ResumeThread` / `GetThreadContext` / `SetThreadContext` (a suspended thread waits in a signal handler that keeps its registers as a CONTEXT); thread priority (kept, not applied) and times; semaphores; `DuplicateHandle` within the process; `GetHandleInformation`; `OpenProcess`; `IsDebuggerPresent` / `CheckRemoteDebuggerPresent` (no debugger); `OutputDebugString`; console modes (a terminal only); the Windows folder (`C:\windows`); `GetUserDefaultLocaleName` (from `LANG`); affinity masks; `GetSystemTimeAdjustment`; `SetSystemTime` (refused: `ERROR_PRIVILEGE_NOT_HELD`, the Linux clock is never changed); `VirtualLock`; `GetOverlappedResult` / `CancelIoEx` (nothing is ever pending); `ReadDirectoryChangesW` (`ERROR_INVALID_FUNCTION`); `AddVectoredExceptionHandler` (in `seh.cpp`, called before frame handlers). |
| The desktop | `user32_desktop.cpp`, `shell32.cpp`, `gdi32.cpp` | Clipboard text through the platform's clipboard (`CF_UNICODETEXT`, `CF_TEXT`; a hidden 1x1 platform window holds the X11 selection when the program has no window); monitors (`EnumDisplayMonitors`, `MonitorFrom*`, `GetMonitorInfo*`, device names `\\.\DISPLAYn`) and `EnumDisplaySettingsW` from the platform's displays and modes; `WindowFromPoint`; `GetAncestor`; `FlashWindowEx`; `CreateIconIndirect` / `DestroyIcon` and `WM_SETICON` setting the platform window's icon; `CreateBitmap`, `CreateDIBSection`, `DeleteObject`, `StretchDIBits` (shown with the platform window's `PresentPixels`); `DragAcceptFiles`, `DragQueryFileW`, `DragFinish` (dropped files come as one `WM_DROPFILES` with an HDROP). |
| Not available | `not_available.cpp`, `user32_desktop.cpp`, `winhttp.cpp` | What Windows answers without the hardware or service, so a program takes its fallback: `D3D11CreateDevice` / `D3D12CreateDevice` (`DXGI_ERROR_UNSUPPORTED`; the player then uses OpenGL), raw input (no devices), HID (`HIDP_STATUS_INVALID_PREPARSED_DATA`), imm32 (no input context), `RegGetValueW` (`ERROR_FILE_NOT_FOUND`), WinHTTP sending (`ERROR_WINHTTP_CANNOT_CONNECT`); (round 6) dbghelp's symbol handler (`SymInitialize`, `SymFromAddr`, `SymGetLineFromAddr64`: `ERROR_NOT_SUPPORTED`, so a crash report names modules and offsets only), `ShellExecuteW` (`SE_ERR_NOASSOC`: no Linux program is opened for a document or a web address), `SHCreateItemFromParsingName` (`E_NOTIMPL`). `SystemFunction036` (RtlGenRandom) is real, on `getrandom` (`bcrypt.cpp`). |
| Registry, token, shortcuts | `advapi32.cpp`, `shell32_links.cpp` | Added for OkayInstaller's probe (`installer/windows/probe`, 2026-11-30). A registry that lives in memory for one run (every run starts empty; nothing is read from or written to a Windows registry file): `RegCreateKeyExW`, `RegOpenKeyExW`, `RegCloseKey`, `RegSetValueExW`, `RegQueryValueExW`, `RegEnumValueW`, `RegEnumKeyExW`, `RegQueryInfoKeyW`, `RegDeleteValueW`, `RegDeleteKeyExW` (a key with subkeys is refused); `RegGetValueW` stays in `not_available.cpp` and still finds nothing. `OpenProcessToken` and `GetTokenInformation(TokenElevation)` (elevated when running as root). `CommandLineToArgvW`; `SHGetKnownFolderPath` for 13 folders, each a Linux folder under `$OKAY_WINRUN_ROOT` (default `/tmp/okay-winrun-<uid>`); the Shell Link object (`CLSID_ShellLink`: `IShellLinkW` and `IPersistFile`) saving and loading `.lnk` files written from [MS-SHLLINK] (header, LinkInfo with the target, the counted strings; no ID list). Checked against Wine: a `.lnk` written by okay-winrun is read by Wine's shell and the other way round, with the same target, arguments, folder, icon and description. |
| COM | `ole32.cpp`, `com.hpp` | Our own COM core (from branch `claude2/okay-com`): `CoInitializeEx`, `CoCreateInstance` over our own class table (an unknown class gets `REGDB_E_CLASSNOTREG`, as on a Windows without that component), task memory, `PropVariantClear`, GUID text. |
| Sound (WASAPI) | `mmdevapi.cpp` | Our own `MMDeviceEnumerator` class and what it leads to: `IMMDeviceEnumerator` (`GetDefaultAudioEndpoint`, `EnumAudioEndpoints`, `GetDevice`, notification callbacks kept but never called), `IMMDeviceCollection`, `IMMDevice` (`Activate` for `IAudioClient`, `OpenPropertyStore` with the friendly name "Speakers (okay-winrun)", `GetId`, `GetState`), `IPropertyStore` (read only), `IAudioClient` (mix format 32-bit float 48 kHz stereo; `IsFormatSupported`; shared-mode `Initialize` with event callback; other formats need `AUTOCONVERTPCM`, as on Windows, then 8/16/24/32-bit PCM and float play; `GetBufferSize`, `GetCurrentPadding`, `GetDevicePeriod` 10 ms / 3 ms, `GetStreamLatency`, `SetEventHandle`, `Start` / `Stop` / `Reset`, `GetService`) and `IAudioRenderClient` (`GetBuffer` / `ReleaseBuffer`, `AUDCLNT_BUFFERFLAGS_SILENT`). The sound goes out through our engine's own platform audio (`okay::platform` `OpenAudio`: ALSA on Linux) at the program's own rate, channels and sample type; the platform's audio thread takes one 10 ms period at a time, lowers the padding and signals the program's event (`SignalEventObject` in `kernel32_threads.cpp`). When the platform's default output does not open, there is no endpoint (`E_NOTFOUND`), as on a Windows without sound. No capture endpoint, no exclusive mode, no loopback, no `IAudioClock` or volume services (`E_NOINTERFACE`). Written from Microsoft's WASAPI and MMDevice API documentation; interface IDs and method order checked against the declaration order in MinGW's headers. |
| Shader compiler | `hlsl.cpp`, `hlsl.hpp`, `d3dcompiler.cpp`, `blob.hpp` | Our own HLSL compiler behind `D3DCompile` (rounds 4 and 5), plus `D3DCreateBlob` and the `ID3DBlob` object. It compiles to shader model 4 and 5 (`vs_4_0`, `ps_4_0`, `vs_4_1`, `ps_4_1`, `vs_5_0`, `ps_5_0`, `vs_5_1`, `ps_5_1`) in a DXBC container (RDEF, ISGN, OSGN, SHDR or, for 5.x, SHEX, and the checksum): a preprocessor (`#define` with arguments, `#if` / `#ifdef` / `#elif`, `#include` through the program's `ID3DInclude` or `D3D_COMPILE_STANDARD_FILE_INCLUDE`, `#pragma pack_matrix`, `pDefines`), scalars, vectors, matrices (column-major in constant buffers, `row_major`), structs, constant buffers with Microsoft's packing rules, arrays and structs (and arrays of structs) in them, `$Globals`, `static` globals, arrays outside constant buffers (local and static, with initializer lists, computed indices: indexable temps `x#`), shader model 5.1's register spaces and resource ranges (`register(t0, space1)`), every texture type (`Texture1D`, `Texture1DArray`, `Texture2D`, `Texture2DArray`, `Texture2DMS`, `Texture3D`, `TextureCube`, `TextureCubeArray`, typed as `Texture2D<uint4>`) with `Sample`, `SampleLevel`, `SampleBias`, `SampleGrad`, `SampleCmp`, `SampleCmpLevelZero`, `Load` (texel offsets too) and `GetDimensions`, samplers, semantics and system values (`SV_Position`, `SV_Target`n, `SV_Depth`, `SV_VertexID`, `SV_InstanceID`, `SV_IsFrontFace`, `SV_PrimitiveID`), interpolation modifiers, `if` / `else`, `switch` / `case` / `default`, `for` / `while` / `do`, `break` / `continue`, early `return` anywhere (a flag and guards), `discard` / `clip`, `?:`, every arithmetic, comparison, logic and bit operator with HLSL's conversions, user functions (inlined, with `out` / `inout`, overloads picked by argument types), and about 50 intrinsics (`acos`, `asin`, `atan`, `atan2`, which shader model 4 has no instruction for, from Abramowitz and Stegun's polynomial approximations 4.4.45 and 4.4.47). It compiles every shader the engine compiles at run time (below). Errors come in fxc's form (`name(line,col): error X3000: ...`); what it does not have yet is an error that says so, never wrong code. Written from Microsoft's HLSL reference, the shader model 4 and 5 assembly references and the token format Microsoft publishes with the WDK; the container layout and checksum, shader model 5's reflection header and entry sizes, and how a value after a struct is packed were worked out from Wine's output as a black box. |
| Root signatures | `d3d12.cpp` | `D3D12SerializeRootSignature` (version 1.0): tables and their ranges, 32-bit constants, root CBV / SRV / UAV, static samplers, in an RTS0 container. Written from Microsoft's documentation of the structures; the layout checked byte for byte against Wine's. |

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
  specified."); Wine's are shorter ("File not found."). So `std::error_code(0).message()` is "The operation completed
  successfully" here and "Success" under Wine.
- The engine's `test_file_copy` passes all 42 checks here; under Wine one fails (copying onto a file with a non-ASCII
  name).
- `D3DCompile`'s messages are in Microsoft's compiler's form (`name(line,col): error X3000: ...`); Wine's compiler
  writes `name:line:col: E5000: ...`.
- `mktime` normalises the fields it is given, as Microsoft documents (Wine left them as given).
- `CancelIoEx` with nothing pending fails with `ERROR_NOT_FOUND`, as Microsoft documents (Wine returns TRUE).
- `RtlGetVersion` says Windows 10.0.19045 (Windows 10 22H2; Wine 9.0 says 10.0.19043).
- `GetTempFileNameW` ends names in ".TMP", as Microsoft documents (Wine writes ".tmp").
- `MapVirtualKeyExW(VK_UP, MAPVK_VK_TO_VSC_EX)` gives 0xE048: the arrow keys are extended keys, and Microsoft documents
  the 0xE0 prefix for them (Wine gives 0x48).
- `system()` runs its command with Linux's `/bin/sh -c` (there is no `cmd.exe`; Wine runs its own). Simple commands
  (`exit 3`, running a program) mean the same; `cmd.exe`'s own commands and quoting do not.
- (Round 7) Byte-range locks keep other handles' `ReadFile` and `WriteFile` out (`ERROR_LOCK_VIOLATION`), as Microsoft
  documents; Wine 9 does not enforce them. Unlocking a range that was not locked gives `ERROR_NOT_LOCKED` (Wine:
  `ERROR_LOCK_VIOLATION`).
- (Round 7) `ReplaceFileW` without a backup name replaces the file (Wine 9 fails it).
- (Round 7) `CreateSymbolicLinkW` makes a real link (a Linux symbolic link), and `GetFileAttributesW`, `FindFirstFileW` and
  `FILE_FLAG_OPEN_REPARSE_POINT` show it as one; Wine 9 reports success and makes nothing.
- (Round 7) The Restart Manager lists the processes that hold a file (read from Linux's `/proc`); Wine 9's lists none and
  gives an empty session key.
- (Round 7) `MOVEFILE_DELAY_UNTIL_REBOOT` is refused with `ERROR_NOT_SUPPORTED`: there is no restart to do it at.
- When the Linux environment lacks them, okay-winrun sets Windows' standard variables at start: `USERPROFILE` (the home
  folder), `APPDATA` (`~/.config`), `LOCALAPPDATA` (`~/.local/share`), `TEMP` / `TMP`, `SystemRoot`, `windir`,
  `USERNAME`, `COMPUTERNAME`, `OS`. Wine points them at folders in its prefix (`C:\users\NAME\AppData\...`).
- A child process started with `CreateProcess` gets only its three standard handles, whatever the inherit flags say.
- WASAPI shared mode takes only the mix format (32-bit float, 48 kHz, stereo) unless the program passes
  `AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM`, as Microsoft documents: `IsFormatSupported` of another format gives `S_FALSE`
  and the mix format as the closest match, and `Initialize` gives `AUDCLNT_E_UNSUPPORTED_FORMAT`. Wine (on ALSA)
  accepts other formats directly (`S_OK`).

## Results (2026-11-30, round 7)

- **Round 7: calls that said "done" but did nothing now work.** `CreateFileW` honours share modes; `DeleteFileW` and
  `MoveFileExW` refuse a file that is open without `FILE_SHARE_DELETE`; `ReadFile` / `WriteFile` use the OVERLAPPED
  offset and give `ERROR_HANDLE_EOF` at the end; `WriteFile` sets the last error; `PeekNamedPipe` copies the bytes;
  `CREATE_SUSPENDED` waits for `ResumeThread`; `strftime` knows `%#c` and `%#x`. New: `LockFile(Ex)` /
  `UnlockFile(Ex)`, `ReplaceFileW` / `A`, `MoveFileExA` / `MoveFileA` with `MOVEFILE_COPY_ALLOWED` and
  `MOVEFILE_WRITE_THROUGH`, real `CreateSymbolicLinkW` / `A`, `GetFinalPathNameByHandleW` / `A`, the Restart Manager
  (read from `/proc`), `WinVerifyTrust` (never says "trusted"), `ShellExecuteExW`, `WinHttpAddRequestHeaders` /
  `WinHttpWriteData`, and named mutexes that other okay-winrun processes can see. `engine_ctest.py --before OLD_RUNNER`
  compares a second okay-winrun build too.
- **OkayInstaller's tests.** `installer_core` and `installer_windows` now give Wine's exact output (before: one check
  differed, and exit code 127). `launcher_versions` and `install_verify` give the same output before and after.
- **Checks.** `crt_tests.sh` gets two new programs, `tests/files.c` (sharing, locks, replace, links, final paths, the
  Restart Manager, `WinVerifyTrust`) and `tests/documented.c` (what Wine does differently from Microsoft's pages, so it runs
  under okay-winrun only); `tests/process.c` is extended. On the final build, after merging main: **10 of 10 runs pass**
  (8 the same as Wine byte for byte, `documented.c` 58 checks passed in both builds). Round 6's okay-winrun fails 4 of the 10.
  `engine_tests.sh` on the merged build: **23 of 23 pass and give Wine's result.**
  okay-ms with `OKAYMS_RUNNER=own` (run before the merge): `test_winrun` 26/0, `_com` 12/0, `_crt` 209/0, `_d3d` 79/0,
  `_gui` 4/0, `test_round45` 88/0; `test_engine_link` 984 passed, 3 failed, all in `link_path_safety`: with okay-winrun
  making real links, okay-ms's build now runs 268 of those checks where the g++ build skips some and runs 262. That is an
  okay-ms test to fix, found here, not fixed.
- **Engine tests not run before.** Started over the ~607 tests round 6 did not run, comparing the new okay-winrun,
  round 6's and Wine. It is slow and was stopped early: **40 of ~607 ran; 39 give Wine's exact output under both the new
  build and round 6's.** The other, `okayscript_lang_fuzz`, differs from Wine under both by the same amount (3,318
  refused against Wine's 3,349). It is not random per run: the test reads its seed files with `directory_iterator`,
  which does not sort, so the seeds come in a different order when the folder is listed in a different order (Linux's
  order under okay-winrun, sorted under Wine). Not fixed. The full count is still round 6's, **495 of 1,094**; a new full
  count was not measured.

## Results (2026-11-30)

- **Round 6: our own editor runs on okay-winrun.** `OkayEngine.exe`, built here from our own source with MinGW
  (`OKAY_USE_SODIUM=OFF`, so a test build, never a release; Release with `-O1`), runs under okay-winrun on Xvfb
  (1600x1000, Mesa's software OpenGL) with `OKAY_DEV=1 OKAY_TEST_NO_SIGNIN=1 --dev`. It reaches its main loop and draws:
  the menu bar, Hierarchy, Scene, Game, Inspector, Console, Problems, Project and Script Editor panels, an untitled scene
  with its Main Camera, about 5 frames a second. Tried with the mouse and keys (xdotool): the File and GameObject menus
  open; GameObject > 3D Object > Sphere adds a sphere, drawn in the 3D Scene view with its move gizmo, and the Inspector
  shows it; Play enters play mode (the green frame, "PLAYING", the Game view) and Stop leaves it, through the editor's
  save prompts; File > Open Scene..., the path typed in, opens the shipped `examples/lighting/sunny_day.okayscene` (26
  objects, drawn in the Scene view), and Play draws its Game view; File > Exit > Don't Save ends it with exit code 0.
  Its log: `platform backend: own`, `own painter: opengl`, `[d3d11] device creation failed` (our
  `DXGI_ERROR_UNSUPPORTED`; it falls back to OpenGL), `[hw] renderer: OpenGL - llvmpipe`. Screenshots were saved outside
  the repository. **What it needed** (each written from Microsoft's documentation of the function, our own code):
  msvcrt's `_environ` data (the crash handler read it: the first run crashed reading the trap behind a missing data
  import), `CreateMutexA` (the editor's one-instance check), `GetVolumePathNameW`, `GetDriveTypeW`,
  `GetVolumeNameForVolumeMountPointW`, `DeviceIoControl` (the hardware report's disk check), `GetKeyboardLayout`,
  `VkKeyScanExW`, `MapVirtualKeyExW` (keys for characters, on entering Play), fibers (`ConvertThreadToFiber`,
  `CreateFiber`, `SwitchToFiber`, ...: the editor runs the game's tick on a fiber in Play), and `RtlGetVersion` (the
  hardware report said "Windows 0.0.0"). After those it ran; then every other function it imports was written too, so
  `okay-winrun --info OkayEngine.exe` says **458 imports, 0 missing** (before: 41 missing): processes, pipes and job
  objects (Build and run), `OpenThread` (the hang watchdog), `ReadProcessMemory`, `GetTempFileNameW`,
  `GetLongPathNameW`, `GetSystemDirectoryW`, `system`, and the not-available answers for dbghelp's symbols and
  `ShellExecuteW`. One bug was found and fixed: `GetKeyState` read the keyboard as the platform reported it, not as the
  program had read its messages (Microsoft documents the second), so a quick Ctrl+key came with Ctrl already up.
- **Round 6: more of the engine's Windows test list.** The next 295 tests (`engine_ctest.py --skip-listed` the round 5
  table), so **495 of the 1,094 tests have now run** (the list grew from 1,074 with main and the editor's own test).
  Of the 295: **269 built, 268 pass on okay-winrun, and Wine gives the same exit code for all 269**; the one failure
  (`asset_streaming_stress`, a time budget on this busy machine) fails the same check under Wine. **252 give Wine's exact
  output**, the other 17 differ only in timings, random numbers, names made from the clock and the Windows name. Three
  tests found gaps, fixed this round: `recovery` (no `GetExitCodeProcess`: processes were missing), `build_settings`
  (`system("exit 3")`: no `system`), `own_switches` (no `LOCALAPPDATA`). 26 do not build with MinGW (test code and test
  link lines, not okay-winrun). Table: `okay_winrun_engine_tests.md`.
- **Round 6: other processes.** `CreateProcessW` / `A` start a Windows program in a new okay-winrun (command-line
  parsing, ".exe" and the search order, environment block, folder, standard handles on pipes), with exit codes,
  `TerminateProcess`, job objects and `_spawn*` / `_cwait`; `system` runs `/bin/sh -c` (there is no `cmd.exe`).
- **Round 6: the wide `scanf` family** (`swscanf`, `fwscanf`, `wscanf`, `vswscanf`, `vfwscanf`, `vwscanf`; and
  `vscanf`): `%s`, `%c` and `%[` store wide characters unless written `%hs`, and `%S` / `%C` the other width, as
  Microsoft documents.
- **Checks.** New `tools/okaywinrun/crt_tests.sh` (okay-winrun's own; the okay-ms suite belongs to another round of work):
  `tests/wscan.c` (wide scanf), `tests/kernel.c` (fibers, mutexes from two threads, volumes, drive types, temporary
  names, `OpenThread`, `RtlGetVersion`, keyboard layout) and `tests/process.c` (a program starting copies of itself:
  command-line quoting, a pipe for its output, exit codes, the environment block, the folder, a missing program,
  `TerminateProcess`, a job, `_spawnv`, `_cwait`, `system`, the standard variables), each built twice (msvcrt, static):
  **6 of 6 runs give Wine's exact output and exit code.** okay-ms's okay-winrun tests (`test_winrun`, `_com`, `_crt`,
  `_d3d`, `_gui`, run on this branch with `OKAYMS_RUNNER=own`): **all pass** (26, 12, 209, 79 and 4 checks; 41 of 41 crt
  runs the same as Wine). The whole okay-ms suite was not re-run.

## Results (2026-11-29)

- **Round 5: the engine's Windows test list on okay-winrun.** The engine library (`okay_engine` and its parts) was built
  with MinGW once (Release, `-O1`, no debug information, `ninja -j2`, about 100 MB of objects, `OKAY_USE_SODIUM=OFF`),
  and `tools/okaywinrun/engine_ctest.py` built the test programs a few at a time and ran each under okay-winrun and
  under Wine (a Wine prefix of its own). **Of the first 200 tests of the list, 189 were built and all 189 pass on
  okay-winrun; 188 give Wine's exact output, and the other (`audio_feed`) differs only in a measured audio queue length
  (a timing). Wine passes the same 189.** The other 11 do not build with MinGW at all (their test code uses Linux
  headers such as `dlfcn.h`, `sys/resource.h`, `setenv`, or names `windows.h` defines as macros): a problem of those
  tests, not of okay-winrun. The table, one line per test: `okay_winrun_engine_tests.md`. No okay-winrun gap was hit,
  so nothing needed fixing for these; the run was stopped after 200 of the 1,074 tests for time (about one test a minute
  on this busy machine, building each program being the slow part).
- **Round 5: our HLSL compiler has shader model 5.** `vs_5_0` / `ps_5_0` (SHEX chunk, the "RD11" reflection header and
  shader model 5's longer variable and type entries) and `vs_5_1` / `ps_5_1` (resource ranges with an ID, a first and
  last register and a register space, `register(b0, space1)`, three-index constant buffer operands, 40-byte binding
  entries). New in the language: `switch` / `case` / `default` (`break` inside, `return` inside, inside loops),
  arrays outside constant buffers (local and `static`, initializer lists, computed indices: indexable temps `x#`),
  structs and arrays of structs in constant buffers, every texture type with `Sample`, `SampleLevel`, `SampleBias`,
  `SampleGrad`, `SampleCmp`, `Load` and `GetDimensions`, typed textures (`Texture2D<uint4>`), `#include` (the program's
  `ID3DInclude` or `D3D_COMPILE_STANDARD_FILE_INCLUDE`), and overloads picked by argument types. Two round 4 bugs were
  found and fixed on the way: functions overloaded with the same number of parameters always used the first one (the
  engine's custom-surface shaders from `.okayshader` files overload `ok_mod`, `ok_smooth` and `ok_norm` for float to
  float4, so their float3 calls were cut to one component), and `$Globals` put every uniform global in a register of
  its own instead of packing them.
- **Judged by Wine (`test_winrun_d3d`, 8 tests, 79 checks, 0 failures).** Nine new cases in `cases.h` (switch, arrays,
  a vertex shader indexing const arrays by `SV_VertexID` like the Xbox triangle, structs in a constant buffer, the
  texture types, texture queries, `#include`, overloads, `$Globals`). For shader model 4.0 and for 5.0, **17 of 17
  cases draw the same pixels** from our blobs as from Wine's (difference 0); `overload` (Wine's compiler has no
  overload resolution) is within 5e-6 of the values the test works out, `trig` within 1.3e-5. Wine's `D3DReflect` gives
  the same bindings, layouts (struct members too) and signatures for 4.0 and 5.0. Shader model 5.1 (Wine's compiler
  has none, and there is no Direct3D 12 here: no Vulkan driver): **38 of 38 blobs are read by Wine's disassembler and are
  their 5.0 code** once 5.1's operand forms are written the 5.0 way; Wine's `D3DReflect` also reads the 5.1 reflection
  data (checked by hand, not in the test).
- **Every engine shader compiles, and the engine's shaders draw the same as Wine's.** `tests/winrun_d3d/engine.cpp`
  compiles everything the engine compiles at run time: the Direct3D 11 renderer's 19 entry points (`D3D11Hlsl.hpp`
  with the Xbox overlay pair), the custom-surface variant for each of the three shipped `examples/shaders/*.okayshader`,
  the RHI bloom pass (vertex shader and three pixel shaders), the Direct3D 12 renderer's shader as written (`VSMain`,
  `PSMain`, `VSDepth` for `vs_5_1` / `ps_5_1`) and as 5.0, and the Xbox triangle (`tri_vs.hlsl`, `tri_ps.hlsl`): **50 of
  50**. Wine's Direct3D 11 then draws 23 vertex / pixel pairs: **20 of 20 pairs Wine's compiler can compile give the same
  pixels from our blobs as from Wine's (largest difference 0)** (Wine's copy of the text has `[unroll]` removed, an
  inverse-trigonometry prelude and `(int)id` in the Xbox triangle: Wine 9.0's compiler has no `[unroll]`, no `acos`,
  and stops on an assertion with a uint index into a const array); the three custom surfaces (Wine cannot compile
  overloads) are accepted and drawn; the three Direct3D 12 5.1 blobs are their 5.0 code. This closes round 4's "never
  drawn with" for the Direct3D 11 renderer's shaders, with one limit: the inputs are made-up numbers, and the lit
  material path of `PSMain` came out one flat colour over the triangle, so not every branch of it ran.
- **Gaps found and fixed this round (C runtime and kernel32).** After main was merged in, okay-ms's new
  `link_runtime_files` (okay-ms's own file runtime, `test_engine_link`) failed on okay-winrun. Two causes: (1) `fseek`,
  `_lseek`, `ftell`, `_tell` and `_chsize` took or gave Linux's 64-bit `long`, but Microsoft's `long` is 32 bits, so a
  negative offset such as `fseek(f, -2, SEEK_CUR)` arrived as about 4 billion (MinGW's g++ build of the test failed
  its check there; Wine passed it); (2) okay-ms's runtime calls `CopyFileW`, `SetFileTime`, `SetFileAttributesW`,
  `FileTimeToLocalFileTime` and `LocalFileTimeToFileTime`, which okay-winrun did not have. All are now there, with
  `CopyFileA`, `CopyFileExW`, `GetFileTime`, `SetFileAttributesA`, `GetFileAttributesExA` and `CompareFileTime`
  (written from Microsoft's documentation of each). New `tests/winrun_crt/seek.c` checks them: the same output as Wine
  for all three builds (msvcrt's printf, fully static, MinGW's printf), and it fails on the old okay-winrun
  (`test_winrun_crt`: 41 of 41 runs the same as Wine, 209 checks, 0 failures).
- **Hostile text still cannot crash it.** 6,000 damaged shader texts built from the new cases and the engine's shaders
  (cuts, insertions, stray brackets, an include handler handing back pieces of the text), under AddressSanitizer and
  UndefinedBehaviorSanitizer, for 4.0, 5.0 and 5.1: errors or code, never a crash.
- **okay-ms's whole suite with `OKAYMS_RUNNER=own`, round 5: no failures** (on commit 657384dc3, this branch with main
  merged in and the fixes above): **91 test programs, 6,402 checks passed, 0 failed**, exit code 0. (Before the merge,
  on 6e0ee1665: 90 programs, 6,013 passed, 1 failed, and that one was Wine's own crash at start in a reference run; the
  first run after the merge had 8 failures, all in `test_engine_link`'s new `link_runtime_files`: the gaps fixed
  above.) The round 4 engine tests (`engine_tests.sh`) still give 23 of 23.

- **Round 4: okay-ms's whole suite runs on okay-winrun with no failures** (`OKAYMS_RUNNER=own sh tools/okayms/build.sh`,
  on commit 1a25d6381 (this branch with main merged in): **90 test programs, 5,956 checks passed, 0 failed**, exit code 0 (before the merge, on 88a68415e: 89 programs, 5,803 checks, 0 failed)). Before this round the same run had 6 failures, all in two
  programs that compile a vertex shader with `D3DCompile`: `com_wine_calls` (test_com, 3 checks: it called Wine's own
  d3dcompiler, which okay-winrun did not have) and `r41_com_import_libraries` (test_round41, 3 checks: `D3DCompile`
  and `D3D12SerializeRootSignature`). Both now pass with our own code (test_com 86 of 86 checks, test_round41 169 of
  169). Nothing in the suite was weakened or skipped.
- **Our own HLSL compiler, judged by Wine's Direct3D 11.** New `test_winrun_d3d` (4 tests, 21 checks, 0 failures):
  `tests/winrun_d3d/compile.c` under okay-winrun compiles 10 shader pairs (`cases.h`: a vertex buffer, interpolation,
  constant buffers with matrices, arrays, a computed index, `int` / `uint` and a `row_major` matrix, textures and
  samplers, about 40 intrinsics, loops / early returns / `discard` / integer division and bit operations, local
  matrices and `transpose`, structs, `out` / `inout`, macros and `#if`, `Texture2D.Load` and texel offsets, inverse
  trigonometry) and checks the blob object and the failures (31 of 31 checks). `draw.c` then draws each case under
  Wine's Direct3D 11 on Xvfb (in a Wine virtual desktop of its own), once from our blobs and once from the blobs Wine's
  own compiler made of the same text: **9 of 9 cases give the same pixels** (an 8x8 float target, all 256 values,
  difference 0). The tenth (`acos`, `asin`, `atan`, `atan2`: Wine's compiler has none) is within 1.3e-5 of the values
  the test works out with `<cmath>` (allowed 1e-4). `reflect.c` runs Wine's `D3DReflect` on both: the same bindings, constant buffer layouts
  (offsets, sizes, types) and signatures. `rootsig.c` gives the same bytes from okay-winrun as from Wine, checksums
  included (one of them exercises the checksum's second last-block form).
- **The engine's own Direct3D 11 shaders compile.** All 17 entry points the engine's renderer compiles at start
  (`ShaderBundle.hpp`'s list: `VSMain`, `PSMain`, the depth, skinning, quad, sky, post and ambient-occlusion shaders
  and the overlay pair) compile with our compiler, and Wine's Direct3D 11 accepts every blob (`CreateVertexShader` /
  `CreatePixelShader`). For the overlay pair `D3DReflect` gives the same as for Wine's compiler; Wine's compiler cannot
  compile the other 15 at all (it has no `[unroll]`), so there is nothing to compare them with. **Not run:** Wine
  turns a shader into OpenGL only when it draws, and no engine scene was drawn with them (okay-winrun has no
  Direct3D 11 device, and the engine's Direct3D 11 renderer was not run under Wine), so their results are unverified.
  `PSMain` is 59,820 bytes: the code is not optimised.
- **Hostile text cannot crash it.** 5,300 damaged shader texts (random cuts, insertions and copies, under
  AddressSanitizer and UndefinedBehaviorSanitizer) gave errors or code, never a crash. Nesting deeper than 400 levels
  (in expressions, statements, `#if` or macros) and code over 16 MB (inlining that doubles at each level) stop with an
  error instead of exhausting the stack or memory.
- **The engine's own unit tests on okay-winrun (first ones).** `tools/okaywinrun/engine_tests.sh` builds 23 of them
  with MinGW (each test with only the engine files it needs; the whole engine library was not built) and runs them:
  **23 of 23 pass, 22 with Wine's exact stdout and exit code** (timings aside), and `test_file_copy` passes its 42
  checks where Wine fails one. They are: math, base64, lightmap, inventory_arbiter, net_packet_layout,
  decimal_to_double, account_data, camera_math, tick_pacer, platform_xdnd, file_copy, log, core_log_profiler,
  profiler_export (job threads), image_svg, and the model readers raw, sib, iqm, ogre, xgl, mdc, csm and
  own_readers_sweep (664,905 checks). One gap was found and fixed: `_findnext64` did not leave Win32's last error at
  `ERROR_NO_MORE_FILES` at the end of a listing, so MinGW's `readdir` took the end for a failure and every
  `std::filesystem` directory iterator threw (`test_log`). New checks in `test_winrun_crt` (`files.c` prints the last
  error, new `fs.cpp` uses `std::filesystem`): 38 of 38 runs give Wine's output; they fail on the old okay-winrun.

- **Sound: our own WASAPI (branch `claude2/okay-wasapi`).** New `test_winrun_com` (okay-ms's suite): 4 tests, 12
  checks, 0 failures. `tests/winrun_com/core.c` gives Wine's exact output and exit code (it was not run by any test
  before). `tests/winrun_com/audio.c` (MinGW-built: enumerator, endpoint, property store, an event-driven client
  playing a 440 Hz sine for half a second with one silent packet, a 16-bit mono 44.1 kHz client with `AUTOCONVERTPCM`
  driven by polling): without a sound card (this container has none) its output and exit code are Wine's, byte for
  byte (both answer `E_NOTFOUND`); with `OKAY_WINRUN_AUDIO=null` 51 of 51 checks pass; with ALSA's `file` PCM as the
  default device (so the sound goes through the engine's real ALSA output into a raw file) 51 of 51 pass, the file
  holds the 16-bit client's sine (4,409 non-zero samples, peak 5,999, about 655 Hz by zero crossings; it wrote
  4,410 samples, peak 6,000, 660 Hz), and okay-winrun passes all 48 checks Wine passes on the same device (Wine fails
  3: it accepts a non-mix format without `AUTOCONVERTPCM`, and its ALSA null device plays faster than real time).
- **The player's sound reaches ALSA.** The MinGW-built `OkaySpacePlayer.exe` under okay-winrun on Xvfb, with ALSA's
  `file` PCM as the default device: its log says `okay-winrun: sound output opened (44100 Hz, 2 channels, float,
  platform audio)` (the engine's WASAPI code asked for 44.1 kHz float with `AUTOCONVERTPCM`), and the file filled at
  real time (29.4 s of 44.1 kHz stereo float in a 30 s run; silent, `sunny_day` has no sound). A test scene
  (`sunny_day` plus one looping `AudioSource` playing a 2 s 440 Hz WAV, made by hand for the check, not shipped) put
  the right sound in the file (441 Hz, peak 0.244 = the WAV's 8000/32768, both channels the same), but in 71 ms
  bursts about 0.2 s apart: the player mixes `freq / 14` (71 ms) of sound per frame in its main loop, and under
  Xvfb's software OpenGL it ran about 5 frames a second. That gap is the player's frame rate, not WASAPI; at 30
  frames a second or more it would be continuous (not measured here).

- **Round 3: our own engine player runs.** `OkaySpacePlayer.exe`, built here from our own source with MinGW (only the
  player target; `OKAY_USE_SODIUM=OFF`, so its crypto line says `crypto=own(no libsodium)`: a test build, never a
  release), runs under okay-winrun on Xvfb (1280x800) with the shipped example `examples/lighting/sunny_day.okayscene`.
  It loads the scene, Direct3D 11 reports "device creation failed" (our `DXGI_ERROR_UNSUPPORTED`), it falls back to
  OpenGL, reaches its main loop and draws frames into its 960x600 window: trees, red roofs, a path and sky, with
  shadows, and "Click to capture the cursor". F3 (sent with xdotool) opened the performance overlay: "renderer: OpenGL
  (GPU)" (Mesa's software OpenGL in Xvfb), about 6 frames a second. It ran 40 seconds until stopped, with no crash.
  Its log: `[scene] loaded 'lighting/sunny_day.okayscene'`, `2D painter: software`, `[d3d11] device creation failed`,
  `[okay] stack: platform=own http=winhttp ...`. Before the COM core was merged it stopped at `CoInitializeEx`
  (the engine's WASAPI audio); with `OKAY_AUDIO_DEVICE=null` (the engine's own switch) it skipped COM and drew too.
- `test_winrun_crt` with round 3's `sys.c` (threads, suspend and registers, semaphores, handles, debugger, console,
  folders, affinity, locked pages, RtlGenRandom, `RegGetValueW`, `_putenv_s`, `ungetwc`, `WSAIoctl`): **37 of 37 runs
  give Wine's exact output and exit code; 189 checks, 0 failures.**
- New `test_winrun_gui` (its own Xvfb): `tests/winrun_gui/desktop.c` checks monitors, display modes, the clipboard,
  `WindowFromPoint`, `GetAncestor`, flashing, icons, DIB sections, `StretchDIBits`, HDROP reading and the not-available
  answers against Microsoft's documented results: **57 of 57 checks pass** (4 test checks, 0 failures). Wine is not
  compared here (its own monitors, clipboard and Direct3D).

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

## Design: a Direct3D 11 device on OpenGL (round 5; designed, not built)

Today `D3D11CreateDevice` answers `DXGI_ERROR_UNSUPPORTED` and the engine's player falls back to its OpenGL renderer.
The next step is a real Direct3D 11 device inside okay-winrun, drawn with OpenGL through the same `okay::platform` GL
context `opengl32.cpp` already uses. The plan, written from Microsoft's Direct3D 11 documentation:

1. **Objects.** `ID3D11Device`, `ID3D11DeviceContext` (immediate only), `IDXGISwapChain` (from
   `D3D11CreateDeviceAndSwapChain` and `IDXGIFactory::CreateSwapChain`) on our COM core (`com.hpp`). Feature level 11_0.
   Buffers become GL buffer objects; `Texture1D/2D/3D` (arrays, cubes) become GL textures; views are records that
   point at them; sampler, rasterizer, blend and depth-stencil states are kept as plain structs and applied at draw
   time. `Map` of a dynamic buffer writes through `glMapBufferRange`; of a staging texture, `glGetTexImage` into memory.
2. **Shaders.** `CreateVertexShader` / `CreatePixelShader` take the DXBC our compiler (or any compiler) makes and turn
   its shader model 4 / 5 tokens into GLSL 3.30 text: one line of GLSL per instruction, temps as `vec4 r[N]`,
   indexable temps as arrays, constant buffers as uniform blocks bound by register, textures as sampler uniforms
   (one GL texture unit per t#, sampler objects per s#), inputs and outputs from the ISGN / OSGN chunks by register.
   The token reader is the one `hlsl.cpp` writes for (the WDK's token format); it is a reader, so it also gets the
   hostile-input limits the compiler has. Clip space: Direct3D's z is 0..1 and y points up in NDC as in GL, so the
   vertex shader ends with `gl_Position.z = 2 * z - w`; the viewport's y is flipped when drawing to the window.
3. **Drawing.** `IASetInputLayout` / `IASetVertexBuffers` become a vertex array object per (layout, buffers);
   `Draw`, `DrawIndexed`, `DrawInstanced` map directly; `OMSetRenderTargets` binds a framebuffer object;
   `Present` blits the back buffer to the window and calls `SwapBuffers`.
4. **How it is tested.** The same pairs `tests/winrun_d3d/draw.c` and `engine.cpp` draw under Wine are drawn under
   okay-winrun, and the pixels compared with Wine's (Wine is the judge, as for the compiler). Then the engine's player
   on Xvfb: it tries Direct3D 11 first, so it would draw with this device instead of falling back to OpenGL, and its
   picture is compared with the OpenGL one.

Not started: nothing of this is written yet. The shader translator is the largest part (about 120 instructions).

## The plan ("no limits")

1. **Done:** okay-ms console programs.
2. **Done:** what okay-ms's tests import: threads, locks, waits, DLLs, memory, exceptions, files, time, text
   conversion, environment, sockets, `bcrypt`, tool help, `WinHttpCrackUrl`.
3. **Done:** programs built by MinGW's g++: our own C runtime `msvcrt.dll`, and their C++ exceptions.
4. **Started (rounds 4 and 5):** the engine's Windows test programs, so the Windows test run can also run on Linux:
   round 5 built the engine library with MinGW and ran its Windows test list with `engine_ctest.py` (Results); round 6
   ran 295 more (495 of 1,094 in all). Next: the other 599 (the run was stopped part way, for time), then make it a
   nightly job.
5. **Started:** windows, input and OpenGL (`user32`, `gdi32`, `opengl32`) on our engine's own platform layer. A MinGW
   OpenGL program runs (window, context, clear, read-back, messages, quit).
   **Player: done (round 3).** The engine's Windows player reaches its main loop and draws a shipped example scene with
   OpenGL (Results). **Editor: done (round 6).** It reaches its main loop and draws, opens a shipped example scene and
   plays it (Results). Next: the launcher, then the editor's Build (it runs compilers through `CreateProcess`).
6. **Started:** COM itself (our own ole32), sound (WASAPI render through the engine's platform audio), and (round 4)
   our own HLSL compiler and root signatures; (round 5) shader model 5.0 / 5.1 and every engine shader. Next: capture
   (microphone), a Direct3D 11 device that runs shaders on OpenGL (designed above, not built), and the rest.
7. **Done (round 4):** okay-ms's whole suite runs on okay-winrun with no failures. Next: make `OKAYMS_RUNNER=own`
   okay-ms's default runner (the owner's decision), so Wine is no longer needed for okay-ms.

## Not done / unverified

- The C runtime has no locales other than "C". A program that calls a missing function stops with the "does not have
  yet" message. A wide stream in Unicode mode (`_O_U16TEXT`) is read one byte per character by `fwscanf`.
- Processes (round 6): only Windows programs start (a Linux program or a `.bat` file gets `ERROR_BAD_EXE_FORMAT`);
  exit codes keep only their low 8 bits (Linux's); only the three standard handles reach a child; process attribute
  lists are accepted and ignored; `system` uses `/bin/sh`, not `cmd.exe`. Round 7: `CREATE_SUSPENDED` now waits for
  `ResumeThread` (a suspended child whose handles are all closed ends, where Windows would keep it suspended);
  `PeekNamedPipe` copies the bytes; that a named mutex exists is seen by other okay-winrun processes, but owning and
  waiting on it are not shared between processes, and an owner that ends without releasing is not detected (no
  `WAIT_ABANDONED`).
- File sharing (round 7): share modes and `FILE_SHARE_DELETE` are checked between the handles and C runtime descriptors
  of one process only; another okay-winrun process does not see them (byte-range locks it does see). Locks keep out
  `ReadFile` and `WriteFile` but not the C runtime's `_read` / `_write` / `fread` / `fwrite`. A Linux symbolic link has
  no kind of its own, so a link is a folder link when it points at a folder, whatever `SYMBOLIC_LINK_FLAG_DIRECTORY`
  said. `WinVerifyTrust` never says a file is trusted: an unsigned program gets `TRUST_E_NOSIGNATURE`, a signed one
  `TRUST_E_PROVIDER_UNKNOWN` (there is no Authenticode check). `RmShutdown` / `RmRestart` are not there.
- Fibers (round 6): a fiber's floating-point state beyond MXCSR and the x87 control word is not switched; fiber local
  storage (`FlsAlloc`) is not tied to fibers.
- The editor (round 6), not done or unverified: only on Xvfb with software OpenGL (about 5 frames a second); Ctrl+A in
  the Open Scene text field did not select the text (in the Hierarchy it selected all objects; not compared with real
  Windows); Build, Script Editor, the asset import dialogs, the file dialog (`IFileDialog`: our COM has no such class,
  so the editor's own text box is used), Help links (`ShellExecuteW` opens nothing), the crash report and the hang
  watchdog were not tried; no sign-in (`OKAY_TEST_NO_SIGNIN=1`) and no launcher (`--dev`).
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
  menus, no GDI drawing beyond bitmaps and `StretchDIBits`; one keyboard layout (US English).
- Round 3, not done or unverified: dropping a file on a window (`WM_DROPFILES`) was not tried with a real drag (Xvfb
  has no file manager; `DragQueryFileW` is checked on a hand-made HDROP); the window icon from `WM_SETICON` was not
  looked at (Xvfb has no title bar); clipboard text was checked inside one program, not with another Linux program;
  `SetThreadPriority` keeps the value but does not change scheduling; a thread suspended while inside okay-winrun's
  own code reports those Linux registers; named semaphores are not shared between processes; `ReadDirectoryChangesW`
  is not available (the engine's asset folder watch falls back); the player was tried with one example scene, with
  the mouse and most keys untried (only F3), and without libsodium.
- Sound, not done or unverified: no real speaker was heard (this container has no sound card: the checks used the
  engine's null device and ALSA's `null` and `file` PCMs); no capture endpoint (a program that wants a microphone
  gets `E_NOTFOUND`); no exclusive mode, loopback, `IAudioClock`, `IAudioClient2` / `3` or volume services; one
  endpoint only, so device-change notifications never come; formats are not converted to the mix format (the
  platform output opens at the program's own rate and channel count, and ALSA's own conversion does the rest); with
  a real ALSA card that cannot open the program's rate, `Initialize` fails with `AUDCLNT_E_ENDPOINT_CREATE_FAILED`.
  ALSA itself prints its "cannot find card '0'" lines on stderr when there is no card. okay-ms's whole suite was
  not re-run with `OKAYMS_RUNNER=own` for this change.
- No Direct3D device (designed in "Design: a Direct3D 11 device on OpenGL", not built) and no registry values. (okay-ms's `com_wine_calls`, which called Wine's own d3dcompiler and
  audio DLLs, now passes on our own `D3DCompile` and WASAPI.)
- The HLSL compiler (rounds 4 and 5), not done: geometry / hull / domain / compute shaders, UAVs and structured
  buffers, arrays of textures, arrays of arrays, arrays of structs outside constant buffers, arrays in structs,
  `packoffset`, `continue` inside a `switch` (refused, as Wine's compiler does), a case that falls through into the next
  after statements (refused). Each gives a clear error. The code is correct but not optimised (every value gets its own
  temp register, inputs are copied first; the Direct3D 11 renderer's `PSMain` is 59,820 bytes); no warnings are given.
  Only Wine judged it: no real Windows, Microsoft compiler or GPU driver has seen our bytecode, so the checksum and
  chunk layouts are checked against Wine only. **Unverified:** shader model 5.1 was never run (no Direct3D 12 here:
  Wine's needs Vulkan); its layout follows Microsoft's D3D12 reflection structures and Wine's disassembler and
  `D3DReflect` read it, nothing more. How a value after a struct in a constant buffer is packed follows Wine (it shares
  the struct's last register); Microsoft's documentation was not at hand to confirm it. Wine's `D3DReflect` reports an
  array of structs as type "float" (ours says void, as for a single struct); the test leaves the type of structs out.
  The custom-surface variants were drawn but not compared with anything (Wine's compiler has no overloads); the
  `overload` case is what checks overload choice.
- Engine unit tests (rounds 5 to 7): round 7 ran 40 more (39 the same as Wine, `okayscript_lang_fuzz` differs from Wine
  by its folder listing order) and was stopped early. Rounds 5 and 6: 495 of the 1,094 tests in the Windows list were run (458 built; 457 pass, and the
  one failure fails under Wine too); the other 599 were not run (time). 37 do not build with MinGW (test code and test
  link lines, listed in `okay_winrun_engine_tests.md`).
  Tests that need a GPU, a window or the network were not singled out: they ran like the others, and those that ran
  passed.
