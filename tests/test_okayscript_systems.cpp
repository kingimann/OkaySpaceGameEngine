#include "test_framework.hpp"
#include "brotli_writer.hpp"
#include "okay/Core/Base64.hpp"
#include "okay/Core/Brotli.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Core/Inflate.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Core/Utf8.hpp"
#include "okay/Components/Inventory.hpp"
#include "okay/Components/InventoryUI.hpp"
#include "okay/Components/TouchControls.hpp"
#include "okay/Components/UIAnchor.hpp"
#include "okay/Input/GameInput.hpp"
#include "okay/Input/InputLogic.hpp"
#include "okay/Input/PlatformKeys.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Animation/AnimationCurve.hpp"
#include "okay/Animation/ClipGraphLogic.hpp"
#include "okay/Animation/HumanoidMotion.hpp"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

// Engine systems compiled from OkayScript (cmake/OkayScriptSystems.cmake, docs/status/okayscript_migration.md),
// checked inside the engine build against their C++ versions, which stay as the fallback: the same results on random
// inputs, and the time of each. In a build without OkayScript systems both paths are the C++ one and the test still
// checks that. Our own code.
namespace {
okay::Random g_random(0x5EEDu);  // a fixed seed: the same inputs every run
std::uint64_t Next() { return g_random.NextUInt64(); }
double Seconds(std::chrono::steady_clock::time_point a) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
}

using Checksum = std::uint32_t (*)(const std::uint8_t*, std::size_t, std::uint32_t);

// The engine's path (OkayScript when built with it) against the C++ version on 20,000 random buffers (every length up
// to 63, then up to 12 KiB, past Adler-32's 5552-byte run), whole and continued over two pieces, from random running
// values (`fresh` every third: the checksum's own starting value).
void CompareRandom(const char* name, Checksum engine, Checksum cpp, std::uint32_t fresh) {
    int same = 0, cases = 0;
    std::vector<std::uint8_t> buf;
    for (int c = 0; c < 20000; ++c) {
        const std::size_t n = c < 64 ? static_cast<std::size_t>(c) : static_cast<std::size_t>(Next() % 12288);
        buf.resize(n);
        const bool ones = c % 10 == 0;  // all 0xFF: the largest sums
        for (auto& b : buf) b = ones ? 0xFFu : static_cast<std::uint8_t>(Next());
        const std::uint32_t start = (c % 3 == 0) ? fresh : static_cast<std::uint32_t>(Next());
        const std::uint32_t a = engine(buf.data(), n, start);
        const std::uint32_t b = cpp(buf.data(), n, start);
        const std::size_t cut = n ? static_cast<std::size_t>(Next() % (n + 1)) : 0;
        const std::uint32_t p = engine(buf.data() + cut, n - cut, engine(buf.data(), cut, start));
        ++cases;
        if (a == b && p == b) ++same;
    }
    std::printf("  %d of %d buffers give the same %s (whole and in two pieces)\n", same, cases, name);
    CHECK(same == cases);
}

// Both paths over the same 16 MiB, best of 5.
void Time(Checksum engine, Checksum cpp, std::uint32_t fresh) {
    std::vector<std::uint8_t> big(16u << 20);
    for (auto& b : big) b = static_cast<std::uint8_t>(Next());
    double best[2] = {1e9, 1e9};
    std::uint32_t r[2] = {0, 0};
    for (int round = 0; round < 5; ++round)
        for (int k = 0; k < 2; ++k) {
            auto t = std::chrono::steady_clock::now();
            r[k] = (k == 0 ? engine : cpp)(big.data(), big.size(), fresh);
            best[k] = std::min(best[k], Seconds(t));
        }
    std::printf("  engine path %.2f ns/byte, C++ %.2f ns/byte (ratio %.2f; best of 5)\n", best[0] * 1e9 / big.size(),
                best[1] * 1e9 / big.size(), best[0] / best[1]);
    CHECK(r[0] == r[1]);
}

std::uint32_t Crc(const std::uint8_t* p, std::size_t n, std::uint32_t c) { return okay::ImageWrite::Crc32(p, n, c); }
std::uint32_t CrcCpp(const std::uint8_t* p, std::size_t n, std::uint32_t c) { return okay::ImageWrite::Crc32Cpp(p, n, c); }
std::uint32_t Adler(const std::uint8_t* p, std::size_t n, std::uint32_t a) { return okay::ImageWrite::Adler32(p, n, a); }
std::uint32_t AdlerCpp(const std::uint8_t* p, std::size_t n, std::uint32_t a) {
    return okay::ImageWrite::Adler32Cpp(p, n, a);
}

// DEFLATE: the engine's okay::inflate::Zlib and Raw (OkayScript when built with it) against ZlibCpp and RawCpp on 600
// streams from the engine's encoder, each also damaged once (a flipped bit or a cut), with strict and lenient options:
// the same success, message, bytes and input count.
struct Decoded { bool ok; std::string why; std::vector<std::uint8_t> out; std::size_t used; };
Decoded Decode(bool engine, bool zlib, const std::vector<std::uint8_t>& in, const okay::inflate::Options& o) {
    namespace inf = okay::inflate;
    Decoded d{false, {}, {}, 0};
    if (zlib) d.ok = engine ? inf::Zlib(in.data(), in.size(), d.out, o, d.why) : inf::ZlibCpp(in.data(), in.size(), d.out, o, d.why);
    else d.ok = engine ? inf::Raw(in.data(), in.size(), d.out, o, d.used, d.why) : inf::RawCpp(in.data(), in.size(), d.out, o, d.used, d.why);
    if (d.ok) d.why.clear();
    else d.used = 0;
    return d;
}
void CompareInflate() {
    int same = 0, cases = 0, decoded = 0;
    for (int c = 0; c < 600; ++c) {
        std::vector<std::uint8_t> data(c % 20 == 0 ? 50000 + Next() % 100000 : Next() % 4000);
        const unsigned period = 1 + static_cast<unsigned>(Next() % 64);
        for (std::size_t i = 0; i < data.size(); ++i)   // half repetitive (matches), half random (literals, stored)
            data[i] = c % 2 ? static_cast<std::uint8_t>((i % period) * 7) : static_cast<std::uint8_t>(Next());
        const bool zlib = c % 3 != 0;
        std::vector<std::uint8_t> s = zlib ? okay::ImageWrite::ZlibCompress(data.data(), data.size())
                                           : okay::ImageWrite::Deflate(data.data(), data.size());
        okay::inflate::Options o = c % 4 == 1 ? okay::inflate::Options::Lenient(data.size() / 2 + 1) : okay::inflate::Options{};
        if (c % 4 == 1) o.stopAtMax = c % 8 == 1;
        for (int damaged = 0; damaged < 2; ++damaged) {
            if (damaged && !s.empty()) {
                if (Next() % 2) s[Next() % s.size()] ^= static_cast<std::uint8_t>(1u << (Next() % 8));
                else s.resize(Next() % s.size());
            }
            const Decoded a = Decode(true, zlib, s, o), b = Decode(false, zlib, s, o);
            ++cases;
            if (a.ok) ++decoded;
            if (a.ok == b.ok && a.why == b.why && a.out == b.out && a.used == b.used) ++same;
            if (!damaged && c % 4 != 1) CHECK(b.ok && b.out == data);
        }
    }
    std::printf("  %d of %d streams decode the same (%d decoded, the rest refused with the same message)\n", same, cases, decoded);
    CHECK(same == cases);
}
void TimeInflate() {
    std::vector<std::uint8_t> big(16u << 20);
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = i % 3 ? static_cast<std::uint8_t>(Next() % 16) : static_cast<std::uint8_t>(i >> 9);
    const std::vector<std::uint8_t> z = okay::ImageWrite::ZlibCompress(big.data(), big.size());
    double best[2] = {1e9, 1e9};
    bool ok[2] = {false, false};
    for (int round = 0; round < 5; ++round)
        for (int k = 0; k < 2; ++k) {
            auto t = std::chrono::steady_clock::now();
            const Decoded d = Decode(k == 0, true, z, okay::inflate::Options{});
            best[k] = std::min(best[k], Seconds(t));
            ok[k] = d.ok && d.out == big;
        }
    std::printf("  zlib %zu -> %zu bytes: engine path %.2f ns/byte, C++ %.2f ns/byte (ratio %.2f; best of 5)\n", z.size(),
                big.size(), best[0] * 1e9 / big.size(), best[1] * 1e9 / big.size(), best[0] / best[1]);
    CHECK(ok[0] && ok[1]);
}

