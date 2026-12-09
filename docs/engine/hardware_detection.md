# Hardware capability detection (`okay::hw`)

> **What this is:** the one place the engine asks "what can this PC do?". Infrastructure plan system 8
> ([infrastructure_plan.md](infrastructure_plan.md), rounds H1, H2 and H3).
>
> **Status:** H1 (CPU, memory, OS, storage) and H2 (graphics adapters, rendering APIs, the renderer in use) are built
> and tested on Linux. The Windows code is compiled with MinGW only: **nothing of it has run on Windows yet**
> (unverified). H3 (owner approval 2026-11-29): a game applies the automatic pick on its first run, saved as "Auto";
> the player's own choice and `OKAY_QUALITY` still win; a game can turn it off in Build Settings. Tested on Linux.
> H4 is not done (see "What is not done").
>
> **Last checked:** 2026-11-29.

## In one minute

```cpp
#include "okay/Platform/Hardware.hpp"

const okay::hw::Snapshot& s = okay::hw::Current();   // detected once, then cached (main thread)
if (okay::hw::Has(okay::hw::Isa::AVX2)) { /* the AVX2 path */ }
int threads = s.cpu.logicalThreads;
const okay::hw::GpuInfo* gpu = s.BestGpu();          // null when no hardware adapter was found
okay::hw::ProfilePick pick = okay::hw::PickProfile(s);   // Low / Medium / High + the reason
```

Every engine system reads the same snapshot. A system that wants a fact must ask `okay::hw`, not the OS. The three
copies that existed before now go through it: `okay::platform::CpuCount()`, `okay::platform::SystemRamMB()` and
`AssetManager::SystemMemoryBytes()`.

## What is detected

| Part | Windows (MinGW build; **unverified**, never run) | Linux (tested) |
|---|---|---|
| CPU vendor, brand, family / model / stepping | cpuid leaves 0, 1, 8000_0002h-8000_0004h | the same cpuid code (x86-64); non-x86: `/proc/cpuinfo` "model name" |
| Instruction sets | cpuid leaves 1, 7.0, 7.1, 8000_0001h plus XGETBV (XCR0): 44 extensions from MMX to AVX-512 FP16, each only when the OS saves its registers | the same |
| Architecture | the build's (x86-64 ...) and the OS's own (`IsWow64Process2`: an x86-64 program on Windows on Arm says arm64) | build + `uname` |
| Cores / threads | `GetLogicalProcessorInformationEx(RelationProcessorCore)` / `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)` (more than 64 threads counted) | `/sys/devices/system/cpu/cpu*/topology` / `sysconf` |
| Hybrid cores, VM | cpuid 7.EDX bit 15, cpuid 1.ECX bit 31 | the same |
| Memory | `GlobalMemoryStatusEx` total and available | `sysconf` total, `/proc/meminfo` MemAvailable |
| OS name and version | `RtlGetVersion` (no version lie), registry ProductName + DisplayVersion ("Windows 11 Pro 24H2"; build 22000+ is called 11), Wine | `/etc/os-release` PRETTY_NAME, kernel release |
| Restrictions | run-time code (a JIT) not allowed when the process has Windows' dynamic-code mitigation, or runs as an AppContainer / UWP / Xbox app | none found on a normal desktop |
| Storage | `GetDiskFreeSpaceEx` (free for this user, total); drive type from `IOCTL_STORAGE_QUERY_PROPERTY` (bus NVMe / USB, else seek penalty: SSD or HDD), network and RAM drives from `GetDriveType` | `statvfs`; `/sys/dev/block/M:m` -> the disk (through partitions and device-mapper "slaves") -> `queue/rotational`, `removable`, name `nvme*` |
| GPUs | DXGI adapters: name, PCI vendor and device, dedicated video memory, shared memory, software flag; D3D11 feature level per adapter (`D3D11CreateDevice` with no output device); D3D12 support (`D3D12CreateDevice` with a null output) | `/sys/class/drm/card*`: PCI ids and driver; video memory only for amdgpu (`mem_info_vram_total`) |
| Rendering APIs | Direct3D 11 (+ best feature level), Direct3D 12, `opengl32.dll`, `vulkan-1.dll` (mapped as data, no code runs) | `libGL.so.1`, `libvulkan.so.1` (dlopen) |
| Renderer in use | from the renderer's own caps once it started: `rhi::QueryD3D11Caps` (feature level, limits) or `rhi::QueryOpenGLCaps` (GL_VENDOR, GL_RENDERER, GL_VERSION, max texture size); Direct3D 12 by name; else Software | `rhi::QueryOpenGLCaps` |

