// okay::hw (infrastructure plan system 8, rounds H1-H2; docs/engine/hardware_detection.md): cpuid decoding from fixed
// register values, the profile pick on fake machines, overrides and fallbacks, the run-only quality level, the
// start-up step, the renderer caps hand-over, real detection on this machine, and what detection costs (benchmark).
#include "test_framework.hpp"
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Core/BuildConfigExtra.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "okay/Core/FrameOverlay.hpp"
#include "okay/Core/HardwareStartup.hpp"
#include "okay/Core/Prefs.hpp"
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Render/ShadowSetup.hpp"
#include "okay/Crypto/Sha256.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

using namespace okay;
using namespace okay::hw;

namespace {

constexpr std::uint64_t GiB = 1024ull * 1024ull * 1024ull;
constexpr std::uint64_t MiB = 1024ull * 1024ull;

std::uint32_t Chars(const char* four) {   // four characters as cpuid returns them (little-endian)
    return (std::uint32_t)(unsigned char)four[0] | ((std::uint32_t)(unsigned char)four[1] << 8) |
           ((std::uint32_t)(unsigned char)four[2] << 16) | ((std::uint32_t)(unsigned char)four[3] << 24);
}
void SetVendor(CpuidDump& d, const char* v12) { d.leaf0.b = Chars(v12); d.leaf0.d = Chars(v12 + 4); d.leaf0.c = Chars(v12 + 8); }
void SetBrand(CpuidDump& d, const char* text) {
    char buf[48] = {0};
    std::strncpy(buf, text, 47);
    for (int i = 0; i < 3; ++i) {
        d.brand[i].a = Chars(buf + i * 16); d.brand[i].b = Chars(buf + i * 16 + 4);
        d.brand[i].c = Chars(buf + i * 16 + 8); d.brand[i].d = Chars(buf + i * 16 + 12);
    }
}
constexpr std::uint32_t B(int i) { return 1u << i; }

// A Coffee Lake-like desktop CPU: SSE..SSE4.2, AES, AVX, AVX2, FMA, BMI, no AVX-512, no SHA.
CpuidDump IntelDump() {
    CpuidDump d;
    d.valid = true;
    d.leaf0.a = 0x16;
    SetVendor(d, "GenuineIntel");
    d.leaf1.a = 0x000906EA;   // family 6, extended model 9, model 0xE, stepping 0xA -> model 0x9E
    d.leaf1.c = B(0) | B(1) | B(9) | B(12) | B(13) | B(19) | B(20) | B(22) | B(23) | B(25) | B(26) | B(27) | B(28) | B(29) | B(30);
    d.leaf1.d = B(23) | B(25) | B(26);
    d.leaf7.a = 0;
    d.leaf7.b = B(3) | B(5) | B(8) | B(18) | B(19);
    d.ext0.a = 0x80000008u;
    d.ext1.c = B(0) | B(5);
    d.ext1.d = B(29);
    SetBrand(d, "Intel(R) Core(TM) i7-8700K CPU @ 3.70GHz");
    d.xcr0 = 0x7;   // x87, SSE and AVX state enabled by the OS
    return d;
}

Snapshot Machine(std::uint64_t ram, int threads, std::uint32_t vendor, std::uint64_t vram, int level = 0xc000) {
    Snapshot s;
    s.memory.totalBytes = ram;
    s.cpu.logicalThreads = threads;
    s.cpu.physicalCores = threads / 2;
    s.gpusDetected = true;
    if (vendor) {
        GpuInfo g;
        g.vendorId = vendor; g.vendor = GpuVendorName(vendor); g.name = std::string(g.vendor) + " test GPU";
        g.dedicatedVideoBytes = vram; g.d3d11FeatureLevel = level;
        s.gpus.push_back(g);
    }
    return s;
}

void SetEnv(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1); else unsetenv(name);
#endif
}

} // namespace

