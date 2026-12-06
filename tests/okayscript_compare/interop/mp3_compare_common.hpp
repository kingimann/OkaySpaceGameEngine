#pragma once
// Shared by mp3_compare.cpp (made-up streams) and mp3_files_compare.cpp (the repository's MP3 files): the engine's MP3
// decoder (engine/src/Audio/Mp3Decoder.cpp, included here once) against its OkayScript port
// (okayscript/engine/audio/mp3.okay through mp3_c.okay): the decoder's float tables bit for bit, DecodeMp3 (result,
// format, frame counts, LAME fields, every sample's bits) and Mp3Stream (open, then a random mix of Read, Seek, Rewind
// and DecodeFrame calls with the same answers). Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Audio/AudioByteSource.cpp"   // the memory source Mp3Stream reads (standard library only)
#include "../../../engine/src/Audio/Mp3Decoder.cpp"        // the decoder (standard library only)

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

struct Mp3Info {
    int32_t sampleRate, channels;
    int64_t samples;
    int32_t framesDecoded, framesSkipped, encoderDelay, encoderPadding, hasLameTag;
    uint32_t xingFrames;
    int32_t samplesPerFrame;
};

extern "C" {
OKAY_C int32_t okay_mp3_decode(const uint8_t* data, uint64_t n, bool trim, float* out, uint64_t room, Mp3Info* info);
OKAY_C uint64_t okay_mp3_message(int32_t code, char* buf, uint64_t cap);
OKAY_C uint64_t okay_mp3_stream_open(const uint8_t* data, uint64_t n, bool trim, bool index, int32_t* error);
OKAY_C void okay_mp3_stream_close(uint64_t h);
OKAY_C void okay_mp3_stream_info(uint64_t h, Mp3Info* info);
OKAY_C uint64_t okay_mp3_stream_read(uint64_t h, float* dst, uint64_t room, uint64_t maxFrames);
OKAY_C bool okay_mp3_stream_seek(uint64_t h, int64_t frame);
OKAY_C void okay_mp3_stream_rewind(uint64_t h);
OKAY_C uint64_t okay_mp3_stream_decode_frame(uint64_t h, float* out, uint64_t room);
OKAY_C void okay_mp3_tables(float* out, uint64_t room);
}

