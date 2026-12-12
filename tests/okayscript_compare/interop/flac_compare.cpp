// The engine's FLAC decoder (engine/src/Audio/FlacDecoder.cpp: DecodeFlac and FlacStream) against its OkayScript port
// (okayscript/okay/audio/flac.okay, moved there from okayscript/engine/audio/flac.okay, through flac_c.okay, compiled
// with `okayscript build --emit obj` and linked here).
// The streams are made up here by a small encoder written from the FLAC format specification (RFC 9639): the fLaC
// marker, STREAMINFO and other metadata blocks (an ID3v2 tag in front now and then), frame headers with every block
// size code (the eight 256 * 2^n sizes, the four 576 * 2^n ones, 192, and sizes in 8 or 16 extra bits), every sample
// rate code (the table, kHz, Hz, tens of Hz, "from STREAMINFO"), every sample size code, fixed and variable blocking
// with coded numbers of 1 to 7 bytes, 1 to 8 independent channels and the three stereo modes, and subframes of every
// kind: constant, verbatim, fixed orders 0 to 4, LPC orders 1 to 32 with precisions 1 to 15 and shifts 0 to 15,
// wasted bits, Rice and Rice2 residuals with partition orders 0 to 8 and escaped partitions. The CRC-8 and CRC-16 are
// the decoder's own (Crc8Byte, Crc16Byte, which are themselves compared with the port's on random bytes). Then wrong
// fields, bad CRCs, non-zero padding, garbage between frames, cut, bit-flipped and random streams. DecodeFlac's result
// (success or the same error text), the rate, the channels and every sample's bits must be the same; FlacStream is
// compared on random Read and Seek calls. With OKAY_INTEROP_TIMING=1 it also times decoding on both sides.
// Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Audio/FlacDecoder.cpp"   // the decoder

#include "compare_util.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

// AudioByteSource::FromPointer is in AudioStream.cpp, with the decode threads this test does not need: the same
// non-owning view, here.
namespace okay {
namespace {
class TestPointerSource : public AudioByteSource {
public:
    TestPointerSource(const unsigned char* d, std::size_t n) : d_(d), n_(n) {}
    std::uint64_t Size() const override { return n_; }
    std::size_t Read(std::uint64_t off, void* dst, std::size_t n) override {
        if (!d_ || off >= n_ || !dst) return 0;
        n = static_cast<std::size_t>(std::min<std::uint64_t>(n, n_ - off));
        std::memcpy(dst, d_ + off, n);
        return n;
    }
private:
    const unsigned char* d_;
    std::size_t n_;
};
} // namespace
std::shared_ptr<AudioByteSource> AudioByteSource::FromPointer(const unsigned char* data, std::size_t size) {
    return std::make_shared<TestPointerSource>(data, size);
}
} // namespace okay

struct FlacInfo {
    int32_t sampleRate, channels;
    uint64_t samples;
};

extern "C" {
OKAY_C int32_t okay_flac_decode(const uint8_t* data, uint64_t n, float* out, uint64_t room, FlacInfo* info);
OKAY_C uint64_t okay_flac_message(int32_t code, char* buf, uint64_t cap);
OKAY_C uint64_t okay_flac_stream_open(const uint8_t* data, uint64_t n, int32_t* code);
OKAY_C void okay_flac_stream_close(uint64_t h);
OKAY_C int32_t okay_flac_stream_rate(uint64_t h);
OKAY_C int32_t okay_flac_stream_channels(uint64_t h);
OKAY_C int64_t okay_flac_stream_total(uint64_t h);
OKAY_C uint64_t okay_flac_stream_read(uint64_t h, float* dst, uint64_t room, uint64_t maxFrames);
OKAY_C bool okay_flac_stream_seek(uint64_t h, int64_t frame);
OKAY_C uint32_t okay_flac_crc8(const uint8_t* p, uint64_t n, uint32_t crc);
OKAY_C uint32_t okay_flac_crc16(const uint8_t* p, uint64_t n, uint32_t crc);
}