// DEFLATE encoding: okay::ImageWrite::Deflate (OkayScript when built with it) against DeflateCpp: the same bytes on 400
// inputs (every length to 64, then up to 300 KiB: random, repeating and few-valued), each decoded back.
void CompareDeflate() {
    int same = 0, back = 0;
    for (int c = 0; c < 400; ++c) {
        std::vector<std::uint8_t> data(c < 64 ? static_cast<std::size_t>(c) : (c % 25 == 0 ? 70000 + Next() % 230000 : Next() % 9000));
        const unsigned kind = static_cast<unsigned>(c % 3);
        for (std::size_t i = 0; i < data.size(); ++i)
            data[i] = kind == 0 ? static_cast<std::uint8_t>(Next()) : kind == 1 ? static_cast<std::uint8_t>(i % 97) : static_cast<std::uint8_t>(Next() % 4);
        const std::vector<std::uint8_t> a = okay::ImageWrite::Deflate(data.data(), data.size());
        if (a == okay::ImageWrite::DeflateCpp(data.data(), data.size())) ++same;
        std::vector<std::uint8_t> out;
        std::size_t used = 0;
        std::string why;
        if (okay::inflate::RawCpp(a.data(), a.size(), out, okay::inflate::Options{}, used, why) && out == data) ++back;
    }
    std::printf("  %d of 400 inputs encode to the same bytes, %d decode back\n", same, back);
    CHECK(same == 400 && back == 400);
}
void TimeDeflate() {
    std::vector<std::uint8_t> big(8u << 20);
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = i % 5 ? static_cast<std::uint8_t>(Next() % 8) : static_cast<std::uint8_t>(i >> 10);
    double best[2] = {1e9, 1e9};
    std::size_t sizes[2] = {0, 0};
    for (int round = 0; round < 3; ++round)
        for (int k = 0; k < 2; ++k) {
            auto t = std::chrono::steady_clock::now();
            sizes[k] = (k == 0 ? okay::ImageWrite::Deflate(big.data(), big.size()) : okay::ImageWrite::DeflateCpp(big.data(), big.size())).size();
            best[k] = std::min(best[k], Seconds(t));
        }
    std::printf("  %zu -> %zu bytes: engine path %.2f ns/byte, C++ %.2f ns/byte (ratio %.2f; best of 3)\n", big.size(), sizes[0],
                best[0] * 1e9 / big.size(), best[1] * 1e9 / big.size(), best[0] / best[1]);
    CHECK(sizes[0] == sizes[1]);
}
// Brotli: okay::brotli::Decode (OkayScript when built with it) against DecodeCpp on 600 random streams that use every
// part of the format (tests/brotli_writer.hpp RandomStream), each also damaged twice (bits flipped, cut short, a byte
// added), with and without an output cap and trailing bytes allowed: the same success, message, bytes and input count;
// every whole stream decodes to what the writer worked out.
int WordForWriter(int length, std::uint64_t wordId, std::uint8_t* dst) {
    return okay::brotli::detail::DictionaryWord(length, wordId, dst);
}
const brw::DecoderTables kBrotliTables{&okay::brotli::detail::WordBits, &WordForWriter, &okay::brotli::detail::ContextLut};
Decoded DecodeBrotli(bool engine, const std::vector<std::uint8_t>& in, const okay::brotli::Options& o) {
    Decoded d{false, {}, {}, 0};
    d.ok = engine ? okay::brotli::Decode(in.data(), in.size(), d.out, o, d.used, d.why)
                  : okay::brotli::DecodeCpp(in.data(), in.size(), d.out, o, d.used, d.why);
    if (d.ok) d.why.clear();
    return d;
}
void CompareBrotli() {
    brw::StreamRandom rnd{Next() | 1};
    int same = 0, cases = 0, decoded = 0, right = 0;
    for (int c = 0; c < 600; ++c) {
        brw::StreamShape shape;
        shape.bytes = c % 40 == 0 ? 100000 + Next() % 300000 : 1 + Next() % 4000;
        shape.metaBlocks = 1 + static_cast<int>(Next() % 4);
        shape.literalPercent = static_cast<int>(Next() % 101);
        shape.blockSwitches = c % 4 != 0;
        std::vector<std::uint8_t> want;
        std::vector<std::uint8_t> s = brw::RandomStream(rnd, shape, kBrotliTables, &want);
        okay::brotli::Options o;
        if (c % 4 == 1) o.maxOutput = want.size() / 2;
        if (c % 4 == 2) o.allowTrailing = true;
        for (int damaged = 0; damaged < 3; ++damaged) {
            if (damaged && !s.empty()) {
                const auto how = Next() % 3;
                if (how == 0) s[Next() % s.size()] ^= static_cast<std::uint8_t>(1u << (Next() % 8));
                else if (how == 1) s.resize(Next() % s.size());
                else s.push_back(static_cast<std::uint8_t>(Next()));
            }
            const Decoded a = DecodeBrotli(true, s, o), b = DecodeBrotli(false, s, o);
            ++cases;
            if (a.ok) ++decoded;
            if (a.ok == b.ok && a.why == b.why && a.out == b.out && a.used == b.used) ++same;
            if (!damaged && c % 4 != 1 && b.ok && b.out == want) ++right;
        }
    }
    std::printf("  %d of %d streams decode the same (%d decoded, the rest refused with the same message); %d of 450 whole "
                "streams give what was written\n", same, cases, decoded, right);
    CHECK(same == cases);
    CHECK(right == 450);
}
void TimeBrotli() {
    brw::StreamRandom rnd{0xB0B0u};
    brw::StreamShape shape;
    shape.bytes = 16u << 20;
    shape.metaBlocks = 16;
    shape.literalPercent = 60;
    shape.onlyCompressed = true;
    std::vector<std::uint8_t> want;
    const std::vector<std::uint8_t> s = brw::RandomStream(rnd, shape, kBrotliTables, &want);
    double best[2] = {1e9, 1e9};
    bool ok[2] = {false, false};
    for (int round = 0; round < 5; ++round)
        for (int k = 0; k < 2; ++k) {
            auto t = std::chrono::steady_clock::now();
            const Decoded d = DecodeBrotli(k == 0, s, okay::brotli::Options{});
            best[k] = std::min(best[k], Seconds(t));
            ok[k] = d.ok && d.out == want;
        }
    std::printf("  brotli %zu -> %zu bytes: engine path %.2f ns/byte, C++ %.2f ns/byte (ratio %.2f; best of 5)\n", s.size(),
                want.size(), best[0] * 1e9 / want.size(), best[1] * 1e9 / want.size(), best[0] / best[1]);
    CHECK(ok[0] && ok[1]);
}
// Base64: the engine's okay::base64 functions (OkayScript when built with it) against EncodeCpp and the three *Cpp
// decoders on 6,000 random byte strings (both alphabets, with and without padding) and on text for the decoders: the
// encoder's own, the same broken (a character changed, added or removed, '=' added, spaces and line breaks put in)
// and random characters. The same text, bytes and answers; the lenient decoder appends to what the vector held.
std::string Base64Text(okay::base64::Alphabet a) {
    namespace b64 = okay::base64;
    const char* other = "=+/-_ \n\r\t.!~A0z";
    std::vector<std::uint8_t> b(Next() % 80);
    for (auto& x : b) x = static_cast<std::uint8_t>(Next());
    std::string t = b64::EncodeCpp(b.data(), b.size(), a, Next() % 2 != 0);
    switch (Next() % 7) {
    case 0: case 1: break;
    case 2: if (!t.empty()) t[Next() % t.size()] = other[Next() % 16]; break;
    case 3: t.insert(t.begin() + static_cast<long>(Next() % (t.size() + 1)), other[Next() % 16]); break;
    case 4: if (!t.empty()) t.erase(t.begin() + static_cast<long>(Next() % t.size())); break;
    case 5: for (std::size_t i = 20; i < t.size(); i += 21) t.insert(t.begin() + static_cast<long>(i), Next() % 2 ? '\n' : ' '); break;
    default: t.clear(); for (std::size_t i = 0, n = Next() % 50; i < n; ++i) t += static_cast<char>(Next()); break;
    }
    return t;
}
void CompareBase64() {
    namespace b64 = okay::base64;
    int same = 0, cases = 0, accepted = 0;
    for (int c = 0; c < 6000; ++c) {
        const b64::Alphabet a = Next() % 2 ? b64::Alphabet::Url : b64::Alphabet::Standard;
        std::vector<std::uint8_t> b(c < 64 ? static_cast<std::size_t>(c) : Next() % 600);
        for (auto& x : b) x = static_cast<std::uint8_t>(Next());
        const bool pad = Next() % 2 != 0;
        bool ok = b64::Encode(b, a, pad) == b64::EncodeCpp(b.data(), b.size(), a, pad);
        const std::string t = Base64Text(a);
        std::vector<std::uint8_t> x(Next() % 3, 7), y = x;   // the lenient decoder appends
        b64::DecodeLenient(t, x, a);
        b64::DecodeLenientCpp(t.data(), t.size(), y, a);
        ok = ok && x == y;
#if defined(OKAY_OKAYSCRIPT_BASE64)
        // The lenient decoder stays C++ in the engine (Base64.hpp: slower in OkayScript); its OkayScript version is
        // still checked here, called directly.
        std::vector<std::uint8_t> z(t.size() / 4 * 3 + 3);
        z.resize(okay_base64_decode_lenient(t.data(), t.size(), z.data(), z.size(), static_cast<int>(a)));
        ok = ok && y.size() >= z.size() && std::equal(z.begin(), z.end(), y.end() - static_cast<long>(z.size()));
#endif
        x.assign(5, 1); y.assign(3, 2);   // the strict ones replace what was there
        const bool p1 = b64::DecodePadded(t, x, a), p2 = b64::DecodePaddedCpp(t.data(), t.size(), y, a);
        ok = ok && p1 == p2 && x == y;
        x.assign(5, 1); y.assign(3, 2);
        const bool u1 = b64::DecodeUnpadded(t, x, a), u2 = b64::DecodeUnpaddedCpp(t.data(), t.size(), y, a);
        ok = ok && u1 == u2 && x == y;
        accepted += p2 + u2;
        ++cases;
        if (ok) ++same;
    }
    std::printf("  %d of %d cases give the same text, bytes and answers (%d strict decodes accepted)\n", same, cases, accepted);
    CHECK(same == cases);
    CHECK(accepted > 1000);
    std::vector<std::uint8_t> out;
    CHECK(b64::DecodePadded("TWFu", out) && std::string(out.begin(), out.end()) == "Man");   // RFC 4648 section 4's example
    CHECK(b64::Encode(reinterpret_cast<const std::uint8_t*>("foobar"), 6) == "Zm9vYmFy");  // section 10's test vectors
    CHECK(b64::Encode(reinterpret_cast<const std::uint8_t*>("fo"), 2) == "Zm8=");
}
template <class Fn>
void TimePair(const char* name, double bytes, Fn engine, Fn cpp) {
    double best[2] = {1e9, 1e9};
    for (int round = 0; round < 5; ++round)
        for (int k = 0; k < 2; ++k) {
            auto t = std::chrono::steady_clock::now();
            (k == 0 ? engine : cpp)();
            best[k] = std::min(best[k], Seconds(t));
        }
    std::printf("  %-16s engine path %.2f ns/byte, C++ %.2f ns/byte (ratio %.2f; best of 5)\n", name, best[0] * 1e9 / bytes,
                best[1] * 1e9 / bytes, best[0] / best[1]);
}
void TimeBase64() {
    namespace b64 = okay::base64;
    std::vector<std::uint8_t> big(4u << 20);
    for (auto& b : big) b = static_cast<std::uint8_t>(Next());
    const std::string text = b64::EncodeCpp(big.data(), big.size());
    const std::string url = b64::EncodeCpp(big.data(), big.size(), b64::Alphabet::Url, false);
    std::vector<std::uint8_t> out;
    std::size_t sink = 0;
    using F = std::function<void()>;
    TimePair("encode", double(big.size()), F([&] { sink += b64::Encode(big).size(); }),
             F([&] { sink += b64::EncodeCpp(big.data(), big.size()).size(); }));
    TimePair("lenient", double(big.size()), F([&] { out.clear(); b64::DecodeLenient(text, out); sink += out.size(); }),
             F([&] { out.clear(); b64::DecodeLenientCpp(text.data(), text.size(), out); sink += out.size(); }));
    TimePair("padded", double(big.size()), F([&] { sink += b64::DecodePadded(text, out); }),
             F([&] { sink += b64::DecodePaddedCpp(text.data(), text.size(), out); }));
    TimePair("unpadded", double(big.size()), F([&] { sink += b64::DecodeUnpadded(url, out); }),
             F([&] { sink += b64::DecodeUnpaddedCpp(url.data(), url.size(), out); }));
    CHECK(sink > 0);
}

