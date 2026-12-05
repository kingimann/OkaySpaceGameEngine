#pragma once
// DEFLATE test streams built from RFC 1951 3.2.3, 3.2.4 and 3.2.6 (stored and fixed-Huffman blocks with literals and
// matches) and wrapped as zlib (RFC 1950) and gzip (RFC 1952): shared by tests/test_inflate_differential.cpp and the
// OkayScript port's comparison (tests/okayscript_compare/interop/inflate_compare.cpp). Header-only, needs only
// okay/Core/Inflate.hpp. Our own code.
#include "okay/Core/Inflate.hpp"

#include <cstdint>
#include <vector>

namespace inflate_streams {

using Bytes = std::vector<uint8_t>;
struct Rng { uint64_t s; uint64_t Next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; } size_t Below(size_t n) { return n ? size_t(Next() % n) : 0; } };

// ---- stream builders (from RFC 1951 3.2.3 / 3.2.4 / 3.2.6) --------------------------------------------------
struct BitWriter {
    Bytes out; uint32_t acc = 0; int n = 0;
    void Bits(uint32_t v, int c) { for (int i = 0; i < c; ++i) { acc |= ((v >> i) & 1u) << n; if (++n == 8) { out.push_back(uint8_t(acc)); acc = 0; n = 0; } } }
    void Code(uint32_t code, int len) { for (int i = len - 1; i >= 0; --i) Bits((code >> i) & 1u, 1); }
    void Align() { if (n) { out.push_back(uint8_t(acc)); acc = 0; n = 0; } }
};
inline void FixedLit(BitWriter& w, int sym) {
    if (sym < 144) w.Code(0x30 + sym, 8); else if (sym < 256) w.Code(0x190 + sym - 144, 9);
    else if (sym < 280) w.Code(sym - 256, 7); else w.Code(0xC0 + sym - 280, 8);
}
inline const int kLB[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
inline const int kLE[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
inline const int kDB[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
inline const int kDE[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
// Random but valid raw deflate: a mix of stored blocks and fixed-Huffman blocks with literals and matches. Returns the plain bytes too.
inline Bytes RandomRaw(Rng& r, Bytes& plain, int blocks) {
    BitWriter w; plain.clear();
    for (int b = 0; b < blocks; ++b) {
        const bool last = b == blocks - 1;
        if (r.Below(3) == 0) {
            w.Bits(last, 1); w.Bits(0, 2); w.Align();
            size_t n = r.Below(200);
            w.out.push_back(uint8_t(n)); w.out.push_back(uint8_t(n >> 8)); w.out.push_back(uint8_t(~n)); w.out.push_back(uint8_t((~n) >> 8));
            for (size_t i = 0; i < n; ++i) { uint8_t c = uint8_t(r.Next()); w.out.push_back(c); plain.push_back(c); }
        } else {
            w.Bits(last, 1); w.Bits(1, 2);
            size_t items = 1 + r.Below(120);
            for (size_t i = 0; i < items; ++i) {
                if (plain.size() >= 3 && r.Below(3) == 0) {
                    int li = int(r.Below(29)); size_t len = kLB[li] + (kLE[li] ? r.Below(size_t(1) << kLE[li]) : 0);
                    if (li == 28) len = 258;
                    int di; size_t back;
                    for (;;) { di = int(r.Below(30)); back = kDB[di] + (kDE[di] ? r.Below(size_t(1) << kDE[di]) : 0); if (back <= plain.size()) break; }
                    FixedLit(w, 257 + li); w.Bits(uint32_t(len - kLB[li]), kLE[li]);
                    w.Code(uint32_t(di), 5); w.Bits(uint32_t(back - kDB[di]), kDE[di]);
                    for (size_t k = 0; k < len; ++k) plain.push_back(plain[plain.size() - back]);
                } else { uint8_t c = uint8_t(r.Next()); FixedLit(w, c); plain.push_back(c); }
            }
            FixedLit(w, 256);
        }
    }
    w.Align();
    return w.out;
}
inline Bytes ZlibWrap(const Bytes& raw, const Bytes& plain) {
    Bytes z = {0x78, 0x9c};
    z.insert(z.end(), raw.begin(), raw.end());
    uint32_t a = okay::inflate::detail::Adler32(plain.data(), plain.size());
    for (int i = 3; i >= 0; --i) z.push_back(uint8_t(a >> (8 * i)));
    return z;
}
inline Bytes GzipWrap(const Bytes& raw, const Bytes& plain) {
    Bytes g = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3};
    g.insert(g.end(), raw.begin(), raw.end());
    uint32_t c = okay::inflate::detail::Crc32(plain.data(), plain.size()), sz = uint32_t(plain.size());
    for (int i = 0; i < 4; ++i) g.push_back(uint8_t(c >> (8 * i)));
    for (int i = 0; i < 4; ++i) g.push_back(uint8_t(sz >> (8 * i)));
    return g;
}


} // namespace inflate_streams
