# okay-winrun: our own runner for Windows programs on Linux (replaces Wine)

Last checked: 2026-11-29 (branch `claude2/okay-winrun-4`, round 4: our own HLSL compiler and root signatures, okay-ms's whole suite with no failures, the first engine unit tests; before it `claude2/okay-wasapi`, sound through our own WASAPI).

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
| kernel32: files and system | `kernel32_files.cpp`, `files.hpp` | Files on the handle table (`CreateFileW`, `ReadFile`, `SetFilePointer(Ex)`, `SetEndOfFile`, sizes, types, attributes, `GetFileInformationByHandle`, delete, move, hard links, directories, `FindFirstFileW`, `GetFullPathNameW`, `GetTempPathW`, disk space, the one volume); `MultiByteToWideChar` / `WideCharToMultiByte`; environment; `FormatMessage`; system time, local time, time zone, performance counter, tick counts; `GetSystemInfo`, `GlobalMemoryStatusEx`, `GetProcessTimes`; `GlobalAlloc` / `LocalAlloc`; heap lock and walk; `GetLastError` / `SetLastError`. |
| C runtime (`msvcrt.dll`) | `msvcrt_*.cpp`, `msvcrt.hpp` | What MinGW programs import: start-up (`__getmainargs`, `_initterm`, `_onexit`, `exit`, the `_fmode` / `_commode` data), `FILE` streams in Microsoft's layout with text mode (LF written as CR LF), our own `printf` / `wprintf` formatter reading Microsoft's `va_list`, `scanf`, `setjmp` / `longjmp`, file descriptors, `_stat64`, `_findfirst64`, directories, strings, character classes, wide characters (16-bit), number parsing, `qsort`, `rand`, math, time and `strftime`, `signal` / `raise`, `_beginthreadex`, the "C" locale. |
| Sockets, random | `ws2_32.cpp`, `bcrypt.cpp` | Windows Sockets on Linux sockets (address families, option numbers, `fd_set` and error codes translated); `BCryptGenRandom` on `getrandom`. |
| Paths, code pages | `paths.cpp`, `codepage.cpp` | The path rule (below); code pages 1252 and 437 (from the engine's tables plus our own rows), UTF-8 for `CP_ACP`. |
| Exceptions | `seh.cpp` | `RaiseException` with the documented two-phase dispatch through the program's unwind tables, `RtlUnwindEx`, `RtlVirtualUnwind` (every unwind code in order, `SET_FPREG` resetting RSP from the frame register, chained info, prolog and epilog rules), `RtlLookupFunctionEntry`, `RtlCaptureContext`, `RtlRestoreContext`, `__C_specific_handler` (C's `__try` / `__except` / `__finally` scope tables), `SetUnhandledExceptionFilter`. Our dispatcher is Linux code without Windows unwind tables, so each call of a language handler records where a walk continues when it reaches our code (the exception's own context, or the frame an outer unwind is on: Windows' collided unwind), innermost first. An unhandled exception ends the program with its code. |
| Text | `text.cpp` | UTF-16 and UTF-8, for every wide-character function. |
| Windows and messages | `user32.cpp`, `gui.hpp` | A Windows window is one of our engine's own platform windows (`okay::platform`: X11 and GLX, opened at run time), so okay-winrun writes no X11 code. Window classes, `CreateWindowEx` (`WM_NCCREATE`, `WM_CREATE`, the first `WM_SIZE` when first shown), `DefWindowProc`, the message queue (`Peek`/`Get`/`Translate`/`DispatchMessage`, `Post`/`SendMessage`, `WM_QUIT`, `MsgWaitForMultipleObjectsEx`), platform events as `WM_*` messages (keys with virtual-key and scan codes from the engine's `Win32Keys.hpp`, text as `WM_CHAR`, mouse buttons and wheel, size, focus, close), window geometry with Windows 10's frame sizes (8-pixel sizing border, 23-pixel caption), window longs, DCs, key and cursor state, `GetSystemMetrics`, message boxes on stderr. |
| Pixel formats | `gdi32.cpp` | One pixel format (RGBA8, depth 24, stencil 8, double-buffered), `SwapBuffers`, `GetDeviceCaps`. |
| OpenGL | `opengl32.cpp`, `opengl_functions.inc` | wgl contexts (also `WGL_ARB_create_context`, swap control, `WGL_ARB_pixel_format`) and 507 OpenGL functions: each an adapter whose type comes from the system's `<GL/gl.h>` / `<GL/glext.h>` prototype, so the compiler converts between the Microsoft and System V calling conventions (they pass floating-point arguments differently). |
| Tool help, WinHTTP | `kernel32_modules.cpp`, `winhttp.cpp` | `CreateToolhelp32Snapshot` of modules with `Module32FirstW` / `Module32NextW`; `GetModuleFileNameW` / `A`; `WinHttpCrackUrl` (RFC 3986 parts); sessions, connections and requests of an offline machine (`WinHttpSendRequest` fails with `ERROR_WINHTTP_CANNOT_CONNECT`). |
| kernel32: thread control and system | `kernel32_threads.cpp`, `kernel32_system.cpp` | `GetCurrentThread`'s pseudo handle; `SuspendThread` / `ResumeThread` / `GetThreadContext` / `SetThreadContext` (a suspended thread waits in a signal handler that keeps its registers as a CONTEXT); thread priority (kept, not applied) and times; semaphores; `DuplicateHandle` within the process; `GetHandleInformation`; `OpenProcess`; `IsDebuggerPresent` / `CheckRemoteDebuggerPresent` (no debugger); `OutputDebugString`; console modes (a terminal only); the Windows folder (`C:\windows`); `GetUserDefaultLocaleName` (from `LANG`); affinity masks; `GetSystemTimeAdjustment`; `SetSystemTime` (refused: `ERROR_PRIVILEGE_NOT_HELD`, the Linux clock is never changed); `VirtualLock`; `GetOverlappedResult` / `CancelIoEx` (nothing is ever pending); `ReadDirectoryChangesW` (`ERROR_INVALID_FUNCTION`); `AddVectoredExceptionHandler` (in `seh.cpp`, called before frame handlers). |
| The desktop | `user32_desktop.cpp`, `shell32.cpp`, `gdi32.cpp` | Clipboard text through the platform's clipboard (`CF_UNICODETEXT`, `CF_TEXT`; a hidden 1x1 platform window holds the X11 selection when the program has no window); monitors (`EnumDisplayMonitors`, `MonitorFrom*`, `GetMonitorInfo*`, device names `\\.\DISPLAYn`) and `EnumDisplaySettingsW` from the platform's displays and modes; `WindowFromPoint`; `GetAncestor`; `FlashWindowEx`; `CreateIconIndirect` / `DestroyIcon` and `WM_SETICON` setting the platform window's icon; `CreateBitmap`, `CreateDIBSection`, `DeleteObject`, `StretchDIBits` (shown with the platform window's `PresentPixels`); `DragAcceptFiles`, `DragQueryFileW`, `DragFinish` (dropped files come as one `WM_DROPFILES` with an HDROP). |
| Not available | `not_available.cpp`, `user32_desktop.cpp`, `winhttp.cpp` | What Windows answers without the hardware or service, so a program takes its fallback: `D3D11CreateDevice` / `D3D12CreateDevice` (`DXGI_ERROR_UNSUPPORTED`; the player then uses OpenGL), raw input (no devices), HID (`HIDP_STATUS_INVALID_PREPARSED_DATA`), imm32 (no input context), `RegGetValueW` (`ERROR_FILE_NOT_FOUND`), WinHTTP sending (`ERROR_WINHTTP_CANNOT_CONNECT`). `SystemFunction036` (RtlGenRandom) is real, on `getrandom` (`bcrypt.cpp`). |
| COM | `ole32.cpp`, `com.hpp` | Our own COM core (from branch `claude2/okay-com`): `CoInitializeEx`, `CoCreateInstance` over our own class table (an unknown class gets `REGDB_E_CLASSNOTREG`, as on a Windows without that component), task memory, `PropVariantClear`, GUID text. |
| Sound (WASAPI) | `mmdevapi.cpp` | Our own `MMDeviceEnumerator` class and what it leads to: `IMMDeviceEnumerator` (`GetDefaultAudioEndpoint`, `EnumAudioEndpoints`, `GetDevice`, notification callbacks kept but never called), `IMMDeviceCollection`, `IMMDevice` (`Activate` for `IAudioClient`, `OpenPropertyStore` with the friendly name "Speakers (okay-winrun)", `GetId`, `GetState`), `IPropertyStore` (read only), `IAudioClient` (mix format 32-bit float 48 kHz stereo; `IsFormatSupported`; shared-mode `Initialize` with event callback; other formats need `AUTOCONVERTPCM`, as on Windows, then 8/16/24/32-bit PCM and float play; `GetBufferSize`, `GetCurrentPadding`, `GetDevicePeriod` 10 ms / 3 ms, `GetStreamLatency`, `SetEventHandle`, `Start` / `Stop` / `Reset`, `GetService`) and `IAudioRenderClient` (`GetBuffer` / `ReleaseBuffer`, `AUDCLNT_BUFFERFLAGS_SILENT`). The sound goes out through our engine's own platform audio (`okay::platform` `OpenAudio`: ALSA on Linux) at the program's own rate, channels and sample type; the platform's audio thread takes one 10 ms period at a time, lowers the padding and signals the program's event (`SignalEventObject` in `kernel32_threads.cpp`). When the platform's default output does not open, there is no endpoint (`E_NOTFOUND`), as on a Windows without sound. No capture endpoint, no exclusive mode, no loopback, no `IAudioClock` or volume services (`E_NOINTERFACE`). Written from Microsoft's WASAPI and MMDevice API documentation; interface IDs and method order checked against the declaration order in MinGW's headers. |
| Shader compiler | `hlsl.cpp`, `hlsl.hpp`, `d3dcompiler.cpp`, `blob.hpp` | Our own HLSL compiler behind `D3DCompile` (round 4), plus `D3DCreateBlob` and the `ID3DBlob` object. It compiles the HLSL small shaders use to shader model 4 (`vs_4_0`, `ps_4_0`, `vs_4_1`, `ps_4_1`) in a DXBC container (RDEF, ISGN, OSGN, SHDR chunks and the checksum): a preprocessor (`#define` with arguments, `#if` / `#ifdef` / `#elif`, `#pragma pack_matrix`, `pDefines`), scalars, vectors, matrices (column-major in constant buffers, `row_major`), structs, constant buffers with Microsoft's packing rules and arrays (constant and computed indices), `$Globals`, `static` globals, `Texture2D` with `Sample`, `SampleLevel`, `SampleCmpLevelZero`, `Load` (texel offsets too), samplers, semantics and system values (`SV_Position`, `SV_Target`n, `SV_Depth`, `SV_VertexID`, `SV_InstanceID`, `SV_IsFrontFace`, `SV_PrimitiveID`), interpolation modifiers, `if` / `else`, `for` / `while` / `do`, `break` / `continue`, early `return` anywhere (a flag and guards), `discard` / `clip`, `?:`, every arithmetic, comparison, logic and bit operator with HLSL's conversions, user functions (inlined, with `out` / `inout`), and about 50 intrinsics (`mul` in every form, `dot`, `cross`, `normalize`, `lerp`, `smoothstep`, `pow`, `sin` / `cos`, `saturate`, `clamp`, ...; `acos`, `asin`, `atan` and `atan2`, which shader model 4 has no instruction for, from Abramowitz and Stegun's polynomial approximations 4.4.45 and 4.4.47, errors at most 6.7e-5 and 1e-5). It compiles all 17 entry points of the engine's own Direct3D 11 shaders (`D3D11Hlsl.hpp`, `D3D11OverlayHlsl.hpp`). Errors come in fxc's form (`name(line,col): error X3000: ...`); what it does not have yet is an error that says so, never wrong code. Written from Microsoft's HLSL reference, the shader model 4 assembly reference and the token format Microsoft publishes with the WDK; the container layout and checksum (MD5's rounds with the container's own last block) were worked out from Wine's output as a black box. |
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
- WASAPI shared mode takes only the mix format (32-bit float, 48 kHz, stereo) unless the program passes
  `AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM`, as Microsoft documents: `IsFormatSupported` of another format gives `S_FALSE`
  and the mix format as the closest match, and `Initialize` gives `AUDCLNT_E_UNSUPPORTED_FORMAT`. Wine (on ALSA)
  accepts other formats directly (`S_OK`).

## Results (2026-11-29)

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

## The plan ("no limits")

1. **Done:** okay-ms console programs.
2. **Done:** what okay-ms's tests import: threads, locks, waits, DLLs, memory, exceptions, files, time, text
   conversion, environment, sockets, `bcrypt`, tool help, `WinHttpCrackUrl`.
3. **Done:** programs built by MinGW's g++: our own C runtime `msvcrt.dll`, and their C++ exceptions.
4. **Started (round 4):** the engine's Windows test programs, so the Windows test run can also run on Linux: 23 unit
   tests built by MinGW pass on okay-winrun (`engine_tests.sh`). Next: build the engine library itself with MinGW
   (needs more free disk than this machine had) and run the whole Windows test list.
5. **Started:** windows, input and OpenGL (`user32`, `gdi32`, `opengl32`) on our engine's own platform layer. A MinGW
   OpenGL program runs (window, context, clear, read-back, messages, quit).
   **Player: done (round 3).** The engine's Windows player reaches its main loop and draws a shipped example scene with
   OpenGL (Results). Next: the editor, then the launcher.
6. **Started:** COM itself (our own ole32), sound (WASAPI render through the engine's platform audio), and (round 4)
   our own HLSL compiler and root signatures. Next: capture (microphone), a Direct3D 11 device that runs our shaders on
   OpenGL, and the rest.
7. **Done (round 4):** okay-ms's whole suite runs on okay-winrun with no failures. Next: make `OKAYMS_RUNNER=own`
   okay-ms's default runner (the owner's decision), so Wine is no longer needed for okay-ms.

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
  menus, no GDI drawing beyond bitmaps and `StretchDIBits`. The editor has not been run on it yet.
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
- No Direct3D device and no registry values. (okay-ms's `com_wine_calls`, which called Wine's own d3dcompiler and
  audio DLLs, now passes on our own `D3DCompile` and WASAPI.)
- The HLSL compiler (round 4), not done: shader model 5 targets (`vs_5_0`, `ps_5_0`; the engine's Direct3D 12 path
  asks for `vs_5_1`), geometry / hull / domain / compute shaders, `switch`, arrays outside constant buffers, structs in
  constant buffers, `#include`, texture types other than `Texture2D`, `packoffset`. Each gives a clear error. The
  engine's own shaders compile but were never drawn with (above). The code is correct but not
  optimised (every value gets its own temp register, inputs are copied first); no warnings are given. Only Wine judged
  it: no real Windows, Microsoft compiler or GPU driver has seen our bytecode, so the checksum and chunk layouts are
  checked against Wine only.
- Engine unit tests (round 4): 23 run; most of the engine's tests need the whole engine library, which was not built
  (MinGW build of the library not tried: the machine had 5 to 8 GB free).