namespace mp3cmp {

using Bytes = std::vector<unsigned char>;

inline std::string Message(int32_t code) {
    char buf[128];
    const uint64_t n = okay_mp3_message(code, buf, sizeof buf);
    return std::string(buf, size_t(n < sizeof buf ? n : sizeof buf));
}

// The decoder's float tables, in the order okay_mp3_tables writes them; the count that differ.
inline int CompareTables(int& compared) {
    const okay::Tables& t = okay::GetTables();
    std::vector<float> c;
    auto add = [&](const float* p, size_t n) { c.insert(c.end(), p, p + n); };
    add(t.pow43, 8208);
    add(t.window, 512);
    add(&t.cosSynth[0][0], 33 * 32);
    add(&t.cos36[0][0], 36 * 18);
    add(&t.cos12[0][0], 12 * 6);
    add(&t.winLong[0][0], 4 * 36);
    add(t.winShort, 12);
    add(t.aliasCs, 8);
    add(t.aliasCa, 8);
    add(&t.isRatio[0][0], 7 * 2);
    std::vector<float> o(c.size());
    okay_mp3_tables(o.data(), o.size());
    int bad = 0;
    for (size_t i = 0; i < c.size(); ++i) bad += SameBits(c[i], o[i], "table entry", int(i)) ? 0 : 1;
    compared = int(c.size());
    return bad;
}

struct Counts {
    int files = 0, decoded = 0, refused = 0, lame = 0, bad = 0;
    long long samples = 0, framesDecoded = 0, framesSkipped = 0;
    int streams = 0, calls = 0;
    long long streamSamples = 0;
};

inline bool CompareDecode(const Bytes& f, bool trim, Counts& n, int i) {
    okay::Mp3Audio a;
    std::string err;
    okay::Mp3Options opt;
    opt.trimGapless = trim;
    const bool okC = okay::DecodeMp3(f.data(), f.size(), a, &err, &opt);
    Mp3Info info{};
    const int32_t code0 = okay_mp3_decode(f.data(), f.size(), trim, nullptr, 0, &info);
    std::vector<float> s(size_t(info.samples));
    const int32_t code = okay_mp3_decode(f.data(), f.size(), trim, s.data(), s.size(), &info);
    ++n.files;
    static int shown = 0;
    auto show = [&](const char* what) {
        if (shown++ < 10)
            std::printf("  file #%d (%zu bytes): %s; C++ %s \"%s\" %zu samples, OkayScript %d \"%s\" %zu samples\n", i,
                        f.size(), what, okC ? "ok" : "fail", err.c_str(), a.samples.size(), code,
                        Message(code).c_str(), s.size());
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
    if (a.framesDecoded != info.framesDecoded || a.framesSkipped != info.framesSkipped) return show("frame counts differ");
    if (int(a.hasLameTag) != info.hasLameTag || a.encoderDelay != info.encoderDelay ||
        a.encoderPadding != info.encoderPadding)
        return show("LAME fields differ");
    if (a.samples.size() != s.size()) return show("sample count differs");
    bool ok = true;
    for (size_t k = 0; k < s.size(); ++k) ok = SameBits(a.samples[k], s[k], "sample", int(k)) && ok;
    if (!ok) return show("samples differ");
    n.samples += (long long)s.size();
    n.framesDecoded += a.framesDecoded;
    n.framesSkipped += a.framesSkipped;
    if (a.hasLameTag) ++n.lame;
    return true;
}

// The stream: open (with or without the index), then `ops` calls drawn from `r`.
inline bool CompareStream(const Bytes& f, bool trim, bool index, InputRandom& r, int ops, Counts& n, int i) {
    okay::Mp3Stream c;
    std::string err;
    okay::Mp3Options opt;
    opt.trimGapless = trim;
    const bool okC = c.Open(okay::AudioByteSource::FromPointer(f.data(), f.size()), &err, &opt, index);
    int32_t code = -1;
    const uint64_t h = okay_mp3_stream_open(f.data(), f.size(), trim, index, &code);
    static int shown = 0;
    auto fail = [&](const char* what) {
        if (shown++ < 10) std::printf("  stream #%d (%zu bytes, index %d): %s\n", i, f.size(), int(index), what);
        okay_mp3_stream_close(h);
        return false;
    };
    if (okC != (h != 0)) return fail("open differs");
    if (!okC) return err == Message(code) ? true : fail("open error text differs");
    ++n.streams;
    auto sameInfo = [&]() {
        Mp3Info info{};
        okay_mp3_stream_info(h, &info);
        return c.SampleRate() == info.sampleRate && c.Channels() == info.channels && c.TotalFrames() == info.samples &&
               c.FramesDecoded() == info.framesDecoded && c.FramesSkipped() == info.framesSkipped &&
               int(c.HasLameTag()) == info.hasLameTag && c.EncoderDelay() == info.encoderDelay &&
               c.EncoderPadding() == info.encoderPadding && c.XingFrames() == info.xingFrames &&
               c.SamplesPerFrame() == info.samplesPerFrame;
    };
    if (!sameInfo()) return fail("format differs");
    const size_t ch = size_t(c.Channels());
    const int64_t total = c.TotalFrames();
    for (int op = 0; op < ops; ++op) {
        ++n.calls;
        const uint32_t kind = r.Below(10);
        if (kind < 2) {
            int64_t frame = total > 0 ? int64_t(r.Next() % uint64_t(total + 1)) : 0;
            const uint32_t odd = r.Below(10);
            if (odd == 0) frame = -int64_t(r.Below(100)) - 1;
            if (odd == 1) frame = total + int64_t(r.Below(5000));
            if (c.Seek(frame) != okay_mp3_stream_seek(h, frame)) return fail("seek answer differs");
        } else if (kind == 2) {
            c.Rewind();
            okay_mp3_stream_rewind(h);
        } else if (kind == 3) {
            std::vector<float> a;
            const bool more = c.DecodeFrame(a);
            std::vector<float> b(4608);
            const uint64_t got = okay_mp3_stream_decode_frame(h, b.data(), b.size());
            if (more != (got != ~uint64_t(0))) return fail("decode-frame answer differs");
            if (more) {
                if (a.size() != got) return fail("decode-frame count differs");
                bool ok = true;
                for (size_t k = 0; k < a.size(); ++k) ok = SameBits(a[k], b[k], "frame sample", int(k)) && ok;
                if (!ok) return fail("decode-frame samples differ");
                n.streamSamples += (long long)a.size();
            }
        } else {
            const uint32_t small = r.Below(4);
            const size_t want = small == 0 ? r.Below(10) : r.Below(6000);
            std::vector<float> a(want * ch + 1), b(want * ch + 1);
            const size_t ga = c.Read(a.data(), want);
            const size_t gb = size_t(okay_mp3_stream_read(h, b.data(), b.size(), want));
            if (ga != gb) return fail("read count differs");
            bool ok = true;
            for (size_t k = 0; k < ga * ch; ++k) ok = SameBits(a[k], b[k], "stream sample", int(k)) && ok;
            if (!ok) return fail("stream samples differ");
            n.streamSamples += (long long)(ga * ch);
        }
        if (!sameInfo()) return fail("counts differ after a call");
    }
    okay_mp3_stream_close(h);
    return true;
}

} // namespace mp3cmp
