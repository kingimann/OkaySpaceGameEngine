// The engine's FLAC decoder (engine/src/Audio/FlacDecoder.cpp: DecodeFlac and FlacStream) against its OkayScript port
// (okayscript/engine/audio/flac.okay through flac_c.okay, compiled with `okayscript build --emit obj` and linked here).
// The files are made up here from the FLAC format specification by a small writer of our own: STREAMINFO with known
// and unknown lengths, other metadata blocks, an ID3v2 tag in front now and then, frames with every block-size,
// sample-rate, channel and bits-per-sample code, constant, verbatim, fixed (orders 0-4) and LPC (orders 1-32)
// subframes with wasted bits, Rice partitions of every order with 4 and 5-bit parameters and escapes, residuals large
// enough to wrap; and damaged: bad CRCs, garbage between frames, cut files, flipped bits, noise. DecodeFlac must give
// the same result (or error text), rate, channels and every sample's bits; FlacStream (over the same bytes) must give
// the same answers to a random mix of Read and Seek calls. With OKAY_INTEROP_TIMING=1 it also times decoding on both
// sides. Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Audio/AudioByteSource.cpp"   // the memory source (standard library only)
#include "../../../engine/src/Audio/FlacDecoder.cpp"       // the decoder (standard library only)

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

struct FlacInfo {
    int32_t sampleRate, channels;
    uint64_t samples;
};

extern "C" {
OKAY_C int32_t okay_flac_decode(const uint8_t* data, uint64_t n, float* out, uint64_t room, FlacInfo* info);
OKAY_C uint64_t okay_flac_message(int32_t code, char* buf, uint64_t cap);
OKAY_C uint64_t okay_flac_stream_open(const uint8_t* data, uint64_t n, int32_t* error);
OKAY_C void okay_flac_stream_close(uint64_t h);
OKAY_C int32_t okay_flac_stream_rate(uint64_t h);
OKAY_C int32_t okay_flac_stream_channels(uint64_t h);
OKAY_C int64_t okay_flac_stream_total(uint64_t h);
OKAY_C uint64_t okay_flac_stream_read(uint64_t h, float* dst, uint64_t room, uint64_t maxFrames);
OKAY_C bool okay_flac_stream_seek(uint64_t h, int64_t frame);
}

