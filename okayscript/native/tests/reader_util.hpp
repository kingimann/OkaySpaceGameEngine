// Two helpers the test programs that read executables share: a little-endian integer from a byte vector, and a
// failure message on standard error. Our own code.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

inline std::uint64_t le(const std::vector<unsigned char>& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | b[at + static_cast<std::size_t>(i)];
    return v;
}

inline int fail(const std::string& why) {
    std::fprintf(stderr, "%s\n", why.c_str());
    return 1;
}