int main() {
    RUN_SUITE("hardware");

    {   // cpuid: vendor, family/model/stepping, brand, instruction sets with the OS state check.
        CpuInfo c;
        DecodeCpuid(IntelDump(), c);
        CHECK(c.vendor == "GenuineIntel");
        CHECK(c.family == 6 && c.model == 0x9E && c.stepping == 0xA);
        CHECK(c.brand == "Intel(R) Core(TM) i7-8700K CPU @ 3.70GHz");
        for (Isa i : {Isa::MMX, Isa::SSE, Isa::SSE2, Isa::SSE3, Isa::SSSE3, Isa::SSE41, Isa::SSE42, Isa::POPCNT, Isa::AES,
                      Isa::PCLMULQDQ, Isa::AVX, Isa::AVX2, Isa::FMA, Isa::F16C, Isa::BMI1, Isa::BMI2, Isa::ADX, Isa::RDRAND,
                      Isa::RDSEED, Isa::MOVBE, Isa::CX16, Isa::LZCNT, Isa::X86_64})
            CHECK(c.Has(i));
        CHECK(!c.Has(Isa::SHA) && !c.Has(Isa::AVX512F) && !c.Has(Isa::SSE4A) && !c.Has(Isa::XOP));
        CHECK(!c.hybrid && !c.hypervisor && !c.avxOsDisabled);
        const std::string list = IsaList(c);
        CHECK(list.find("SSE4.2") != std::string::npos && list.find("AVX2") != std::string::npos && list.find("x86-64") != std::string::npos);
        CHECK(list.find("AVX-512") == std::string::npos);
    }
    {   // The OS has not enabled the AVX registers (XCR0 without the YMM bit): AVX, AVX2, FMA, F16C are not usable.
        CpuidDump d = IntelDump();
        d.xcr0 = 0x3;
        CpuInfo c; DecodeCpuid(d, c);
        CHECK(!c.Has(Isa::AVX) && !c.Has(Isa::AVX2) && !c.Has(Isa::FMA) && !c.Has(Isa::F16C));
        CHECK(c.avxOsDisabled);
        CHECK(c.Has(Isa::SSE42) && c.Has(Isa::BMI2));   // not AVX-encoded: still usable
        d.leaf1.c &= ~B(27);                            // no OSXSAVE at all
        d.xcr0 = 0x7;                                   // (a stale value must be ignored)
        CpuInfo c2; DecodeCpuid(d, c2);
        CHECK(!c2.Has(Isa::AVX) && c2.avxOsDisabled);
    }
    {   // AVX-512 needs the opmask and ZMM state (XCR0 bits 5-7) as well as the YMM state.
        CpuidDump d = IntelDump();
        d.leaf7.b |= B(16) | B(17) | B(28) | B(30) | B(31) | B(29);
        d.leaf7.c = B(1) | B(6) | B(8) | B(9) | B(10) | B(11) | B(12) | B(14);
        d.leaf7.d = B(15) | B(23);
        d.leaf7.a = 1;
        d.leaf7s1.a = B(4) | B(5);
        d.xcr0 = 0xE7;
        CpuInfo c; DecodeCpuid(d, c);
        for (Isa i : {Isa::AVX512F, Isa::AVX512DQ, Isa::AVX512CD, Isa::AVX512BW, Isa::AVX512VL, Isa::AVX512VBMI, Isa::AVX512VBMI2,
                      Isa::AVX512VNNI, Isa::AVX512BITALG, Isa::AVX512VPOPCNTDQ, Isa::AVX512FP16, Isa::AVX512BF16, Isa::AVXVNNI,
                      Isa::GFNI, Isa::VAES, Isa::VPCLMULQDQ, Isa::SHA})
            CHECK(c.Has(i));
        CHECK(c.hybrid);
        d.xcr0 = 0x7;   // the OS saves YMM but not ZMM: AVX-512 off, AVX-VNNI (VEX) and VAES still on
        CpuInfo c2; DecodeCpuid(d, c2);
        CHECK(!c2.Has(Isa::AVX512F) && !c2.Has(Isa::AVX512BF16) && !c2.Has(Isa::AVX512FP16));
        CHECK(c2.Has(Isa::AVXVNNI) && c2.Has(Isa::VAES) && c2.Has(Isa::GFNI) && c2.Has(Isa::AVX2));
        d.leaf7.a = 0;  // sub-leaf 1 not offered: its bits are ignored
        CpuInfo c3; DecodeCpuid(d, c3);
        CHECK(!c3.Has(Isa::AVXVNNI));
    }
    {   // Leaves above the highest one the CPU reports are ignored, whatever the registers hold.
        CpuidDump d = IntelDump();
        d.leaf0.a = 1;           // no leaf 7
        d.ext0.a = 0x80000000u;  // no extended leaves
        CpuInfo c; DecodeCpuid(d, c);
        CHECK(!c.Has(Isa::AVX2) && !c.Has(Isa::BMI1) && !c.Has(Isa::X86_64) && !c.Has(Isa::LZCNT));
        CHECK(c.Has(Isa::AVX) && c.brand.empty());
        CpuidDump none; CpuInfo c4; c4.vendor = "kept";
        DecodeCpuid(none, c4);   // not x86: nothing touched
        CHECK(c4.vendor == "kept" && c4.isa == 0);
    }
    {   // An AMD Zen 3: extended family folded in (0xF + 0xA = 0x19), SSE4a / XOP bits from 8000_0001h, a hypervisor.
        CpuidDump d;
        d.valid = true;
        d.leaf0.a = 0x10;
        SetVendor(d, "AuthenticAMD");
        d.leaf1.a = 0x00A20F10;
        d.leaf1.c = B(0) | B(9) | B(19) | B(20) | B(27) | B(28) | B(31);
        d.leaf1.d = B(25) | B(26);
        d.ext0.a = 0x80000020u;
        d.ext1.c = B(5) | B(6) | B(11) | B(16);
        d.ext1.d = B(29);
        SetBrand(d, "AMD Ryzen 7 5800X 8-Core Processor             ");
        d.xcr0 = 0x7;
        CpuInfo c; DecodeCpuid(d, c);
        CHECK(c.vendor == "AuthenticAMD" && c.family == 0x19 && c.model == 0x21 && c.stepping == 0);
        CHECK(c.brand == "AMD Ryzen 7 5800X 8-Core Processor");   // trailing padding trimmed
        CHECK(c.Has(Isa::SSE4A) && c.Has(Isa::XOP) && c.Has(Isa::FMA4) && c.Has(Isa::LZCNT) && c.hypervisor);
        CHECK(std::string(IsaName(Isa::SSE41)) == "SSE4.1" && std::string(IsaName(Isa::AVX512F)) == "AVX-512F");
    }

    {   // Names and small helpers.
        CHECK(FeatureLevelName(0xb000) == "11_0" && FeatureLevelName(0xc100) == "12_1" && FeatureLevelName(0x9300) == "9_3");
        CHECK(FeatureLevelName(0).empty());
        CHECK(std::string(GpuVendorName(0x10DE)) == "NVIDIA" && std::string(GpuVendorName(0x1002)) == "AMD" &&
              std::string(GpuVendorName(0x8086)) == "Intel" && std::string(GpuVendorName(0x9999)).empty());
        CHECK(DriveKindFromSysfs("nvme0n1", 0, 0) == DriveKind::Nvme);
        CHECK(DriveKindFromSysfs("sda", 1, 0) == DriveKind::Hdd);
        CHECK(DriveKindFromSysfs("sda", 0, 0) == DriveKind::Ssd);
        CHECK(DriveKindFromSysfs("sdb", 0, 1) == DriveKind::Usb);
        CHECK(DriveKindFromSysfs("zram0", 0, 0) == DriveKind::Ram);
        CHECK(DriveKindFromSysfs("vda", -1, -1) == DriveKind::Unknown);
        CHECK(std::string(DriveKindName(DriveKind::Nvme)) == "NVMe SSD");
        CHECK(FormatBytes(12 * GiB) == "12.0 GB" && FormatBytes(512 * MiB) == "512 MB");
        Profile p = Profile::Low;
        CHECK(ParseProfile("HIGH", p) && p == Profile::High);
        CHECK(ParseProfile(" medium ", p) && p == Profile::Medium);
        CHECK(ParseProfile("0", p) && p == Profile::Low);
        CHECK(!ParseProfile("auto", p) && !ParseProfile("ultra", p) && !ParseProfile("", p));
    }

    {   // The profile pick on fake machines.
        const std::uint64_t ram16 = (std::uint64_t)(15.8 * (double)GiB), ram8 = (std::uint64_t)(7.8 * (double)GiB);
        CHECK(PickProfile(Machine(ram16, 16, 0x10DE, 8 * GiB)).profile == Profile::High);
        CHECK(PickProfile(Machine(32 * GiB, 12, 0x1002, 12 * GiB, 0xc100)).profile == Profile::High);
        CHECK(PickProfile(Machine(ram16, 8, 0x8086, 128 * MiB)).profile == Profile::Medium);          // integrated graphics
        CHECK(PickProfile(Machine((std::uint64_t)(6.5 * (double)GiB), 8, 0x8086, 128 * MiB)).profile == Profile::Low);   // + under 8 GB
        CHECK(PickProfile(Machine(4 * GiB, 8, 0x10DE, 8 * GiB)).profile == Profile::Low);             // under 6 GB of memory
        CHECK(PickProfile(Machine(ram16, 2, 0x10DE, 8 * GiB)).profile == Profile::Low);               // 2 threads
        CHECK(PickProfile(Machine(ram16, 16, 0x10DE, 3 * GiB)).profile == Profile::Medium);           // small dedicated GPU
        CHECK(PickProfile(Machine(ram8, 16, 0x10DE, 8 * GiB)).profile == Profile::Medium);            // 8 GB of memory
        CHECK(PickProfile(Machine(ram16, 4, 0x10DE, 8 * GiB)).profile == Profile::Medium);            // 4 threads
        CHECK(PickProfile(Machine(ram16, 16, 0x10DE, 8 * GiB, 0xa100)).profile == Profile::Medium);   // feature level 10_1
        CHECK(PickProfile(Machine(ram16, 16, 0x10DE, 0)).profile == Profile::Medium);                 // memory unknown (Linux sysfs)
        CHECK(PickProfile(Machine(ram16, 16, 0, 0)).profile == Profile::Medium);                      // no adapter listed
        CHECK(PickProfile(Machine(0, 0, 0, 0)).profile == Profile::Medium);                           // nothing known: the middle
        Snapshot sw = Machine(ram16, 16, 0x1414, 0);
        sw.gpus[0].software = true;                                                                   // Basic Render Driver only
        CHECK(PickProfile(sw).profile == Profile::Low);
        Snapshot fell = Machine(ram16, 16, 0x10DE, 8 * GiB);
        fell.renderer.backend = "Software"; fell.renderer.gpu = false;                                // the GPU renderer did not start
        const ProfilePick fp = PickProfile(fell);
        CHECK(fp.profile == Profile::Low && fp.reason.find("software renderer") != std::string::npos);
        fell.renderer.backend = "Direct3D 11"; fell.renderer.gpu = true;
        CHECK(PickProfile(fell).profile == Profile::High);
        CHECK(PickProfile(Machine(ram16, 16, 0x10DE, 8 * GiB)).reason.find("NVIDIA with 8.0 GB") != std::string::npos);

        // The best adapter: the hardware one with the most dedicated memory; software adapters never win.
        Snapshot two = Machine(ram16, 16, 0x8086, 128 * MiB);
        GpuInfo big; big.name = "big"; big.vendorId = 0x10DE; big.dedicatedVideoBytes = 6 * GiB; two.gpus.push_back(big);
        GpuInfo warp; warp.name = "warp"; warp.software = true; warp.dedicatedVideoBytes = 64 * GiB; two.gpus.push_back(warp);
        CHECK(two.BestGpu() && two.BestGpu()->name == "big");
        CHECK(Snapshot().BestGpu() == nullptr);
    }

    {   // Who wins: OKAY_QUALITY for this run, then the player's saved level, then the automatic pick.
        const Snapshot s = Machine(32 * GiB, 16, 0x10DE, 8 * GiB);
        ResolvedProfile r = ResolveProfile(s, -1, nullptr);
        CHECK(r.profile == Profile::High && r.source == ProfileSource::Auto && r.automatic.profile == Profile::High);
        r = ResolveProfile(s, 0, nullptr);
        CHECK(r.profile == Profile::Low && r.source == ProfileSource::Saved && r.automatic.profile == Profile::High);
        r = ResolveProfile(s, 0, "medium");
        CHECK(r.profile == Profile::Medium && r.source == ProfileSource::Override);
        r = ResolveProfile(s, 0, "AUTO");
        CHECK(r.profile == Profile::High && r.source == ProfileSource::Override);
        r = ResolveProfile(s, 1, "ultra");   // a bad value is ignored
        CHECK(r.profile == Profile::Medium && r.source == ProfileSource::Saved);
        r = ResolveProfile(s, 7, "");        // out of range saved level: ignored
        CHECK(r.profile == Profile::High && r.source == ProfileSource::Auto);
        CHECK(std::string(ProfileSourceName(ProfileSource::Override)) == "OKAY_QUALITY");
        ResolvedProfile t; t.profile = Profile::Low; t.source = ProfileSource::Saved; t.automatic.profile = Profile::High;
        CHECK(hwstartup::ProfileText(t) == "Low (saved; auto would pick High)");
    }

    {   // The run-only quality level and the "(recommended)" label (okay::DisplaySettings).
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        DisplaySettings::SetQualityForThisRun(0);
        CHECK(DisplaySettings::Quality() == 0 && DisplaySettings::QualityForThisRun() && !DisplaySettings::QualityChosen());
        CHECK(!ShadowsEnabled());                           // the Low preset was applied
        DisplaySettings::Save();
        CHECK(!Prefs::Has("video.quality"));                // nothing the player chose: nothing saved
        DisplaySettings::SetQuality(1);                     // the player's own choice ends the run-only level and is saved
        CHECK(!DisplaySettings::QualityForThisRun() && DisplaySettings::QualityChosen() && Prefs::GetInt("video.quality", -1) == 1);
        DisplaySettings::SetQualityForThisRun(2);
        DisplaySettings::Save();
        CHECK(Prefs::GetInt("video.quality", -1) == 1);     // the saved level stays
        DisplaySettings::Load();
        CHECK(DisplaySettings::Quality() == 1 && !DisplaySettings::QualityForThisRun());
        CHECK(DisplaySettings::QualityOptionLabel(2) == "High");
        DisplaySettings::SetDetectedQuality(2);
        CHECK(DisplaySettings::QualityOptionLabel(2) == "High (recommended)" && DisplaySettings::QualityOptionLabel(0) == "Low");
        DisplaySettings::ResetToDefaults();
        CHECK(DisplaySettings::DetectedQuality() == -1);
        Prefs::Clear();
    }

    {   // The renderer's caps become okay::hw's "renderer in use".
        rhi::Caps none;
        RendererInfo r = rhi::ToHardwareInfo(none);
        CHECK(r.backend == "Software" && !r.gpu);
        rhi::Caps gl; gl.backend = rhi::Backend::OpenGL; gl.deviceName = "OpenGL: Mesa Intel(R) UHD Graphics 630";
        gl.version = "3.2 (Compatibility Profile) Mesa 24.0"; gl.maxTextureSize = 16384; gl.floatRenderTargets = true;
        r = rhi::ToHardwareInfo(gl);
        CHECK(r.backend == "OpenGL" && r.device == "Mesa Intel(R) UHD Graphics 630" && r.gpu && r.maxTextureSize == 16384 && r.floatRenderTargets);
        CHECK(rhi::QueryD3D11Caps(nullptr).backend == rhi::Backend::Software);   // null device (and every non-Windows build)
        CHECK(rhi::QueryOpenGLCaps().backend == rhi::Backend::Software);         // GL not loaded in this test
    }

    {   // Real detection on this machine (CI: Linux; the Windows path runs in the release on the owner's PC).
        const Snapshot s = Detect();
        std::printf("  detected: %s\n", SummaryLine(s).c_str());
        CHECK(s.cpu.logicalThreads > 0);
        CHECK(s.cpu.logicalThreads == platform::CpuCount());                 // one home for the count
        CHECK(s.cpu.physicalCores > 0 && s.cpu.physicalCores <= s.cpu.logicalThreads);
        CHECK(s.memory.totalBytes > 0 && s.memory.availableBytes <= s.memory.totalBytes);
        CHECK((int)(s.memory.totalBytes / MiB) == platform::SystemRamMB());
        CHECK(!s.cpu.arch.empty() && !s.cpu.nativeArch.empty() && !s.os.family.empty() && !s.os.name.empty());
        CHECK(s.gpusDetected);
#if defined(__x86_64__) || defined(_M_X64)
        CHECK(s.cpu.arch == "x86-64" && s.cpu.Has(Isa::SSE2) && s.cpu.Has(Isa::X86_64) && !s.cpu.vendor.empty());
        CHECK(Has(Isa::SSE2));
#endif
#if defined(OKAY_SHA256_SHANI)
        CHECK(okay::crypto::sha256_detail::CpuHasShaNi() == (s.cpu.Has(Isa::SHA) && s.cpu.Has(Isa::SSSE3) && s.cpu.Has(Isa::SSE41)));
#endif
#if defined(__linux__)
        CHECK(s.os.family == "Linux" && s.os.canGenerateCode && !s.os.version.empty());
#endif
        const std::string tmp = std::filesystem::temp_directory_path().string();
        const StorageInfo st = QueryStorage("temp", tmp);
        CHECK(st.ok && st.totalBytes > 0 && st.freeBytes <= st.totalBytes && st.label == "temp");
        const StorageInfo missing = QueryStorage("missing", tmp + "/okay_hw_no_such_folder_123");
        CHECK(!missing.ok);
        const std::string rep = Report(s);
        CHECK(rep.find("Processor") != std::string::npos && rep.find("Graphics") != std::string::npos && rep.find("Automatic pick") != std::string::npos);
    }

    {   // The start-up step: OKAY_QUALITY applied for this run (player), the overlay line, the software fallback re-pick.
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        SetEnv("OKAY_QUALITY", "low");
        const std::string tmp = std::filesystem::temp_directory_path().string();
        ResolvedProfile r = hwstartup::Begin({{"temp", tmp}}, true);
        CHECK(r.profile == Profile::Low && r.source == ProfileSource::Override);
        CHECK(DisplaySettings::Quality() == 0 && DisplaySettings::QualityForThisRun() && !Prefs::Has("video.quality"));
        CHECK(Current().storage.size() == 1 && Current().storage[0].ok);
        CHECK(FrameOverlay::HardwareLine().find("profile Low (OKAY_QUALITY") == 0);
        CHECK(DisplaySettings::DetectedQuality() == (int)r.automatic.profile);
        SetEnv("OKAY_QUALITY", nullptr);
        DisplaySettings::ResetToDefaults();
        r = hwstartup::Begin({}, false);
        CHECK(r.source == ProfileSource::Auto && !DisplaySettings::QualityForThisRun() && !DisplaySettings::QualityChosen());   // auto pick never applied
        RendererInfo soft; soft.backend = "Software"; soft.gpu = false;
        hwstartup::NoteRenderer(soft);
        CHECK(Current().renderer.backend == "Software" && hwstartup::Resolved().automatic.profile == Profile::Low);
        DisplaySettings::ResetToDefaults();
        Prefs::Clear();
    }

    {   // Round H3: the automatic pick applied on a game's first run (owner approval 2026-11-29).
        SetEnv("OKAY_QUALITY", nullptr);
        auto restart = [] {   // a new start of the game: the in-memory settings are rebuilt from the saved prefs
            DisplaySettings::ResetToDefaults();
            DisplaySettings::Restore();
        };
        // 1. First run, never chosen: the pick is applied and saved, marked as Auto.
        Prefs::Clear();
        restart();
        ResolvedProfile r = hwstartup::Begin({}, true, true);
        const int pick = (int)r.automatic.profile;
        CHECK(r.source == ProfileSource::Auto && (int)r.profile == pick);
        CHECK(DisplaySettings::QualityChosen() && DisplaySettings::QualityAuto() && DisplaySettings::Quality() == pick);
        CHECK(!DisplaySettings::QualityForThisRun() && DisplaySettings::AutoQualityEnabled());
        CHECK(Prefs::GetInt("video.quality", -1) == pick && Prefs::GetInt("video.quality.auto", 0) == 1);
        CHECK(DisplaySettings::Preset(pick).shadows == ShadowsEnabled());   // the preset is in force
        CHECK(hwstartup::ProfileText(r) == std::string(ProfileName(r.automatic.profile)) + " (auto)");
        // 2. The software renderer: Low for this run, the saved Auto level kept for the next run.
        RendererInfo soft; soft.backend = "Software"; soft.gpu = false;
        hwstartup::NoteRenderer(soft);
        CHECK(DisplaySettings::Quality() == 0 && DisplaySettings::QualityForThisRun() && !ShadowsEnabled());
        DisplaySettings::Save();
        CHECK(Prefs::GetInt("video.quality", -1) == pick && Prefs::GetInt("video.quality.auto", 0) == 1);
        // 3. The next start (a GPU renderer this time): still Auto, the same pick, nothing new to apply.
        restart();
        r = hwstartup::Begin({}, true, true);
        CHECK(r.source == ProfileSource::Auto && DisplaySettings::QualityAuto() && DisplaySettings::Quality() == pick);
        CHECK(!DisplaySettings::QualityForThisRun());
        // 4. A saved Auto level from another PC (or an older pick): picked again and saved.
        const int other = pick == 2 ? 0 : 2;
        Prefs::SetInt("video.quality", other);
        restart();
        CHECK(DisplaySettings::Quality() == other && DisplaySettings::QualityAuto());
        hwstartup::Begin({}, true, true);
        CHECK(DisplaySettings::Quality() == pick && DisplaySettings::QualityAuto() && Prefs::GetInt("video.quality", -1) == pick);
        // 5. The player's own choice wins, next start too.
        DisplaySettings::SetQuality(other);
        CHECK(!DisplaySettings::QualityAuto() && !Prefs::Has("video.quality.auto"));
        restart();
        r = hwstartup::Begin({}, true, true);
        CHECK(r.source == ProfileSource::Saved && (int)r.profile == other && DisplaySettings::Quality() == other && !DisplaySettings::QualityAuto());
        hwstartup::NoteRenderer(soft);                           // the software renderer does not override the player's choice
        CHECK(DisplaySettings::Quality() == other && !DisplaySettings::QualityForThisRun());
        // 6. Back to Auto (Settings): the pick again, marked as Auto.
        DisplaySettings::UseAutoQuality();
        CHECK(DisplaySettings::QualityAuto() && DisplaySettings::Quality() == DisplaySettings::DetectedQuality());
        CHECK(Prefs::GetInt("video.quality.auto", 0) == 1);
        // 7. OKAY_QUALITY wins over a first run and saves nothing.
        Prefs::Clear();
        restart();
        SetEnv("OKAY_QUALITY", "medium");
        r = hwstartup::Begin({}, true, true);
        CHECK(r.source == ProfileSource::Override && r.profile == Profile::Medium);
        CHECK(DisplaySettings::Quality() == 1 && DisplaySettings::QualityForThisRun() && !DisplaySettings::QualityChosen());
        DisplaySettings::Save();
        CHECK(!Prefs::Has("video.quality") && !Prefs::Has("video.quality.auto"));
        // ... and over a saved Auto level (which stays saved).
        DisplaySettings::ResetToDefaults();
        DisplaySettings::SetQualityAuto(other);
        restart();
        SetEnv("OKAY_QUALITY", "low");
        r = hwstartup::Begin({}, true, true);
        CHECK(r.source == ProfileSource::Override && DisplaySettings::Quality() == 0 && DisplaySettings::QualityForThisRun());
        CHECK(Prefs::GetInt("video.quality", -1) == other && Prefs::GetInt("video.quality.auto", 0) == 1);
        SetEnv("OKAY_QUALITY", nullptr);
        // 8. A settings file from before H3 (a level, no Auto mark) counts as the player's choice.
        Prefs::Clear();
        Prefs::SetInt("video.quality", 1);
        restart();
        r = hwstartup::Begin({}, true, true);
        CHECK(r.source == ProfileSource::Saved && DisplaySettings::Quality() == 1 && !DisplaySettings::QualityAuto());
        CHECK(!Prefs::Has("video.quality.auto"));
        // 9. The game turned the first-run pick off (Build Settings): nothing applied or saved, as before H3.
        Prefs::Clear();
        restart();
        r = hwstartup::Begin({}, true, false);
        CHECK(r.source == ProfileSource::Auto && !DisplaySettings::QualityChosen() && !DisplaySettings::AutoQualityEnabled());
        CHECK(!Prefs::Has("video.quality"));
        // The editor (no override, no pick) never applies anything either.
        r = hwstartup::Begin({}, false, true);
        CHECK(!DisplaySettings::QualityChosen() && !DisplaySettings::AutoQualityEnabled());
        // 10. The switch in game.okayconfig: on by default (no line written), "auto_quality=0" turns it off.
        buildpipe::ExtraConfig ec;
        CHECK(ec.autoQuality && buildpipe::WriteExtraConfig(ec).find("auto_quality") == std::string::npos);
        CHECK(buildpipe::ApplyExtraKey(ec, "auto_quality", "0") && !ec.autoQuality);
        CHECK(buildpipe::WriteExtraConfig(ec).find("auto_quality=0\n") != std::string::npos);
        CHECK(buildpipe::ApplyExtraKey(ec, "auto_quality", "1") && ec.autoQuality);
        DisplaySettings::ResetToDefaults();
        Prefs::Clear();
    }

    {   // Fake machine through the one interface (SetCurrent): what a system reads back.
        Snapshot fake = Machine(32 * GiB, 16, 0x10DE, 8 * GiB);
        CpuInfo c; DecodeCpuid(IntelDump(), c); fake.cpu.isa = c.isa;
        SetCurrent(fake);
        CHECK(Has(Isa::AVX2) && !Has(Isa::AVX512F) && Current().gpus.size() == 1);
        SetCurrent(Detect());
    }

    {   // Benchmark: what detection costs. Detect() runs once at start-up; DecodeCpuid is pure arithmetic.
        using clk = std::chrono::steady_clock;
        const int runs = 10;
        auto t0 = clk::now();
        for (int i = 0; i < runs; ++i) { Snapshot s = Detect(); (void)s; }
        const double fullMs = std::chrono::duration<double, std::milli>(clk::now() - t0).count() / runs;
        DetectOptions noGpu; noGpu.gpus = false;
        t0 = clk::now();
        for (int i = 0; i < runs; ++i) { Snapshot s = Detect(noGpu); (void)s; }
        const double cpuMs = std::chrono::duration<double, std::milli>(clk::now() - t0).count() / runs;
        const CpuidDump d = IntelDump();
        std::uint64_t sink = 0;
        t0 = clk::now();
        for (int i = 0; i < 100000; ++i) { CpuInfo c; DecodeCpuid(d, c); sink += c.isa; }
        const double decodeUs = std::chrono::duration<double, std::micro>(clk::now() - t0).count() / 100000.0;
        std::printf("  bench: Detect() %.3f ms, without GPUs %.3f ms, DecodeCpuid %.3f us (sink %llu)\n", fullMs, cpuMs, decodeUs,
                    (unsigned long long)(sink & 1));
        CHECK(fullMs < 2000.0);   // a loose guard: start-up must not stall (a real run is a few milliseconds)
    }

    TEST_MAIN_RESULT();
}
