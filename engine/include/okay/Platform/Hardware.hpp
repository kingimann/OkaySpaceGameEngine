#pragma once
// okay::hw - what this machine can do, behind one interface (infrastructure plan system 8, rounds H1 and H2;
// docs/engine/hardware_detection.md).
//
//   const okay::hw::Snapshot& s = okay::hw::Current();     // detected once, then cached (main thread)
//   if (okay::hw::Has(okay::hw::Isa::AVX2)) ...            // instruction sets the CPU has AND the OS lets us use
//   okay::hw::ProfilePick p = okay::hw::PickProfile(s);    // Low / Medium / High with the reason
//
// What it covers:
//   CPU      vendor, brand string, family/model/stepping, build and native architecture, the instruction-set list
//            (cpuid on x86 / x86-64), physical cores and logical threads, hybrid (P/E cores) and "inside a VM" flags
//   memory   total and available RAM
//   OS       name, version, build, 64-bit, Wine, restrictions (may the process generate code at run time: no on
//            UWP / Xbox and the web, no when Windows' dynamic-code policy is on)
//   storage  free and total space and the drive type (NVMe, SSD, HDD, USB) for folders the caller names
//   GPU      the adapters (Windows: DXGI; Linux: /sys/class/drm), name, PCI vendor and device, dedicated video memory,
//            Direct3D 11 feature level and Direct3D 12 support, plus the renderer that actually started (RendererInfo,
//            filled from the renderer's own caps: rhi::Caps, the GL strings, the D3D11 device)
//   APIs     which rendering APIs this machine offers (D3D11, D3D12, OpenGL library, Vulkan loader)
//
// Privacy (owner decision, infrastructure plan default 14): nothing here leaves the machine. The snapshot holds no
// serial numbers or machine ids; those stay in the anti-cheat collector (okay/AntiCheat/AntiCheatHardware.hpp), which
// is separate on purpose and shares no code with this file.
//
// Written from: the Intel 64 and IA-32 Architectures Software Developer's Manual vol. 2A (CPUID, XGETBV) and the AMD64
// Architecture Programmer's Manual vol. 3 (CPUID function 8000_0001h); Microsoft's Win32 documentation
// (GetLogicalProcessorInformationEx, GlobalMemoryStatusEx, RtlGetVersion, IsWow64Process2, GetProcessMitigationPolicy,
// GetDiskFreeSpaceEx, IOCTL_STORAGE_QUERY_PROPERTY, CreateDXGIFactory1 / IDXGIAdapter1::GetDesc1, D3D11CreateDevice,
// D3D12CreateDevice); the Linux sysfs and procfs documentation (/sys/devices/system/cpu, /proc/meminfo,
// /sys/block/<dev>/queue/rotational, /sys/class/drm) and os-release(5); the OpenGL specification (glGetString). No
// code from another project.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace okay::hw {

// ---- CPU ------------------------------------------------------------------------------------------------------
/// Instruction-set extensions. Each one is reported only when the CPU has it AND the OS saves its registers
/// (AVX needs the OS to enable the YMM state in XCR0; AVX-512 the opmask and ZMM state).
enum class Isa : int {
    MMX, SSE, SSE2, SSE3, SSSE3, SSE41, SSE42, SSE4A, POPCNT, LZCNT, PCLMULQDQ, AES, SHA, CX16, MOVBE, F16C, FMA,
    FMA4, XOP, AVX, AVX2, BMI1, BMI2, ADX, RDRAND, RDSEED, AVX512F, AVX512DQ, AVX512CD, AVX512BW, AVX512VL,
    AVX512IFMA, AVX512VBMI, AVX512VBMI2, AVX512VNNI, AVX512BITALG, AVX512VPOPCNTDQ, AVX512BF16, AVX512FP16, AVXVNNI,
    GFNI, VAES, VPCLMULQDQ, X86_64,
    Count
};
/// The usual short name ("SSE4.2", "AVX-512F", "x86-64").
const char* IsaName(Isa i);