namespace {

InputRandom rnd(0xF1AC0DE5EEDULL);
using Bytes = std::vector<unsigned char>;

std::string Message(int32_t code) {
    char buf[128];
    const uint64_t n = okay_flac_message(code, buf, sizeof buf);
    return std::string(buf, size_t(n < sizeof buf ? n : sizeof buf));
}

// ---- writing bits, most significant first
struct BitWriter {
    Bytes b;
    unsigned cur = 0;
    int fill = 0;
    void Put(uint64_t v, int n) {
        for (int i = n - 1; i >= 0; --i) {
            cur = (cur << 1) | unsigned((v >> i) & 1u);
            if (++fill == 8) { b.push_back((unsigned char)cur); cur = 0; fill = 0; }
        }
    }
    void PutSigned(int64_t v, int n) { if (n > 0) Put(uint64_t(v) & (n >= 64 ? ~0ull : ((1ull << n) - 1)), n); }
    void Zeros(uint64_t n) { for (uint64_t i = 0; i < n; ++i) Put(0, 1); }
    void Pad(bool ones) { while (fill != 0) Put(ones ? 1 : 0, 1); }
};

// What the encoder made, to show that every kind was there.
struct Coverage {
    long long subframes[4] = {};   // constant, verbatim, fixed, LPC
    long long fixedOrder[5] = {};
    long long lpcOrders = 0, lpcMaxOrder = 0, wasted = 0, rice2 = 0, escapes = 0, partitionsAbove0 = 0;
    long long stereo[3] = {};      // left/side, side/right, mid/side
    long long blockCodes[16] = {}, rateCodes[16] = {}, bpsCodes[8] = {}, codedBytes[8] = {};
    long long frames = 0, variable = 0;
};
Coverage cov;

int BitLen(uint64_t v) { int n = 0; while (v) { ++n; v >>= 1; } return n; }
// Bits a two's complement number needs.
int SignedBits(int64_t v) { return v >= 0 ? BitLen(uint64_t(v)) + 1 : BitLen(uint64_t(~v)) + 1; }
uint32_t ZigZag(int32_t r) { return r >= 0 ? uint32_t(r) << 1 : (uint32_t(-(int64_t(r) + 1)) << 1) | 1u; }

// The residual of `n = block - order` values (RFC 9639 section 9.2.7): Rice (4-bit parameters) or Rice2 (5-bit).
void PutResidual(BitWriter& w, const std::vector<int32_t>& res, int block, int order) {
    uint32_t umax = 0;
    for (int32_t r : res) umax = std::max(umax, ZigZag(r));
    int method = rnd.Below(3) == 0 ? 1 : 0;
    if (BitLen(umax) > 14 + 12) method = 1;   // a 4-bit parameter would make unary runs too long
    if (method == 1) ++cov.rice2;
    // The largest partition order this block allows (each partition longer than the order, the block a multiple).
    int pmax = 0;
    while (pmax < 8 && (block % (2 << pmax)) == 0 && (block >> (pmax + 1)) > order) ++pmax;
    int porder = pmax == 0 ? 0 : int(rnd.Below(uint32_t(pmax + 1)));
    if (rnd.Below(300) == 0) porder = int(rnd.Below(16));   // possibly one the block does not allow
    if (porder > 0) ++cov.partitionsAbove0;
    w.Put(uint64_t(method), 2);
    w.Put(uint64_t(porder), 4);
    const int paramBits = method == 0 ? 4 : 5;
    const int escape = (1 << paramBits) - 1;
    const int parts = 1 << porder;
    size_t at = 0;
    for (int p = 0; p < parts; ++p) {
        int n = porder == 0 ? block - order : (block >> porder);
        if (porder > 0 && p == 0) n -= order;
        if (n < 0) n = 0;
        if (at + size_t(n) > res.size()) n = int(res.size() - at);
        uint32_t pmaxU = 0;
        int64_t lo = 0, hi = 0;
        uint64_t sum = 0;
        for (int i = 0; i < n; ++i) {
            const int32_t r = res[at + size_t(i)];
            pmaxU = std::max(pmaxU, ZigZag(r));
            lo = std::min<int64_t>(lo, r);
            hi = std::max<int64_t>(hi, r);
            sum += ZigZag(r);
        }
        const int width = (lo == 0 && hi == 0) ? 0 : std::max(SignedBits(lo), SignedBits(hi));
        bool useEscape = width <= 31 && rnd.Below(10) == 0;
        // Rice parameter: about the mean's bit length, never so small that a quotient passes 2^12.
        int param = n > 0 ? BitLen(sum / uint64_t(n)) : 0;
        const int adjust = int(rnd.Below(5)) - 2;
        param = std::max(0, param + adjust);
        param = std::max(param, BitLen(pmaxU) - 12);
        if (param >= escape) {
            if (width <= 31) useEscape = true;
            else param = escape - 1;
        }
        if (useEscape) {
            ++cov.escapes;
            w.Put(uint64_t(escape), paramBits);
            int ew = width;
            if (rnd.Below(4) == 0) ew = std::min(31, width + int(rnd.Below(4)));
            w.Put(uint64_t(ew), 5);
            for (int i = 0; i < n; ++i) if (ew > 0) w.PutSigned(res[at + size_t(i)], ew);
        } else {
            w.Put(uint64_t(param), paramBits);
            for (int i = 0; i < n; ++i) {
                const uint32_t u = ZigZag(res[at + size_t(i)]);
                w.Zeros(u >> param);
                w.Put(1, 1);
                if (param > 0) w.Put(u & ((1ull << param) - 1), param);
            }
        }
        at += size_t(n);
    }
}

// A signal of `block` values of `width` bits (signed).
std::vector<int64_t> MakeSignal(int block, int width) {
    std::vector<int64_t> s(static_cast<size_t>(block));
    const int64_t top = (int64_t(1) << (width - 1)) - 1;
    const int64_t bottom = -(int64_t(1) << (width - 1));
    const unsigned kind = rnd.Below(7);
    const uint64_t range = uint64_t(top - bottom) + 1;
    int64_t amp = int64_t(rnd.Next() % (uint64_t(top) + 1));
    if (rnd.Below(2) == 0) amp >>= rnd.Below(uint32_t(width));
    int64_t v = 0;
    int64_t step = 1 + int64_t(rnd.Below(64));
    for (int i = 0; i < block; ++i) {
        int64_t x = 0;
        switch (kind) {
        case 0: x = 0; break;                                                             // silence
        case 1: x = bottom + int64_t(rnd.Next() % range); break;                          // noise, full range
        case 2: {                                                                          // a triangle wave plus noise
            const int64_t period = 2 * step + 2;
            const int64_t ph = i % period;
            const int64_t tri = ph <= period / 2 ? ph : period - ph;
            x = amp == 0 ? 0 : (tri * amp) / (period / 2) - amp / 2;
            const int64_t noise = int64_t(rnd.Below(5)) - 2;
            x += noise;
            break;
        }
        case 3: {                                                                          // a random walk
            const int64_t d = int64_t(rnd.Below(uint32_t(2 * step + 1))) - step;
            v += d;
            x = v;
            break;
        }
        case 4: x = (i & 1) ? top : bottom; break;                                         // the extremes
        case 5: x = int64_t(rnd.Below(7)) - 3; break;                                      // small noise
        default: x = amp == 0 ? 0 : (int64_t(rnd.Next() % uint64_t(2 * amp + 1)) - amp); break;
        }
        s[size_t(i)] = std::min(top, std::max(bottom, x));
    }
    return s;
}

int64_t ShrSigned(int64_t v, int n) { return n <= 0 ? v : (v < 0 ? ~((~v) >> n) : v >> n); }

// One subframe of `block` samples at `bps` bits (RFC 9639 section 9.2).
void PutSubframe(BitWriter& w, int block, int bps) {
    int wasted = 0;
    if (rnd.Below(6) == 0 && bps > 1) wasted = 1 + int(rnd.Below(uint32_t(std::min(bps - 1, 31))));
    const int width = bps - wasted;
    std::vector<int64_t> x = MakeSignal(block, width);
    int kind;
    const unsigned pick = rnd.Below(20);
    if (pick == 0) kind = 0;
    else if (pick < 3) kind = 1;
    else if (pick < 10) kind = 2;
    else kind = 3;
    if (rnd.Below(400) == 0) {   // a reserved subframe type
        w.Put(0, 1);
        const unsigned bad[] = {2, 3, 4, 5, 6, 7, 13, 14, 15, 16, 24, 31};
        w.Put(bad[rnd.Below(12)], 6);
        w.Put(0, 1);
        return;
    }
    int order = 0;
    if (kind == 2) {
        order = int(rnd.Below(5));
        if (order > block) order = block;
    } else if (kind == 3) {
        order = 1 + int(rnd.Below(rnd.Below(4) == 0 ? 32 : 12));
        if (order > block) kind = 1;
    }
    w.Put(rnd.Below(500) == 0 ? 1 : 0, 1);   // the reserved bit, now and then wrong
    const unsigned type = kind == 0 ? 0 : kind == 1 ? 1 : kind == 2 ? unsigned(8 + order) : unsigned(32 + order - 1);
    w.Put(type, 6);
    if (wasted > 0) {
        ++cov.wasted;
        w.Put(1, 1);
        w.Zeros(uint64_t(wasted - 1));
        w.Put(1, 1);
    } else {
        w.Put(0, 1);
    }
    ++cov.subframes[kind];
    if (kind == 0) {
        w.PutSigned(x[0], width);
        return;
    }
    if (kind == 1) {
        for (int64_t v : x) w.PutSigned(v, width);
        return;
    }
    for (int i = 0; i < order; ++i) w.PutSigned(x[size_t(i)], width);
    std::vector<int32_t> res(size_t(block - order));
    if (kind == 2) {
        ++cov.fixedOrder[order];
        static const int kCoef[5][4] = {{0, 0, 0, 0}, {1, 0, 0, 0}, {2, -1, 0, 0}, {3, -3, 1, 0}, {4, -6, 4, -1}};
        for (int i = order; i < block; ++i) {
            int64_t pred = 0;
            for (int j = 0; j < order; ++j) pred += int64_t(kCoef[order][j]) * x[size_t(i - 1 - j)];
            res[size_t(i - order)] = int32_t(uint32_t(uint64_t(x[size_t(i)] - pred)));   // wraps as the decoder does
        }
    } else {
        ++cov.lpcOrders;
        cov.lpcMaxOrder = std::max<long long>(cov.lpcMaxOrder, order);
        int prec = 1 + int(rnd.Below(15));
        int shift = int(rnd.Below(16));
        unsigned precField = unsigned(prec - 1);
        unsigned shiftField = unsigned(shift);
        if (rnd.Below(300) == 0) precField = 15;                       // reserved precision
        if (rnd.Below(300) == 0) shiftField = 16 + rnd.Below(16);      // a negative shift
        std::vector<int64_t> coef(static_cast<size_t>(order));
        for (int j = 0; j < order; ++j) {
            const int64_t lim = int64_t(1) << (prec - 1);
            coef[size_t(j)] = int64_t(rnd.Below(uint32_t(2 * lim))) - lim;
        }
        w.Put(precField, 4);
        w.Put(shiftField, 5);
        for (int j = 0; j < order; ++j) w.PutSigned(coef[size_t(j)], prec);
        for (int i = order; i < block; ++i) {
            int64_t sum = 0;
            for (int j = 0; j < order; ++j) sum += coef[size_t(j)] * x[size_t(i - 1 - j)];
            const int64_t pred = ShrSigned(sum, shift);
            res[size_t(i - order)] = int32_t(uint32_t(uint64_t(x[size_t(i)] - pred)));
        }
    }
    if (rnd.Below(3000) == 0 && !res.empty()) {   // a unary run past the decoder's limit (2^22)
        w.Put(0, 2);
        w.Put(0, 4);
        w.Put(0, 4);
        w.Zeros((1u << 22) + 2);
        w.Put(1, 1);
        return;
    }
    PutResidual(w, res, block, order);
}

// The UTF-8-like coded number (RFC 9639 section 9.1.5), 1 to 7 bytes.
void PutCoded(BitWriter& w, uint64_t v) {
    if (v < 0x80) { w.Put(v, 8); ++cov.codedBytes[1]; return; }
    int extra;
    if (v < (1ull << 11)) extra = 1;
    else if (v < (1ull << 16)) extra = 2;
    else if (v < (1ull << 21)) extra = 3;
    else if (v < (1ull << 26)) extra = 4;
    else if (v < (1ull << 31)) extra = 5;
    else extra = 6;
    ++cov.codedBytes[extra + 1];
    const unsigned lead[] = {0, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE};
    w.Put(lead[extra] | unsigned(v >> (6 * extra)), 8);
    for (int i = extra - 1; i >= 0; --i) w.Put(0x80 | ((v >> (6 * i)) & 0x3F), 8);
}

struct StreamPlan {
    int rate = 44100, channels = 2, bps = 16;
    bool variable = false;
    int fixedBlock = 4096;
};

const int kTableRates[12] = {0, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000};
const int kTableBps[8] = {0, 8, 12, 0, 16, 20, 24, 32};

int PickBlock() {
    const unsigned k = rnd.Below(10);
    if (k == 0) return 192;
    if (k == 1) return 576 << rnd.Below(rnd.Below(4) == 0 ? 4 : 2);
    if (k == 2) return 256 << rnd.Below(rnd.Below(8) == 0 ? 8 : 4);
    if (k == 3 && rnd.Below(20) == 0) return 65535 + int(rnd.Below(2));   // 65536 is over the decoder's limit
    if (k < 6) return 1 + int(rnd.Below(40));
    return 1 + int(rnd.Below(700));
}

// One frame (RFC 9639 section 9.1). Returns the frame's bytes.
Bytes MakeFrame(const StreamPlan& sp, int block, uint64_t number) {
    BitWriter w;
    ++cov.frames;
    w.Put(0x3FFE, 14);
    w.Put(rnd.Below(200) == 0 ? 1 : 0, 1);   // the reserved bit, now and then wrong
    w.Put(sp.variable ? 1 : 0, 1);
    if (sp.variable) ++cov.variable;
    // Block size code.
    unsigned bcode;
    if (block == 192) bcode = 1;
    else if (block == 576 || block == 1152 || block == 2304 || block == 4608) bcode = 2 + unsigned(BitLen(unsigned(block / 576)) - 1);
    else if (block >= 256 && block <= 32768 && (block & (block - 1)) == 0) bcode = 8 + unsigned(BitLen(unsigned(block / 256)) - 1);
    else bcode = block <= 256 ? 6 : 7;
    if (bcode < 6 || bcode >= 8) {
        if (rnd.Below(5) == 0) bcode = block <= 256 ? 6 : 7;   // a standard size given in the extra bytes
    }
    if (rnd.Below(400) == 0) bcode = 0;   // reserved
    ++cov.blockCodes[bcode];
    // Sample rate code.
    std::vector<unsigned> rates = {0};
    for (unsigned c = 1; c < 12; ++c) if (kTableRates[c] == sp.rate) rates.push_back(c);
    if (sp.rate % 1000 == 0 && sp.rate / 1000 < 256) rates.push_back(12);
    if (sp.rate < 65536) rates.push_back(13);
    if (sp.rate % 10 == 0 && sp.rate / 10 < 65536) rates.push_back(14);
    unsigned rcode = rates[rnd.Below(unsigned(rates.size()))];
    if (rnd.Below(300) == 0) rcode = rnd.Below(16);   // possibly another rate, or 15
    ++cov.rateCodes[rcode];
    // Channel code.
    unsigned ccode = unsigned(sp.channels - 1);
    if (sp.channels == 2 && rnd.Below(4) != 0) ccode = 8 + rnd.Below(3);
    if (rnd.Below(400) == 0) ccode = rnd.Below(16);
    // Sample size code: from STREAMINFO (0), the matching one, or now and then another or the reserved ones.
    unsigned scode = 0;
    for (unsigned c = 1; c < 8; ++c) if (kTableBps[c] == sp.bps && rnd.Below(2) == 0) scode = c;
    if (rnd.Below(200) == 0) scode = rnd.Below(8);
    ++cov.bpsCodes[scode];
    w.Put(bcode, 4);
    w.Put(rcode, 4);
    w.Put(ccode, 4);
    w.Put(scode, 3);
    w.Put(0, 1);
    if (rnd.Below(300) == 0) {
        w.Put(0xFF, 8);   // not a coded number
    } else {
        uint64_t coded = number;
        if (rnd.Below(50) == 0) {   // any number of 1 to 36 bits
            const unsigned drop = 28 + rnd.Below(36);
            coded = rnd.Next() >> drop;
        }
        PutCoded(w, coded);
    }
    if (bcode == 6) w.Put(unsigned(block - 1) & 0xFF, 8);
    if (bcode == 7) w.Put(unsigned(block - 1) & 0xFFFF, 16);
    if (rcode == 12) w.Put(unsigned(sp.rate / 1000) & 0xFF, 8);
    if (rcode == 13) w.Put(unsigned(sp.rate) & 0xFFFF, 16);
    if (rcode == 14) w.Put(unsigned(sp.rate / 10) & 0xFFFF, 16);
    // CRC-8 of the header so far.
    uint8_t crc8 = 0;
    for (unsigned char c : w.b) crc8 = okay::Crc8Byte(crc8, c);
    if (rnd.Below(150) == 0) crc8 ^= uint8_t(1u << rnd.Below(8));
    w.Put(crc8, 8);
    const int fbps = kTableBps[scode] ? kTableBps[scode] : sp.bps;
    const int nch = ccode < 8 ? int(ccode) + 1 : 2;
    const int blockUsed = std::min(block, 65535);
    for (int c = 0; c < nch && c < 8; ++c) {
        int cbps = fbps;
        if ((ccode == 8 || ccode == 10) && c == 1) cbps = fbps + 1;
        if (ccode == 9 && c == 0) cbps = fbps + 1;
        if (cbps > 32) cbps = 32;   // the decoder refuses this frame (a side channel of a 32-bit stream)
        PutSubframe(w, blockUsed, cbps);
    }
    if (ccode >= 8 && ccode <= 10) ++cov.stereo[ccode - 8];
    w.Pad(rnd.Below(300) == 0);
    uint16_t crc16 = 0;
    for (unsigned char c : w.b) crc16 = okay::Crc16Byte(crc16, c);
    if (rnd.Below(150) == 0) crc16 ^= uint16_t(1u << rnd.Below(16));
    w.Put(crc16, 16);
    return w.b;
}

void Put24(Bytes& b, uint32_t v) { b.push_back((unsigned char)(v >> 16)); b.push_back((unsigned char)(v >> 8)); b.push_back((unsigned char)v); }

Bytes RandomBytes(size_t n) {
    Bytes b(n);
    for (auto& c : b) c = (unsigned char)rnd.Below(256);
    return b;
}

// A metadata block (RFC 9639 section 8.1).
void PutBlock(Bytes& f, bool last, unsigned type, const Bytes& body) {
    f.push_back((unsigned char)((last ? 0x80 : 0) | (type & 0x7F)));
    Put24(f, uint32_t(body.size()));
    f.insert(f.end(), body.begin(), body.end());
}

Bytes StreamInfo(const StreamPlan& sp, uint64_t total) {
    BitWriter w;
    w.Put(16, 16);
    w.Put(65535, 16);
    w.Put(0, 24);
    w.Put(0, 24);
    w.Put(uint64_t(sp.rate) & 0xFFFFF, 20);
    w.Put(uint64_t(sp.channels - 1) & 7, 3);
    w.Put(uint64_t(sp.bps - 1) & 31, 5);
    w.Put(total & ((1ull << 36) - 1), 36);
    for (int i = 0; i < 16; ++i) w.Put(rnd.Below(256), 8);   // the MD5: not checked
    return w.b;
}

Bytes MakeStream() {
    if (rnd.Below(60) == 0) {   // noise, with or without the marker
        Bytes f = RandomBytes(rnd.Below(200));
        if (rnd.Below(2) == 0 && f.size() >= 4) { f[0] = 'f'; f[1] = 'L'; f[2] = 'a'; f[3] = 'C'; }
        return f;
    }
    StreamPlan sp;
    const unsigned chPick = rnd.Below(10);
    sp.channels = chPick < 4 ? 2 : chPick < 7 ? 1 : 1 + int(rnd.Below(8));
    const unsigned bpsPick = rnd.Below(10);
    if (bpsPick < 6) {
        const int common[6] = {8, 12, 16, 20, 24, 32};
        sp.bps = common[rnd.Below(6)];
    } else {
        sp.bps = 4 + int(rnd.Below(29));
    }
    const unsigned ratePick = rnd.Below(10);
    if (ratePick < 6) sp.rate = kTableRates[1 + rnd.Below(11)];
    else if (ratePick < 8) sp.rate = 1 + int(rnd.Below(655350));
    else if (ratePick < 9) sp.rate = 1000 * (1 + int(rnd.Below(255)));
    else sp.rate = 10 * (1 + int(rnd.Below(65535)));
    sp.variable = rnd.Below(4) == 0;
    sp.fixedBlock = PickBlock();
    // The frames, at most about 30,000 samples in all.
    std::vector<Bytes> frames;
    uint64_t samples = 0;
    const int nframes = 1 + int(rnd.Below(rnd.Below(4) == 0 ? 30 : 6));
    for (int i = 0; i < nframes && samples * uint64_t(sp.channels) < 30000; ++i) {
        const int block = sp.variable ? PickBlock() : sp.fixedBlock;
        if (block > 4096 && samples > 0 && rnd.Below(2) == 0) continue;
        frames.push_back(MakeFrame(sp, block, sp.variable ? samples : uint64_t(i)));
        samples += uint64_t(block);
    }
    uint64_t total = samples;
    const unsigned totPick = rnd.Below(8);
    if (totPick == 0) total = 0;
    else if (totPick == 1) total = rnd.Below(uint32_t(samples + 1));
    else if (totPick == 2) total = samples + rnd.Below(1000);
    // Metadata blocks.
    Bytes meta;
    std::vector<std::pair<unsigned, Bytes>> blocks;
    Bytes si = StreamInfo(sp, total);
    if (rnd.Below(150) == 0) { si[10] = 0; si[11] = 0; si[12] &= 0x0F; }   // rate 0
    if (rnd.Below(150) == 0) { si[12] &= 0xFE; si[13] &= 0x0F; }            // 1 bit per sample
    if (rnd.Below(100) == 0) si.resize(rnd.Below(34));                      // short
    if (rnd.Below(30) == 0) { Bytes more = RandomBytes(rnd.Below(20)); si.insert(si.end(), more.begin(), more.end()); }
    const unsigned extra = rnd.Below(3) == 0 ? rnd.Below(5) : 0;
    for (unsigned i = 0; i < extra; ++i) {
        const unsigned types[] = {1, 2, 3, 4, 5, 6, 7, 126, 127};
        const unsigned type = types[rnd.Below(9)];
        blocks.push_back({type, RandomBytes(rnd.Below(120))});
    }
    if (rnd.Below(100) != 0) {
        const size_t at = rnd.Below(4) == 0 ? rnd.Below(uint32_t(blocks.size() + 1)) : 0;
        blocks.insert(blocks.begin() + std::ptrdiff_t(at), {0, si});
    }
    if (rnd.Below(100) == 0) blocks.push_back({0, si});   // a second STREAMINFO
    if (rnd.Below(400) == 0)
        for (int i = 0; i < 130; ++i) blocks.push_back({1, Bytes()});   // past the decoder's 128 blocks
    const bool noLast = rnd.Below(150) == 0;
    for (size_t i = 0; i < blocks.size(); ++i) PutBlock(meta, !noLast && i + 1 == blocks.size(), blocks[i].first, blocks[i].second);
    if (rnd.Below(200) == 0 && meta.size() >= 4) meta[meta.size() - 1 - rnd.Below(4)] ^= 0x40;   // a wrong length
    Bytes f;
    if (rnd.Below(15) == 0) {   // an ID3v2 tag in front (sizes in 7-bit bytes)
        const uint32_t tag = rnd.Below(300);
        const bool footer = rnd.Below(3) == 0;
        const unsigned char h[10] = {'I', 'D', '3', 4, 0, (unsigned char)(footer ? 0x10 : 0),
                                     (unsigned char)((tag >> 21) & 0x7F), (unsigned char)((tag >> 14) & 0x7F),
                                     (unsigned char)((tag >> 7) & 0x7F), (unsigned char)(tag & 0x7F)};
        f.insert(f.end(), h, h + 10);
        const Bytes body = RandomBytes(tag + (footer ? 10 : 0));
        f.insert(f.end(), body.begin(), body.end());
    }
    const char* marker = rnd.Below(80) == 0 ? "fLaX" : "fLaC";
    f.insert(f.end(), marker, marker + 4);
    f.insert(f.end(), meta.begin(), meta.end());
    for (const Bytes& fr : frames) {
        if (rnd.Below(25) == 0) {   // garbage between frames, now and then with a sync code in it
            Bytes g = RandomBytes(rnd.Below(40));
            if (g.size() >= 2 && rnd.Below(2) == 0) { g[0] = 0xFF; g[1] = 0xF8; }
            f.insert(f.end(), g.begin(), g.end());
        }
        f.insert(f.end(), fr.begin(), fr.end());
    }
    if (rnd.Below(12) == 0) f.resize(rnd.Below(uint32_t(f.size() + 1)));   // cut anywhere
    if (rnd.Below(12) == 0 && !f.empty()) {
        const int n = 1 + int(rnd.Below(4));
        for (int k = 0; k < n; ++k) {
            const uint32_t at = rnd.Below(uint32_t(f.size()));
            const unsigned bit = rnd.Below(8);
            f[at] ^= (unsigned char)(1u << bit);
        }
    }
    return f;
}

struct Counts {
    int streams = 0, decoded = 0, refused = 0, bad = 0, opened = 0, reads = 0, seeks = 0;
    long long samples = 0, streamSamples = 0;
    int byError[8] = {};
};

bool CompareDecode(const Bytes& f, Counts& n, int i) {
    okay::FlacAudio a;
    std::string err;
    const bool okC = okay::DecodeFlac(f.data(), f.size(), a, &err);
    FlacInfo info{};
    std::vector<float> s(a.samples.size());
    int32_t code = okay_flac_decode(f.data(), f.size(), s.data(), s.size(), &info);
    if (info.samples > s.size()) {   // the port found more: ask again with room for it
        s.resize(size_t(info.samples));
        code = okay_flac_decode(f.data(), f.size(), s.data(), s.size(), &info);
    }
    static int shown = 0;
    auto show = [&](const char* what) {
        if (shown++ < 10)
            std::printf("  stream #%d (%zu bytes): %s; C++ %s \"%s\" %zu samples, OkayScript %d \"%s\" %llu samples\n", i,
                        f.size(), what, okC ? "ok" : "fail", err.c_str(), a.samples.size(), code, Message(code).c_str(),
                        (unsigned long long)info.samples);
    };
    if (okC != (code == 0)) { show("success differs"); return false; }
    if (a.sampleRate != info.sampleRate || a.channels != info.channels) { show("format differs"); return false; }
    if (!okC) {
        ++n.refused;
        if (code >= 0 && code < 8) ++n.byError[code];
        if (err != Message(code)) { show("error text differs"); return false; }
        return true;
    }
    ++n.decoded;
    if (a.samples.size() != info.samples) { show("sample count differs"); return false; }
    bool ok = true;
    for (size_t k = 0; k < s.size() && ok; ++k) ok = SameBits(a.samples[k], s[k], "sample", int(k));
    n.samples += (long long)s.size();
    if (!ok) { show("samples differ"); return false; }
    return true;
}

// FlacStream on both sides: open, then random reads and seeks.
bool CompareStream(const Bytes& f, Counts& n, int i) {
    okay::FlacStream st;
    std::string err;
    const bool okC = st.Open(okay::AudioByteSource::FromPointer(f.data(), f.size()), &err);
    int32_t code = -1;
    const uint64_t h = okay_flac_stream_open(f.data(), f.size(), &code);
    static int shown = 0;
    auto show = [&](const char* what, int step) {
        if (shown++ < 10) std::printf("  stream #%d (%zu bytes): %s at step %d\n", i, f.size(), what, step);
    };
    if (okC != (h != 0) || okC != st.IsOpen()) { show("open differs", 0); okay_flac_stream_close(h); return false; }
    if (!okC) {
        const bool same = err == Message(code);
        if (!same) show("open error differs", 0);
        return same;
    }
    ++n.opened;
    bool ok = st.SampleRate() == okay_flac_stream_rate(h) && st.Channels() == okay_flac_stream_channels(h) &&
              st.TotalFrames() == okay_flac_stream_total(h);
    if (!ok) show("rate, channels or total differ", 0);
    const int ch = st.Channels();
    const int64_t total = st.TotalFrames();
    const int steps = 1 + int(rnd.Below(14));
    for (int k = 0; k < steps && ok; ++k) {
        if (rnd.Below(3) == 0) {
            int64_t to;
            const unsigned how = rnd.Below(4);
            if (how == 0) to = int64_t(rnd.Below(2000)) - 50;
            else if (how == 1 && total > 0) to = total - int64_t(rnd.Below(300)) + 100;
            else to = int64_t(rnd.Below(40000));
            ++n.seeks;
            if (st.Seek(to) != okay_flac_stream_seek(h, to)) { show("seek differs", k); ok = false; }
        } else {
            const uint64_t want = rnd.Below(5) == 0 ? 0 : 1 + rnd.Below(rnd.Below(3) == 0 ? 9000 : 700);
            std::vector<float> a(size_t(want) * size_t(ch) + 1), b(size_t(want) * size_t(ch) + 1);
            const size_t gotC = st.Read(a.data(), size_t(want));
            const uint64_t gotO = okay_flac_stream_read(h, b.data(), want * uint64_t(ch), want);
            ++n.reads;
            if (gotC != gotO) { show("read count differs", k); ok = false; break; }
            for (size_t q = 0; q < gotC * size_t(ch) && ok; ++q) ok = SameBits(a[q], b[q], "stream sample", int(q));
            n.streamSamples += (long long)(gotC * size_t(ch));
            if (!ok) show("read samples differ", k);
        }
    }
    okay_flac_stream_close(h);
    return ok;
}

void CompareStreams() {
    Counts n;
    for (int i = 0; i < 6000; ++i) {
        const Bytes f = MakeStream();
        ++n.streams;
        bool ok = CompareDecode(f, n, i);
        if (rnd.Below(3) == 0) ok = CompareStream(f, n, i) && ok;
        if (!ok) ++n.bad;
    }
    // Empty input: DecodeFlac says "no audio data", FlacStream "not a FLAC file".
    {
        okay::FlacAudio a;
        std::string err;
        okay::DecodeFlac(nullptr, 0, a, &err);
        FlacInfo info{};
        const int32_t code = okay_flac_decode(nullptr, 0, nullptr, 0, &info);
        if (err != Message(code)) { std::printf("  empty input: \"%s\" against \"%s\"\n", err.c_str(), Message(code).c_str()); ++n.bad; }
        okay::FlacStream st;
        const unsigned char one = 0;
        st.Open(okay::AudioByteSource::FromPointer(&one, 0), &err);
        int32_t c2 = -1;
        const uint64_t h = okay_flac_stream_open(&one, 0, &c2);
        if (h != 0 || err != Message(c2)) { std::printf("  empty stream: \"%s\" against \"%s\"\n", err.c_str(), Message(c2).c_str()); ++n.bad; }
    }
    std::printf("flac streams: %d compared (%d decoded, %d refused; %lld samples), %d differ\n", n.streams, n.decoded,
                n.refused, n.samples, n.bad);
    std::printf("  refused: not FLAC %d, metadata cut %d, bad stream info %d, unsupported %d, no stream info %d, "
                "no readable frame %d\n", n.byError[2], n.byError[3], n.byError[4], n.byError[5], n.byError[6], n.byError[7]);
    std::printf("  FlacStream: %d opened, %d reads (%lld samples), %d seeks\n", n.opened, n.reads, n.streamSamples, n.seeks);
    std::printf("  made: %lld frames (%lld variable), subframes constant %lld, verbatim %lld, fixed %lld (orders 0-4: "
                "%lld %lld %lld %lld %lld), LPC %lld (up to order %lld)\n", cov.frames, cov.variable, cov.subframes[0],
                cov.subframes[1], cov.subframes[2], cov.fixedOrder[0], cov.fixedOrder[1], cov.fixedOrder[2],
                cov.fixedOrder[3], cov.fixedOrder[4], cov.subframes[3], cov.lpcMaxOrder);
    std::printf("  made: wasted bits %lld, Rice2 %lld, escaped partitions %lld, partition order above 0 %lld, "
                "left/side %lld, side/right %lld, mid/side %lld\n", cov.wasted, cov.rice2, cov.escapes,
                cov.partitionsAbove0, cov.stereo[0], cov.stereo[1], cov.stereo[2]);
    std::printf("  made: block size codes");
    for (int c = 0; c < 16; ++c) std::printf(" %lld", cov.blockCodes[c]);
    std::printf("; rate codes");
    for (int c = 0; c < 16; ++c) std::printf(" %lld", cov.rateCodes[c]);
    std::printf("; size codes");
    for (int c = 0; c < 8; ++c) std::printf(" %lld", cov.bpsCodes[c]);
    std::printf("; coded number bytes");
    for (int c = 1; c < 8; ++c) std::printf(" %lld", cov.codedBytes[c]);
    std::printf("\n");
    DifferTotal() += n.bad;
}

// CRC-8 and CRC-16 on random bytes, with running values.
void CompareCrcs() {
    int bad = 0, compared = 0;
    for (int i = 0; i < 20000; ++i) {
        const Bytes b = RandomBytes(rnd.Below(64));
        const uint32_t start8 = rnd.Below(256);
        const uint32_t start16 = rnd.Below(65536);
        uint8_t c8 = uint8_t(start8);
        uint16_t c16 = uint16_t(start16);
        for (unsigned char c : b) { c8 = okay::Crc8Byte(c8, c); c16 = okay::Crc16Byte(c16, c); }
        compared += 2;
        if (okay_flac_crc8(b.data(), b.size(), start8) != c8) ++bad;
        if (okay_flac_crc16(b.data(), b.size(), start16) != c16) ++bad;
    }
    ReportCount("crc-8 and crc-16", compared, bad);
}

// The FLAC files in the repository's test data (tests/data/audio/flac, made by another encoder than the one here),
// whole and damaged (cut and bit-flipped, from their own random sequence, so the lines above do not depend on whether
// the repository is there).
void CompareRepoFiles() {
    if (!RepoHere()) { RepoNotHere(); return; }
    static const char* const kFiles[] = {"noise_mono_8k_fixed.flac", "noise_mono_8k_lpc.flac", "pcm24_mono_16k.flac",
                                         "sine_mono_44k.flac", "tones_stereo_22k.flac"};
    InputRandom r2(0x5EED0F1ACULL);
    Counts n;
    long long compared = 0, bad = 0;
    for (const char* name : kFiles) {
        std::string text;
        if (!ReadRepoFile(std::string("tests/data/audio/flac/") + name, text)) {
            std::printf("  cannot read %s\n", name);
            ++bad;
            continue;
        }
        const Bytes whole(text.begin(), text.end());
        for (int k = 0; k < 200; ++k) {
            Bytes f = whole;
            if (k > 0) {
                if (r2.Below(2) == 0) {
                    const uint32_t keep = r2.Below(uint32_t(f.size() + 1));
                    f.resize(keep);
                }
                const int flips = int(r2.Below(5));
                for (int q = 0; q < flips && !f.empty(); ++q) {
                    const uint32_t at = r2.Below(uint32_t(f.size()));
                    const unsigned bit = r2.Below(8);
                    f[at] ^= (unsigned char)(1u << bit);
                }
            }
            ++compared;
            bool ok = CompareDecode(f, n, k);
            if (k % 4 == 0) ok = CompareStream(f, n, k) && ok;
            if (!ok) ++bad;
        }
    }
    ReportRepo("repository FLAC files, whole and damaged", compared, bad, 1000);
    std::printf("  (%s)\n", n.decoded >= 5 ? "the whole files decoded" : "too few decoded");
}

void TimeDecode() {
    // Ten seconds of 16-bit stereo at 44.1 kHz in 4096-sample frames, LPC and mid/side; then 24-bit 6 channels.
    for (int kind = 0; kind < 2; ++kind) {
        StreamPlan sp;
        sp.rate = kind == 0 ? 44100 : 48000;
        sp.channels = kind == 0 ? 2 : 6;
        sp.bps = kind == 0 ? 16 : 24;
        sp.fixedBlock = 4096;
        Bytes f = {'f', 'L', 'a', 'C'};
        const int frames = kind == 0 ? 108 : 40;
        PutBlock(f, true, 0, StreamInfo(sp, uint64_t(frames) * 4096));
        const Coverage keep = cov;
        for (int i = 0; i < frames; ++i) {
            Bytes fr = MakeFrame(sp, 4096, uint64_t(i));
            f.insert(f.end(), fr.begin(), fr.end());
        }
        cov = keep;
        okay::FlacAudio a;
        okay::DecodeFlac(f.data(), f.size(), a, nullptr);
        std::vector<float> s(a.samples.size());
        FlacInfo info{};
        const double tc = BestSeconds([&] { okay::DecodeFlac(f.data(), f.size(), a, nullptr); });
        const double to = BestSeconds([&] { okay_flac_decode(f.data(), f.size(), s.data(), s.size(), &info); });
        TimingLine(kind == 0 ? "flac 16-bit 2ch" : "flac 24-bit 6ch", tc, to, double(a.samples.size()), "sample");
    }
}

} // namespace

int main() {
    CompareCrcs();
    CompareStreams();
    CompareRepoFiles();
    if (TimingWanted()) TimeDecode();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
