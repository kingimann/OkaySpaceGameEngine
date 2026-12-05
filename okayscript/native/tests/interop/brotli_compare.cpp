// A comparative port (docs/scripting/okayscript_systems_design.md section 59): the engine's Brotli decoder
// (okay::brotli in engine/src/Core/Brotli.cpp) against its OkayScript port (okayscript/engine/core/brotli.okay, compiled
// with `okayscript build --emit obj` and linked here). Inputs: random streams that use every part of the format
// (tests/brotli_writer.hpp RandomStream: block switches, context maps, every distance kind, dictionary words, metadata
// and uncompressed meta-blocks), the RFC trivial compressor's streams, every one of them also damaged (bits flipped,
// cut short, bytes added), and random bytes. Each is decoded with one of several option sets (no cap, a cap below the
// size, the size exactly, trailing bytes allowed): success, the error message, the decoded bytes and the input used
// must all be the same, and a whole stream must decode to what the writer worked out. With OKAY_INTEROP_TIMING=1 it
// also times both. Our own code.
// The engine's own dispatch is what is tested: with OKAY_OKAYSCRIPT_BROTLI, okay::brotli::Decode calls the OkayScript
// port (output and prefix-code pool in std::vectors through Brotli.cpp's GrowBytes, dictionary words through its Word),
// and DecodeCpp is the C++.
#define OKAY_OKAYSCRIPT_BROTLI 1
#include "c_abi.hpp"
#define OKAY_OKAYSCRIPT_CALL OKAY_C
#include "../../../../engine/src/Core/Brotli.cpp"   // the decoder (standard library only)
#include "../../../../tests/brotli_writer.hpp"       // the test writer and its random streams

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

namespace br = okay::brotli;

int WordForWriter(int length, std::uint64_t wordId, std::uint8_t* dst) { return br::detail::DictionaryWord(length, wordId, dst); }
const brw::DecoderTables kTables{&br::detail::WordBits, &WordForWriter, &br::detail::ContextLut};

struct Result { bool ok; std::string why; std::vector<uint8_t> out; size_t consumed; };

br::Options MakeOptions(int set, size_t dataSize) {
    br::Options o;
    switch (set) {
        case 0: break;                                                  // defaults
        case 1: o.allowTrailing = true; break;                          // bytes after the stream ignored
        case 2: o.maxOutput = dataSize / 2; break;                      // a cap below the size: refused
        case 3: o.maxOutput = dataSize; break;                          // exactly the size
        case 4: o.maxOutput = dataSize + 1; o.allowTrailing = true; break;
        case 5: o.maxOutput = 0; break;                                 // nothing allowed
    }
    return o;
}

Result Run(bool cpp, const std::vector<uint8_t>& in, const br::Options& o) {
    Result r{};
    r.consumed = 0;
    r.ok = cpp ? br::DecodeCpp(in.data(), in.size(), r.out, o, r.consumed, r.why) : br::Decode(in.data(), in.size(), r.out, o, r.consumed, r.why);
    if (r.ok) r.why.clear();
    return r;
}

int g_shown = 0;
bool Same(const Result& a, const Result& b, const char* what, int i) {
    if (a.ok == b.ok && a.why == b.why && a.out == b.out && a.consumed == b.consumed) return true;
    if (g_shown++ < 10)
        std::printf("  %s #%d: C++ %s \"%s\" %zu bytes used %zu; OkayScript %s \"%s\" %zu bytes used %zu\n", what, i,
                    a.ok ? "ok" : "fail", a.why.c_str(), a.out.size(), a.consumed, b.ok ? "ok" : "fail", b.why.c_str(),
                    b.out.size(), b.consumed);
    return false;
}

// The RFC's trivial compressor (section 11.1): uncompressed meta-blocks, then an empty last one.
std::vector<uint8_t> Trivial(InputRandom& rnd) {
    std::vector<uint8_t> d(rnd.Below(5000));
    for (auto& b : d) b = uint8_t(rnd.Next() >> 56);
    return brw::StoredStream(d.data(), d.size(), 1 + rnd.Below(2000));
}

}  // namespace