/// The raw cpuid registers the decoder reads, so tests can feed fixed values (no CPU needed).
struct CpuidRegs { std::uint32_t a = 0, b = 0, c = 0, d = 0; };
struct CpuidDump {
    bool valid = false;            ///< false when this is not an x86 CPU (or cpuid could not run)
    CpuidRegs leaf0;               ///< highest basic leaf (a) and the vendor string (b, d, c)
    CpuidRegs leaf1;               ///< version (a) and feature bits (c, d)
    CpuidRegs leaf7;               ///< structured extended features, sub-leaf 0 (b, c, d)
    CpuidRegs leaf7s1;             ///< sub-leaf 1 (a)
    CpuidRegs ext0;                ///< 8000_0000h: highest extended leaf (a)
    CpuidRegs ext1;                ///< 8000_0001h: extended feature bits (c, d)
    CpuidRegs brand[3];            ///< 8000_0002h..8000_0004h: the brand string
    std::uint64_t xcr0 = 0;        ///< XGETBV(0) when leaf1.c has OSXSAVE, else 0
};

struct CpuInfo {
    std::string vendor;            ///< "GenuineIntel", "AuthenticAMD", ... ("" when unknown)
    std::string brand;             ///< "AMD Ryzen 7 5800X 8-Core Processor" (spaces trimmed; "" when unknown)
    std::string arch;              ///< what this program was built for: "x86-64", "x86", "arm64", "arm", "wasm32"
    std::string nativeArch;        ///< what the OS runs on ("arm64" for an x86-64 program emulated on Windows on Arm)
    int family = 0, model = 0, stepping = 0;   ///< display family / model (extended fields folded in)
    int physicalCores = 0;         ///< 0 = unknown
    int logicalThreads = 0;        ///< 0 = unknown
    bool hybrid = false;           ///< performance and efficiency cores (cpuid 7.EDX bit 15)
    bool hypervisor = false;       ///< running inside a virtual machine (cpuid 1.ECX bit 31)
    bool avxOsDisabled = false;    ///< the CPU has AVX but the OS has not enabled its registers
    std::uint64_t isa = 0;         ///< bit i = Isa(i) usable; read with Has()
    bool Has(Isa i) const { return (isa >> (int)i) & 1u; }
};

/// Decode a cpuid dump (pure: used by tests with fixed values and by Detect with the real ones).
/// Fills vendor, brand, family/model/stepping, hybrid, hypervisor, avxOsDisabled and isa; leaves the rest alone.
void DecodeCpuid(const CpuidDump& d, CpuInfo& out);
/// Read the real registers (x86 / x86-64 only; `valid` stays false elsewhere).
CpuidDump ReadCpuid();
/// The usable instruction sets as text, in Isa order: "SSE SSE2 ... AVX2 SHA". "" when none are known.
std::string IsaList(const CpuInfo& c);

// ---- Memory, OS, storage --------------------------------------------------------------------------------------
struct MemoryInfo {
    std::uint64_t totalBytes = 0;      ///< physical memory; 0 = unknown
    std::uint64_t availableBytes = 0;  ///< free for programs right now; 0 = unknown
};

struct OsInfo {
    std::string family;            ///< "Windows", "Linux", "macOS", "Web", "Xbox (UWP)"
    std::string name;              ///< "Windows 11 Pro 24H2", "Ubuntu 24.04.1 LTS"
    std::string version;           ///< "10.0.26100" / the kernel release "6.8.0-45-generic"
    int major = 0, minor = 0, build = 0;
    bool is64Bit = false;          ///< the OS (not only this program) is 64-bit
    bool wine = false;             ///< Windows API provided by Wine (ntdll exports wine_get_version)
    // Restrictions: what the OS or the store does not let this process do.
    bool canGenerateCode = true;   ///< may map memory as executable at run time (a JIT): false on UWP / Xbox, the web,
                                   ///< and when Windows' "prohibit dynamic code" mitigation is on for this process
    bool sandboxedStoreApp = false;///< runs as a store / AppContainer app (UWP, Xbox): limited file and process access
    std::string restrictions;      ///< those in words ("" when none)
};

