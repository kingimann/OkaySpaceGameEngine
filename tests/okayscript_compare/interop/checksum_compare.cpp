// A comparative port (docs/scripting/okayscript_systems_design.md section 59): the engine's CRC-32
// (okay::ImageWrite::Crc32, engine/include/okay/Core/ImageWrite.hpp) and Adler-32 (okay::inflate::detail::Adler32,
// engine/include/okay/Core/Inflate.hpp) against their OkayScript port (okayscript/engine/core/checksum.okay, compiled
// with `okayscript build --emit obj` and linked here). Random buffers of every length from 0 to a few thousand bytes,
// some longer than Adler-32's 5552-byte reduction run, and a checksum continued over two pieces: the results must be
// the same 32-bit numbers. With OKAY_INTEROP_TIMING=1 it also times both over a 1 MiB buffer. Our own code.
#include "c_abi.hpp"
#include "okay/Core/Inflate.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <vector>

extern "C" {
OKAY_C uint32_t okay_crc32(const uint8_t* p, uint64_t n, uint32_t crc);
OKAY_C uint32_t okay_adler32(const uint8_t* p, uint64_t n, uint32_t adler);
}

int main() {
    InputRandom rnd(0x6A09E667F3BCC909ULL);
    constexpr int kCount = 20000;
    // One pool of bytes; each case is a slice of it. Some bytes are all 0xFF (Adler-32's largest sums).
    std::vector<uint8_t> pool(1 << 20);
    for (size_t i = 0; i < pool.size(); ++i) pool[i] = uint8_t(rnd.Next() >> 56);
    for (size_t i = 0; i < 40000; ++i) pool[i] = 0xFF;
    struct Case { size_t at, n, cut; };
    std::vector<Case> cases;
    for (int i = 0; i < kCount; ++i) {
        size_t n = i % 10 == 0 ? 5000 + rnd.Below(30000) : rnd.Below(2000);  // a tenth past the 5552-byte run
        if (i < 64) n = size_t(i);                                             // every length 0..63
        size_t at = i % 7 == 0 ? rnd.Below(1000) : rnd.Below(uint32_t(pool.size() - n));
        cases.push_back({at, n, n ? rnd.Below(uint32_t(n)) : 0});
    }

    int bad = 0;
    for (const Case& c : cases) {
        const uint8_t* p = pool.data() + c.at;
        if (okay::ImageWrite::Crc32(p, c.n) != okay_crc32(p, c.n, 0)) ++bad;
    }
    ReportCount("crc32", kCount, bad);
    bad = 0;
    for (const Case& c : cases) {  // in two pieces: the second continues the first's result
        const uint8_t* p = pool.data() + c.at;
        uint32_t a = okay::ImageWrite::Crc32(p + c.cut, c.n - c.cut, okay::ImageWrite::Crc32(p, c.cut));
        uint32_t b = okay_crc32(p + c.cut, c.n - c.cut, okay_crc32(p, c.cut, 0));
        if (a != b || a != okay::ImageWrite::Crc32(p, c.n)) ++bad;
    }
    ReportCount("crc32 continued", kCount, bad);
    bad = 0;
    for (const Case& c : cases) {
        const uint8_t* p = pool.data() + c.at;
        if (okay::inflate::detail::Adler32(p, c.n) != okay_adler32(p, c.n, 1)) ++bad;
    }
    ReportCount("adler32", kCount, bad);
    bad = 0;
    for (const Case& c : cases) {  // continued: the C++ Adler32 always starts at 1, so the whole is the reference
        const uint8_t* p = pool.data() + c.at;
        if (okay_adler32(p + c.cut, c.n - c.cut, okay_adler32(p, c.cut, 1)) != okay::inflate::detail::Adler32(p, c.n)) ++bad;
    }
    ReportCount("adler32 continued", kCount, bad);
    // The usual check values for the nine ASCII digits "123456789" (CRC-32 0xCBF43926; Adler-32 0x091E01DE, worked
    // by hand: a = 1 + 477 = 0x1DE, b = 50 + 100 + ... + 478 = 2334 = 0x91E), so both sides being wrong the same way
    // shows too.
    const uint8_t digits[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    std::printf("check values: crc32 %08x, adler32 %08x\n", okay_crc32(digits, 9, 0), okay_adler32(digits, 9, 1));

    if (TimingWanted()) {
        const uint8_t* p = pool.data();
        const size_t n = pool.size();
        volatile uint32_t sink = 0;
        double a = BestSeconds([&] { sink = okay::ImageWrite::Crc32(p, n); });
        double b = BestSeconds([&] { sink = okay_crc32(p, n, 0); });
        TimingLine("crc32 1 MiB", a, b, double(n), "byte");
        a = BestSeconds([&] { sink = okay::inflate::detail::Adler32(p, n); });
        b = BestSeconds([&] { sink = okay_adler32(p, n, 1); });
        TimingLine("adler32 1 MiB", a, b, double(n), "byte");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
