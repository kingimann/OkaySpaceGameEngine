// Round 40: GNU inline assembly, the CPUID and XGETBV forms of Platform/Hardware.cpp (Intel SDM
// vol. 2A CPUID, vol. 2C XGETBV), compared with g++ on the same machine.
#include <cstdint>
#include <cstdio>
#include <cstring>

struct Regs {
    std::uint32_t a, b, c, d;
};
static void Cpuid(std::uint32_t leaf, std::uint32_t sub, Regs& r) {
    __asm__ __volatile__("cpuid" : "=a"(r.a), "=b"(r.b), "=c"(r.c), "=d"(r.d) : "0"(leaf), "2"(sub));
}
static std::uint64_t Xgetbv0() {
    std::uint32_t lo = 0, hi = 0;
    __asm__ __volatile__(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0));
    return ((std::uint64_t)hi << 32) | lo;
}

int main() {
    Regs r{};
    long keep = 12345;  // a value held across the instruction
    Cpuid(0, 0, r);
    char vendor[13];
    std::memcpy(vendor, &r.b, 4);
    std::memcpy(vendor + 4, &r.d, 4);
    std::memcpy(vendor + 8, &r.c, 4);
    vendor[12] = 0;
    std::printf("vendor %s max %s\n", vendor, r.a >= 1 ? "ok" : "none");
    Regs one{};
    Cpuid(1, 0, one);
    const bool osxsave = (one.c >> 27) & 1;
    std::printf("family %u sse2 %u osxsave %d\n", (one.a >> 8) & 0xF, (one.d >> 26) & 1, (int)osxsave);
    if (osxsave) std::printf("xcr0 x87+sse %d\n", (int)(Xgetbv0() & 3));
    std::printf("kept %ld\n", keep);
    return 0;
}
