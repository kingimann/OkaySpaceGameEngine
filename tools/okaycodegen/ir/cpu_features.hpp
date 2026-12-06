#pragma once
// The CPU a program is compiled for (design note 75): which instructions beyond each target's baseline OkayCodegen may
// use. The baseline runs everywhere: SSE2 on x86-64 (every x86-64 CPU has it) and Advanced SIMD (NEON) on AArch64
// (every ARMv8-A CPU that runs Linux or Windows has it). `--cpu` names a level:
//   x86-64:  generic (= x86-64, the default), x86-64-v2, x86-64-v3, x86-64-v4 (the microarchitecture levels of the
//            System V x86-64 psABI, section 3.1.1), or native (what the compiling machine has, read with CPUID);
//   AArch64: generic (= armv8-a, the default), armv8.1-a (LSE atomics), armv8.2-a, or native (AT_HWCAP on AArch64
//            Linux; the same as generic when compiling on another architecture).
// A program built for a level above the baseline runs only on CPUs that have it. Feature bits from the Intel SDM
// vol. 2A (CPUID leaves 1, 7 and 0x80000001, XGETBV) and the psABI's level table. Our own code.
#include <string>

namespace okaycodegen {

struct CpuFeatures {
    bool arm64 = false;
    // x86-64
    bool sse3 = false, ssse3 = false, sse41 = false, sse42 = false, popcnt = false;  // x86-64-v2
    bool avx = false, avx2 = false, bmi1 = false, bmi2 = false, fma = false, lzcnt = false, movbe = false;  // v3
    bool avx512 = false;  // v4 (F, BW, CD, DQ, VL)
    // AArch64 (Arm ARM: FEAT_LSE in 8.1, FEAT_DotProd in 8.2)
    bool lse = false, dotprod = false;
    // The loop vectorizer may run (--no-vectorize turns it off: the same results, scalar loops; for comparing).
    bool vectorize = true;

    // The x86-64 psABI level these features make up (1 to 4); on AArch64 1.
    int level() const;
    std::string name() const;
};

// The baseline of a target: what the default output may use.
CpuFeatures baselineCpu(bool arm64);
// A level by name for a target ("generic", "native", "x86-64", "x86-64-v2", "x86-64-v3", "x86-64-v4", "armv8-a",
// "armv8.1-a", "armv8.2-a"); false, with a message, for a name that is not one.
bool parseCpu(const std::string& name, bool arm64, CpuFeatures& out, std::string& error);
// The features of the machine running the compiler (x86-64: CPUID and XGETBV; elsewhere the baseline).
CpuFeatures hostCpu();
// Every name parseCpu takes for a target, for messages.
std::string cpuNames(bool arm64);

// The CPU the module being compiled is for. The front end sets it before optimizing (opt/vectorize.cpp weighs what a
// vector loop costs on it) and it stays set while the target's selection runs (x64/vector.cpp uses SSE4.1 and SSE4.2
// instructions when they are there). The default is the x86-64 baseline.
void setTargetCpu(const CpuFeatures& cpu);
const CpuFeatures& targetCpu();

}  // namespace okaycodegen
