#pragma once
// Our own PNG writer: CRC32, Adler32, a DEFLATE compressor (LZ77 with hash chains plus
// dynamic Huffman blocks, stored-block fallback) and the zlib and PNG containers.
// No third-party code. Output is a standard PNG any decoder opens.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace okay {
namespace ImageWrite {

namespace detail {
// The CRC-32 table (ISO 3309 / ITU-T V.42, the reflected polynomial used by PNG, gzip and ZIP), made at compile time:
// no start-up work and no data race. The engine's one CRC-32 (docs/engine/shared_code.md); header-only so code that
// links no engine library (shared/, the Xbox tool, tests) uses it too.
struct Crc32Table {
    std::uint32_t t[256];
    constexpr Crc32Table() : t{} {
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
    }
};
inline constexpr Crc32Table kCrc32Table{};
} // namespace detail

// The calling convention of OkayScript's C functions: the platform's own. Only the compiler's interop tests set it, to run
// windows-x64 code on Linux (okayscript/native/tests/interop/c_abi.hpp).
#ifndef OKAY_OKAYSCRIPT_CALL
#define OKAY_OKAYSCRIPT_CALL
#endif

#if defined(OKAY_OKAYSCRIPT_CHECKSUMS)
// CRC-32 in OkayScript (okayscript/engine/core/checksum.okay, built into the engine by cmake/OkayScriptSystems.cmake).
extern "C" std::uint32_t okay_crc32(const std::uint8_t* data, std::uint64_t size, std::uint32_t crc);
extern "C" std::uint32_t okay_adler32(const std::uint8_t* data, std::uint64_t size, std::uint32_t adler);
#endif

/// The C++ CRC-32: the fallback while the OkayScript version is being verified, and the reference the comparison
/// test (tests/test_okayscript_systems.cpp) checks it against.
inline std::uint32_t Crc32Cpp(const std::uint8_t* data, std::size_t size, std::uint32_t crc = 0) {
    crc = ~crc;
    for (std::size_t i = 0; i < size; ++i) crc = detail::kCrc32Table.t[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

/// CRC-32 (IEEE, as used by PNG, gzip and ZIP). Pass a previous result as `crc` to continue a running checksum.
/// The OkayScript version in an engine built with it (OKAY_OKAYSCRIPT_CHECKSUMS), otherwise the C++ one.
inline std::uint32_t Crc32(const std::uint8_t* data, std::size_t size, std::uint32_t crc = 0) {
#if defined(OKAY_OKAYSCRIPT_CHECKSUMS)
    return okay_crc32(data, size, crc);
#else
    return Crc32Cpp(data, size, crc);
#endif
}
/// The same over the bytes of a string.
inline std::uint32_t Crc32(const std::string& s, std::uint32_t crc = 0) {
    return Crc32(reinterpret_cast<const std::uint8_t*>(s.data()), s.size(), crc);
}
/// The C++ Adler-32 (RFC 1950 section 8.2): the fallback while the OkayScript version is being verified, and the
/// reference the comparison test checks it against.
inline std::uint32_t Adler32Cpp(const std::uint8_t* data, std::size_t size, std::uint32_t adler = 1) {
    std::uint32_t a = adler & 0xFFFFu, b = adler >> 16;
    while (size > 0) {
        const std::size_t n = size < 5552 ? size : 5552;   // the longest run before the sums can overflow 32 bits
        for (std::size_t i = 0; i < n; ++i) { a += data[i]; b += a; }
        a %= 65521u; b %= 65521u;
        data += n; size -= n;
    }
    return (b << 16) | a;
}
/// Adler-32 (zlib): the engine's one copy (docs/engine/shared_code.md). Pass a previous result as `adler` to continue.
/// The OkayScript version in an engine built with it (OKAY_OKAYSCRIPT_CHECKSUMS), otherwise the C++ one.
inline std::uint32_t Adler32(const std::uint8_t* data, std::size_t size, std::uint32_t adler = 1) {
#if defined(OKAY_OKAYSCRIPT_CHECKSUMS)
    return okay_adler32(data, size, adler);
#else
    return Adler32Cpp(data, size, adler);
#endif
}
/// Raw DEFLATE stream (RFC 1951). The OkayScript version in an engine built with it (OKAY_OKAYSCRIPT_DEFLATE,
/// okayscript/engine/core/deflate.okay), otherwise DeflateCpp; both write the same bytes.
std::vector<std::uint8_t> Deflate(const std::uint8_t* data, std::size_t size);
/// The C++ DEFLATE encoder: the fallback while the OkayScript version is being verified, and the reference its tests use.
std::vector<std::uint8_t> DeflateCpp(const std::uint8_t* data, std::size_t size);
/// zlib stream (RFC 1950): header + DEFLATE + Adler-32.
std::vector<std::uint8_t> ZlibCompress(const std::uint8_t* data, std::size_t size);

/// PNG row filtering (PNG specification section 9): `h` rows of `stride` bytes (`bpp` bytes a pixel) into `raw`, each
/// row as its filter's number then the filtered bytes (h * (stride + 1) bytes), the filter with the smallest sum of
/// signed residuals per row. The OkayScript version in an engine built with it (OKAY_OKAYSCRIPT_PNG_FILTER,
/// okayscript/engine/core/png_filter.okay), otherwise FilterRowsCpp; both write the same bytes.
void FilterRows(const std::uint8_t* pixels, std::size_t stride, std::size_t h, std::size_t bpp, std::uint8_t* raw);
void FilterRowsCpp(const std::uint8_t* pixels, std::size_t stride, std::size_t h, std::size_t bpp, std::uint8_t* raw);

/// Encode a PNG. `channels` is 1 (grey), 2 (grey+alpha), 3 (RGB) or 4 (RGBA), 8 bits each,
/// rows tightly packed top to bottom. Returns an empty vector on invalid arguments.
std::vector<std::uint8_t> EncodePNG(int width, int height, int channels, const std::uint8_t* pixels);
/// Encode and write a PNG file. Returns false on invalid arguments or I/O failure.
bool WritePNG(const std::string& path, int width, int height, int channels, const std::uint8_t* pixels);

} // namespace ImageWrite
} // namespace okay
