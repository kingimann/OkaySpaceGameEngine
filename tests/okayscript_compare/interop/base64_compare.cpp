// A comparative port (docs/scripting/okayscript_systems_design.md section 59): the engine's Base64
// (engine/include/okay/Core/Base64.hpp, okay::base64) against its OkayScript port (okayscript/engine/core/base64.okay,
// compiled with `okayscript build --emit obj` and linked here). Encode on random bytes (both alphabets, with and
// without padding), and the three decoders on the encoder's own text, on that text broken in random ways (a character
// changed, added or removed, '=' moved, spaces and line breaks put in) and on random characters: the same bytes, the
// same lengths and the same true/false. With OKAY_INTEROP_TIMING=1 it also times both. Our own code.
#include "c_abi.hpp"
#include "okay/Core/Base64.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace b64 = okay::base64;

extern "C" {
OKAY_C uint64_t okay_base64_encode(const uint8_t* p, uint64_t n, uint8_t* out, uint64_t room, int32_t alphabet, bool pad);
OKAY_C uint64_t okay_base64_decode_lenient(const char* text, uint64_t n, uint8_t* out, uint64_t room, int32_t alphabet);
OKAY_C bool okay_base64_decode_padded(const char* text, uint64_t n, uint8_t* out, uint64_t room, uint64_t* written, int32_t alphabet);
OKAY_C bool okay_base64_decode_unpadded(const char* text, uint64_t n, uint8_t* out, uint64_t room, uint64_t* written, int32_t alphabet);
}

namespace {

InputRandom rnd(0xBB67AE8584CAA73BULL);

std::vector<uint8_t> Bytes(size_t n) {
    std::vector<uint8_t> b(n);
    for (auto& x : b) x = uint8_t(rnd.Next() >> 56);
    return b;
}

// Text for the decoders: good text, good text broken in one of several ways, or random characters.
std::string Text(b64::Alphabet a) {
    const char* other = "=+/-_ \n\r\t.!~A0z";
    std::vector<uint8_t> b = Bytes(rnd.Below(60));
    bool pad = rnd.Below(2) != 0;
    std::string t = b64::EncodeCpp(b.data(), b.size(), a, pad);
    switch (rnd.Below(8)) {
    case 0: case 1: break;                                                                  // as encoded
    case 2: if (!t.empty()) t[rnd.Below(uint32_t(t.size()))] = other[rnd.Below(16)]; break; // one changed
    case 3: t.insert(t.begin() + rnd.Below(uint32_t(t.size() + 1)), other[rnd.Below(16)]); break;  // one added
    case 4: if (!t.empty()) t.erase(t.begin() + rnd.Below(uint32_t(t.size()))); break;     // one removed
    case 5:                                                                                 // line breaks and spaces
        for (size_t i = 76; i < t.size(); i += 77) t.insert(t.begin() + i, rnd.Below(2) ? '\n' : ' ');
        break;
    case 6: t += "="; break;                                                                // padding added
    default: {                                                                              // random characters
        t.clear();
        for (uint32_t i = 0, n = rnd.Below(40); i < n; ++i) t += char(rnd.Below(2) ? b64::Chars(a)[rnd.Below(64)] : char(rnd.Next() >> 56));
    }
    }
    return t;
}

}  // namespace

