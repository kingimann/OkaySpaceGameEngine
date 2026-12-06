// CPU levels and feature detection (ir/cpu_features.hpp, design note 75). Our own code: the CPUID leaves and bits from
// the Intel 64 and IA-32 Architectures Software Developer's Manual vol. 2A (CPUID: leaf 1 ECX, leaf 7 sub-leaf 0 EBX,
// leaf 0x80000001 ECX; XGETBV for the OS's saving of the YMM and ZMM state), the levels from the System V x86-64 psABI
// 3.1.1.
#include "ir/cpu_features.hpp"

#include <cstdint>
#if defined(__aarch64__) && defined(__linux__)
#include <sys/auxv.h>
#endif

namespace okaycodegen {

namespace {

CpuFeatures& current() {
    static CpuFeatures c = baselineCpu(false);
    return c;
}

void setLevel(CpuFeatures& c, int level) {
    if (level >= 2) c.sse3 = c.ssse3 = c.sse41 = c.sse42 = c.popcnt = true;
    if (level >= 3) c.avx = c.avx2 = c.bmi1 = c.bmi2 = c.fma = c.lzcnt = c.movbe = true;
    if (level >= 4) c.avx512 = true;
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
void cpuid(std::uint32_t leaf, std::uint32_t sub, std::uint32_t r[4]) {
    std::uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(leaf), "c"(sub));
    r[0] = a;
    r[1] = b;
    r[2] = c;
    r[3] = d;
}
std::uint64_t xgetbv0() {
    std::uint32_t lo, hi;
    __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    return (static_cast<std::uint64_t>(hi) << 32) | lo;
}
#define OKAY_HAVE_CPUID 1
#endif

}  // namespace

int CpuFeatures::level() const {
    if (arm64) return 1;
    if (!(sse3 && ssse3 && sse41 && sse42 && popcnt)) return 1;
    if (!(avx && avx2 && bmi1 && bmi2 && fma && lzcnt && movbe)) return 2;
    return avx512 ? 4 : 3;
}

std::string CpuFeatures::name() const {
    if (arm64) return dotprod ? "armv8.2-a" : lse ? "armv8.1-a" : "armv8-a";
    const int l = level();
    return l == 1 ? "x86-64" : "x86-64-v" + std::to_string(l);
}

CpuFeatures baselineCpu(bool arm64) {
    CpuFeatures c;
    c.arm64 = arm64;
    return c;
}

std::string cpuNames(bool arm64) {
    return arm64 ? "generic, native, armv8-a, armv8.1-a, armv8.2-a"
                 : "generic, native, x86-64, x86-64-v2, x86-64-v3, x86-64-v4";
}

bool parseCpu(const std::string& name, bool arm64, CpuFeatures& out, std::string& error) {
    out = baselineCpu(arm64);
    if (name == "generic") return true;
    if (name == "native") {
        const CpuFeatures host = hostCpu();
        if (host.arm64 == arm64) out = host;
        return true;
    }
    if (arm64) {
        if (name == "armv8-a") return true;
        if (name == "armv8.1-a" || name == "armv8.2-a") {
            out.lse = true;
            out.dotprod = name == "armv8.2-a";
            return true;
        }
    } else {
        if (name == "x86-64") return true;
        for (int l = 2; l <= 4; ++l)
            if (name == "x86-64-v" + std::to_string(l)) {
                setLevel(out, l);
                return true;
            }
    }
    error = "unknown CPU '" + name + "' for this target (" + cpuNames(arm64) + ")";
    return false;
}

CpuFeatures hostCpu() {
#if defined(OKAY_HAVE_CPUID)
    CpuFeatures c = baselineCpu(false);
    std::uint32_t r[4];
    cpuid(0, 0, r);
    const std::uint32_t maxLeaf = r[0];
    cpuid(1, 0, r);
    const std::uint32_t ecx1 = r[2];
    c.sse3 = (ecx1 >> 0) & 1;
    c.ssse3 = (ecx1 >> 9) & 1;
    c.fma = (ecx1 >> 12) & 1;
    c.sse41 = (ecx1 >> 19) & 1;
    c.sse42 = (ecx1 >> 20) & 1;
    c.movbe = (ecx1 >> 22) & 1;
    c.popcnt = (ecx1 >> 23) & 1;
    const bool osxsave = (ecx1 >> 27) & 1;
    const bool avxBit = (ecx1 >> 28) & 1;
    const std::uint64_t xcr0 = osxsave ? xgetbv0() : 0;
    const bool ymm = (xcr0 & 6) == 6;               // the OS saves XMM and YMM state
    const bool zmm = (xcr0 & 0xE6) == 0xE6;         // and the AVX-512 state
    c.avx = avxBit && ymm;
    if (!c.avx) c.fma = false;
    if (maxLeaf >= 7) {
        cpuid(7, 0, r);
        const std::uint32_t ebx7 = r[1];
        c.bmi1 = (ebx7 >> 3) & 1;
        c.avx2 = c.avx && ((ebx7 >> 5) & 1);
        c.bmi2 = (ebx7 >> 8) & 1;
        const std::uint32_t need512 = (1u << 16) | (1u << 17) | (1u << 28) | (1u << 30) | (1u << 31);
        c.avx512 = zmm && (ebx7 & need512) == need512;
    }
    cpuid(0x80000000u, 0, r);
    if (r[0] >= 0x80000001u) {
        cpuid(0x80000001u, 0, r);
        c.lzcnt = (r[2] >> 5) & 1;
    }
    return c;
#elif defined(__aarch64__) && defined(__linux__)
    // Linux's AT_HWCAP bits for AArch64 (the kernel's Documentation/arch/arm64/elf_hwcaps): ATOMICS (bit 8, FEAT_LSE)
    // and ASIMDDP (bit 20, FEAT_DotProd).
    CpuFeatures c = baselineCpu(true);
    const unsigned long hw = getauxval(AT_HWCAP);
    c.lse = (hw >> 8) & 1;
    c.dotprod = c.lse && ((hw >> 20) & 1);
    return c;
#elif defined(__aarch64__)
    return baselineCpu(true);
#else
    return baselineCpu(false);
#endif
}

void setTargetCpu(const CpuFeatures& cpu) { current() = cpu; }
const CpuFeatures& targetCpu() { return current(); }

}  // namespace okaycodegen