// UTF-8: the whole-text functions of okay::utf8 (OkayScript when built with it) against their *Cpp versions on 6,000
// random texts: well-formed characters of every length mixed with every broken kind (a continuation byte alone, a
// sequence cut short, overlong forms, encoded surrogates, values above U+10FFFF, bytes that never start one) and random
// bytes. The same strings; FromUtf16 also gets lone surrogates.
std::string Utf8Text() {
    std::string s;
    for (std::uint64_t k = 0, parts = Next() % 30; k < parts; ++k) {
        switch (Next() % 9) {
        case 0: s += static_cast<char>(0x80 + Next() % 0x40); break;                                  // continuation alone
        case 1: { std::string c; okay::utf8::Append(c, static_cast<std::uint32_t>(0x800 + Next() % 0x10F000));
                  s += c.substr(0, 1 + Next() % (c.size() - 1)); break; }                              // cut short
        case 2: s += static_cast<char>(0xC0 + Next() % 2); s += static_cast<char>(0x80 + Next() % 0x40); break;  // overlong
        case 3: s += '\xED'; s += static_cast<char>(0xA0 + Next() % 0x20); s += static_cast<char>(0x80); break;  // surrogate
        case 4: s += '\xF4'; s += static_cast<char>(0x90 + Next() % 0x30); s += "\x80\x80"; break;  // above U+10FFFF
        case 5: s += static_cast<char>(Next()); break;                                                // any byte
        default: {                                                                                    // a real character
            const std::uint32_t lens[] = {0x80, 0x800, 0x10000, 0x110000};
            const std::uint32_t cp = static_cast<std::uint32_t>(Next() % lens[Next() % 4]);
            if (cp < 0xD800 || cp > 0xDFFF) okay::utf8::Append(s, cp);
        }
        }
    }
    return s;
}
void CompareUtf8() {
    namespace u8 = okay::utf8;
    int same = 0, cases = 0;
    for (int c = 0; c < 6000; ++c) {
        const std::string s = Utf8Text();
        bool ok = u8::Sanitize(s) == u8::SanitizeCpp(s);
        for (std::size_t start : {std::size_t(0), std::size_t(1), std::size_t(4), std::size_t(30)})
            for (std::size_t count : {std::size_t(0), std::size_t(2), std::size_t(9), std::size_t(-1)})
                ok = ok && u8::Substr(s, start, count) == u8::SubstrCpp(s, start, count);
        for (std::size_t m : {std::size_t(0), std::size_t(1), std::size_t(3), std::size_t(8), s.size() / 2, s.size()})
            ok = ok && u8::TruncateBytes(s, m) == u8::TruncateBytesCpp(s, m);
        ok = ok && u8::ToUtf16(s) == u8::ToUtf16Cpp(s.data(), s.size()) && u8::ToUtf32(s) == u8::ToUtf32Cpp(s);
        std::u16string w = u8::ToUtf16Cpp(s.data(), s.size());
        for (auto& unit : w)
            if (Next() % 8 == 0) unit = static_cast<char16_t>(0xD800 + Next() % 0x800);
        ok = ok && u8::FromUtf16(w) == u8::FromUtf16Cpp(w);
        ok = ok && u8::FromWide(u8::ToWide(u8::SanitizeCpp(s))) == u8::SanitizeCpp(s);   // the wide string round trip
        ++cases;
        if (ok) ++same;
    }
    std::printf("  %d of %d texts give the same strings\n", same, cases);
    CHECK(same == cases);
    CHECK(u8::ToUtf16("\xF0\x9F\x98\x80") == std::u16string(u"\U0001F600"));   // U+1F600 as a surrogate pair (RFC 2781)
}
void TimeUtf8() {
    namespace u8 = okay::utf8;
    std::string good, broken;
    while (good.size() < (4u << 20)) {
        const std::string t = Utf8Text();
        broken += t;
        good += u8::SanitizeCpp(t);
    }
    const std::u16string w = u8::ToUtf16Cpp(good.data(), good.size());
    std::size_t sink = 0;
    using F = std::function<void()>;
    TimePair("sanitize broken", double(broken.size()), F([&] { sink += u8::Sanitize(broken).size(); }), F([&] { sink += u8::SanitizeCpp(broken).size(); }));
    TimePair("sanitize valid", double(good.size()), F([&] { sink += u8::Sanitize(good).size(); }), F([&] { sink += u8::SanitizeCpp(good).size(); }));
    TimePair("substr", double(good.size()), F([&] { sink += u8::Substr(good, 1000, 500000).size(); }),
             F([&] { sink += u8::SubstrCpp(good, 1000, 500000).size(); }));
    TimePair("truncate_bytes", double(good.size()), F([&] { sink += u8::TruncateBytes(good, good.size() - 9).size(); }),
             F([&] { sink += u8::TruncateBytesCpp(good, good.size() - 9).size(); }));
    TimePair("to_utf16", double(good.size()), F([&] { sink += u8::ToUtf16(good).size(); }),
             F([&] { sink += u8::ToUtf16Cpp(good.data(), good.size()).size(); }));
    TimePair("from_utf16", double(good.size()), F([&] { sink += u8::FromUtf16(w).size(); }), F([&] { sink += u8::FromUtf16Cpp(w).size(); }));
    TimePair("to_utf32", double(good.size()), F([&] { sink += u8::ToUtf32(good).size(); }), F([&] { sink += u8::ToUtf32Cpp(good).size(); }));
    CHECK(sink > 0);
}

