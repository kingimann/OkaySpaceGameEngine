// A comparative port (docs/scripting/okayscript_systems_design.md section 59): the engine's DEFLATE decoder
// (okay::inflate in engine/include/okay/Core/Inflate.hpp) against its OkayScript port (okayscript/engine/core/inflate.okay,
// compiled with `okayscript build --emit obj` and linked here). Inputs: streams from the engine's own encoder
// (okay::ImageWrite::Deflate and ZlibCompress, dynamic and stored blocks), stored and fixed-Huffman streams
// (tests/inflate_streams.hpp), gzip members with optional header fields, every one of them also damaged (bits flipped, cut short, a byte added), and random
// bytes. Each is decoded with several option sets (strict, lenient, a small cap, stopping at the cap, a size hint):
// success, the error message, the decoded bytes and the input used must all be the same. With
// OKAY_INTEROP_TIMING=1 it also times both. Our own code.
// The engine's own dispatch is what is tested: with OKAY_OKAYSCRIPT_INFLATE, okay::inflate::Raw, Zlib and Gzip call the
// OkayScript port (writing into a std::vector through the header's GrowVec), and RawCpp, ZlibCpp and GzipCpp are the C++.
#define OKAY_OKAYSCRIPT_INFLATE 1
#include "c_abi.hpp"
#define OKAY_OKAYSCRIPT_CALL OKAY_C
#include "okay/Core/Inflate.hpp"
#include "../../../../engine/src/Core/ImageWrite.cpp"   // the encoder (header-free part of the engine, no other deps)
#include "../../../../tests/inflate_streams.hpp"         // stored and fixed-Huffman streams, zlib and gzip wrapping

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

// A gzip member (inflate_streams::GzipWrap) given some of the optional header fields of RFC 1952 section 2.3.
std::vector<uint8_t> GzipWithFields(InputRandom& rnd, const std::vector<uint8_t>& raw, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> g = inflate_streams::GzipWrap(raw, data);
    const uint8_t flg = uint8_t(rnd.Below(32)) & 0x1e;
    std::vector<uint8_t> fields;
    if (flg & 0x04) fields.insert(fields.end(), {3, 0, 'a', 'b', 'c'});
    if (flg & 0x08) fields.insert(fields.end(), {'n', 'a', 'm', 'e', 0});
    if (flg & 0x10) fields.insert(fields.end(), {'n', 'o', 't', 'e', 0});
    if (flg & 0x02) fields.insert(fields.end(), {0x12, 0x34});
    g[3] = flg;
    g.insert(g.begin() + 10, fields.begin(), fields.end());
    return g;
}

// Data that compresses in different ways: runs, a few repeated words, random bytes.
std::vector<uint8_t> MakeData(InputRandom& rnd, size_t n) {
    std::vector<uint8_t> d(n);
    int style = int(rnd.Below(4));
    for (size_t i = 0; i < n; ++i) {
        if (style == 0) d[i] = uint8_t(rnd.Next() >> 56);
        else if (style == 1) d[i] = uint8_t((i / (1 + rnd.Below(40))) & 3);
        else if (style == 2) d[i] = uint8_t("the quick brown fox "[i % 20]);
        else d[i] = uint8_t(i < 4 || rnd.Below(10) ? d[i - (i < 4 ? 0 : 1 + rnd.Below(4))] : rnd.Next() >> 56);
    }
    return d;
}

struct Result { bool ok; std::string why; std::vector<uint8_t> out; size_t consumed; };

okay::inflate::Options MakeOptions(int set, size_t dataSize) {
    okay::inflate::Options o;
    switch (set) {
        case 0: break;                                                             // strict defaults
        case 1: o = okay::inflate::Options::Lenient(size_t(1) << 31); break;     // images and models
        case 2: o.maxOutput = dataSize / 2 + 1; break;                           // a cap below the size: refused
        case 3: o = okay::inflate::Options::Lenient(dataSize / 3 + 1); o.stopAtMax = true; break;   // PNG style
        case 4: o.hint = dataSize + 7; break;                                    // a size hint
        case 5: o.maxOutput = dataSize; break;                                   // exactly the size
    }
    return o;
}

Result Run(bool cpp, int kind, const std::vector<uint8_t>& in, const okay::inflate::Options& o) {
    namespace inf = okay::inflate;
    Result r{};
    r.consumed = 0;
    if (kind == 0) r.ok = cpp ? inf::RawCpp(in.data(), in.size(), r.out, o, r.consumed, r.why) : inf::Raw(in.data(), in.size(), r.out, o, r.consumed, r.why);
    else if (kind == 1) r.ok = cpp ? inf::ZlibCpp(in.data(), in.size(), r.out, o, r.why) : inf::Zlib(in.data(), in.size(), r.out, o, r.why);
    else r.ok = cpp ? inf::GzipCpp(in.data(), in.size(), r.out, o, r.why) : inf::Gzip(in.data(), in.size(), r.out, o, r.why);
    if (r.ok) r.why.clear();
    if (kind != 0 || !r.ok || o.stopAtMax) r.consumed = 0;   // only meaningful for a whole raw stream
    return r;
}
Result RunCpp(int kind, const std::vector<uint8_t>& in, const okay::inflate::Options& o) { return Run(true, kind, in, o); }
Result RunOkay(int kind, const std::vector<uint8_t>& in, const okay::inflate::Options& o) { return Run(false, kind, in, o); }

