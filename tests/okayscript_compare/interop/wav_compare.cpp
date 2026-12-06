// The engine's WAV decoder (engine/src/Audio/WavDecoder.cpp: DecodeWav, ToS16 and the IMA tables) against its OkayScript
// port (okayscript/engine/audio/wav.okay through wav_c.okay, compiled with `okayscript build --emit obj` and linked
// here). The files are made up here from the RIFF/WAVE layout: PCM of every bit depth from 1 to 32 (and wrong ones),
// 32 and 64-bit float with NaNs and infinities among the samples, A-law, mu-law, Microsoft ADPCM (standard and own
// coefficient tables, damaged predictor indexes) and IMA ADPCM (step indexes above 88), plain and WAVE_FORMAT_EXTENSIBLE
// (right and wrong sub-format GUIDs), with extra chunks, odd chunk sizes, data before fmt, repeated chunks, data
// chunks longer than the file, cut files, flipped bytes, plain noise, and small budgets (Limits). The result (success or
// the same error text), the format, every sample's bits and every warning's text, in order, must be the same. ToS16 is
// checked on the decoded samples and on values on and around each rounding half. With OKAY_INTEROP_TIMING=1 it also
// times decoding on both sides. Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Audio/AudioByteSource.cpp"   // the memory source WavStream reads (standard library only)
#include "../../../engine/src/Audio/WavDecoder.cpp"       // the decoder and WavStream

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace wav = okay::wav;

struct WavInfo {
    int32_t sampleRate, channels, encoding, bitsPerSample;
    uint64_t samples, warnings;
};
struct WavStreamInfo {
    int32_t sampleRate, channels, encoding, bitsPerSample;
    uint64_t totalFrames;
};

extern "C" {
OKAY_C int32_t okay_wav_decode(const uint8_t* data, uint64_t n, wav::Limits limits, float* out, uint64_t room,
                               int32_t* warnings, uint64_t warningRoom, WavInfo* info);
OKAY_C uint64_t okay_wav_message(int32_t code, char* buf, uint64_t cap);
OKAY_C void okay_wav_to_s16(const float* samples, uint64_t n, int16_t* out, uint64_t room);
OKAY_C int32_t okay_wav_ima_step(int32_t i);
OKAY_C int32_t okay_wav_ima_index_adjust(int32_t i);
OKAY_C uint64_t okay_wav_stream_open(const uint8_t* data, uint64_t n, wav::Limits limits, int32_t* error);
OKAY_C void okay_wav_stream_close(uint64_t h);
OKAY_C void okay_wav_stream_info(uint64_t h, WavStreamInfo* info);
OKAY_C uint64_t okay_wav_stream_read(uint64_t h, float* dst, uint64_t room, uint64_t maxFrames);
OKAY_C bool okay_wav_stream_seek(uint64_t h, uint64_t frame);
OKAY_C uint64_t okay_wav_stream_position(uint64_t h);
OKAY_C int32_t okay_wav_stream_error(uint64_t h);
OKAY_C uint64_t okay_wav_stream_warnings(uint64_t h, int32_t* out, uint64_t room);
}