// ---- Input (okay/Input/InputLogic.hpp): the engine's path (OkayScript in a build with OKAY_OKAYSCRIPT_INPUT) against
// the C++ versions on random touch frames and key layouts; then the time of the engine's own functions on a scene with
// each version (the build has both and chooses when it starts: inputlogic::UseOkayScript).
float RandF(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(Next() >> 40) / static_cast<float>(1u << 24); }

void CompareInput() {
    namespace il = okay::inputlogic;
    il::SetUseOkayScript(true);   // the dispatching functions below run the OkayScript version (in a build that has it)
    int frames = 0, same = 0;
    for (int scene = 0; scene < 400; ++scene) {
        std::vector<il::TouchControlState> a(1 + Next() % 6);
        for (auto& c : a) {
            c = il::TouchControlState{};
            c.kind = static_cast<int>(Next() % 3);
            c.originX = RandF(0.0f, 800.0f); c.originY = RandF(0.0f, 600.0f);
            c.sizeX = RandF(30.0f, 200.0f); c.sizeY = RandF(30.0f, 200.0f);
            c.deadZone = RandF(-0.2f, 1.2f);
            c.floating = Next() % 2; c.diagonals = Next() % 2;
        }
        std::vector<il::TouchControlState> b = a;
        for (int f = 0; f < 60; ++f, ++frames) {
            std::vector<il::TouchFinger> fingers(Next() % 4);
            for (std::size_t i = 0; i < fingers.size(); ++i) {
                const auto& c = a[Next() % a.size()];
                fingers[i] = il::TouchFinger{static_cast<long long>(1 + i), c.originX + c.sizeX * RandF(-0.2f, 1.2f),
                                             c.originY + c.sizeY * RandF(-0.2f, 1.2f), static_cast<unsigned char>(Next() % 3 == 0),
                                             static_cast<unsigned char>(Next() % 5 == 0)};
            }
            il::TouchPointer p{RandF(0.0f, 900.0f), RandF(0.0f, 700.0f), static_cast<unsigned char>(Next() % 2),
                               static_cast<unsigned char>(Next() % 3 == 0), static_cast<unsigned char>(Next() % 5 == 0), 0};
            std::vector<long long> u1(2 * a.size()), c1(2 * a.size()), u2(2 * a.size()), c2(2 * a.size());
            const long long n1 = il::TouchSample(fingers.data(), (long long)fingers.size(), a.data(), (long long)a.size(), p, u1.data(), c1.data());
            const long long n2 = il::TouchSampleCpp(fingers.data(), (long long)fingers.size(), b.data(), (long long)b.size(), p, u2.data(), c2.data());
            bool ok = n1 == n2 && std::equal(c1.begin(), c1.begin() + n1, c2.begin());
            for (std::size_t i = 0; i < a.size(); ++i) ok = ok && std::memcmp(&a[i], &b[i], sizeof a[i]) == 0;
            if (ok) ++same;
            b = a;
        }
    }
    std::printf("  %d of %d touch frames the same (controls, bit for bit, and claims)\n", same, frames);
    CHECK(same == frames);

    int keys = 0, keysSame = 0;
    for (int k = 0; k < 300; ++k)
        for (int c = -128; c < 128; ++c)
            for (int pos = 0; pos < 2; ++pos, ++keys)
                if (il::KeyForLetter(k, static_cast<char>(c), pos != 0) == il::KeyForLetterCpp(k, static_cast<char>(c), pos != 0)) ++keysSame;
    int held = 0, heldSame = 0;
    for (int i = 0; i < 2000; ++i, ++held) {
        bool down[512];
        int layout[256];
        for (bool& d : down) d = Next() % 4 == 0;
        for (int& l : layout) l = static_cast<int>(Next() % 260);
        auto isHeld = [&](int key) { return key >= 0 && key < 512 && down[key]; };
        auto charKey = [&](char c) { return layout[static_cast<unsigned char>(c)]; };
        char x[3 * il::kMaxChars], y[3 * il::kMaxChars];
        const int nx = il::HeldMainKeys(isHeld, charKey, i % 2 == 0, x), ny = il::HeldMainKeysCpp(isHeld, charKey, i % 2 == 0, y);
        const int ex = il::ExtendedKeys(isHeld, x + nx), ey = il::ExtendedKeysCpp(isHeld, y + ny);
        const int key = static_cast<int>(Next() % 300);
        const int tx = il::TapChars(key, charKey, x + nx + ex), ty = il::TapCharsCpp(key, charKey, y + ny + ey);
        if (nx == ny && ex == ey && tx == ty && std::memcmp(x, y, static_cast<std::size_t>(nx + ex + tx)) == 0) ++heldSame;
    }
    std::printf("  %d of %d letter keys and %d of %d key sets (held, extended, one press) the same\n", keysSame, keys, heldSame, held);
    CHECK(keysSame == keys);
    CHECK(heldSame == held);
    il::SetUseOkayScript(false);
}

