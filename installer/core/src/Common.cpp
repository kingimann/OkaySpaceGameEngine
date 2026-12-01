// OkayInstaller core: shared pieces (Common.hpp). Written for this repository from the C++17 standard library
// documentation; the SHA-256 is the engine's own (okay/Crypto/Sha256.hpp, FIPS 180-4).
#include "okayinstall/Common.hpp"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <random>
#include <vector>

#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/LongPath.hpp"

namespace okayinstall {

bool IsHex64(std::string_view s) {
    if (s.size() != 64) return false;
    for (char c : s) {
        const bool digit = c >= '0' && c <= '9';
        const bool lowerHex = c >= 'a' && c <= 'f';
        const bool upperHex = c >= 'A' && c <= 'F';
        if (!digit && !lowerHex && !upperHex) return false;
    }
    return true;
}

std::string HexOf(const std::uint8_t* p, std::size_t n) {
    std::string out(n * 2, '0');
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned hi = p[i] >> 4, lo = p[i] & 15u;
        out[2 * i] = char(hi < 10 ? '0' + hi : 'a' + (hi - 10));
        out[2 * i + 1] = char(lo < 10 ? '0' + lo : 'a' + (lo - 10));
    }
    return out;
}

bool HashFile(const fs::path& file, std::string& sha256, const std::function<bool()>& cancelled,
              const std::function<void(std::uint64_t)>& onBytes) {
    sha256.clear();
    std::ifstream in(SysPath(file), std::ios::binary);
    if (!in) return false;
    okay::crypto::Sha256 h;
    std::vector<char> buf(1u << 20);
    std::uint64_t done = 0;
    while (in) {
        if (cancelled && cancelled()) return false;
        in.read(buf.data(), std::streamsize(buf.size()));
        const std::streamsize got = in.gcount();
        if (got > 0) {
            h.Update(reinterpret_cast<const std::uint8_t*>(buf.data()), std::size_t(got));
            done += std::uint64_t(got);
            if (onBytes) onBytes(done);
        }
    }
    if (in.bad()) return false;
    std::uint8_t d[32];
    h.Final(d);
    sha256 = HexOf(d, sizeof d);
    return true;
}

std::string PathText(const fs::path& p) {
#if defined(_WIN32)
    return fs::path(FromExtendedLength(p.native())).u8string();   // never show the "\\?\" form (LongPath.hpp)
#else
    return p.u8string();
#endif
}

fs::path RelPath(std::string_view utf8) { return fs::u8path(std::string(utf8)); }

std::string SizeText(std::uint64_t bytes) {
    char b[64];
    if (bytes < 1024) { std::snprintf(b, sizeof b, "%llu bytes", (unsigned long long)bytes); return b; }
    const char* units[] = {"KB", "MB", "GB", "TB"};
    double v = double(bytes) / 1024.0;
    int u = 0;
    while (v >= 1024.0 && u < 3) { v /= 1024.0; ++u; }
    std::snprintf(b, sizeof b, v < 10.0 ? "%.1f %s" : "%.0f %s", v, units[u]);
    return b;
}

std::string UtcNow() {
    const std::time_t t = std::time(nullptr);
    std::tm tmv{};
#if defined(_WIN32)
    gmtime_s(&tmv, &t);
#else
    gmtime_r(&t, &tmv);
#endif
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    return b;
}

std::string RandomTag() {
    std::random_device rd;
    const std::uint32_t v = rd();
    std::uint8_t bytes[4] = {std::uint8_t(v >> 24), std::uint8_t(v >> 16), std::uint8_t(v >> 8), std::uint8_t(v)};
    return HexOf(bytes, 4);
}

}  // namespace okayinstall