int g_shown = 0;
bool Same(const Result& a, const Result& b, const char* what, int i) {
    if (a.ok == b.ok && a.why == b.why && a.out == b.out && a.consumed == b.consumed) return true;
    if (g_shown++ < 10)
        std::printf("  %s #%d: C++ %s \"%s\" %zu bytes used %zu; OkayScript %s \"%s\" %zu bytes used %zu\n", what, i,
                    a.ok ? "ok" : "fail", a.why.c_str(), a.out.size(), a.consumed, b.ok ? "ok" : "fail", b.why.c_str(),
                    b.out.size(), b.consumed);
    return false;
}

}  // namespace

int main() {
    InputRandom rnd(0x3C6EF372FE94F82BULL);
    constexpr int kStreams = 1500;
    int compared = 0, bad = 0, damagedCompared = 0, damagedBad = 0, okCount = 0;
    for (int i = 0; i < kStreams; ++i) {
        size_t n = i % 25 == 0 ? 20000 + rnd.Below(200000) : rnd.Below(3000);
        std::vector<uint8_t> data = MakeData(rnd, n);
        std::vector<uint8_t> raw;
        if (i % 3 == 2) {   // stored and fixed-Huffman blocks; `data` becomes what they decode to
            inflate_streams::Rng srng{rnd.Next() | 1};
            raw = inflate_streams::RandomRaw(srng, data, 1 + int(rnd.Below(5)));
        } else {
            raw = okay::ImageWrite::Deflate(data.data(), data.size());
        }
        std::vector<uint8_t> zlib = inflate_streams::ZlibWrap(raw, data);
        std::vector<uint8_t> gz = GzipWithFields(rnd, raw, data);
        const std::vector<uint8_t>* streams[3] = {&raw, &zlib, &gz};
        for (int kind = 0; kind < 3; ++kind) {
            int set = int(rnd.Below(6));
            okay::inflate::Options o = MakeOptions(set, data.size());
            Result a = RunCpp(kind, *streams[kind], o), b = RunOkay(kind, *streams[kind], o);
            ++compared;
            if (a.ok) ++okCount;
            if (!Same(a, b, "whole", i)) ++bad;
            // damaged copies: bits flipped, cut short, a byte added at the end
            for (int d = 0; d < 4; ++d) {
                std::vector<uint8_t> s = *streams[kind];
                int how = int(rnd.Below(3));
                if (how == 0 && !s.empty()) {
                    for (int f = 0, flips = 1 + int(rnd.Below(4)); f < flips; ++f) s[rnd.Below(uint32_t(s.size()))] ^= uint8_t(1u << rnd.Below(8));
                } else if (how == 1 && !s.empty()) {
                    s.resize(rnd.Below(uint32_t(s.size())));
                } else {
                    s.push_back(uint8_t(rnd.Next() >> 56));
                }
                Result c = RunCpp(kind, s, o), e = RunOkay(kind, s, o);
                ++damagedCompared;
                if (!Same(c, e, "damaged", i)) ++damagedBad;
            }
        }
    }
    // random bytes, as all three kinds
    int randomCompared = 0, randomBad = 0;
    for (int i = 0; i < 6000; ++i) {
        std::vector<uint8_t> s(rnd.Below(64));
        for (auto& b : s) b = uint8_t(rnd.Next() >> 56);
        if (i % 3 == 1 && s.size() >= 2) { s[0] = 0x78; s[1] = 0x9C; }
        if (i % 3 == 2 && s.size() >= 4) { s[0] = 0x1f; s[1] = 0x8b; s[2] = 8; s[3] &= 0x1e; }
        okay::inflate::Options o = MakeOptions(int(rnd.Below(6)), 1000);
        Result a = RunCpp(i % 3, s, o), b = RunOkay(i % 3, s, o);
        ++randomCompared;
        if (!Same(a, b, "random", i)) ++randomBad;
    }
    std::printf("most whole streams decode: %s\n", okCount > compared / 2 ? "yes" : "no");
    ReportCount("inflate", compared, bad);
    ReportCount("inflate damaged", damagedCompared, damagedBad);
    ReportCount("inflate random bytes", randomCompared, randomBad);

    if (TimingWanted()) {
        InputRandom trnd(42);
        std::vector<uint8_t> big;
        for (int k = 0; k < 64; ++k) { auto part = MakeData(trnd, 1 << 18); big.insert(big.end(), part.begin(), part.end()); }
        std::vector<uint8_t> z = okay::ImageWrite::ZlibCompress(big.data(), big.size());
        okay::inflate::Options o;
        volatile size_t sink = 0;
        double cpp = BestSeconds([&] { Result r = RunCpp(1, z, o); sink = sink + r.out.size(); });
        double oks = BestSeconds([&] { Result r = RunOkay(1, z, o); sink = sink + r.out.size(); });
        TimingLine("inflate zlib", cpp, oks, double(big.size()), "byte");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "inflate port: same results" : "inflate port: DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