void TimeInput() {
    using namespace okay;
    UICanvas::Set(1280, 720);
    Input::SetTouchScreen(true);
    Scene scene("input-time");
    scene.physicsEnabled = false;
    for (int i = 0; i < 200; ++i) scene.CreateGameObject("Prop");
    for (int i = 0; i < 3; ++i) scene.CreateGameObject("Stick")->AddComponent<VirtualJoystick>()->position = {40.0f + 300.0f * i, -40.0f};
    for (int i = 0; i < 3; ++i) scene.CreateGameObject("Pad")->AddComponent<TouchDPad>()->position = {220.0f + 300.0f * i, -40.0f};
    for (int i = 0; i < 2; ++i) scene.CreateGameObject("Button")->AddComponent<TouchButton>()->position = {-40.0f - 200.0f * i, -40.0f};
    GameObject* player = scene.CreateGameObject("Player");
    player->tag = "Player";
    player->AddComponent<Inventory>();
    player->AddComponent<InventoryUI>()->toggleKey = 'e';
    Input::FeedTouch(1, 0, {120, 600});
    Input::FeedTouch(2, 0, {300, 610});
    Input::FeedKeys({'e'});
    const int kRounds = 2000;
    long long sink = 0;
    for (int version = 0; version < 2; ++version) {
    inputlogic::SetUseOkayScript(version == 1);
    double best[3] = {1e9, 1e9, 1e9};
    for (int round = 0; round < 5; ++round) {
        auto t = std::chrono::steady_clock::now();
        for (int r = 0; r < kRounds; ++r) TouchControls::Sample(scene);
        best[0] = std::min(best[0], Seconds(t));
        t = std::chrono::steady_clock::now();
        for (int r = 0; r < kRounds; ++r) sink += LeanKeyTaken(&scene, r % 2 ? 'e' : 'q') ? 1 : 0;
        best[1] = std::min(best[1], Seconds(t));
        t = std::chrono::steady_clock::now();
        for (int r = 0; r < kRounds; ++r) {
            std::vector<char> down;
            auto heldKey = [r](platform::Key k) { return ((int)k + r) % 7 == 0; };
            AppendHeldMainKeys(heldKey, [](char c) { return KeyForLetter(platform::Key::Unknown, c); }, false, down);
            AppendExtendedKeys(heldKey, down);
            sink += static_cast<long long>(down.size());
        }
        best[2] = std::min(best[2], Seconds(t));
    }
    std::printf("  input glue %s: TouchControls::Sample %.0f ns, LeanKeyTaken %.0f ns, held keys %.0f ns (a 210-object "
                "scene, 8 controls, 2 fingers; best of 5)\n",
                inputlogic::ImplementationName(), best[0] * 1e9 / kRounds, best[1] * 1e9 / kRounds, best[2] * 1e9 / kRounds);
    }
    inputlogic::SetUseOkayScript(false);
    Input::FeedKeys({});
    Input::FeedTouch(1, 2, {120, 600});
    Input::FeedTouch(2, 2, {300, 610});
    CHECK(sink > 0);
}