What a field holds when it could not be read: empty text, 0 or false. Detection never fails and never throws. All DLLs
(`dxgi`, `d3d11`, `d3d12`, `advapi32`) are loaded at run time, so a PC without D3D12 just says "no" and no program got
a new link library.

## Privacy

Nothing here leaves the machine (owner decision, plan default 14). It is written to the local log, shown on the F3
overlay and in the editor's System Information window, and put on the clipboard only when you press Copy. The snapshot
holds no serial numbers, MAC addresses or machine ids. Those stay in the anti-cheat collector
(`okay/AntiCheat/AntiCheatHardware.hpp`), which shares no code with `okay::hw` on purpose.

## The performance profile

`okay::hw::PickProfile` gives Low, Medium or High (the same three levels as `DisplaySettings` quality). The rules, in
order (a "16 GB" PC reports about 15.8 GB, so the limits leave room):

1. The software renderer is drawing (no GPU renderer started) -> **Low**.
2. Only a software adapter was listed (Microsoft Basic Render Driver) -> **Low**.
3. Under 6 GB of memory, or fewer than 4 CPU threads -> **Low**.
4. No adapter listed, or its video memory is unknown (most Linux drivers) -> **Medium**.
5. Under 1 GB of dedicated video memory (integrated graphics): **Low** with under 8 GB of memory, else **Medium**.
6. 4 GB or more of video memory, 12 GB or more of memory, 6 or more threads and (when known) Direct3D feature level
   11_0 or better -> **High**.
7. Anything else -> **Medium** (the reason names what was missing).

Who wins (`okay::hw::ResolveProfile`): `OKAY_QUALITY` for this run (`low`, `medium`, `high`, or `auto` for the
automatic pick), then the level the player saved in the game's Settings screen, then the automatic pick. A bad
`OKAY_QUALITY` value is ignored with a warning in the log.

What is applied (round H3 since 2026-11-29):

- **`OKAY_QUALITY` set:** the player applies that level for this run only (`DisplaySettings::SetQualityForThisRun`):
  shadows, lighting and post effects follow the preset, and nothing is saved. Choosing a level in Settings ends it.
- **The player chose a level in Settings:** that level, as before. A settings file from before H3 that holds a level
  counts as chosen, so an existing player sees no change.
- **Never chosen (first run):** the automatic pick is applied and saved as the starting level, marked as Auto
  (`video.quality` plus `video.quality.auto=1` in the game's prefs file). The Settings screen's Quality list shows
  "Auto (High)" as a fourth row after Low / Medium / High; the level that fits also still says "(recommended)".
- **Saved as Auto:** picked again on every start, so a new graphics card moves it. Picking Low, Medium or High in
  Settings makes it the player's choice from then on; picking "Auto (...)" goes back.
- **The software renderer is drawing** (no GPU renderer started) while the level is Auto: Low for this run only; the
  saved Auto level stays, so the next start with a working GPU renderer picks again. A level the player chose is kept
  even then (their choice wins).
- **The game turned the pick off** (Build Settings > Graphics > "Pick quality for this PC on first run", on by
  default; `auto_quality=0` in `game.okayconfig`): the game's own render settings stay until the player chooses, as
  before H3, and the Settings screen has no Auto row.

The decision is written to the log as one `[hw] quality:` line (examples below).

## Start-up

`okay::hwstartup::Begin(folders, applyOverride)` (`okay/Core/HardwareStartup.hpp`) is the shared start-up step:

- **Player:** right after the saved display settings load, with the folders `game` and `saves`, override applied,
  and the first-run pick when the game allows it (`Begin(folders, true, cfg.extra.autoQuality)`).
  After the renderer starts, `hwstartup::NoteRenderer` records it (D3D12, D3D11, OpenGL or Software, in the same order
  the frame loop uses) and redoes the pick (the software fallback turns Auto into Low).
- **Editor:** after the GPU renderers start (splash step "Checking this PC"), with the editor settings folder; no
  override is applied and nothing is saved. The Console gets one "This PC: ..." line. Since 2026-12-09, when no quality
  level was chosen, the editor then applies the resolved level for this run (`DisplaySettings::SetQualityForThisRun`)
  and says so in the Console; a level saved in the editor's settings, loaded next, replaces it.

Log lines (the game's log file when Build Settings > Game sets one, else stderr; the editor's Console):

```
[hw] CPU AMD Ryzen 7 5800X 8-Core Processor (8 cores / 16 threads, x86-64, AVX2), 31.9 GB RAM, Windows 11 Pro 24H2 (10.0.26100), GPU NVIDIA GeForce RTX 3060 (12.0 GB, D3D 12_1)
[hw] instruction sets: MMX SSE SSE2 SSE3 SSSE3 SSE4.1 SSE4.2 SSE4a POPCNT LZCNT ... AVX AVX2 ...
[hw] game folder: 812.4 GB free of 931.5 GB, NVMe SSD
[hw] quality profile: High (auto) - automatic pick High because dedicated graphics (NVIDIA with 12.0 GB); 31.9 GB RAM, 16 threads
[hw] quality: first run: applied the automatic pick High and saved it as Auto (the player can change it in Settings)
[hw] renderer: Direct3D 11 - Direct3D 11 (feature level 11) - feature level 12_1 - max texture 16384
```

The `[hw] quality:` line says what was applied and why. The other forms: "Auto - High (saved as the automatic pick,
unchanged)", "Auto: the automatic pick changed from Medium to High, applied and saved", "Medium chosen by the player in
Settings - kept", "applied Low for this run (OKAY_QUALITY), nothing saved", "applied Low for this run because the
software renderer is drawing (the saved Auto level is kept)" (after the renderer line), and "the automatic first-run
pick is off for this game (Build Settings > Graphics); the game's own render settings apply until the player chooses a
level in Settings".

