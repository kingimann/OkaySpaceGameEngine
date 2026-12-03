#pragma once

// The unit tests' counter: CHECK(name, condition) and CHECK_BYTES(name, got, want) count a pass or
// print the failure; finish(suite) prints "<suite>: N passed, M failed" and gives the exit code.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace okaycodegen_test {

struct Tally {
    int pass = 0;
    int fail = 0;
};
inline Tally& tally() {
    static Tally t;
    return t;
}

inline void check(const std::string& name, bool ok, const std::string& detail = "") {
    if (ok) {
        ++tally().pass;
        return;
    }
    ++tally().fail;
    std::fprintf(stderr, "FAIL %s %s\n", name.c_str(), detail.c_str());
}

inline std::string hex(const std::vector<unsigned char>& b) {
    std::string s;
    char buf[4];
    for (unsigned char c : b) {
        std::snprintf(buf, sizeof buf, "%02X ", c);
        s += buf;
    }
    return s;
}

inline void checkBytes(const std::string& name, const std::vector<unsigned char>& got,
                       const std::vector<unsigned char>& want) {
    check(name, got == want, "got [" + hex(got) + "] want [" + hex(want) + "]");
}

// The n-byte little-endian number at `at` (0 when it runs past the end).
inline std::uint64_t readLe(const std::vector<unsigned char>& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    if (at + static_cast<std::size_t>(n) > b.size()) return 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | b[at + static_cast<std::size_t>(i)];
    return v;
}

inline int finish(const char* suite) {
    std::printf("%s: %d passed, %d failed\n", suite, tally().pass, tally().fail);
    return tally().fail == 0 ? 0 : 1;
}

}  // namespace okaycodegen_test