// ---- Animation (okay/Animation/AnimationLogic.hpp, HumanoidMotion): the engine's path (OkayScript when the build has it
// and it is switched on here) against the C++ versions. The curves use no C library function, so they must be the same
// bits; the motion uses sin, cos, atan2, acos and pow, whose last bit is the C library's own (okay.math's are correctly
// rounded or within 1 ulp), so the poses must agree within a bound, which the line prints. The interop test
// (tests/okayscript_compare/interop/animation_compare.cpp) checks them bit for bit with the same math on both sides.
// RandF: the one the Input section above defines.

void CompareAnimation() {
    namespace hm = okay::HumanoidMotion;
    okay::animlogic::SetUseOkayScript(true);
    int curves = 0, same = 0, reduced = 0, reducedSame = 0;
    for (int c = 0; c < 3000; ++c) {
        okay::AnimationCurve curve;
        curve.smooth = Next() % 2 == 0;
        curve.wrap = static_cast<okay::AnimationCurve::Wrap>(Next() % 3);
        float t = RandF(-3.0f, 3.0f), v = RandF(-5.0f, 5.0f);
        const int n = static_cast<int>(Next() % 30);
        for (int k = 0; k < n; ++k) {
            t += Next() % 8 == 0 ? 0.0f : RandF(0.001f, 1.0f);
            if (Next() % 3 != 0) v = RandF(-5.0f, 5.0f);
            curve.AddKey(t, v);
        }
        for (int r = 0; r < 40; ++r, ++curves) {
            const float at = RandF(-10.0f, 15.0f);
            const float a = curve.Evaluate(at);
            const float b = okay::animlogic::CurveEvaluateCpp(curve.Keys().data(), static_cast<long long>(curve.Count()),
                                                              static_cast<int>(curve.wrap), curve.smooth, at);
            if (a == b || (a != a && b != b)) ++same;
        }
        okay::AnimationCurve lin = curve;
        lin.smooth = false;
        std::vector<long long> keep(curve.Count() + 1);
        const long long m = okay::animlogic::CurveReduceCpp(curve.Keys().data(), static_cast<long long>(curve.Count()), false,
                                                            0.05f, keep.data());
        const std::size_t removed = lin.Reduce(0.05f);
        ++reduced;
        if ((m < 0 && removed == 0) || (m >= 0 && removed == curve.Count() - static_cast<std::size_t>(m) &&
                                        lin.Count() == static_cast<std::size_t>(m)))
            ++reducedSame;
    }
    std::printf("  %d of %d curve readings the same bits, %d of %d reductions the same\n", same, curves, reducedSame, reduced);
    CHECK(same == curves);
    CHECK(reducedSame == reduced);

    // The motion, with the engine's C library on the C++ side.
    float worstAngle = 0.0f, worstHip = 0.0f;
    int poses = 0, exact = 0;
    std::vector<okay::Vec3> a, b;
    for (int i = 0; i < 20000; ++i, ++poses) {
        static const int states[] = {1, 2, 3, 4, 5, 6, 7, 9, 12, 13, 14, 15, 17, 18, 19};
        const int state = states[Next() % 15];
        hm::Inputs in;
        in.speed = Next() % 5 == 0 ? -1.0f : RandF(0.0f, 9.0f);
        in.phase = RandF(0.0f, 1.0f);
        in.runW = Next() % 3 == 0 ? RandF(0.0f, 1.0f) : (state == 3 ? 1.0f : 0.0f);
        in.travelYaw = RandF(-120.0f, 120.0f);
        in.lowerYaw = RandF(-40.0f, 40.0f);
        in.landK = Next() % 3 == 0 ? RandF(0.0f, 1.0f) : 0.0f;
        const float t = RandF(0.0f, 60.0f);
        hm::Pose(state, t, in, a);
        hm::cpp::Pose(state, t, in, b);
        bool all = true;
        for (std::size_t k = 0; k < a.size(); ++k) {
            const float d = std::fmax(std::fabs(a[k].x - b[k].x), std::fmax(std::fabs(a[k].y - b[k].y), std::fabs(a[k].z - b[k].z)));
            worstAngle = std::fmax(worstAngle, d);
            all = all && a[k].x == b[k].x && a[k].y == b[k].y && a[k].z == b[k].z;
        }
        if (all) ++exact;
        worstHip = std::fmax(worstHip, std::fabs(hm::HipY(state, in) - hm::cpp::HipY(state, in)));
    }
    okay::animlogic::SetUseOkayScript(false);
    std::printf("  %d of %d poses the same bits; largest difference %.6f degrees, hips %.7f rig units (C library "
                "against okay.math)\n", exact, poses, worstAngle, worstHip);
    CHECK(worstAngle < 0.05f);
    CHECK(worstHip < 0.0005f);
}