enum class DriveKind { Unknown, Hdd, Ssd, Nvme, Usb, Network, Ram };
const char* DriveKindName(DriveKind k);   ///< "unknown", "HDD", "SSD", "NVMe SSD", "USB", "network", "RAM disk"

struct StorageInfo {
    std::string label;             ///< what the caller called it ("project", "saves")
    std::string path;              ///< the folder asked about
    std::uint64_t freeBytes = 0;   ///< free for this user; 0 with ok = false when the folder could not be read
    std::uint64_t totalBytes = 0;
    DriveKind kind = DriveKind::Unknown;
    bool ok = false;
};
/// Free / total space and the drive type of the drive that holds `path` (a folder that exists).
StorageInfo QueryStorage(const std::string& label, const std::string& path);
/// Linux helper, pure (tested): the drive kind from a block device name and its sysfs "rotational" / "removable"
/// values (-1 = not readable). "nvme0n1" -> Nvme, rotational 1 -> Hdd, 0 -> Ssd, removable 1 -> Usb.
DriveKind DriveKindFromSysfs(const std::string& blockName, int rotational, int removable);

// ---- GPU and rendering APIs (round H2) ------------------------------------------------------------------------
struct GpuInfo {
    std::string name;              ///< "NVIDIA GeForce RTX 3060", or "PCI 10de:2504" when only the ids are known
    std::string vendor;            ///< "NVIDIA", "AMD", "Intel", "Microsoft", ... from the PCI vendor id
    std::uint32_t vendorId = 0, deviceId = 0;
    std::uint64_t dedicatedVideoBytes = 0;   ///< 0 = unknown (an integrated GPU often reports a small number)
    std::uint64_t sharedSystemBytes = 0;     ///< system memory the GPU may borrow; 0 = unknown
    bool software = false;         ///< a software adapter (Microsoft Basic Render Driver, llvmpipe)
    int d3d11FeatureLevel = 0;     ///< 0xb000 = 11_0, 0xc100 = 12_1 ...; 0 = unknown or not Windows
    bool d3d12 = false;            ///< D3D12CreateDevice says a device could be made on this adapter
    std::string source;            ///< where the facts came from: "DXGI", "sysfs"
};
/// "11_0", "12_1" for a feature-level code; "" for 0.
std::string FeatureLevelName(int code);
/// The vendor's short name for a PCI vendor id ("" when not one we know).
const char* GpuVendorName(std::uint32_t pciVendorId);

/// The renderer that actually started, filled from its own caps (rhi::Caps, GL strings, the D3D11 device).
struct RendererInfo {
    std::string backend;           ///< "Direct3D 11", "Direct3D 12", "OpenGL", "Software"
    std::string device;            ///< GL_RENDERER, or the adapter description
    std::string version;           ///< GL_VERSION, or "feature level 11_0"
    std::string vendor;            ///< GL_VENDOR when known
    int maxTextureSize = 0;
    bool floatRenderTargets = false;
    bool depthTextures = false;
    bool gpu = false;              ///< false for the software renderer
};

struct RenderApis {
    bool d3d11 = false;            ///< a Direct3D 11 device can be made (feature level in d3d11FeatureLevel)
    int d3d11FeatureLevel = 0;     ///< best over the adapters
    bool d3d12 = false;
    bool openglLibrary = false;    ///< opengl32.dll / libGL.so.1 is present (the version is known once a context runs)
    bool vulkanLoader = false;     ///< vulkan-1.dll / libvulkan.so.1 is present (we have no Vulkan renderer)
};

// ---- The device and its power (phones and tablets; Mobile round M1, 2026-11-30) --------------------------------
/// What kind of machine this is. A desktop backend leaves Desktop; the Android and iOS backends set Phone or Tablet through
/// their platform probe (SetPlatformProbe), the Xbox app Console, the web player Web.
enum class FormFactor : int { Desktop = 0, Phone, Tablet, Console, Web };
const char* FormFactorName(FormFactor f);   ///< "desktop", "phone", "tablet", "console", "web"
inline bool IsMobile(FormFactor f) { return f == FormFactor::Phone || f == FormFactor::Tablet; }

