// okay::hw, the pure part: cpuid decoding, names, the profile pick and the report text. No OS calls here, so the
// tests feed it fixed register values and fake machines (tests/test_hardware.cpp).
//
// The cpuid bit positions are from the Intel 64 and IA-32 Architectures Software Developer's Manual, vol. 2A, the
// CPUID instruction (leaves 0, 1, 7 sub-leaves 0 and 1, 8000_0000h..8000_0004h) and XGETBV (XCR0 state bits), and the
// AMD64 Architecture Programmer's Manual vol. 3, appendix E (function 8000_0001h: LZCNT/ABM, SSE4A, XOP, FMA4, LM).
// The profile rules are our own (docs/engine/hardware_detection.md).
#include "okay/Platform/Hardware.hpp"
#include "okay/Core/StringUtil.hpp"   // okay::str::Trim, LowerAscii
#include <cstdio>
#include <cstring>

namespace okay::hw {

namespace {
constexpr std::uint64_t kGiB = 1024ull * 1024ull * 1024ull;
constexpr std::uint64_t kMiB = 1024ull * 1024ull;

inline bool Bit(std::uint32_t v, int b) { return (v >> b) & 1u; }

const char* const kIsaNames[(int)Isa::Count] = {
    "MMX", "SSE", "SSE2", "SSE3", "SSSE3", "SSE4.1", "SSE4.2", "SSE4a", "POPCNT", "LZCNT", "PCLMULQDQ", "AES", "SHA",
    "CMPXCHG16B", "MOVBE", "F16C", "FMA3", "FMA4", "XOP", "AVX", "AVX2", "BMI1", "BMI2", "ADX", "RDRAND", "RDSEED",
    "AVX-512F", "AVX-512DQ", "AVX-512CD", "AVX-512BW", "AVX-512VL", "AVX-512IFMA", "AVX-512VBMI", "AVX-512VBMI2",
    "AVX-512VNNI", "AVX-512BITALG", "AVX-512VPOPCNTDQ", "AVX-512BF16", "AVX-512FP16", "AVX-VNNI", "GFNI", "VAES",
    "VPCLMULQDQ", "x86-64"};

void AppendRegChars(std::string& s, std::uint32_t r) {
    for (int i = 0; i < 4; ++i) s.push_back((char)((r >> (8 * i)) & 0xFFu));   // little-endian: the low byte first
}

// cpuid text pads with NUL bytes and runs of spaces (the brand string, in the middle on some CPUs): NULs become spaces,
// runs become one space, then the ends are trimmed with okay::str::Trim.
std::string RegisterText(const std::string& raw) {
    std::string out;
    bool space = false;
    for (char c : raw) {
        if (c == '\0' || c == '\t') c = ' ';
        if (c == ' ') { if (!space) out.push_back(' '); space = true; }
        else { out.push_back(c); space = false; }
    }
    return str::Trim(out);
}
} // namespace

const char* IsaName(Isa i) {
    const int k = (int)i;
    return k >= 0 && k < (int)Isa::Count ? kIsaNames[k] : "?";
}

void DecodeCpuid(const CpuidDump& d, CpuInfo& out) {
    if (!d.valid) return;
    out.vendor.clear();
    AppendRegChars(out.vendor, d.leaf0.b);   // the vendor string is EBX, EDX, ECX in that order
    AppendRegChars(out.vendor, d.leaf0.d);
    AppendRegChars(out.vendor, d.leaf0.c);
    out.vendor = RegisterText(out.vendor);
    const std::uint32_t maxBasic = d.leaf0.a;

    std::uint64_t isa = 0;
    auto set = [&isa](Isa i, bool on) { if (on) isa |= 1ull << (int)i; };
    bool avxOs = false, avx512Os = false;
    if (maxBasic >= 1) {
        const std::uint32_t a = d.leaf1.a, c = d.leaf1.c, dx = d.leaf1.d;
        const int baseFamily = (int)((a >> 8) & 0xFu), extFamily = (int)((a >> 20) & 0xFFu);
        const int baseModel = (int)((a >> 4) & 0xFu), extModel = (int)((a >> 16) & 0xFu);
        out.family = baseFamily == 0xF ? baseFamily + extFamily : baseFamily;
        out.model = (baseFamily == 0x6 || baseFamily == 0xF) ? (extModel << 4) + baseModel : baseModel;
        out.stepping = (int)(a & 0xFu);
        out.hypervisor = Bit(c, 31);
        // XCR0: bit 1 SSE (XMM) and bit 2 AVX (YMM) state; bits 5..7 the AVX-512 opmask, ZMM_Hi256 and Hi16_ZMM state.
        const bool osxsave = Bit(c, 27);
        avxOs = osxsave && (d.xcr0 & 0x6u) == 0x6u;
        avx512Os = avxOs && (d.xcr0 & 0xE0u) == 0xE0u;
        set(Isa::MMX, Bit(dx, 23)); set(Isa::SSE, Bit(dx, 25)); set(Isa::SSE2, Bit(dx, 26));
        set(Isa::SSE3, Bit(c, 0)); set(Isa::PCLMULQDQ, Bit(c, 1)); set(Isa::SSSE3, Bit(c, 9));
        set(Isa::FMA, Bit(c, 12) && avxOs); set(Isa::CX16, Bit(c, 13)); set(Isa::SSE41, Bit(c, 19));
        set(Isa::SSE42, Bit(c, 20)); set(Isa::MOVBE, Bit(c, 22)); set(Isa::POPCNT, Bit(c, 23));
        set(Isa::AES, Bit(c, 25)); set(Isa::AVX, Bit(c, 28) && avxOs); set(Isa::F16C, Bit(c, 29) && avxOs);
        set(Isa::RDRAND, Bit(c, 30));
        out.avxOsDisabled = Bit(c, 28) && !avxOs;
    }
    if (maxBasic >= 7) {
        const std::uint32_t b = d.leaf7.b, c = d.leaf7.c, dx = d.leaf7.d;
        set(Isa::BMI1, Bit(b, 3)); set(Isa::AVX2, Bit(b, 5) && avxOs); set(Isa::BMI2, Bit(b, 8));
        set(Isa::AVX512F, Bit(b, 16) && avx512Os); set(Isa::AVX512DQ, Bit(b, 17) && avx512Os);
        set(Isa::RDSEED, Bit(b, 18)); set(Isa::ADX, Bit(b, 19)); set(Isa::AVX512IFMA, Bit(b, 21) && avx512Os);
        set(Isa::AVX512CD, Bit(b, 28) && avx512Os); set(Isa::SHA, Bit(b, 29));
        set(Isa::AVX512BW, Bit(b, 30) && avx512Os); set(Isa::AVX512VL, Bit(b, 31) && avx512Os);
        set(Isa::AVX512VBMI, Bit(c, 1) && avx512Os); set(Isa::AVX512VBMI2, Bit(c, 6) && avx512Os);
        set(Isa::GFNI, Bit(c, 8)); set(Isa::VAES, Bit(c, 9) && avxOs); set(Isa::VPCLMULQDQ, Bit(c, 10) && avxOs);
        set(Isa::AVX512VNNI, Bit(c, 11) && avx512Os); set(Isa::AVX512BITALG, Bit(c, 12) && avx512Os);
        set(Isa::AVX512VPOPCNTDQ, Bit(c, 14) && avx512Os);
        out.hybrid = Bit(dx, 15);
        set(Isa::AVX512FP16, Bit(dx, 23) && avx512Os);
        if (d.leaf7.a >= 1) {   // leaf 7 sub-leaf 0 EAX = the highest sub-leaf
            set(Isa::AVXVNNI, Bit(d.leaf7s1.a, 4) && avxOs);
            set(Isa::AVX512BF16, Bit(d.leaf7s1.a, 5) && avx512Os);
        }
    }
    const std::uint32_t maxExt = d.ext0.a;
    if (maxExt >= 0x80000001u) {
        const std::uint32_t c = d.ext1.c, dx = d.ext1.d;
        set(Isa::LZCNT, Bit(c, 5)); set(Isa::SSE4A, Bit(c, 6)); set(Isa::XOP, Bit(c, 11) && avxOs);
        set(Isa::FMA4, Bit(c, 16) && avxOs); set(Isa::X86_64, Bit(dx, 29));
    }
    if (maxExt >= 0x80000004u) {
        std::string b;
        for (const CpuidRegs& r : d.brand) { AppendRegChars(b, r.a); AppendRegChars(b, r.b); AppendRegChars(b, r.c); AppendRegChars(b, r.d); }
        out.brand = RegisterText(b);
    }
    out.isa = isa;
}

std::string IsaList(const CpuInfo& c) {
    std::string s;
    for (int i = 0; i < (int)Isa::Count; ++i) {
        if (!c.Has((Isa)i)) continue;
        if (!s.empty()) s.push_back(' ');
        s += kIsaNames[i];
    }
    return s;
}

const char* DriveKindName(DriveKind k) {
    switch (k) {
        case DriveKind::Hdd: return "HDD";
        case DriveKind::Ssd: return "SSD";
        case DriveKind::Nvme: return "NVMe SSD";
        case DriveKind::Usb: return "USB";
        case DriveKind::Network: return "network";
        case DriveKind::Ram: return "RAM disk";
        case DriveKind::Unknown: break;
    }
    return "unknown";
}

DriveKind DriveKindFromSysfs(const std::string& blockName, int rotational, int removable) {
    if (blockName.rfind("nvme", 0) == 0) return DriveKind::Nvme;
    if (blockName.rfind("zram", 0) == 0 || blockName.rfind("ram", 0) == 0) return DriveKind::Ram;
    if (blockName.rfind("nbd", 0) == 0) return DriveKind::Network;
    if (removable == 1) return DriveKind::Usb;
    if (rotational == 1) return DriveKind::Hdd;
    if (rotational == 0) return DriveKind::Ssd;
    return DriveKind::Unknown;
}

std::string FeatureLevelName(int code) {
    if (code <= 0) return "";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d_%d", (code >> 12) & 0xF, (code >> 8) & 0xF);   // D3D_FEATURE_LEVEL_x_y = 0xx y00
    return buf;
}

const char* GpuVendorName(std::uint32_t id) {
    switch (id) {   // PCI-SIG vendor ids
        case 0x10DE: return "NVIDIA";
        case 0x1002: case 0x1022: return "AMD";
        case 0x8086: return "Intel";
        case 0x1414: return "Microsoft";
        case 0x5143: return "Qualcomm";
        case 0x13B5: return "Arm";
        case 0x106B: return "Apple";
        case 0x15AD: return "VMware";
        case 0x1AF4: return "Red Hat (virtio)";
        case 0x80EE: return "VirtualBox";
        case 0x1234: return "QEMU";
        default: return "";
    }
}

const GpuInfo* Snapshot::BestGpu() const {
    const GpuInfo* best = nullptr;
    for (const GpuInfo& g : gpus) {
        if (g.software) continue;
        if (!best || g.dedicatedVideoBytes > best->dedicatedVideoBytes) best = &g;
    }
    return best;
}

std::string FormatBytes(std::uint64_t bytes) {
    char buf[32];
    if (bytes >= kGiB) std::snprintf(buf, sizeof(buf), "%.1f GB", (double)bytes / (double)kGiB);
    else if (bytes >= kMiB) std::snprintf(buf, sizeof(buf), "%llu MB", (unsigned long long)(bytes / kMiB));
    else std::snprintf(buf, sizeof(buf), "%llu KB", (unsigned long long)(bytes / 1024ull));
    return buf;
}

// ---- Profile --------------------------------------------------------------------------------------------------
const char* ProfileName(Profile p) {
    switch (p) {
        case Profile::Low: return "Low";
        case Profile::Medium: return "Medium";
        case Profile::High: return "High";
    }
    return "Medium";
}

bool ParseProfile(const std::string& text, Profile& out) {
    const std::string t = str::LowerAscii(str::Trim(text));
    if (t == "low" || t == "0") { out = Profile::Low; return true; }
    if (t == "medium" || t == "mid" || t == "1") { out = Profile::Medium; return true; }
    if (t == "high" || t == "2") { out = Profile::High; return true; }
    return false;
}

const char* ProfileSourceName(ProfileSource s) {
    switch (s) {
        case ProfileSource::Auto: return "auto";
        case ProfileSource::Saved: return "saved";
        case ProfileSource::Override: return "OKAY_QUALITY";
    }
    return "auto";
}

// The thresholds allow for memory the firmware keeps: a "16 GB" PC reports about 15.8 GB, an "8 GB" one about 7.8.
// ---- Phones and tablets ---------------------------------------------------------------------------------------
const char* FormFactorName(FormFactor f) {
    switch (f) {
        case FormFactor::Desktop: return "desktop";
        case FormFactor::Phone: return "phone";
        case FormFactor::Tablet: return "tablet";
        case FormFactor::Console: return "console";
        case FormFactor::Web: return "web";
    }
    return "desktop";
}
const char* GpuClassName(GpuClass c) {
    switch (c) {
        case GpuClass::Low: return "low";
        case GpuClass::Mid: return "mid";
        case GpuClass::High: return "high";
        default: return "unknown";
    }
}
const char* ThermalStateName(ThermalState t) {
    switch (t) {
        case ThermalState::Fair: return "fair";
        case ThermalState::Serious: return "serious";
        case ThermalState::Critical: return "critical";
        default: return "nominal";
    }
}

namespace {
// The first run of digits after `at` in `s` (-1 when none follows within a few characters).
int NumberAfter(const std::string& s, std::size_t at) {
    std::size_t i = at;
    while (i < s.size() && i < at + 8 && !(s[i] >= '0' && s[i] <= '9')) ++i;
    if (i >= s.size() || !(s[i] >= '0' && s[i] <= '9')) return -1;
    int n = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9' && n < 100000) n = n * 10 + (s[i++] - '0');
    return n;
}
} // namespace

GpuClass GpuClassFromName(const std::string& name) {
    const std::string n = str::LowerAscii(name);
    if (n.find("apple") != std::string::npos || n.find("immortalis") != std::string::npos || n.find("xclipse") != std::string::npos)
        return GpuClass::High;
    std::size_t at = n.find("adreno");
    if (at != std::string::npos) {
        const int v = NumberAfter(n, at + 6);
        if (v < 0) return GpuClass::Unknown;
        if (v >= 640) return GpuClass::High;
        if (v >= 600) return GpuClass::Mid;
        return GpuClass::Low;
    }
    at = n.find("mali-g");
    if (at == std::string::npos) at = n.find("mali g");
    if (at != std::string::npos) {
        const int v = NumberAfter(n, at + 6);
        if (v < 0) return GpuClass::Low;
        const int lead = v >= 100 ? v / 100 : v / 10;   // G710 -> 7, G78 -> 7, G57 -> 5
        if (lead >= 7) return GpuClass::High;
        if (lead >= 5) return GpuClass::Mid;
        return GpuClass::Low;
    }
    if (n.find("mali") != std::string::npos || n.find("powervr") != std::string::npos) return GpuClass::Low;
    return GpuClass::Unknown;
}

ProfilePick PickMobileProfile(const Snapshot& s) {
    ProfilePick p;
    const std::uint64_t ram = s.memory.totalBytes;
    const int cores = s.cpu.logicalThreads;
    char facts[200];
    std::snprintf(facts, sizeof(facts), "%s %s, %s RAM, %d cores, %s GPU class", FormFactorName(s.device.form),
                  s.device.model.empty() ? "(model unknown)" : s.device.model.c_str(), ram ? FormatBytes(ram).c_str() : "unknown",
                  cores, GpuClassName(s.device.gpuClass));
    if (!s.renderer.backend.empty() && !s.renderer.gpu) { p.profile = Profile::Low; p.reason = std::string("the software renderer draws; ") + facts; return p; }
    // A "3 GB" phone reports about 2.8 GB to apps, a "6 GB" one about 5.6 GB.
    if (ram && ram < (std::uint64_t)(2.75 * (double)kGiB)) { p.profile = Profile::Low; p.reason = std::string("under 3 GB of memory; ") + facts; return p; }
    if (cores > 0 && cores < 4) { p.profile = Profile::Low; p.reason = std::string("fewer than 4 CPU cores; ") + facts; return p; }
    if (s.device.gpuClass == GpuClass::Low) { p.profile = Profile::Low; p.reason = std::string("an entry-level GPU; ") + facts; return p; }
    if (s.device.gpuClass == GpuClass::High && ram >= (std::uint64_t)(5.5 * (double)kGiB) && cores >= 6) {
        p.profile = Profile::High; p.reason = std::string("a fast GPU, 6 GB or more and 6 or more cores; ") + facts; return p;
    }
    p.profile = Profile::Medium;
    p.reason = std::string(s.device.gpuClass == GpuClass::Unknown ? "GPU class unknown" :
                           s.device.gpuClass == GpuClass::Mid ? "a mid-range GPU" : "a fast GPU but under 6 GB or 6 cores") + "; " + facts;
    return p;
}

ProfilePick PickProfile(const Snapshot& s) {
    if (IsMobile(s.device.form)) return PickMobileProfile(s);
    ProfilePick p;
    const std::uint64_t ram = s.memory.totalBytes;
    const int threads = s.cpu.logicalThreads;
    char facts[160];
    std::snprintf(facts, sizeof(facts), "%s RAM, %d threads", ram ? FormatBytes(ram).c_str() : "unknown", threads);

    if (!s.renderer.backend.empty() && !s.renderer.gpu) {
        p.profile = Profile::Low; p.reason = std::string("the software renderer draws (no GPU renderer started); ") + facts;
        return p;
    }
    bool anyGpu = false, allSoftware = true;
    for (const GpuInfo& g : s.gpus) { anyGpu = true; if (!g.software) allSoftware = false; }
    if (anyGpu && allSoftware) {
        p.profile = Profile::Low; p.reason = std::string("only a software graphics adapter was found; ") + facts;
        return p;
    }
    if (ram && ram < (std::uint64_t)(5.5 * (double)kGiB)) {
        p.profile = Profile::Low; p.reason = std::string("under 6 GB of memory; ") + facts;
        return p;
    }
    if (threads > 0 && threads < 4) {
        p.profile = Profile::Low; p.reason = std::string("fewer than 4 CPU threads; ") + facts;
        return p;
    }
    const GpuInfo* g = s.BestGpu();
    const std::uint64_t vram = g ? g->dedicatedVideoBytes : 0;
    if (!g || vram == 0) {
        p.profile = Profile::Medium;
        p.reason = std::string(g ? "graphics memory unknown" : "no graphics adapter listed") + "; " + facts;
        return p;
    }
    const std::string gpuFact = std::string(g->vendor.empty() ? "GPU" : g->vendor) + " with " + FormatBytes(vram);
    if (vram < kGiB) {   // an integrated GPU: DXGI reports a small carve-out (128-512 MB)
        if (ram && ram < (std::uint64_t)(7.5 * (double)kGiB)) {
            p.profile = Profile::Low; p.reason = "integrated graphics (" + gpuFact + ") and under 8 GB of memory; " + facts;
        } else {
            p.profile = Profile::Medium; p.reason = "integrated graphics (" + gpuFact + "); " + facts;
        }
        return p;
    }
    const bool strongGpu = vram >= (std::uint64_t)(3.5 * (double)kGiB);
    const bool enoughRam = ram >= (std::uint64_t)(11.5 * (double)kGiB);
    const bool enoughThreads = threads >= 6;
    const bool levelOk = g->d3d11FeatureLevel == 0 || g->d3d11FeatureLevel >= 0xb000;
    if (strongGpu && enoughRam && enoughThreads && levelOk) {
        p.profile = Profile::High; p.reason = "dedicated graphics (" + gpuFact + "); " + facts;
        return p;
    }
    p.profile = Profile::Medium;
    std::string why;
    if (!strongGpu) why = "graphics memory under 4 GB";
    else if (!enoughRam) why = "under 12 GB of memory";
    else if (!enoughThreads) why = "fewer than 6 CPU threads";
    else why = "Direct3D feature level below 11_0";
    p.reason = why + " (" + gpuFact + "); " + facts;
    return p;
}

ResolvedProfile ResolveProfile(const Snapshot& s, int savedLevel, const char* envOverride) {
    ResolvedProfile r;
    r.automatic = PickProfile(s);
    r.profile = r.automatic.profile;
    r.source = ProfileSource::Auto;
    if (envOverride && *envOverride) {
        Profile p;
        if (ParseProfile(envOverride, p)) { r.profile = p; r.source = ProfileSource::Override; return r; }
        if (str::LowerAscii(str::Trim(envOverride)) == "auto") { r.source = ProfileSource::Override; return r; }   // force the automatic pick
    }
    if (savedLevel >= 0 && savedLevel <= 2) { r.profile = (Profile)savedLevel; r.source = ProfileSource::Saved; }
    return r;
}

// ---- Text -----------------------------------------------------------------------------------------------------
namespace {
std::string CpuShort(const CpuInfo& c) {
    std::string s = c.brand.empty() ? (c.vendor.empty() ? std::string("unknown CPU") : c.vendor) : c.brand;
    char buf[96];
    std::snprintf(buf, sizeof(buf), " (%d cores / %d threads, %s", c.physicalCores, c.logicalThreads, c.arch.empty() ? "?" : c.arch.c_str());
    s += buf;
    const Isa top[] = {Isa::AVX512F, Isa::AVX2, Isa::AVX, Isa::SSE42, Isa::SSE2};
    for (Isa i : top) if (c.Has(i)) { s += ", "; s += IsaName(i); break; }
    s += ")";
    return s;
}
std::string GpuShort(const GpuInfo& g) {
    std::string s = g.name;
    std::string extra;
    if (g.dedicatedVideoBytes) extra = FormatBytes(g.dedicatedVideoBytes);
    if (g.d3d11FeatureLevel) { if (!extra.empty()) extra += ", "; extra += "D3D " + FeatureLevelName(g.d3d11FeatureLevel); }
    if (g.software) { if (!extra.empty()) extra += ", "; extra += "software"; }
    if (!extra.empty()) s += " (" + extra + ")";
    return s;
}
std::string OsShort(const OsInfo& o) {
    std::string s = o.name.empty() ? o.family : o.name;
    if (!o.version.empty()) s += " (" + o.version + ")";
    if (o.wine) s += " under Wine";
    return s;
}
} // namespace

std::string SummaryLine(const Snapshot& s) {
    std::string out = "CPU " + CpuShort(s.cpu);
    out += ", " + (s.memory.totalBytes ? FormatBytes(s.memory.totalBytes) : std::string("unknown")) + " RAM";
    out += ", " + OsShort(s.os);
    if (const GpuInfo* g = s.BestGpu()) out += ", GPU " + GpuShort(*g);
    else if (!s.gpus.empty()) out += ", GPU " + GpuShort(s.gpus.front());
    else if (s.gpusDetected) out += ", GPU none listed";
    if (!s.renderer.backend.empty()) out += ", renderer " + s.renderer.backend;
    return out;
}

std::string Report(const Snapshot& s) {
    std::string r;
    char buf[256];
    auto line = [&r](const std::string& k, const std::string& v) { r += k; r += ": "; r += v; r += "\n"; };
    const CpuInfo& c = s.cpu;
    r += "Processor\n";
    line("  Name", c.brand.empty() ? "unknown" : c.brand);
    line("  Vendor", c.vendor.empty() ? "unknown" : c.vendor);
    std::snprintf(buf, sizeof(buf), "%s program on %s", c.arch.c_str(), c.nativeArch.empty() ? c.arch.c_str() : c.nativeArch.c_str());
    line("  Architecture", buf);
    std::snprintf(buf, sizeof(buf), "family %d, model %d, stepping %d", c.family, c.model, c.stepping);
    line("  Version", buf);
    std::snprintf(buf, sizeof(buf), "%d physical, %d logical%s", c.physicalCores, c.logicalThreads, c.hybrid ? " (performance + efficiency cores)" : "");
    line("  Cores", buf);
    line("  Instruction sets", IsaList(c).empty() ? "not detected (not an x86 CPU)" : IsaList(c));
    if (c.avxOsDisabled) line("  Note", "the CPU has AVX but the OS has not enabled it");
    if (c.hypervisor) line("  Note", "running inside a virtual machine");
    r += "Memory\n";
    line("  Total", s.memory.totalBytes ? FormatBytes(s.memory.totalBytes) : "unknown");
    line("  Available", s.memory.availableBytes ? FormatBytes(s.memory.availableBytes) : "unknown");
    r += "Operating system\n";
    line("  Name", s.os.name.empty() ? s.os.family : s.os.name);
    line("  Version", s.os.version.empty() ? "unknown" : s.os.version);
    line("  64-bit", s.os.is64Bit ? "yes" : "no");
    if (s.os.wine) line("  Wine", "yes");
    line("  Run-time code (JIT)", s.os.canGenerateCode ? "allowed" : "not allowed");
    line("  Restrictions", s.os.restrictions.empty() ? "none found" : s.os.restrictions);
    if (s.device.form != FormFactor::Desktop) {   // a phone, tablet, console or the web (filled by the platform probe)
        r += "Device\n";
        line("  Kind", FormFactorName(s.device.form));
        const std::string who = s.device.manufacturer + (s.device.manufacturer.empty() || s.device.model.empty() ? "" : " ") + s.device.model;
        line("  Model", who.empty() ? "unknown" : who);
        if (s.device.screenW > 0) {
            std::snprintf(buf, sizeof(buf), "%d x %d pixels, %.0f ppi%s", s.device.screenW, s.device.screenH, (double)s.device.screenDpi, s.device.notch ? ", camera cut-out" : "");
            line("  Screen", buf);
        }
        line("  GPU class", GpuClassName(s.device.gpuClass));
        line("  Thermal state", ThermalStateName(s.power.thermal));
        line("  Low power mode", s.power.lowPowerMode ? "on" : "off");
    }
    if (!s.storage.empty()) {
        r += "Storage\n";
        for (const StorageInfo& st : s.storage) {
            if (!st.ok) { line("  " + st.label, st.path + " (could not be read)"); continue; }
            std::snprintf(buf, sizeof(buf), "%s free of %s, %s", FormatBytes(st.freeBytes).c_str(), FormatBytes(st.totalBytes).c_str(), DriveKindName(st.kind));
            line("  " + st.label, std::string(buf) + "  [" + st.path + "]");
        }
    }
    r += "Graphics\n";
    if (!s.gpusDetected) line("  Adapters", "not detected");
    else if (s.gpus.empty()) line("  Adapters", "none listed");
    for (std::size_t i = 0; i < s.gpus.size(); ++i) {
        const GpuInfo& g = s.gpus[i];
        std::snprintf(buf, sizeof(buf), "  Adapter %d", (int)i + 1);
        std::string v = g.name;
        if (!g.vendor.empty()) v += " [" + g.vendor + "]";
        char ids[64]; std::snprintf(ids, sizeof(ids), " PCI %04x:%04x", g.vendorId, g.deviceId);
        v += ids;
        v += ", video memory " + (g.dedicatedVideoBytes ? FormatBytes(g.dedicatedVideoBytes) : std::string("unknown"));
        if (g.sharedSystemBytes) v += ", shared " + FormatBytes(g.sharedSystemBytes);
        if (g.d3d11FeatureLevel) v += ", D3D11 feature level " + FeatureLevelName(g.d3d11FeatureLevel);
        if (g.d3d12) v += ", D3D12";
        if (g.software) v += ", software adapter";
        if (!g.source.empty()) v += " (" + g.source + ")";
        line(buf, v);
    }
    std::string apis;
    auto api = [&apis](bool on, const std::string& n) { if (!on) return; if (!apis.empty()) apis += ", "; apis += n; };
    api(s.apis.d3d11, "Direct3D 11" + (s.apis.d3d11FeatureLevel ? " (" + FeatureLevelName(s.apis.d3d11FeatureLevel) + ")" : std::string()));
    api(s.apis.d3d12, "Direct3D 12");
    api(s.apis.openglLibrary, "OpenGL library");
    api(s.apis.vulkanLoader, "Vulkan loader (no Vulkan renderer yet)");
    line("  APIs", apis.empty() ? (s.gpusDetected ? "none found" : "not detected") : apis);
    if (s.renderer.backend.empty()) line("  Renderer in use", "not started yet");
    else {
        std::string v = s.renderer.backend;
        if (!s.renderer.device.empty()) v += " - " + s.renderer.device;
        if (!s.renderer.version.empty()) v += " - " + s.renderer.version;
        line("  Renderer in use", v);
        if (s.renderer.maxTextureSize) {
            std::snprintf(buf, sizeof(buf), "max texture %d, float targets %s, depth textures %s", s.renderer.maxTextureSize,
                          s.renderer.floatRenderTargets ? "yes" : "no", s.renderer.depthTextures ? "yes" : "no");
            line("  Renderer limits", buf);
        }
    }
    const ProfilePick p = PickProfile(s);
    r += "Performance profile\n";
    line("  Automatic pick", std::string(ProfileName(p.profile)) + " (" + p.reason + ")");
    return r;
}

} // namespace okay::hw