// The time of the engine's own functions, with the C++ and then the OkayScript version.
void TimeAnimation() {
    namespace hm = okay::HumanoidMotion;
    okay::AnimationCurve curve;
    for (int i = 0; i < 300; ++i) curve.AddKey(static_cast<float>(i) / 30.0f, std::sin(static_cast<float>(i) * 0.1f));
    curve.wrap = okay::AnimationCurve::Wrap::Loop;
    const int kCurve = 400000, kPoses = 20000;
    for (int version = 0; version < 2; ++version) {
        okay::animlogic::SetUseOkayScript(version == 1);
        double best[2] = {1e9, 1e9};
        float sink = 0.0f;
        std::vector<okay::Vec3> pose;
        for (int round = 0; round < 5; ++round) {
            auto t = std::chrono::steady_clock::now();
            for (int r = 0; r < kCurve; ++r) sink += curve.Evaluate(static_cast<float>(r) * 0.00731f);
            best[0] = std::min(best[0], Seconds(t));
            t = std::chrono::steady_clock::now();
            hm::Inputs in;
            in.speed = 3.0f;
            in.runW = 0.4f;
            for (int r = 0; r < kPoses; ++r) {
                in.phase = static_cast<float>(r) * 0.013f;
                hm::Pose(r % 2 ? 2 : 3, 0.0f, in, pose);
                sink += pose[hm::B_LSHIN].x;
            }
            best[1] = std::min(best[1], Seconds(t));
        }
        std::printf("  animation math %s: AnimationCurve::Evaluate (300 keys, smooth) %.1f ns, HumanoidMotion::Pose "
                    "(walk/run blend) %.0f ns (best of 5)\n",
                    okay::animlogic::ImplementationName(), best[0] * 1e9 / kCurve, best[1] * 1e9 / kPoses);
        CHECK(sink == sink);
    }
    okay::animlogic::SetUseOkayScript(false);
}

// ---- The clip graph (okay/Animation/ClipGraphLogic.hpp): the engine's path against the C++ versions. Blend weights,
// pairs, crossfades and phases use no C library function: the same bits. The slerps and the layer sums use sin, cos
// and acos: within a bound, which the line prints (clipgraph_compare.cpp checks them bit for bit with the same math).
void CompareClipGraph() {
    namespace cl = okay::cliplogic;
    using okay::Quat;
    okay::animlogic::SetUseOkayScript(true);
    auto unit = [] { return cl::QNormalized(Quat{RandF(-1, 1), RandF(-1, 1), RandF(-1, 1), RandF(-1, 1)}); };
    auto qd = [](const Quat& a, const Quat& b) {
        return std::fmax(std::fmax(std::fabs(a.x - b.x), std::fabs(a.y - b.y)), std::fmax(std::fabs(a.z - b.z), std::fabs(a.w - b.w)));
    };
    int n = 0, exact = 0;
    float worst = 0.0f;
    for (int i = 0; i < 20000; ++i) {
        const Quat a = unit(), b = unit();
        const float u = RandF(0.0f, 1.0f);
        const float d = qd(cl::SlerpShort(a, b, u), cl::SlerpShortCpp(a, b, u));
        worst = std::fmax(worst, d);
        cl::Trs ta, tb;
        ta.r = a; tb.r = b; ta.p = okay::Vec3{RandF(-1, 1), 0, 1}; tb.p = okay::Vec3{0, RandF(-1, 1), 2};
        const cl::Trs c1 = cl::Crossfade(ta, tb, u), c2 = cl::CrossfadeCpp(ta, tb, u);
        cl::PoseAccum s1, s2;
        cl::PoseAccumAdd(s1, ta, tb, 0.25f + u, (i & 1) != 0);
        cl::PoseAccumAddCpp(s2, ta, tb, 0.25f + u, (i & 1) != 0);
        cl::PoseAccumAdd(s1, tb, ta, 1.0f - u, (i & 1) != 0);
        cl::PoseAccumAddCpp(s2, tb, ta, 1.0f - u, (i & 1) != 0);
        cl::Trs o1 = ta, o2 = ta;
        cl::PoseAccumApply(s1, o1, u, (i & 1) != 0);
        cl::PoseAccumApplyCpp(s2, o2, u, (i & 1) != 0);
        worst = std::fmax(worst, qd(o1.r, o2.r));
        std::vector<cl::Point2> m;
        const int k = 1 + static_cast<int>(Next() % 7);
        for (int j = 0; j < k; ++j) m.push_back(cl::Point2{RandF(-3, 3), RandF(-3, 3)});
        auto at = [&m](int j) { return m[static_cast<std::size_t>(j)]; };
        std::vector<float> w1(m.size()), w2(m.size());
        const float px = RandF(-4, 4), py = RandF(-4, 4);
        cl::Weights2D(k, at, px, py, w1.data());
        cl::Weights2DCpp(k, at, px, py, w2.data());
        int l1, h1, l2, h2;
        float x1, x2;
        cl::PickMotions(k, at, px, l1, h1, x1);
        cl::PickMotionsCpp(k, at, px, l2, h2, x2);
        const float ph = RandF(-2, 2);
        ++n;
        if (w1 == w2 && l1 == l2 && h1 == h2 && x1 == x2 && c1.r.x == c2.r.x && c1.r.w == c2.r.w && c1.p.x == c2.p.x &&
            s1.q.x == s2.q.x && s1.w == s2.w && cl::AdvanceBlendPhase(ph, u, true) == cl::AdvanceBlendPhaseCpp(ph, u, true) &&
            cl::ExitTimeReached(ph, u, true) == cl::ExitTimeReachedCpp(ph, u, true))
            ++exact;
    }
    okay::animlogic::SetUseOkayScript(false);
    std::printf("  %d of %d blend weights, pairs, crossfades, sums and phases the same bits; slerps and landed sums "
                "within %.9f (C library against okay.math)\n", exact, n, worst);
    CHECK(exact == n);
    CHECK(worst < 1e-5f);
}

// The time of the clip graph's engine functions, with the C++ and then the OkayScript version.
void TimeClipGraph() {
    namespace cl = okay::cliplogic;
    using okay::Quat;
    const Quat qa = cl::QNormalized(Quat{0.1f, 0.2f, 0.3f, 0.9f}), qb = cl::QNormalized(Quat{-0.4f, 0.1f, 0.2f, 0.8f});
    const std::vector<cl::Point2> m = {{0, 0}, {0, -1.4f}, {0, -4}, {-1.4f, 0}, {1.4f, 0}, {0, 1.4f}, {0, 4}};
    auto at = [&m](int j) { return m[static_cast<std::size_t>(j)]; };
    const int kCalls = 400000;
    for (int version = 0; version < 2; ++version) {
        okay::animlogic::SetUseOkayScript(version == 1);
        double best[3] = {1e9, 1e9, 1e9};
        float sink = 0.0f, w[7];
        for (int round = 0; round < 5; ++round) {
            auto t = std::chrono::steady_clock::now();
            for (int r = 0; r < kCalls; ++r) sink += cl::SlerpShort(qa, qb, static_cast<float>(r) * 2.4e-6f).x;
            best[0] = std::min(best[0], Seconds(t));
            t = std::chrono::steady_clock::now();
            for (int r = 0; r < kCalls; ++r) { cl::Weights2D(7, at, static_cast<float>(r) * 1e-6f, -1.0f, w); sink += w[1]; }
            best[1] = std::min(best[1], Seconds(t));
            t = std::chrono::steady_clock::now();
            cl::Trs t1, t2;
            t1.r = qa; t2.r = qb;
            for (int r = 0; r < kCalls; ++r) {
                cl::PoseAccum acc;
                cl::PoseAccumAdd(acc, t1, t1, 0.3f, false);
                cl::PoseAccumAdd(acc, t2, t2, 0.7f, false);
                cl::Trs c = t1;
                cl::PoseAccumApply(acc, c, 0.5f, false);
                sink += c.r.x;
            }
            best[2] = std::min(best[2], Seconds(t));
        }
        std::printf("  clip graph %s: SlerpShort %.1f ns, Weights2D (7 motions) %.1f ns, a bone's two-clip layer blend "
                    "%.1f ns (best of 5)\n", okay::animlogic::ImplementationName(), best[0] * 1e9 / kCalls,
                    best[1] * 1e9 / kCalls, best[2] * 1e9 / kCalls);
        CHECK(sink == sink);
    }
    okay::animlogic::SetUseOkayScript(false);
}
}  // namespace