int main() {
    InputRandom rnd(0x9E3779B97F4A7C15ULL);
    brw::StreamRandom srnd{0xD1B54A32D192ED03ULL};
    constexpr int kStreams = 2000;
    int compared = 0, bad = 0, damagedCompared = 0, damagedBad = 0, wholeRight = 0, wholeCount = 0;
    for (int i = 0; i < kStreams; ++i) {
        std::vector<uint8_t> decoded, s;
        if (i % 10 == 9) {
            s = Trivial(rnd);
        } else {
            brw::StreamShape shape;
            shape.bytes = i % 50 == 0 ? 100000 + rnd.Below(400000) : 1 + rnd.Below(4000);
            shape.metaBlocks = 1 + int(rnd.Below(4));
            shape.literalPercent = int(rnd.Below(101));
            shape.blockSwitches = rnd.Below(4) != 0;
            s = brw::RandomStream(srnd, shape, kTables, &decoded);
            // the writer's own check: the C++ decodes its stream to what it worked out
            Result w = Run(true, s, br::Options{});
            ++wholeCount;
            if (w.ok && w.out == decoded) ++wholeRight;
            else if (wholeCount - wholeRight <= 3) std::printf("  writer stream #%d: C++ %s \"%s\"\n", i, w.ok ? "ok, other bytes" : "fail", w.why.c_str());
        }
        const br::Options o = MakeOptions(int(rnd.Below(6)), decoded.size());
        Result a = Run(true, s, o), b = Run(false, s, o);
        ++compared;
        if (!Same(a, b, "whole", i)) ++bad;
        // damaged copies: bits flipped, cut short, bytes added at the end
        for (int d = 0; d < 6; ++d) {
            std::vector<uint8_t> m = s;
            const int how = int(rnd.Below(3));
            if (how == 0 && !m.empty()) {
                for (int f = 0, flips = 1 + int(rnd.Below(4)); f < flips; ++f) m[rnd.Below(uint32_t(m.size()))] ^= uint8_t(1u << rnd.Below(8));
            } else if (how == 1 && !m.empty()) {
                m.resize(rnd.Below(uint32_t(m.size())));
            } else {
                for (int k = 0, extra = 1 + int(rnd.Below(3)); k < extra; ++k) m.push_back(uint8_t(rnd.Next() >> 56));
            }
            const br::Options od = MakeOptions(int(rnd.Below(6)), decoded.size());
            Result c = Run(true, m, od), e = Run(false, m, od);
            ++damagedCompared;
            if (!Same(c, e, "damaged", i)) ++damagedBad;
        }
    }
    // random bytes
    int randomCompared = 0, randomBad = 0;
    for (int i = 0; i < 20000; ++i) {
        std::vector<uint8_t> s(rnd.Below(80));
        for (auto& b : s) b = uint8_t(rnd.Next() >> 56);
        const br::Options o = MakeOptions(int(rnd.Below(6)), 1000);
        Result a = Run(true, s, o), b = Run(false, s, o);
        ++randomCompared;
        if (!Same(a, b, "random", i)) ++randomBad;
    }
    std::printf("writer streams decode to what was written: %s\n", wholeRight == wholeCount ? "all" : "NOT ALL");
    ReportCount("brotli", compared, bad);
    ReportCount("brotli damaged", damagedCompared, damagedBad);
    ReportCount("brotli random bytes", randomCompared, randomBad);
    if (wholeRight != wholeCount) DifferTotal() += wholeCount - wholeRight;

    if (TimingWanted()) {
        // Three shapes of 16 MiB in compressed meta-blocks of about 1 MiB: mostly literals, with and without frequent
        // block switches, and mostly copies.
        static const char* const kNames[3] = {"brotli literals", "brotli plain", "brotli copies"};
        for (int shapeKind = 0; shapeKind < 3; ++shapeKind) {
            brw::StreamRandom trnd{0x1234567u + uint64_t(shapeKind)};
            brw::StreamShape shape;
            shape.bytes = 16u << 20;
            shape.metaBlocks = 16;
            shape.literalPercent = shapeKind < 2 ? 90 : 25;
            shape.blockSwitches = shapeKind != 1;
            shape.onlyCompressed = true;
            std::vector<uint8_t> decoded;
            const std::vector<uint8_t> s = brw::RandomStream(trnd, shape, kTables, &decoded);
            volatile size_t sink = 0;
            double cpp = BestSeconds([&] { Result r = Run(true, s, br::Options{}); sink = sink + r.out.size(); });
            double oks = BestSeconds([&] { Result r = Run(false, s, br::Options{}); sink = sink + r.out.size(); });
            TimingLine(kNames[shapeKind], cpp, oks, double(decoded.size()), "byte");
        }
    }
    std::printf("%s\n", DifferTotal() == 0 ? "brotli port: same results" : "brotli port: DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