(The example values are illustrative; the format is what the code prints.)

## Interfaces

| Function | What it does |
|---|---|
| `hw::Detect(DetectOptions)` | runs every detector, no cache; `gpus = false` skips the adapter list; `folders` = storage to report |
| `hw::Current()` / `hw::SetCurrent(s)` | the process-wide snapshot (first call detects with GPUs, no folders) / replace it (a host, a test) |
| `hw::NoteRenderer(r)` | record the renderer that started |
| `hw::Has(Isa)` | a usable instruction set |
| `hw::LogicalThreads()`, `TotalRamBytes()`, `AvailableRamBytes()` | cheap single facts, no snapshot |
| `hw::QueryStorage(label, path)` | one folder's drive: free, total, type |
| `hw::DecodeCpuid(dump, cpu)` / `hw::ReadCpuid()` | the pure decoder and the real register reader |
| `hw::PickProfile`, `hw::ResolveProfile`, `hw::ParseProfile` | the profile rules |
| `hw::SummaryLine`, `hw::Report`, `hw::IsaList`, `hw::FormatBytes` | text for logs and the System Information window |
| `rhi::QueryOpenGLCaps()`, `rhi::QueryD3D11Caps(dev)`, `rhi::ToHardwareInfo(caps)` | the renderer's caps without making a device, and their `hw::RendererInfo` form |
| `DisplaySettings::SetQualityForThisRun`, `SetDetectedQuality`, `QualityOptionLabel` | the run-only level and the "(recommended)" label |
| `DisplaySettings::SetQualityAuto`, `QualityAuto`, `PlayerQuality`, `UseAutoQuality`, `SetAutoQualityEnabled`, `AutoQualityLabel` | H3: the saved Auto level, the player's own level, back to Auto, the game's switch, "Auto (High)" |
| `buildpipe::ExtraConfig::autoQuality` (`auto_quality=0`) | H3: the game's off switch, written by Build Settings only when off |
| `hwstartup::Begin`, `NoteRenderer`, `Resolved`, `ProfileText` | the player / editor start-up step |

Files: `engine/include/okay/Platform/Hardware.hpp`; `engine/src/Platform/Hardware.cpp` (OS part),
`HardwareGpu.cpp` (adapters and APIs), `HardwareModel.cpp` (pure: decoding, profile, text);
`engine/include/okay/Core/HardwareStartup.hpp` + `engine/src/Core/HardwareStartup.cpp`.

Written from: Intel 64 and IA-32 Architectures Software Developer's Manual vol. 2A (CPUID, XGETBV), AMD64 Architecture
Programmer's Manual vol. 3 (CPUID 8000_0001h), Microsoft's Win32 / DXGI / Direct3D documentation for each call named
above, the Linux sysfs / procfs documentation and os-release(5), the OpenGL specification (glGetString). No code from
another project; no library.

