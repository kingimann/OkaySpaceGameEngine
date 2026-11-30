# Hardware capability detection (`okay::hw`)

> **What this is:** the one place the engine asks "what can this PC do?". Infrastructure plan system 8
> ([infrastructure_plan.md](infrastructure_plan.md), rounds H1 and H2).
>
> **Status:** H1 (CPU, memory, OS, storage) and H2 (graphics adapters, rendering APIs, the renderer in use) are built
> and tested on Linux. The Windows code is compiled with MinGW only: **nothing of it has run on Windows yet**
> (unverified). The automatic profile pick is computed, logged and shown, but **not applied on its own** (round H3,
> see "What is not done").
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

What is applied today:

- **`OKAY_QUALITY` set:** the player applies that level for this run only (`DisplaySettings::SetQualityForThisRun`):
  shadows, lighting and post effects follow the preset, and nothing is saved. Choosing a level in Settings ends it.
- **The player saved a level:** that level, as before.
- **Neither:** the game's own render settings (Build Settings) stay in force, as before. The automatic pick is only
  shown: the Settings screen's Quality list marks it "(recommended)", the F3 overlay and the log name it. Applying it
  by itself on the first run is round H3 and changes how existing games look, so it waits for the owner's approval.

## Start-up

`okay::hwstartup::Begin(folders, applyOverride)` (`okay/Core/HardwareStartup.hpp`) is the shared start-up step:

- **Player:** right after the saved display settings load, with the folders `game` and `saves`, override applied.
  After the renderer starts, `hwstartup::NoteRenderer` records it (D3D12, D3D11, OpenGL or Software, in the same order
  the frame loop uses) and redoes the pick (the software fallback turns Auto into Low).
- **Editor:** after the GPU renderers start (splash step "Checking this PC"), with the editor settings folder; no
  override is applied (the editor has no quality preset). The Console gets one "This PC: ..." line.

Log lines (the game's log file when Build Settings > Game sets one, else stderr; the editor's Console):

```
[hw] CPU AMD Ryzen 7 5800X 8-Core Processor (8 cores / 16 threads, x86-64, AVX2), 31.9 GB RAM, Windows 11 Pro 24H2 (10.0.26100), GPU NVIDIA GeForce RTX 3060 (12.0 GB, D3D 12_1)
[hw] instruction sets: MMX SSE SSE2 SSE3 SSSE3 SSE4.1 SSE4.2 SSE4a POPCNT LZCNT ... AVX AVX2 ...
[hw] game folder: 812.4 GB free of 931.5 GB, NVMe SSD
[hw] quality profile: High (auto) - automatic pick High because dedicated graphics (NVIDIA with 12.0 GB); 31.9 GB RAM, 16 threads; not applied until ...
[hw] renderer: Direct3D 11 - Direct3D 11 (feature level 11) - feature level 12_1 - max texture 16384
```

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
start-up step with `OKAY_QUALITY`, and a benchmark.

Benchmark (printed by the test; two runs on the Linux container, 2026-11-29, Release -O1, 4-thread Xeon VM): one full
`Detect()` took 3.6-4.0 ms (most of it is opening libGL / libvulkan to see whether they exist), 0.11-0.65 ms without the
GPU part, and decoding one cpuid dump about 1 microsecond. The Windows cost with DXGI and the D3D11 / D3D12 probes is not measured.
The test fails if one detection takes over 2 seconds.

## What is not done

- **Windows has not run any of this.** The DXGI, D3D, registry and storage-ioctl code is compiled with MinGW only.
- **H3:** applying the automatic pick on a game's first run (it is shown and logged, not applied).
- **H4:** the systems that should read `okay::hw` (job worker count, texture budget, the SHA-NI path in
  `Crypto/Sha256.hpp`, a future JIT) still read their own facts or nothing; the SHA-NI check stays in the header-only
  SHA-256 code because tools that do not link the engine use it (the test checks both agree).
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