namespace {

InputRandom rnd(0xF1AC0FF1CEULL);

std::string Message(int32_t code) {
    char buf[128];
    const uint64_t n = okay_flac_message(code, buf, sizeof buf);
    return std::string(buf, size_t(n < sizeof buf ? n : sizeof buf));
}

using Bytes = std::vector<unsigned char>;

// Bits, most significant first.
struct Writer {
    Bytes b;
    int used = 0;   // bits used in the last byte (0: start a new one)
    void Put(uint64_t v, int n) {
        for (int i = n - 1; i >= 0; --i) {
            if (used == 0) b.push_back(0);
            if ((v >> i) & 1) b.back() |= (unsigned char)(0x80u >> used);
            used = (used + 1) & 7;
        }
    }
    void PutSigned(int64_t v, int n) { Put(uint64_t(v) & (n >= 64 ? ~0ull : ((1ull << n) - 1)), n); }
    void Align() { used = 0; }
};

// FLAC's CRC-8 (x^8 + x^2 + x + 1) and CRC-16 (x^16 + x^15 + x^2 + 1), most significant bit first, start 0.
unsigned Crc(const Bytes& b, size_t from, size_t to, unsigned poly, int width) {
    unsigned crc = 0;
    const unsigned top = 1u << (width - 1), mask = (width == 32) ? ~0u : ((1u << width) - 1);
    for (size_t i = from; i < to; ++i) {
        crc ^= unsigned(b[i]) << (width - 8);
        for (int k = 0; k < 8; ++k) crc = ((crc & top) ? (crc << 1) ^ poly : crc << 1) & mask;
    }
    return crc;
}

void PutUtf8(Writer& w, uint64_t v) {
    if (v < 0x80) { w.Put(v, 8); return; }
    int extra = v < 0x800 ? 1 : v < 0x10000 ? 2 : v < 0x200000 ? 3 : v < 0x4000000 ? 4 : v < 0x80000000ull ? 5 : 6;
    static const unsigned lead[7] = {0, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE};
    w.Put(lead[extra] | (extra == 6 ? 0 : unsigned(v >> (6 * extra))), 8);
    for (int i = extra - 1; i >= 0; --i) w.Put(0x80 | ((v >> (6 * i)) & 0x3F), 8);
}

int64_t SmallSigned(int bits) {   // a value that fits in `bits` signed bits, usually small
    if (bits <= 1) return 0;
    const int use = rnd.Below(4) == 0 ? bits : 1 + int(rnd.Below(unsigned(bits < 12 ? bits : 12)));
    const int64_t half = int64_t(1) << (use - 1);
    return int64_t(rnd.Next() % uint64_t(2 * half)) - half;
}

// A residual for `block` samples after `order` warm-up samples.
void PutResidual(Writer& w, int block, int order) {
    const int method = rnd.Below(6) == 0 ? 1 : 0;
    const int paramBits = method == 0 ? 4 : 5;
    int porder = int(rnd.Below(5));
    if (rnd.Below(20) == 0) porder = int(rnd.Below(16));
    while (porder > 0 && ((block >> porder) <= order || (block % (1 << porder)) != 0) && rnd.Below(20) != 0) --porder;
    w.Put(unsigned(method), 2);
    w.Put(unsigned(porder), 4);
    const int parts = 1 << porder;
    for (int p = 0; p < parts; ++p) {
        int n = porder == 0 ? block - order : (block >> porder);
        if (porder > 0 && p == 0) n -= order;
        if (n < 0) n = 0;
        if (rnd.Below(12) == 0) {   // escaped: plain signed numbers of `width` bits
            w.Put((1u << paramBits) - 1, paramBits);
            const int width = int(rnd.Below(rnd.Below(10) == 0 ? 33 : 20));
            w.Put(unsigned(width), 5);
            for (int i = 0; i < n; ++i) if (width > 0) w.PutSigned(SmallSigned(width), width);
        } else {
            const int param = int(rnd.Below(unsigned((1 << paramBits) - 1)));
            w.Put(unsigned(param), paramBits);
            for (int i = 0; i < n; ++i) {
                int64_t v = SmallSigned(param + 3);
                if (rnd.Below(2000) == 0) v = rnd.Below(2) ? 0x7FFFFFFF : -0x7FFFFFFF;   // wraps the sum
                const uint64_t u = v >= 0 ? uint64_t(v) * 2 : uint64_t(-v) * 2 - 1;
                const uint64_t q = u >> param;
                if (q > 5000) {   // too long to write out: a zero instead
                    w.Put(1, 1);
                    if (param) w.Put(0, param);
                    continue;
                }
                for (uint64_t k = 0; k < q; ++k) w.Put(0, 1);
                w.Put(1, 1);
                if (param) w.Put(u & ((1ull << param) - 1), param);
            }
        }
    }
}

void PutSubframe(Writer& w, int block, int bps) {
    w.Put(rnd.Below(200) == 0 ? 1 : 0, 1);   // reserved, now and then wrong
    int kind;
    switch (rnd.Below(10)) {
    case 0: kind = 0; break;                                       // constant
    case 1: kind = 1; break;                                       // verbatim
    case 2: case 3: case 4: kind = 8 + int(rnd.Below(5)); break;   // fixed
    case 5: kind = int(rnd.Below(64)); break;                      // anything, reserved kinds too
    default: kind = 32 + int(rnd.Below(rnd.Below(4) == 0 ? 32 : 12)); break;   // LPC
    }
    w.Put(unsigned(kind), 6);
    int wasted = 0;
    if (rnd.Below(8) == 0) {
        wasted = 1 + int(rnd.Below(bps > 2 ? 4 : 1));
        w.Put(1, 1);
        for (int k = 1; k < wasted; ++k) w.Put(0, 1);
        w.Put(1, 1);
    } else {
        w.Put(0, 1);
    }
    const int width = bps - wasted > 0 ? bps - wasted : 1;
    if (kind == 0) { w.PutSigned(SmallSigned(width), width); return; }
    if (kind == 1) { for (int i = 0; i < block; ++i) w.PutSigned(SmallSigned(width), width); return; }
    if ((kind & 0x38) == 0x08 && (kind & 7) <= 4) {
        const int order = kind & 7;
        for (int i = 0; i < order && i < block; ++i) w.PutSigned(SmallSigned(width), width);
        PutResidual(w, block, order);
        return;
    }
    if (kind >= 32) {
        const int order = (kind & 31) + 1;
        for (int i = 0; i < order && i < block; ++i) w.PutSigned(SmallSigned(width), width);
        const int prec = 1 + int(rnd.Below(15));
        w.Put(rnd.Below(100) == 0 ? 15 : unsigned(prec - 1), 4);
        const int shift = rnd.Below(50) == 0 ? -int(rnd.Below(16)) - 1 : int(rnd.Below(16));
        w.Put(unsigned(shift) & 31, 5);
        for (int j = 0; j < order; ++j) w.PutSigned(SmallSigned(prec) / (1 + int(rnd.Below(4))), prec);
        PutResidual(w, block, order);
    }
}

struct Stream {
    int rate, channels, bps;
};

const int kRates[] = {0, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000};
const int kBpsCode[] = {0, 8, 12, 0, 16, 20, 24, 32};

void PutFrame(Bytes& out, const Stream& s, uint64_t number) {
    Writer w;
    const size_t base = 0;
    w.Put(0x3FFE, 14);
    w.Put(rnd.Below(100) == 0 ? 1 : 0, 1);   // reserved
    w.Put(rnd.Below(2), 1);                  // blocking strategy
    int blockCode, block;
    switch (rnd.Below(5)) {
    case 0: blockCode = 1; block = 192; break;
    case 1: blockCode = 2 + int(rnd.Below(4)); block = 576 << (blockCode - 2); break;
    case 2: blockCode = 8 + int(rnd.Below(4)); block = 256 << (blockCode - 8); break;
    case 3: blockCode = 6; block = 1 + int(rnd.Below(256)); break;
    default: blockCode = 7; block = 1 + int(rnd.Below(rnd.Below(10) == 0 ? 20000 : 3000)); break;
    }
    if (rnd.Below(200) == 0) blockCode = 0;   // reserved
    w.Put(unsigned(blockCode), 4);
    int rateCode = 0;
    for (int c = 1; c <= 11; ++c) if (kRates[c] == s.rate && rnd.Below(2)) rateCode = c;
    if (rateCode == 0 && rnd.Below(2)) {
        if (s.rate % 1000 == 0 && s.rate / 1000 < 256) rateCode = 12;
        else if (s.rate < 65536) rateCode = 13;
        else if (s.rate % 10 == 0 && s.rate / 10 < 65536) rateCode = 14;
    }
    if (rnd.Below(200) == 0) rateCode = 15;
    w.Put(unsigned(rateCode), 4);
    int chanCode = s.channels - 1;
    if (s.channels == 2 && rnd.Below(2)) chanCode = 8 + int(rnd.Below(3));
    if (rnd.Below(300) == 0) chanCode = 11 + int(rnd.Below(5));
    w.Put(unsigned(chanCode), 4);
    int bpsCode = 0;
    for (int c = 1; c <= 7; ++c) if (kBpsCode[c] == s.bps && rnd.Below(2)) bpsCode = c;
    if (rnd.Below(200) == 0) bpsCode = 3;
    w.Put(unsigned(bpsCode), 3);
    w.Put(rnd.Below(200) == 0 ? 1 : 0, 1);
    PutUtf8(w, number);
    if (blockCode == 6) w.Put(unsigned(block - 1), 8);
    if (blockCode == 7) w.Put(unsigned(block - 1), 16);
    if (rateCode == 12) w.Put(unsigned(s.rate / 1000), 8);
    if (rateCode == 13) w.Put(unsigned(s.rate), 16);
    if (rateCode == 14) w.Put(unsigned(s.rate / 10), 16);
    unsigned crc8 = Crc(w.b, base, w.b.size(), 0x07, 8);
    if (rnd.Below(60) == 0) crc8 ^= 1;
    w.Put(crc8, 8);
    for (int c = 0; c < s.channels; ++c) {
        int cbps = s.bps;
        if ((chanCode == 8 || chanCode == 10) && c == 1) cbps = s.bps + 1;
        if (chanCode == 9 && c == 0) cbps = s.bps + 1;
        if (cbps > 32) cbps = 32;
        PutSubframe(w, block, cbps);
    }
    if (w.used && rnd.Below(80) == 0) w.Put(1, 1);   // a padding bit that is not zero
    w.Align();
    unsigned crc16 = Crc(w.b, base, w.b.size(), 0x8005, 16);
    if (rnd.Below(60) == 0) crc16 ^= 0x100;
    w.Put(crc16, 16);
    out.insert(out.end(), w.b.begin(), w.b.end());
}

void PutBlockHeader(Bytes& f, bool last, int type, uint32_t len) {
    f.push_back((unsigned char)((last ? 0x80 : 0) | (type & 0x7F)));
    f.push_back((unsigned char)(len >> 16));
    f.push_back((unsigned char)(len >> 8));
    f.push_back((unsigned char)len);
}

Bytes MakeFile() {
    Bytes f;
    if (rnd.Below(40) == 0) {   // noise, sometimes behind a marker
        if (rnd.Below(2)) { const char* m = "fLaC"; f.insert(f.end(), m, m + 4); }
        for (unsigned i = 0, n = rnd.Below(300); i < n; ++i) f.push_back((unsigned char)rnd.Below(256));
        return f;
    }
    if (rnd.Below(10) == 0) {   // an ID3v2 tag
        const unsigned len = rnd.Below(60);
        const char* id = "ID3";
        f.insert(f.end(), id, id + 3);
        f.push_back(4); f.push_back(0);
        const bool footer = rnd.Below(4) == 0;
        f.push_back(footer ? 0x10 : 0);
        f.push_back(0); f.push_back(0); f.push_back(0); f.push_back((unsigned char)(len & 0x7F));
        for (unsigned i = 0; i < len + (footer ? 10 : 0); ++i) f.push_back((unsigned char)rnd.Below(256));
    }
    const char* m = rnd.Below(60) == 0 ? "fLaX" : "fLaC";
    f.insert(f.end(), m, m + 4);
    Stream s;
    switch (rnd.Below(4)) {
    case 0: s.rate = kRates[1 + rnd.Below(11)]; break;
    case 1: s.rate = 1000 * int(1 + rnd.Below(255)); break;
    case 2: s.rate = int(1 + rnd.Below(65535)); break;
    default: s.rate = 10 * int(1 + rnd.Below(65535)); break;
    }
    s.channels = rnd.Below(3) == 0 ? 1 + int(rnd.Below(8)) : 1 + int(rnd.Below(2));
    s.bps = rnd.Below(3) == 0 ? 4 + int(rnd.Below(29)) : kBpsCode[1 + rnd.Below(7)];
    if (s.bps == 0) s.bps = 16;
    const int frames = int(rnd.Below(6));
    uint64_t total = rnd.Below(3) == 0 ? 0 : rnd.Below(20000);
    // Extra blocks before STREAMINFO sometimes (a file the decoder still reads; the order is not checked).
    const bool extraFirst = rnd.Below(10) == 0;
    auto extra = [&](bool last) {
        const uint32_t len = rnd.Below(50);
        PutBlockHeader(f, last, 1 + int(rnd.Below(6)), len);
        for (uint32_t i = 0; i < len; ++i) f.push_back(0);
    };
    if (extraFirst) extra(false);
    const bool infoLast = rnd.Below(3) == 0;
    const uint32_t infoLen = rnd.Below(40) == 0 ? 30 : 34;
    PutBlockHeader(f, infoLast, rnd.Below(80) == 0 ? 5 : 0, infoLen);
    {
        Writer w;
        w.Put(4096, 16); w.Put(4096, 16); w.Put(0, 24); w.Put(0, 24);
        int rate = s.rate, ch = s.channels, bps = s.bps;
        if (rnd.Below(60) == 0) rate = 0;
        if (rnd.Below(60) == 0) bps = 3;
        w.Put(unsigned(rate), 20); w.Put(unsigned(ch - 1), 3); w.Put(unsigned(bps - 1), 5); w.Put(total, 36);
        for (int i = 0; i < 16; ++i) w.Put(rnd.Below(256), 8);   // MD5, not checked
        w.b.resize(infoLen);
        f.insert(f.end(), w.b.begin(), w.b.end());
    }
    if (!infoLast) extra(true);
    if (rnd.Below(30) == 0) PutBlockHeader(f, true, 0, 34), f.resize(f.size() + 34);   // a second STREAMINFO
    for (int k = 0; k < frames; ++k) {
        if (rnd.Below(10) == 0) for (unsigned i = 0, n = rnd.Below(20); i < n; ++i) f.push_back((unsigned char)rnd.Below(256));
        PutFrame(f, s, uint64_t(k));
    }
    if (rnd.Below(10) == 0 && !f.empty()) f.resize(rnd.Below(unsigned(f.size()) + 1));
    if (rnd.Below(10) == 0 && !f.empty())
        for (int k = 0, n = 1 + int(rnd.Below(3)); k < n; ++k) {
            const unsigned bit = rnd.Below(8);   // one draw a statement
            f[rnd.Below(unsigned(f.size()))] ^= (unsigned char)(1u << bit);
        }
    return f;
}

struct Counts {
    int files = 0, decoded = 0, refused = 0, bad = 0, streams = 0, calls = 0;
    long long samples = 0, streamSamples = 0;
};

bool CompareDecode(const Bytes& f, Counts& n, int i) {
    okay::FlacAudio a;
    std::string err;
    const bool okC = okay::DecodeFlac(f.data(), f.size(), a, &err);
    FlacInfo info{};
    const int32_t code0 = okay_flac_decode(f.data(), f.size(), nullptr, 0, &info);
    std::vector<float> s(size_t(info.samples));
    const int32_t code = okay_flac_decode(f.data(), f.size(), s.data(), s.size(), &info);
    ++n.files;
    static int shown = 0;
    auto show = [&](const char* what) {
        if (shown++ < 10)
            std::printf("  file #%d (%zu bytes): %s; C++ %s \"%s\" %zu samples, OkayScript %d \"%s\" %zu samples\n", i,
                        f.size(), what, okC ? "ok" : "fail", err.c_str(), a.samples.size(), code, Message(code).c_str(),
                        s.size());
        return false;
    };
    if (code != code0) return show("two calls disagree");
    if (okC != (code == 0)) return show("success differs");
    if (!okC) {
        ++n.refused;
        return err == Message(code) ? true : show("error text differs");
    }
    ++n.decoded;
    if (a.sampleRate != info.sampleRate || a.channels != info.channels) return show("format differs");
    if (a.samples.size() != s.size()) return show("sample count differs");
    bool ok = true;
    for (size_t k = 0; k < s.size(); ++k) ok = SameBits(a.samples[k], s[k], "sample", int(k)) && ok;
    n.samples += (long long)s.size();
    return ok ? true : show("samples differ");
}

// The stream API: a random mix of reads and seeks, the same answers.
bool CompareStream(const Bytes& f, Counts& n, int i) {
    okay::FlacStream c;
    std::string err;
    const bool okC = c.Open(okay::AudioByteSource::FromPointer(f.data(), f.size()), &err);
    int32_t code = -1;
    const uint64_t h = okay_flac_stream_open(f.data(), f.size(), &code);
    static int shown = 0;
    auto fail = [&](const char* what) {
        if (shown++ < 10) std::printf("  stream #%d: %s\n", i, what);
        okay_flac_stream_close(h);
        return false;
    };
    if (okC != (h != 0)) return fail("open differs");
    if (!okC) return err == Message(code) ? true : fail("open error text differs");
    ++n.streams;
    if (c.SampleRate() != okay_flac_stream_rate(h) || c.Channels() != okay_flac_stream_channels(h) ||
        c.TotalFrames() != okay_flac_stream_total(h))
        return fail("format differs");
    const int ch = c.Channels();
    for (int op = 0; op < 30; ++op) {
        ++n.calls;
        if (rnd.Below(4) == 0) {
            const int64_t total = c.TotalFrames() > 0 ? c.TotalFrames() : 20000;
            int64_t frame = int64_t(rnd.Below(unsigned(total + 50))) - 10;
            if (rnd.Below(10) == 0) frame = total + int64_t(rnd.Below(1000));
            if (c.Seek(frame) != okay_flac_stream_seek(h, frame)) return fail("seek answer differs");
        } else {
            const size_t want = rnd.Below(4) == 0 ? rnd.Below(10) : rnd.Below(5000);
            std::vector<float> a(want * size_t(ch) + 1), b(want * size_t(ch) + 1);
            const size_t ga = c.Read(a.data(), want);
            const size_t gb = size_t(okay_flac_stream_read(h, b.data(), b.size(), want));
            if (ga != gb) return fail("read count differs");
            bool ok = true;
            for (size_t k = 0; k < ga * size_t(ch); ++k) ok = SameBits(a[k], b[k], "stream sample", int(k)) && ok;
            if (!ok) return fail("stream samples differ");
            n.streamSamples += (long long)(ga * size_t(ch));
        }
    }
    okay_flac_stream_close(h);
    return true;
}

void TimeDecode() {
    // A long stereo 16-bit file of LPC frames.
    Bytes f;
    const char* m = "fLaC";
    f.insert(f.end(), m, m + 4);
    PutBlockHeader(f, true, 0, 34);
    Writer w;
    w.Put(4096, 16); w.Put(4096, 16); w.Put(0, 24); w.Put(0, 24);
    w.Put(44100, 20); w.Put(1, 3); w.Put(15, 5); w.Put(0, 36);
    for (int i = 0; i < 16; ++i) w.Put(0, 8);
    f.insert(f.end(), w.b.begin(), w.b.end());
    Stream s{44100, 2, 16};
    for (int k = 0; k < 400; ++k) PutFrame(f, s, uint64_t(k));
    okay::FlacAudio a;
    FlacInfo info{};
    okay_flac_decode(f.data(), f.size(), nullptr, 0, &info);
    std::vector<float> out(size_t(info.samples));
    const double tc = BestSeconds([&] { okay::DecodeFlac(f.data(), f.size(), a); });
    const double to = BestSeconds([&] { okay_flac_decode(f.data(), f.size(), out.data(), out.size(), &info); });
    TimingLine("flac", tc, to, double(f.size()), "byte");
}

} // namespace

int main() {
    Counts n;
    for (int i = 0; i < 6000; ++i) {
        const Bytes f = MakeFile();
        bool ok = CompareDecode(f, n, i);
        if (i % 3 == 0) ok = CompareStream(f, n, i) && ok;
        if (!ok) ++n.bad;
    }
    std::printf("flac files: %d compared (%d decoded, %d refused; %lld samples), %d differ\n", n.files, n.decoded,
                n.refused, n.samples, n.bad);
    std::printf("flac streams: %d opened, %d read and seek calls, %lld samples read\n", n.streams, n.calls,
                n.streamSamples);
    DifferTotal() += n.bad;
    if (TimingWanted()) TimeDecode();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
