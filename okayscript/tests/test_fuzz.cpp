// Fuzz test of the bytecode reader and verifier (VM2): damaged .okbc files must be refused with a BytecodeError or,
// when the reader and verifier accept them, run without crashing (any script error is fine). Built normally it is a
// quick regression run; built with -fsanitize=address,undefined it is the full check that no input reads or writes
// out of bounds. OKS_FUZZ_ROUNDS (environment) sets the number of damaged files (default 4000), OKS_FUZZ_SEED the
// start of the random sequence.
//
// The seeds are every CLI case program (tests/okayscript_cli) and a few programs that use every kind of instruction,
// compiled to bytecode. Each round damages one: bits flipped, bytes overwritten with random or edge values (0, -1, 2^31
// - 1, small numbers), a range cut out or duplicated, the file cut short, or random bytes. Most damage also gets the
// checksum and length put right, so the checks behind them (tables, indexes, the verifier) are what is tested.
// Written for this project (a plain mutation fuzzer; the random numbers are our own xorshift).
#include "TestKit.hpp"
#include "okayscript/BytecodeFile.hpp"
#include "okayscript/Parser.hpp"
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <sstream>
#include <vector>

namespace {

struct Rng {
    std::uint64_t s;
    std::uint64_t Next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    std::size_t Below(std::size_t n) { return n ? (std::size_t)(Next() % n) : 0; }
};

void FixHeader(std::string& b) {
    if (b.size() < okayscript::kBytecodeHeaderSize) return;
    const std::uint32_t len = (std::uint32_t)(b.size() - okayscript::kBytecodeHeaderSize);
    for (int i = 0; i < 4; ++i) b[24 + (std::size_t)i] = (char)((len >> (8 * i)) & 0xFF);
    for (int i = 0; i < 4; ++i) b[28 + (std::size_t)i] = 0;
    const std::uint32_t crc = okayscript::Crc32(reinterpret_cast<const unsigned char*>(b.data()), b.size());
    for (int i = 0; i < 4; ++i) b[28 + (std::size_t)i] = (char)((crc >> (8 * i)) & 0xFF);
}

std::string Damage(const std::string& seed, Rng& r) {
    std::string b = seed;
    const std::size_t lo = r.Below(4) == 0 ? 0 : okayscript::kBytecodeHeaderSize;   // mostly past the header
    auto at = [&]() { return b.size() > lo ? lo + r.Below(b.size() - lo) : 0; };
    const int kind = (int)r.Below(7);
    const int times = 1 + (int)r.Below(4);
    for (int t = 0; t < times && !b.empty(); ++t) {
        switch (kind) {
            case 0: { const std::size_t i = at(); b[i] = (char)(b[i] ^ (1 << r.Below(8))); break; }
            case 1: { const std::size_t i = at(); b[i] = (char)r.Next(); break; }
            case 2: {   // a 32-bit edge value over 4 bytes (counts, indexes, operands)
                static const std::uint32_t edges[] = {0u, 1u, 2u, 3u, 7u, 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0xFFFFu, 0x10000u, 255u, 64u};
                const std::uint32_t v = edges[r.Below(sizeof edges / sizeof edges[0])];
                const std::size_t i = at();
                for (int k = 0; k < 4 && i + (std::size_t)k < b.size(); ++k) b[i + (std::size_t)k] = (char)((v >> (8 * k)) & 0xFF);
                break;
            }
            case 3: { const std::size_t i = at(); const std::size_t n = r.Below(16) + 1; b.erase(i, n); break; }
            case 4: { const std::size_t i = at(); const std::size_t n = r.Below(24) + 1; b.insert(i, b.substr(i, n)); break; }
            case 5: b.resize(r.Below(b.size() + 1)); break;
            default: { const std::size_t i = at(); b[i] = (char)(r.Next() & 0x0F); break; }   // small numbers: often in range
        }
    }
    if (r.Below(8) != 0) FixHeader(b);   // usually: get past the checksum to the deeper checks
    return b;
}

struct Totals { long refused = 0, ran = 0, scriptErrors = 0, other = 0; };

void TryOne(const std::string& bytes, Totals& t) {
    okayscript::Program probe;
    try {
        okayscript::ReadBytecode(bytes, probe);
    } catch (const okayscript::BytecodeError&) {
        ++t.refused;
        return;
    }
    // Accepted: it must run safely. Tight limits keep each run short.
    okayscript::Interpreter in;
    okayscript::InstallStandardLibrary(in);
    std::ostringstream out;
    std::istringstream input;
    in.SetOutput(&out);
    in.SetInput(&input);
    in.GetLimits().maxInstructions = 20000;
    in.GetLimits().maxCallDepth = 40;
    in.GetLimits().maxLoopIterations = 5000;
    ++t.ran;
    try {
        in.Run(bytes, "fuzz.okbc");
        if (in.HasFunction("main")) in.Call("main");
    } catch (const okayscript::ScriptError&) {
        ++t.scriptErrors;
    } catch (const okayscript::ExitRequest&) {
    } catch (const std::bad_alloc&) {
        ++t.other;
    } catch (const std::exception&) {
        ++t.other;
    }
}

std::vector<std::string> Seeds() {
    std::vector<std::string> sources = {
        "var s = 0\nfor (var i = 0; i < 10; i++) { s += i * 2 }\nprint(s, $\"s={s}!\", s > 3 ? \"big\" : \"small\")",
        "function f(a, b = 2) { var t = a; foreach (var x in [1, 2]) { t += x } try { throw \"e\" } catch (e) { t += 1 } finally { t += 1 } return t + b }\nprint(f(1), f(b: 3, a: 1))",
        "class P { public int x = 1; static int n = 0; P(int v) { x = v; n++; } public int Get() { return x; }\n"
        "  public static P operator +(P a, P b) { return new P(a.x + b.x); } }\nvar p = new P(2) + new P(3)\nprint(p.Get(), P.n, p?.x)",
        "function g(k) { for (var i = 0; i < k; i++) { yield i } }\nprint(g(3).to_list())\nvar mk = (b) => (x) => b + x\nprint(mk(1)(2))\n"
        "var m = {a: 1}\nm.b = 2\nm[\"a\"] += 3\nvar [q, w] = [1, 2]\nvar {a} = m\nprint(m, q, w, a, m ?? 0)\nvar z\nz ??= 5\n"
        "switch (z) { case 5: print(\"five\"); break; default: print(\"d\") }\nint k = 3\nconst string c = \"c\"\nprint((float)k, k, c, 5L * 2)",
        "var n = 0\ndo { n++; if (n == 2) continue; } while (n < 4)\nwhile (true) { n++; if (n > 9) break; }\nprint(n, -n, !true)\n"
        "OnHit += (v) => print(\"hit\", v)\nscore = 1\nscore += 2\nfunction s() { static int r = 0; r++; return r }\nprint(s(), s(), score)",
    };
    for (auto& e : std::filesystem::directory_iterator(OKS_CLI_CASES)) {
        if (e.path().extension() != ".okay") continue;
        std::ifstream f(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        sources.push_back(ss.str());
    }
    std::vector<std::string> seeds;
    for (const std::string& src : sources) {
        okayscript::Program p;
        try { okayscript::ParseSource(src, p); } catch (const okayscript::SyntaxError&) { continue; }   // the error cases
        seeds.push_back(okayscript::WriteBytecode(p, "seed.okay"));
    }
    return seeds;
}

} // namespace

int main() {
    const std::vector<std::string> seeds = Seeds();
    TEST("seeds");
    CHECK(seeds.size() >= 10);
    long rounds = 4000;
    if (const char* e = std::getenv("OKS_FUZZ_ROUNDS")) rounds = std::atol(e);
    std::uint64_t seed = 0x9E3779B97F4A7C15ull;
    if (const char* e = std::getenv("OKS_FUZZ_SEED")) seed = std::strtoull(e, nullptr, 10) | 1;
    Rng r{seed};
    Totals t;
    TEST("every undamaged seed loads and runs");
    for (const std::string& s : seeds) {
        Totals one;
        TryOne(s, one);
        CHECK_EQ(one.refused, 0L);
    }
    TEST("damaged files are refused or run safely");
    for (long i = 0; i < rounds; ++i) TryOne(Damage(seeds[r.Below(seeds.size())], r), t);
    TEST("random bytes after a good header are refused");
    for (int i = 0; i < 200; ++i) {
        std::string b = seeds[0].substr(0, okayscript::kBytecodeHeaderSize);
        const std::size_t n = r.Below(400);
        for (std::size_t k = 0; k < n; ++k) b.push_back((char)r.Next());
        FixHeader(b);
        Totals one;
        TryOne(b, one);
        CHECK_EQ(one.ran, 0L);
    }
    // Reaching here without a crash (or, under the sanitizers, without a report) is the test.
    std::cout << "fuzz: " << rounds << " damaged files: " << t.refused << " refused, " << t.ran << " accepted and run ("
              << t.scriptErrors << " ended with a script error, " << t.other << " with another error)\n";
    CHECK(t.refused > rounds / 2);
    TEST_RESULT();
}