int main() {
    constexpr int kCount = 50000;
    std::vector<uint8_t> out(1 << 16);
    int bad = 0;
    for (int i = 0; i < kCount; ++i) {
        std::vector<uint8_t> b = Bytes(i < 64 ? size_t(i) : rnd.Below(300));
        b64::Alphabet a = rnd.Below(2) ? b64::Alphabet::Url : b64::Alphabet::Standard;
        bool pad = rnd.Below(2) != 0;
        std::string want = b64::EncodeCpp(b.data(), b.size(), a, pad);
        uint64_t n = okay_base64_encode(b.data(), b.size(), out.data(), out.size(), int32_t(a), pad);
        if (std::string(out.begin(), out.begin() + long(n)) != want) {
            if (bad < 5) std::printf("  encode #%d: C++ %s, OkayScript %.*s\n", i, want.c_str(), int(n), (const char*)out.data());
            ++bad;
        }
    }
    ReportCount("encode", kCount, bad);

    std::vector<std::string> texts;
    std::vector<b64::Alphabet> alphabets;
    for (int i = 0; i < kCount; ++i) {
        alphabets.push_back(rnd.Below(2) ? b64::Alphabet::Url : b64::Alphabet::Standard);
        texts.push_back(Text(alphabets.back()));
    }
    int accepted = 0;
    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        std::vector<uint8_t> want;
        b64::DecodeLenientCpp(texts[i].data(), texts[i].size(), want, alphabets[i]);
        uint64_t n = okay_base64_decode_lenient(texts[i].data(), texts[i].size(), out.data(), out.size(), int32_t(alphabets[i]));
        if (std::vector<uint8_t>(out.begin(), out.begin() + long(n)) != want) ++bad;
    }
    ReportCount("decode lenient", kCount, bad);
    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        std::vector<uint8_t> want;
        bool ok = b64::DecodePaddedCpp(texts[i].data(), texts[i].size(), want, alphabets[i]);
        uint64_t n = 0;
        bool got = okay_base64_decode_padded(texts[i].data(), texts[i].size(), out.data(), out.size(), &n, int32_t(alphabets[i]));
        accepted += ok;
        // On success the bytes must match; on failure only the answer (the C++ leaves what it had decoded, as does
        // the port, so those are compared too).
        if (ok != got || std::vector<uint8_t>(out.begin(), out.begin() + long(n)) != want) ++bad;
    }
    ReportCount("decode padded", kCount, bad);
    std::printf("  (padded: %s of the texts accepted)\n", accepted > 1000 && accepted < kCount - 1000 ? "some" : "too few or too many");
    accepted = 0;
    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        std::vector<uint8_t> want;
        bool ok = b64::DecodeUnpaddedCpp(texts[i].data(), texts[i].size(), want, alphabets[i]);
        uint64_t n = 0;
        bool got = okay_base64_decode_unpadded(texts[i].data(), texts[i].size(), out.data(), out.size(), &n, int32_t(alphabets[i]));
        accepted += ok;
        if (ok != got || std::vector<uint8_t>(out.begin(), out.begin() + long(n)) != want) ++bad;
    }
    ReportCount("decode unpadded", kCount, bad);
    std::printf("  (unpadded: %s of the texts accepted)\n", accepted > 1000 && accepted < kCount - 1000 ? "some" : "too few or too many");

    if (TimingWanted()) {
        std::vector<uint8_t> big = Bytes(1 << 20);
        std::string text = b64::EncodeCpp(big.data(), big.size());
        std::vector<uint8_t> dec, buf(text.size() + 16);
        volatile uint64_t sink = 0;
        double a = BestSeconds([&] { sink = b64::EncodeCpp(big.data(), big.size()).size(); });
        double b = BestSeconds([&] { sink = okay_base64_encode(big.data(), big.size(), buf.data(), buf.size(), 0, true); });
        TimingLine("encode 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { dec.clear(); b64::DecodeLenientCpp(text.data(), text.size(), dec); sink = dec.size(); });
        b = BestSeconds([&] { sink = okay_base64_decode_lenient(text.data(), text.size(), buf.data(), buf.size(), 0); });
        TimingLine("lenient 1 MiB", a, b, double(big.size()), "byte");
        a = BestSeconds([&] { sink = b64::DecodePaddedCpp(text.data(), text.size(), dec); });
        b = BestSeconds([&] { uint64_t n; sink = okay_base64_decode_padded(text.data(), text.size(), buf.data(), buf.size(), &n, 0); });
        TimingLine("padded 1 MiB", a, b, double(big.size()), "byte");
        std::string url = b64::EncodeCpp(big.data(), big.size(), b64::Alphabet::Url, false);
        a = BestSeconds([&] { sink = b64::DecodeUnpaddedCpp(url.data(), url.size(), dec, b64::Alphabet::Url); });
        b = BestSeconds([&] { uint64_t n; sink = okay_base64_decode_unpadded(url.data(), url.size(), buf.data(), buf.size(), &n, 1); });
        TimingLine("unpadded 1 MiB", a, b, double(big.size()), "byte");
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