namespace {

InputRandom rnd(0x0A0D10DECAFULL);

std::string Message(int32_t code) {
    char buf[128];
    const uint64_t n = okay_wav_message(code, buf, sizeof buf);
    return std::string(buf, size_t(n < sizeof buf ? n : sizeof buf));
}

using Bytes = std::vector<unsigned char>;

void Put16(Bytes& b, unsigned v) { b.push_back((unsigned char)(v & 0xFF)); b.push_back((unsigned char)((v >> 8) & 0xFF)); }
void Put32(Bytes& b, uint32_t v) { Put16(b, v & 0xFFFF); Put16(b, v >> 16); }
void Tag(Bytes& b, const char* t) { b.insert(b.end(), t, t + 4); }
void Chunk(Bytes& b, const char* id, const Bytes& body, bool pad = true) {
    Tag(b, id);
    Put32(b, uint32_t(body.size()));
    b.insert(b.end(), body.begin(), body.end());
    if (pad && (body.size() & 1)) b.push_back(0);
}
Bytes RandomBytes(size_t n) {
    Bytes b(n);
    for (auto& c : b) c = (unsigned char)rnd.Below(256);
    return b;
}

// What a made-up file's fmt says.
struct Plan {
    unsigned tag = 1;
    unsigned channels = 1;
    uint32_t rate = 44100;
    unsigned blockAlign = 0;
    unsigned bits = 16;
    bool extensible = false;
    unsigned spb = 0;
    std::vector<int> coef;   // MS ADPCM own table (pairs), empty for none
};

unsigned PickTag() {
    switch (rnd.Below(14)) {
    case 0: case 1: case 2: return 1;     // PCM
    case 3: case 4: return 3;             // float
    case 5: return 6;                     // A-law
    case 6: return 7;                     // mu-law
    case 7: case 8: case 9: return 2;     // MS ADPCM
    case 10: case 11: case 12: return 0x11;   // IMA ADPCM
    default: return rnd.Below(2) ? 0x55 : rnd.Below(65536);   // something else
    }
}

Plan MakePlan() {
    Plan p;
    p.tag = PickTag();
    // One draw a statement where C++ leaves the order of two draws open (operands of + or -, a call's arguments).
    if (rnd.Below(8) == 0) {
        p.channels = rnd.Below(40);
    } else {
        const unsigned two = rnd.Below(2);
        const unsigned more = rnd.Below(4) == 0 ? rnd.Below(6) : 0;
        p.channels = 1 + two + more;
    }
    p.rate = rnd.Below(10) == 0 ? (rnd.Below(2) ? 0 : 768000 + rnd.Below(3)) : 8000 + rnd.Below(90000);
    switch (p.tag) {
    case 1:
        if (rnd.Below(10) == 0) {
            p.bits = rnd.Below(41);
        } else {
            const unsigned bytes = 1 + rnd.Below(4);
            const unsigned less = rnd.Below(4) == 0 ? rnd.Below(7) : 0;
            p.bits = 8 * bytes - less;
        }
        break;
    case 3: p.bits = rnd.Below(10) == 0 ? 16 : (rnd.Below(2) ? 32 : 64); break;
    case 6: case 7: p.bits = rnd.Below(10) == 0 ? 16 : 8; break;
    case 2: case 0x11: p.bits = rnd.Below(12) == 0 ? 3 + rnd.Below(2) * 5 : (rnd.Below(15) == 0 ? 0 : 4); break;
    default: p.bits = 16; break;
    }
    const unsigned ch = p.channels ? p.channels : 1;
    if (p.tag == 2) {
        const unsigned hdr = 7 * ch;
        p.blockAlign = rnd.Below(10) == 0 ? rnd.Below(70000) : hdr + rnd.Below(300);
        if (rnd.Below(3) == 0) {
            const unsigned nc = rnd.Below(20) == 0 ? 257 : rnd.Below(12);
            for (unsigned i = 0; i < 2 * nc; ++i) p.coef.push_back(int(rnd.Below(1024)) - 512);
        }
        p.spb = rnd.Below(3) == 0 ? rnd.Below(600) : (p.blockAlign >= hdr ? (p.blockAlign - hdr) * 2 / ch + 2 : 0);
    } else if (p.tag == 0x11) {
        const unsigned hdr = 4 * ch;
        p.blockAlign = rnd.Below(10) == 0 ? rnd.Below(70000) : hdr + hdr * rnd.Below(40);
        p.spb = rnd.Below(3) == 0 ? rnd.Below(600) : (p.blockAlign >= hdr ? 1 + 8 * ((p.blockAlign - hdr) / hdr) : 0);
    } else {
        const unsigned sb = (p.bits + 7) / 8;
        p.blockAlign = rnd.Below(6) == 0 ? rnd.Below(3 * sb * ch + 1) : sb * ch;
    }
    p.extensible = (p.tag == 1 || p.tag == 3 || p.tag == 6 || p.tag == 7) && rnd.Below(5) == 0;
    return p;
}

Bytes FmtBody(const Plan& p) {
    Bytes b;
    Put16(b, p.extensible ? 0xFFFE : p.tag);
    Put16(b, p.channels);
    Put32(b, p.rate);
    Put32(b, p.rate * p.blockAlign);
    Put16(b, p.blockAlign);
    Put16(b, p.bits);
    if (p.extensible) {
        Put16(b, rnd.Below(8) == 0 ? 10 : 22);
        Put16(b, p.bits);   // valid bits
        Put32(b, 3);        // channel mask
        Put16(b, p.tag);
        static const unsigned char tail[14] = {0, 0, 0, 0, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
        b.insert(b.end(), tail, tail + 14);
        if (rnd.Below(8) == 0) b[b.size() - 1 - rnd.Below(14)] ^= 1;   // a wrong GUID
    } else if (p.tag == 2) {
        Put16(b, 4 + 2 * 0);   // cbSize, not looked at
        Put16(b, p.spb);
        const unsigned nc = unsigned(p.coef.size() / 2);
        Put16(b, nc);
        for (int c : p.coef) Put16(b, unsigned(c) & 0xFFFF);
    } else if (p.tag == 0x11) {
        Put16(b, 2);
        Put16(b, p.spb);
    } else if (rnd.Below(2)) {
        Put16(b, 0);   // WAVEFORMATEX with no extra bytes
    }
    if (rnd.Below(15) == 0) b.resize(rnd.Below(unsigned(b.size()) + 1));   // cut short
    return b;
}

Bytes DataBody(const Plan& p) {
    const unsigned ch = p.channels ? p.channels : 1;
    size_t len;
    if (p.tag == 2 || p.tag == 0x11) {
        const size_t blocks = rnd.Below(6);
        len = blocks * p.blockAlign + (rnd.Below(2) ? rnd.Below(p.blockAlign + 1) : 0);
    } else {
        const size_t stride = p.blockAlign ? p.blockAlign : 1;
        const size_t frames = rnd.Below(300);
        len = stride * frames + (rnd.Below(5) == 0 ? rnd.Below(5) : 0);
    }
    if (len > 200000) len = 200000;
    Bytes b = RandomBytes(len);
    if (p.tag == 3 && p.bits == 32) {   // mostly ordinary floats, now and then a NaN, an infinity or a huge one
        for (size_t i = 0; i + 4 <= len; i += 4) {
            float v = float(int(rnd.Below(2000001)) - 1000000) / 900000.0f;
            switch (rnd.Below(30)) {
            case 0: v = std::numeric_limits<float>::quiet_NaN(); break;
            case 1: v = -std::numeric_limits<float>::infinity(); break;
            case 2: v = 3e38f; break;
            case 3: continue;   // random bits
            default: break;
            }
            std::memcpy(&b[i], &v, 4);
        }
    } else if (p.tag == 3 && p.bits == 64) {
        for (size_t i = 0; i + 8 <= len; i += 8) {
            double v = double(int(rnd.Below(2000001)) - 1000000) / 900001.0;
            switch (rnd.Below(30)) {
            case 0: v = std::numeric_limits<double>::quiet_NaN(); break;
            case 1: v = 1e300; break;   // past float: infinity after the conversion
            case 2: v = 1e-310; break;  // subnormal double
            case 3: continue;
            default: break;
            }
            std::memcpy(&b[i], &v, 8);
        }
    } else if (p.tag == 2 && p.blockAlign) {
        // Block headers: predictor indexes mostly in range of the table in use.
        const unsigned nco = p.coef.empty() ? 7 : unsigned(p.coef.size() / 2);
        for (size_t at = 0; at + 7 * ch <= len; at += p.blockAlign)
            for (unsigned c = 0; c < ch; ++c) b[at + c] = (unsigned char)(rnd.Below(10) == 0 ? rnd.Below(256) : rnd.Below(nco ? nco : 1));
    } else if (p.tag == 0x11 && p.blockAlign) {
        for (size_t at = 0; at + 4 * ch <= len; at += p.blockAlign)
            for (unsigned c = 0; c < ch; ++c) b[at + 4 * c + 2] = (unsigned char)(rnd.Below(8) == 0 ? rnd.Below(256) : rnd.Below(89));
    }
    return b;
}

Bytes MakeFile() {
    if (rnd.Below(40) == 0) return RandomBytes(rnd.Below(64));   // noise
    const Plan p = MakePlan();
    Bytes chunks;
    const Bytes fmt = FmtBody(p), data = DataBody(p);
    const bool dataFirst = rnd.Below(6) == 0;
    auto junk = [&] {
        if (rnd.Below(4) != 0) return;
        const bool pad = rnd.Below(5) != 0;
        const Bytes body = RandomBytes(rnd.Below(40));
        Chunk(chunks, rnd.Below(2) ? "LIST" : "fact", body, pad);
    };
    junk();
    if (rnd.Below(25) != 0 && !dataFirst) { Chunk(chunks, "fmt ", fmt); junk(); }
    if (rnd.Below(25) != 0) {
        if (rnd.Below(12) == 0) {   // a data chunk that says it is longer than the file, or 0xFFFFFFFF
            Tag(chunks, "data");
            Put32(chunks, rnd.Below(2) ? 0xFFFFFFFFu : uint32_t(data.size() + 1 + rnd.Below(1000)));
            chunks.insert(chunks.end(), data.begin(), data.end());
        } else {
            Chunk(chunks, "data", data);
        }
    }
    if (dataFirst) Chunk(chunks, "fmt ", fmt);
    junk();
    if (rnd.Below(10) == 0) Chunk(chunks, "fmt ", FmtBody(MakePlan()));   // a second fmt: ignored
    if (rnd.Below(10) == 0) Chunk(chunks, "data", RandomBytes(rnd.Below(30)));
    Bytes f;
    Tag(f, rnd.Below(40) == 0 ? "RIFX" : "RIFF");
    Put32(f, uint32_t(chunks.size() + 4));
    Tag(f, rnd.Below(40) == 0 ? "WAVX" : "WAVE");
    f.insert(f.end(), chunks.begin(), chunks.end());
    if (rnd.Below(10) == 0) f.resize(rnd.Below(unsigned(f.size()) + 1));   // cut anywhere
    if (rnd.Below(10) == 0 && !f.empty())
        for (int k = 0, n = 1 + int(rnd.Below(4)); k < n; ++k) {
            const unsigned bit = rnd.Below(8);
            f[rnd.Below(unsigned(f.size()))] ^= (unsigned char)(1u << bit);
        }
    return f;
}

wav::Limits MakeLimits() {
    wav::Limits L;
    if (rnd.Below(6) != 0) return L;
    switch (rnd.Below(5)) {
    case 0: L.maxChunks = int(rnd.Below(6)); break;
    case 1: L.maxChannels = int(1 + rnd.Below(3)); break;
    case 2: L.maxOutputSamples = rnd.Below(2000); break;
    case 3: L.maxInputBytes = rnd.Below(400); break;
    default: L.maxSampleRate = rnd.Below(50000); L.maxChannels = 64; break;
    }
    return L;
}

struct Counts {
    int files = 0, decoded = 0, refused = 0, samples = 0, warnings = 0, bad = 0;
    int byEncoding[6] = {};
};

bool CompareFile(const Bytes& f, const wav::Limits& L, Counts& n, int i) {
    wav::WavAudio a;
    std::string err;
    const bool okC = wav::DecodeWav(f.data(), f.size(), a, &err, &L);
    WavInfo info{};
    const int32_t code0 = okay_wav_decode(f.data(), f.size(), L, nullptr, 0, nullptr, 0, &info);
    std::vector<float> s(size_t(info.samples));
    std::vector<int32_t> w(size_t(info.warnings));
    const int32_t code = okay_wav_decode(f.data(), f.size(), L, s.data(), s.size(), w.data(), w.size(), &info);
    ++n.files;
    static int shown = 0;
    auto show = [&](const char* what) {
        if (shown++ < 10)
            std::printf("  file #%d (%zu bytes): %s; C++ %s \"%s\", OkayScript %d \"%s\"\n", i, f.size(), what,
                        okC ? "ok" : "fail", err.c_str(), code, Message(code).c_str());
    };
    if (code != code0) { show("two calls disagree"); return false; }
    if (okC != (code == 0)) { show("success differs"); return false; }
    if (!okC) {
        ++n.refused;
        if (err != Message(code)) { show("error text differs"); return false; }
        return true;
    }
    ++n.decoded;
    ++n.byEncoding[int(a.encoding)];
    if (a.sampleRate != info.sampleRate || a.channels != info.channels || int(a.encoding) != info.encoding ||
        a.bitsPerSample != info.bitsPerSample) { show("format differs"); return false; }
    if (a.samples.size() != s.size()) { show("sample count differs"); return false; }
    bool ok = true;
    for (size_t k = 0; k < s.size(); ++k) ok = SameBits(a.samples[k], s[k], "sample", int(k)) && ok;
    n.samples += int(s.size());
    if (!ok) { show("samples differ"); return false; }
    if (a.warnings.size() != w.size()) { show("warning count differs"); return false; }
    for (size_t k = 0; k < w.size(); ++k)
        if (a.warnings[k] != Message(w[k])) { show("warning text differs"); return false; }
    n.warnings += int(w.size());
    // ToS16 on what was decoded (no NaN: the decoder makes none).
    const std::vector<int16_t> c16 = wav::ToS16(a);
    std::vector<int16_t> o16(s.size());
    okay_wav_to_s16(s.data(), s.size(), o16.data(), o16.size());
    if (c16 != o16) { show("ToS16 differs"); return false; }
    return true;
}

// WavStream over the same bytes: the open result (or error text), the format, a random mix of Read and Seek calls with
// the same counts, samples, positions and stop reasons, and the same warnings. Its own random numbers, so the files
// above stay the same.
InputRandom streamRnd(0x5743A7E3ULL);

struct StreamCounts {
    int streams = 0, refused = 0, calls = 0, stops = 0, bad = 0;
    long long samples = 0;
};

bool SameWarnings(const std::vector<std::string>& c, uint64_t h) {
    std::vector<int32_t> w(size_t(okay_wav_stream_warnings(h, nullptr, 0)));
    okay_wav_stream_warnings(h, w.data(), w.size());
    if (c.size() != w.size()) return false;
    for (size_t k = 0; k < w.size(); ++k)
        if (c[k] != Message(w[k])) return false;
    return true;
}

bool CompareStream(const Bytes& f, const wav::Limits& L, StreamCounts& n, int i) {
    wav::WavStream c;
    std::string err;
    const bool okC = c.Open(okay::AudioByteSource::FromPointer(f.data(), f.size()), &err, &L);
    int32_t code = -1;
    const uint64_t h = okay_wav_stream_open(f.data(), f.size(), L, &code);
    static int shown = 0;
    auto fail = [&](const char* what) {
        if (shown++ < 10) std::printf("  stream #%d (%zu bytes): %s\n", i, f.size(), what);
        okay_wav_stream_close(h);
        return false;
    };
    if (okC != (h != 0)) return fail("open differs");
    if (!okC) {
        ++n.refused;
        return err == Message(code) ? true : fail("open error text differs");
    }
    ++n.streams;
    WavStreamInfo info{};
    okay_wav_stream_info(h, &info);
    if (c.SampleRate() != info.sampleRate || c.Channels() != info.channels || int(c.GetEncoding()) != info.encoding ||
        c.BitsPerSample() != info.bitsPerSample || c.TotalFrames() != info.totalFrames)
        return fail("format differs");
    if (!SameWarnings(c.Warnings(), h)) return fail("open warnings differ");
    const size_t ch = size_t(c.Channels());
    const uint64_t total = c.TotalFrames();
    for (int op = 0; op < 24; ++op) {
        ++n.calls;
        if (streamRnd.Below(4) == 0) {
            uint64_t frame = total ? streamRnd.Next() % (total + 1) : 0;
            if (streamRnd.Below(8) == 0) frame = total + streamRnd.Below(1000);
            if (c.Seek(frame) != okay_wav_stream_seek(h, frame)) return fail("seek answer differs");
        } else {
            const size_t want = streamRnd.Below(4) == 0 ? streamRnd.Below(10) : streamRnd.Below(40000);
            std::vector<float> a(want * ch + 1), b(want * ch + 1);
            const size_t ga = c.Read(a.data(), want);
            const size_t gb = size_t(okay_wav_stream_read(h, b.data(), b.size(), want));
            if (ga != gb) return fail("read count differs");
            bool ok = true;
            for (size_t k = 0; k < ga * ch; ++k) ok = SameBits(a[k], b[k], "stream sample", int(k)) && ok;
            if (!ok) return fail("stream samples differ");
            n.samples += (long long)(ga * ch);
        }
        if (c.Position() != okay_wav_stream_position(h)) return fail("position differs");
        if (c.Error() != Message(okay_wav_stream_error(h))) return fail("stop reason differs");
        if (!c.Error().empty()) ++n.stops;
    }
    if (!SameWarnings(c.Warnings(), h)) return fail("warnings differ");
    okay_wav_stream_close(h);
    return true;
}

void CompareFiles() {
    Counts n;
    StreamCounts sn;
    for (int i = 0; i < 30000; ++i) {
        const Bytes f = MakeFile();
        const wav::Limits L = MakeLimits();
        if (!CompareFile(f, L, n, i)) ++n.bad;
        if (i % 3 == 0 && !CompareStream(f, L, sn, i)) ++sn.bad;
    }
    std::printf("wav streams: %d opened, %d refused, %d read and seek calls (%d after a stop), %lld samples read, %d differ\n",
                sn.streams, sn.refused, sn.calls, sn.stops, sn.samples, sn.bad);
    DifferTotal() += sn.bad;
    std::printf("wav files: %d compared (%d decoded, %d refused; %d samples, %d warnings), %d differ\n", n.files, n.decoded,
                n.refused, n.samples, n.warnings, n.bad);
    std::printf("  decoded by encoding: PCM %d, float %d, A-law %d, mu-law %d, MS ADPCM %d, IMA ADPCM %d\n", n.byEncoding[0],
                n.byEncoding[1], n.byEncoding[2], n.byEncoding[3], n.byEncoding[4], n.byEncoding[5]);
    DifferTotal() += n.bad;
}

// ToS16 around every rounding half and at the ends, and on random values (no NaN: the C++ leaves it undefined).
void CompareToS16() {
    std::vector<float> in;
    for (int k = -32800; k <= 32800; ++k) {
        const float base = float(k) + 0.5f;
        in.push_back(base / 32768.0f);
        in.push_back(std::nextafter(base, 1e9f) / 32768.0f);
        in.push_back(std::nextafter(base, -1e9f) / 32768.0f);
        in.push_back(float(k) / 32768.0f);
    }
    for (int i = 0; i < 100000; ++i) in.push_back((float(rnd.Below(1u << 24)) / float(1u << 23) - 1.0f) * 1.2f);
    const float extremes[] = {0.0f, -0.0f, 1.0f, -1.0f, 2.0f, -2.0f, 1e30f, -1e30f, std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(), 1e-40f, -1e-40f};
    for (float e : extremes) in.push_back(e);
    wav::WavAudio a;
    a.channels = 1;
    a.samples = in;
    const std::vector<int16_t> c16 = wav::ToS16(a);
    std::vector<int16_t> o16(in.size());
    okay_wav_to_s16(in.data(), in.size(), o16.data(), o16.size());
    int bad = 0;
    for (size_t i = 0; i < in.size(); ++i)
        if (c16[i] != o16[i]) {
            if (bad++ < 10) std::printf("  ToS16 %.9g: C++ %d, OkayScript %d\n", in[i], c16[i], o16[i]);
        }
    ReportCount("to s16", int(in.size()), bad);
}

void CompareTables() {
    int bad = 0;
    for (int i = 0; i < 89; ++i) if (wav::ImaAdpcmSteps()[i] != okay_wav_ima_step(i)) ++bad;
    for (int i = 0; i < 8; ++i) if (wav::ImaAdpcmIndexAdjust()[i] != okay_wav_ima_index_adjust(i)) ++bad;
    ReportCount("ima tables", 89 + 8, bad);
}

void TimeDecode() {
    // Ten seconds of 16-bit stereo and of IMA ADPCM stereo at 48 kHz.
    for (int kind = 0; kind < 2; ++kind) {
        Plan p;
        p.channels = 2;
        p.rate = 48000;
        if (kind == 0) { p.tag = 1; p.bits = 16; p.blockAlign = 4; }
        else { p.tag = 0x11; p.bits = 4; p.blockAlign = 1024; p.spb = 1 + 8 * ((1024 - 8) / 8); }
        Bytes chunks, fmt;
        Put16(fmt, p.tag); Put16(fmt, p.channels); Put32(fmt, p.rate); Put32(fmt, p.rate * p.blockAlign);
        Put16(fmt, p.blockAlign); Put16(fmt, p.bits); Put16(fmt, 2); Put16(fmt, p.spb);
        Chunk(chunks, "fmt ", fmt);
        Chunk(chunks, "data", RandomBytes(kind == 0 ? 48000 * 4 * 10 : 1024 * 470));
        Bytes f;
        Tag(f, "RIFF"); Put32(f, uint32_t(chunks.size() + 4)); Tag(f, "WAVE");
        f.insert(f.end(), chunks.begin(), chunks.end());
        wav::WavAudio a;
        WavInfo info{};
        okay_wav_decode(f.data(), f.size(), wav::Limits(), nullptr, 0, nullptr, 0, &info);
        std::vector<float> s(size_t(info.samples));
        std::vector<int32_t> w(size_t(info.warnings) + 1);
        const double tc = BestSeconds([&] { wav::DecodeWav(f.data(), f.size(), a); });
        const double to = BestSeconds([&] {
            okay_wav_decode(f.data(), f.size(), wav::Limits(), s.data(), s.size(), w.data(), w.size(), &info);
        });
        TimingLine(kind == 0 ? "wav pcm16" : "wav ima", tc, to, double(f.size()), "byte");
    }
}

} // namespace

int main() {
    CompareTables();
    CompareToS16();
    CompareFiles();
    if (TimingWanted()) TimeDecode();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