int main() {
    // OKAY_REQUIRE_OKAYSCRIPT_SYSTEMS=1 (the real-Windows run, .github/workflows/windows-tests.yml): a build without
    // every OkayScript system would compare the C++ with itself, so it fails instead.
    const char* require = std::getenv("OKAY_REQUIRE_OKAYSCRIPT_SYSTEMS");
    if (require && std::string(require) == "1") {
        RUN_SUITE("Every OkayScript system is built in");
#if defined(OKAY_OKAYSCRIPT_CHECKSUMS) && defined(OKAY_OKAYSCRIPT_INFLATE) && defined(OKAY_OKAYSCRIPT_DEFLATE) && \
    defined(OKAY_OKAYSCRIPT_BROTLI) && defined(OKAY_OKAYSCRIPT_BASE64) && defined(OKAY_OKAYSCRIPT_UTF8)
        CHECK(true);
#else
        std::printf("  this build has the C++ fallback for at least one system\n");
        CHECK(false);
#endif
    }
#if defined(OKAY_OKAYSCRIPT_CHECKSUMS)
    std::printf("CHECKSUMS: OkayScript (okayscript/engine/core/checksum.okay)\n");
#else
    std::printf("CHECKSUMS: C++ fallback (this build has no OkayScript systems)\n");
#endif
    const auto* nine = reinterpret_cast<const std::uint8_t*>("123456789");
    RUN_SUITE("CRC-32: OkayScript against C++");
    CompareRandom("CRC-32", Crc, CrcCpp, 0u);
    // "123456789" is 0xCBF43926: the check value of the CRC-32 used by PNG, gzip and ZIP.
    CHECK(okay::ImageWrite::Crc32(nine, 9) == 0xCBF43926u);
    CHECK(okay::ImageWrite::Crc32(nullptr, 0) == 0u);
    RUN_SUITE("CRC-32: time over 16 MiB");
    Time(Crc, CrcCpp, 0u);
    RUN_SUITE("Adler-32: OkayScript against C++");
    CompareRandom("Adler-32", Adler, AdlerCpp, 1u);
    // "Wikipedia" is 0x11E60398 (RFC 1950's two sums worked by hand: 920 and 4582); nothing is 1.
    CHECK(okay::ImageWrite::Adler32(reinterpret_cast<const std::uint8_t*>("Wikipedia"), 9) == 0x11E60398u);
    CHECK(okay::ImageWrite::Adler32(nullptr, 0) == 1u);
    CHECK(okay::ImageWrite::Adler32(nine, 9) == 0x091E01DEu);
    RUN_SUITE("Adler-32: time over 16 MiB");
    Time(Adler, AdlerCpp, 1u);
#if defined(OKAY_OKAYSCRIPT_INFLATE)
    std::printf("INFLATE: OkayScript (okayscript/engine/core/inflate.okay)\n");
#else
    std::printf("INFLATE: C++ fallback\n");
#endif
    RUN_SUITE("Inflate: OkayScript against C++");
    CompareInflate();
    RUN_SUITE("Inflate: time over 16 MiB");
    TimeInflate();
#if defined(OKAY_OKAYSCRIPT_DEFLATE)
    std::printf("DEFLATE: OkayScript (okayscript/engine/core/deflate.okay)\n");
#else
    std::printf("DEFLATE: C++ fallback\n");
#endif
    RUN_SUITE("Deflate: OkayScript against C++");
    CompareDeflate();
    RUN_SUITE("Deflate: time over 8 MiB");
    TimeDeflate();
#if defined(OKAY_OKAYSCRIPT_BROTLI)
    std::printf("BROTLI: OkayScript (okayscript/engine/core/brotli.okay)\n");
#else
    std::printf("BROTLI: C++ fallback\n");
#endif
    RUN_SUITE("Brotli: OkayScript against C++");
    CompareBrotli();
    RUN_SUITE("Brotli: time over 16 MiB");
    TimeBrotli();
#if defined(OKAY_OKAYSCRIPT_BASE64)
    std::printf("BASE64: OkayScript (okayscript/engine/core/base64.okay)\n");
#else
    std::printf("BASE64: C++ fallback\n");
#endif
    RUN_SUITE("Base64: OkayScript against C++");
    CompareBase64();
    RUN_SUITE("Base64: time over 4 MiB");
    TimeBase64();
#if defined(OKAY_OKAYSCRIPT_UTF8)
    std::printf("UTF8: OkayScript (okayscript/engine/core/utf8.okay)\n");
#else
    std::printf("UTF8: C++ fallback\n");
#endif
    RUN_SUITE("UTF-8: OkayScript against C++");
    CompareUtf8();
    RUN_SUITE("UTF-8: time over 4 MiB");
    TimeUtf8();
#if defined(OKAY_OKAYSCRIPT_INPUT)
    std::printf("INPUT: OkayScript (okayscript/engine/input/input.okay) and C++, chosen at start (OKAY_OKAYSCRIPT_INPUT=1)\n");
#else
    std::printf("INPUT: C++ only (this build has no OkayScript systems)\n");
#endif
    RUN_SUITE("Input: OkayScript against C++");
    CompareInput();
    RUN_SUITE("Input: time of the engine's functions");
    TimeInput();
#if defined(OKAY_OKAYSCRIPT_ANIMATION)
    std::printf("ANIMATION: OkayScript (okayscript/engine/animation/animation.okay) and C++, chosen at start (OKAY_OKAYSCRIPT_ANIMATION=1)\n");
#else
    std::printf("ANIMATION: C++ fallback\n");
#endif
    RUN_SUITE("Animation: OkayScript against C++");
    CompareAnimation();
    RUN_SUITE("Animation: time of the engine's functions");
    TimeAnimation();
    RUN_SUITE("Clip graph: OkayScript against C++");
    CompareClipGraph();
    RUN_SUITE("Clip graph: time of the engine's functions");
    TimeClipGraph();
    TEST_MAIN_RESULT();
}
