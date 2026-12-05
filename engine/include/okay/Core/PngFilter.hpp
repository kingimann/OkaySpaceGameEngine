#pragma once
// okay::png: PNG row filtering (PNG specification, ISO/IEC 15948, section 9), the one home of both directions: the
// writer's filter choice (FilterRows, used by okay::ImageWrite::EncodePNG) and the reader's unfiltering (UnfilterRow,
// used by the PNG decoder in engine/src/Core/ImageDecode.cpp), with one Paeth predictor. Each dispatches to its
// OkayScript version (okayscript/engine/core/png_filter.okay) in an engine built with it (OKAY_OKAYSCRIPT_PNG_FILTER),
// otherwise to the C++ here (FilterRowsCpp, UnfilterRowCpp, kept as the fallback and as the reference of the
// comparison tests). Written from the PNG specification. Our own code.
#include "okay/Core/ImageWrite.hpp"   // OKAY_OKAYSCRIPT_CALL

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(OKAY_OKAYSCRIPT_PNG_FILTER)
extern "C" OKAY_OKAYSCRIPT_CALL void okay_png_filter(const std::uint8_t* pixels, std::uint64_t stride, std::uint64_t h,
                                                     std::uint64_t bpp, std::uint8_t* raw);
extern "C" OKAY_OKAYSCRIPT_CALL bool okay_png_unfilter(int ft, std::uint8_t* cur, const std::uint8_t* prev,
                                                       std::uint64_t stride, std::uint64_t bpp);
#endif

namespace okay::png {

/// The Paeth predictor (section 9.4): of left a, up b and up-left c, the one nearest a + b - c; a first, then b.
inline int Paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

/// The C++ FilterRows (see below).
inline void FilterRowsCpp(const std::uint8_t* pixels, std::size_t stride, std::size_t h, std::size_t bpp, std::uint8_t* raw) {
    // Filter each row with whichever of the five PNG filters gives the smallest sum of
    // absolute (signed) residuals, the usual heuristic.
    std::vector<std::uint8_t> cand[5];
    for (auto& c : cand) c.resize(stride);
    const std::vector<std::uint8_t> zeroRow(stride, 0);
    for (std::size_t y = 0; y < h; ++y) {
        const std::uint8_t* cur = pixels + y * stride;
        const std::uint8_t* up = y ? pixels + (y - 1) * stride : zeroRow.data();
        for (std::size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? cur[i - bpp] : 0, b = up[i], c = i >= bpp ? up[i - bpp] : 0;
            cand[0][i] = cur[i];
            cand[1][i] = static_cast<std::uint8_t>(cur[i] - a);
            cand[2][i] = static_cast<std::uint8_t>(cur[i] - b);
            cand[3][i] = static_cast<std::uint8_t>(cur[i] - ((a + b) >> 1));
            cand[4][i] = static_cast<std::uint8_t>(cur[i] - Paeth(a, b, c));
        }
        int best = 0;
        std::uint64_t bestScore = ~std::uint64_t(0);
        for (int f = 0; f < 5; ++f) {
            std::uint64_t s = 0;
            for (std::size_t i = 0; i < stride; ++i) { const int v = static_cast<std::int8_t>(cand[f][i]); s += static_cast<std::uint64_t>(v < 0 ? -v : v); }
            if (s < bestScore) { bestScore = s; best = f; }
        }
        std::uint8_t* dst = raw + y * (stride + 1);
        dst[0] = static_cast<std::uint8_t>(best);
        std::memcpy(dst + 1, cand[best].data(), stride);
    }
}

/// The writer's filter choice: `h` rows of `stride` bytes (`bpp` bytes a pixel) into `raw`, each row as its filter's
/// number then the filtered bytes (h * (stride + 1) bytes), the filter with the smallest sum of signed residuals.
inline void FilterRows(const std::uint8_t* pixels, std::size_t stride, std::size_t h, std::size_t bpp, std::uint8_t* raw) {
#if defined(OKAY_OKAYSCRIPT_PNG_FILTER)
    okay_png_filter(pixels, stride, h, bpp, raw);
#else
    FilterRowsCpp(pixels, stride, h, bpp, raw);
#endif
}

/// The C++ UnfilterRow (see below).
inline bool UnfilterRowCpp(int ft, std::uint8_t* cur, const std::uint8_t* prev, std::size_t stride, std::size_t bytesPP) {
    switch (ft) {
        case 0: break;
        case 1: for (std::size_t i = bytesPP; i < stride; ++i) cur[i] = static_cast<std::uint8_t>(cur[i] + cur[i - bytesPP]); break;
        case 2: for (std::size_t i = 0; i < stride; ++i) cur[i] = static_cast<std::uint8_t>(cur[i] + prev[i]); break;
        case 3:
            for (std::size_t i = 0; i < stride; ++i) {
                const int a = i >= bytesPP ? cur[i - bytesPP] : 0;
                cur[i] = static_cast<std::uint8_t>(cur[i] + ((a + prev[i]) >> 1));
            }
            break;
        case 4:
            for (std::size_t i = 0; i < stride; ++i) {
                const int a = i >= bytesPP ? cur[i - bytesPP] : 0;
                const int c = i >= bytesPP ? prev[i - bytesPP] : 0;
                cur[i] = static_cast<std::uint8_t>(cur[i] + Paeth(a, prev[i], c));
            }
            break;
        default: return false;
    }
    return true;
}

/// The reader's unfiltering: undo filter `ft` (0-4) on the row at `cur` (`stride` bytes, `bytesPP` bytes a pixel, at
/// least 1) in place, given the row above at `prev` (zeros for the first row). False for a filter number above 4.
inline bool UnfilterRow(int ft, std::uint8_t* cur, const std::uint8_t* prev, std::size_t stride, std::size_t bytesPP) {
#if defined(OKAY_OKAYSCRIPT_PNG_FILTER)
    return okay_png_unfilter(ft, cur, prev, stride, bytesPP);
#else
    return UnfilterRowCpp(ft, cur, prev, stride, bytesPP);
#endif
}

} // namespace okay::png