/// A rough speed class of a phone or tablet GPU (our own reading of the GPU families, not a benchmark).
enum class GpuClass : int { Unknown = 0, Low, Mid, High };
const char* GpuClassName(GpuClass c);       ///< "unknown", "low", "mid", "high"
/// The class from the renderer or GPU name a phone reports (GL_RENDERER, MTLDevice.name). Pure; rules in
/// docs/engine/hardware_detection.md "Phones and tablets": Adreno 640 and up, Adreno 7xx/8xx, Mali-G7x/G7xx/G9xx, Immortalis,
/// Xclipse and Apple GPUs are High; Adreno 600-639 and Mali-G5x/G6x/G5xx/G6xx are Mid; other Adreno, Mali, PowerVR are Low;
/// anything else (a desktop GPU name included) is Unknown.
GpuClass GpuClassFromName(const std::string& name);

struct DeviceInfo {
    FormFactor form = FormFactor::Desktop;
    std::string manufacturer;      ///< "Google", "Apple", "Samsung" ("" on a desktop or when unknown)
    std::string model;             ///< "Pixel 8", "iPhone16,1", "SM-S921B" ("" on a desktop or when unknown)
    int screenW = 0, screenH = 0;  ///< the built-in screen in pixels, natural orientation (portrait on a phone); 0 = unknown
    float screenDpi = 0.0f;        ///< its pixels per inch; 0 = unknown
    bool notch = false;            ///< a camera cut-out (notch, island, punch hole) takes part of the screen
    GpuClass gpuClass = GpuClass::Unknown;
    int osApiLevel = 0;            ///< Android API level (34 = Android 14); 0 elsewhere
};

/// The device's heat, in the four steps iOS reports (ProcessInfo.ThermalState); Android's PowerManager thermal status maps onto
/// them (NONE / LIGHT -> Nominal, MODERATE -> Fair, SEVERE -> Serious, CRITICAL and above -> Critical).
enum class ThermalState : int { Nominal = 0, Fair, Serious, Critical };
const char* ThermalStateName(ThermalState t);   ///< "nominal", "fair", "serious", "critical"

/// Power facts that change while the game runs (battery level and charging are okay::device::Status, Core/DeviceStatus.hpp).
struct PowerInfo {
    ThermalState thermal = ThermalState::Nominal;
    bool lowPowerMode = false;     ///< iOS Low Power Mode / Android Battery Saver is on
};

// ---- The snapshot and the one interface ---------------------------------------------------------------------
struct Snapshot {
    CpuInfo cpu;
    MemoryInfo memory;
    OsInfo os;
    std::vector<StorageInfo> storage;
    std::vector<GpuInfo> gpus;     ///< empty when none could be listed
    RenderApis apis;
    RendererInfo renderer;         ///< empty backend until NoteRenderer
    bool gpusDetected = false;     ///< the GPU part ran (DetectOptions::gpus)
    DeviceInfo device;             ///< Desktop with nothing else known, unless a platform probe filled it (phones, tablets)
    PowerInfo power;               ///< at detection time; SetPower keeps Current() up to date

    /// The adapter most likely to draw: the hardware one with the most dedicated memory; null when none.
    const GpuInfo* BestGpu() const;
};

struct DetectOptions {
    bool gpus = true;              ///< list the adapters and probe D3D11 / D3D12 (a few milliseconds on Windows)
    /// Folders to report storage for, as {label, path} pairs. Missing folders are reported with ok = false.
    std::vector<std::pair<std::string, std::string>> folders;
};

/// Run every detector (no caching). Never fails: what cannot be read stays empty / 0 / false.
Snapshot Detect(const DetectOptions& opt = DetectOptions());