## Tests and cost

`ctest -R hardware` (`tests/test_hardware.cpp`): cpuid decoding from fixed register values (Intel and AMD layouts, the
OS-state rules for AVX and AVX-512, leaves above the CPU's maximum ignored, brand trimming), drive kinds, names, the
profile pick on 16 fake machines, who wins (override, saved, auto, bad values), the run-only quality level and its
saving rules, the "(recommended)" label, the caps hand-over, real detection on the test machine (cross-checked with
`CpuCount`, `SystemRamMB` and the SHA-256 code's own SHA-NI check), storage for a real and a missing folder, the
start-up step with `OKAY_QUALITY`, round H3 (first run applies and saves Auto, the software renderer gives Low for
the run and keeps Auto, a stale Auto level is picked again, the player's choice wins, back to Auto, `OKAY_QUALITY` wins
and saves nothing, an old settings file counts as chosen, the game's off switch, the start-up step called as the editor calls it never applies (the editor applies a run-only level itself since 2026-12-09), the
`auto_quality` line), and a benchmark. `ctest -R display_settings` checks the storage (the Auto mark, old files, run-only
levels on top of Auto); `ctest -R ui_input_guard` the Settings screen's "Auto (Medium)" row.

Benchmark (printed by the test; two runs on the Linux container, 2026-11-29, Release -O1, 4-thread Xeon VM): one full
`Detect()` took 3.6-4.0 ms (most of it is opening libGL / libvulkan to see whether they exist), 0.11-0.65 ms without the
GPU part, and decoding one cpuid dump about 1 microsecond. The Windows cost with DXGI and the D3D11 / D3D12 probes is not measured.
The test fails if one detection takes over 2 seconds.

## What is not done

- **Windows has not run any of this.** The DXGI, D3D, registry and storage-ioctl code is compiled with MinGW only.
- **H3 on Windows:** the first-run pick is tested on Linux only; on Windows it depends on the unverified DXGI facts.
- **H4:** the systems that should read `okay::hw` (job worker count, texture budget, the SHA-NI path in
  `Crypto/Sha256.hpp`, a future JIT) still read their own facts or nothing; the SHA-NI check stays in the header-only
  SHA-256 code because tools that do not link the engine use it (the test checks both agree). Looked at on 2026-11-29
  and left: `JobSystem::DefaultWorkerCount` gives the same number as `hw::LogicalThreads` on PCs up to 64 threads, but
  `Jobs.cpp` is built alone (without the platform files) by the okay-winrun engine test list, so making it call
  `okay::hw` would break that build; the texture budget (`AssetManager::VramBudget`) would change on every PC with a
  known video memory if `hwstartup` reported it (`ReportVideoMemory` has no caller today), so it is not "unchanged
  machines keep their behaviour".
- Linux video memory for NVIDIA and Intel drivers (sysfs does not say); GPU names on Linux are PCI ids plus the driver.
- The OpenGL version is only known once a context runs (the "OpenGL library" line says the DLL exists).
- macOS: parked (rule 14).

## Phones and tablets

Added 2026-11-30 for the Mobile system (feature map 37.10). `Snapshot::device` (form, maker, model, screen, density,
notch, GPU class, Android API level) and `Snapshot::power` (heat, low power mode) are filled by a platform's probe
(`hw::SetPlatformProbe`, run at the end of every `Detect`); a desktop leaves them at Desktop / unknown. `SetPower` keeps
`Current().power` up to date. Battery level and charging stay in `okay::device::Status`.

**GPU class** (`GpuClassFromName`, our own reading of the GPU families, not a benchmark): Adreno 640 and up, Adreno
7xx/8xx, Mali-G7x / G7xx / G9xx, Immortalis, Xclipse and Apple GPUs are High; Adreno 600-639 and Mali-G5x / G6x /
G5xx / G6xx are Mid; other Adreno, Mali and PowerVR are Low; any other name is Unknown.

**The phone rule** (`PickMobileProfile`; `PickProfile` uses it when the form is Phone or Tablet, since the PC thresholds
would put every phone at Low): the software renderer, under 3 GB of memory (2.75 GiB, what a "3 GB" phone reports),
fewer than 4 cores or a Low GPU class: Low. A High GPU class with at least 6 GB (5.5 GiB) and 6 cores: High. Otherwise
Medium. Heat does not change the tier; the battery rule (`okay/Platform/MobilePower.hpp`) lowers the quality while hot.

