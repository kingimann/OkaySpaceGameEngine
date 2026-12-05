// A comparative port (docs/scripting/okayscript_systems_design.md section 59): the engine's DEFLATE encoder
// (okay::ImageWrite::DeflateCpp, engine/src/Core/ImageWrite.cpp) against its OkayScript port
// (okayscript/engine/core/deflate.okay), through the engine's own dispatch: with OKAY_OKAYSCRIPT_DEFLATE defined,
// okay::ImageWrite::Deflate and ZlibCompress call the port. Inputs of every length 0 to 300, then up to 400 KiB
// (several 65,536-token blocks), random (stored blocks), repeating, few-valued and text-like bytes: the two must write
// the same bytes, and the C++ decoder must give the input back. With OKAY_INTEROP_TIMING=1 it also times both.
// Our own code.
#define OKAY_OKAYSCRIPT_DEFLATE 1
#include "c_abi.hpp"
#define OKAY_OKAYSCRIPT_CALL OKAY_C
#include "okay/Core/Inflate.hpp"
#include "../../../../engine/src/Core/ImageWrite.cpp"   // the encoder and its dispatch (no other engine code)

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {
std::vector<uint8_t> Input(InputRandom& rnd, int i) {
    size_t n = i <= 300 ? size_t(i) : (i % 40 == 0 ? 70000 + rnd.Below(330000) : rnd.Below(20000));
    std::vector<uint8_t> d(n);
    const int style = i % 5;
    const uint32_t period = 1 + rnd.Below(300);
    for (size_t k = 0; k < n; ++k) {
        if (style == 0) d[k] = uint8_t(rnd.Next() >> 56);                                // random: stored blocks
        else if (style == 1) d[k] = uint8_t((k % period) * 13);                          // repeats: long matches
        else if (style == 2) d[k] = uint8_t(rnd.Below(3));                               // few values: short codes
        else if (style == 3) d[k] = uint8_t("pixels of a png row, "[k % 21] + (rnd.Below(40) == 0));
        else d[k] = k > 300 && rnd.Below(4) ? d[k - 1 - rnd.Below(300)] : uint8_t(rnd.Next() >> 60);   // near matches
    }
    return d;
}
}  // namespace

int main() {
    InputRandom rnd(0xBB67AE8584CAA73BULL);
    constexpr int kCount = 1300;
    int bad = 0, roundTrip = 0;
    for (int i = 0; i < kCount; ++i) {
        const std::vector<uint8_t> d = Input(rnd, i);
        const std::vector<uint8_t> a = okay::ImageWrite::DeflateCpp(d.data(), d.size());
        const std::vector<uint8_t> b = okay::ImageWrite::Deflate(d.data(), d.size());
        if (a != b) {
            if (bad < 10) std::printf("  #%d (%zu bytes): C++ wrote %zu bytes, OkayScript %zu\n", i, d.size(), a.size(), b.size());
            ++bad;
        }
        std::vector<uint8_t> back;
        size_t used = 0;
        std::string why;
        if (!okay::inflate::RawCpp(b.data(), b.size(), back, okay::inflate::Options{}, used, why) || back != d) ++roundTrip;
    }
    ReportCount("deflate", kCount, bad);
    ReportCount("deflate round trip", kCount, roundTrip);
    {   // zlib: the header, the port's body and the Adler-32
        const std::vector<uint8_t> d = Input(rnd, 1001);
        std::vector<uint8_t> z = okay::ImageWrite::ZlibCompress(d.data(), d.size()), back;
        std::string why;
        ReportCount("zlib round trip", 1, okay::inflate::ZlibCpp(z.data(), z.size(), back, okay::inflate::Options{}, why) && back == d ? 0 : 1);
    }
    if (TimingWanted()) {
        std::vector<uint8_t> big;
        for (int k = 0; k < 40; ++k) { auto part = Input(rnd, 1000 + k); big.insert(big.end(), part.begin(), part.end()); }
        while (big.size() < (4u << 20)) big.insert(big.end(), big.begin(), big.begin() + std::min<size_t>(big.size(), (4u << 20) - big.size()));
        volatile size_t sink = 0;
        double cpp = BestSeconds([&] { sink = sink + okay::ImageWrite::DeflateCpp(big.data(), big.size()).size(); });
        double oks = BestSeconds([&] { sink = sink + okay::ImageWrite::Deflate(big.data(), big.size()).size(); });
        TimingLine("deflate", cpp, oks, double(big.size()), "byte");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "deflate port: same bytes" : "deflate port: DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