/// The process-wide snapshot: detected on the first call (with the GPU part, no folders) and kept. Use from the main
/// thread, or after the main thread has called it once.
const Snapshot& Current();
/// Replace the process-wide snapshot (a host that detected with folders, or a test with a fake machine).
void SetCurrent(const Snapshot& s);
/// Record the renderer that started (the player and editor call this once a renderer is up).
void NoteRenderer(const RendererInfo& r);
/// Shortcut: Current().cpu.Has(i).
bool Has(Isa i);

/// A platform's own detector, run at the end of every Detect (null = none, the default). The Android and iOS backends install one
/// that fills `device` (form, model, screen, notch, GPU class), the memory and core counts their APIs report, and `power`
/// (ActivityManager.MemoryInfo, Build.MODEL, DisplayMetrics; UIDevice, UIScreen, ProcessInfo). Install it before the first Current().
using PlatformProbe = void (*)(Snapshot& s);
void SetPlatformProbe(PlatformProbe probe);
/// The power facts changed (a thermal or low-power notification): Current().power becomes `p`.
void SetPower(const PowerInfo& p);

// Cheap single facts, no snapshot needed (okay::platform::CpuCount / SystemRamMB and AssetManager use these).
int LogicalThreads();                 ///< 0 = unknown
std::uint64_t TotalRamBytes();        ///< 0 = unknown
std::uint64_t AvailableRamBytes();    ///< 0 = unknown

// ---- Performance profile (Low / Medium / High) ---------------------------------------------------------------
/// The levels match okay::DisplaySettings quality: 0 Low, 1 Medium, 2 High.
enum class Profile : int { Low = 0, Medium = 1, High = 2 };
const char* ProfileName(Profile p);   ///< "Low", "Medium", "High"
/// "low" / "medium" / "high" / "0" / "1" / "2" (any case). "auto" and anything else -> false.
bool ParseProfile(const std::string& text, Profile& out);

struct ProfilePick {
    Profile profile = Profile::Medium;
    std::string reason;            ///< "dedicated GPU with 8 GB, 32 GB RAM, 16 threads"
};
/// The automatic choice for a machine (pure; rules in docs/engine/hardware_detection.md "How the profile is picked"). A phone or
/// tablet (device.form) is picked by PickMobileProfile instead: the desktop thresholds would put every phone at Low.
ProfilePick PickProfile(const Snapshot& s);
/// The rule for phones and tablets (pure; docs/engine/hardware_detection.md "Phones and tablets"): the software renderer, under
/// 3 GB of memory, fewer than 4 cores or a Low GPU class -> Low; a High GPU class with at least 6 GB and 6 cores -> High; else Medium.
ProfilePick PickMobileProfile(const Snapshot& s);

enum class ProfileSource { Auto, Saved, Override };
const char* ProfileSourceName(ProfileSource s);   ///< "auto", "saved", "OKAY_QUALITY"
struct ResolvedProfile {
    Profile profile = Profile::Medium;  ///< what is in effect
    ProfileSource source = ProfileSource::Auto;
    ProfilePick automatic;              ///< what the machine would get on its own
};
/// Who wins: an OKAY_QUALITY value ("low"/"medium"/"high"; "auto" = the automatic pick) for this run, then the level
/// the player saved (`savedLevel` 0..2, -1 = none), then the automatic pick. A bad OKAY_QUALITY value is ignored.
ResolvedProfile ResolveProfile(const Snapshot& s, int savedLevel, const char* envOverride);

// ---- Text for logs and the System Information window ---------------------------------------------------------
/// One line for the start-up log: "CPU AMD Ryzen 7 5800X (8 cores / 16 threads, x86-64, AVX2), 32 GB RAM,
/// Windows 11 Pro 24H2 (10.0.26100), GPU NVIDIA GeForce RTX 3060 (12 GB, D3D 12_1)".
std::string SummaryLine(const Snapshot& s);
/// Several lines, everything in the snapshot (the editor's Help > System Information and its Copy button).
std::string Report(const Snapshot& s);
/// "12.0 GB", "512 MB" (binary units, one decimal from 1 GB).
std::string FormatBytes(std::uint64_t bytes);

} // namespace okay::hw
