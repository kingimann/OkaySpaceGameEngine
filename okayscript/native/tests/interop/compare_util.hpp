#pragma once
// Shared by the comparative-port tests here (noise_compare.cpp, vec3_compare.cpp; design note sections 21 and 29):
// a float's bits, and the bit-for-bit check that prints the first 10 differences. Our own code.
#include <cstdint>
#include <cstdio>
#include <cstring>

inline uint32_t Bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
// a and b (C++ and OkayScript) are the same bits; else the first 10 differences are printed.
inline bool SameBits(float a, float b, const char* name, int i) {
    if (Bits(a) == Bits(b)) return true;
    static int shown = 0;
    if (shown++ < 10) std::printf("  %s #%d: C++ %.9g (%08x), OkayScript %.9g (%08x)\n", name, i, a, Bits(a), b, Bits(b));
    return false;
}
