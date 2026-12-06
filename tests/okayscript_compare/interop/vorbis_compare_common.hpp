#pragma once
// Shared by vorbis_compare.cpp (made-up streams) and vorbis_files_compare.cpp (the repository's Ogg Vorbis files): the
// engine's Vorbis decoder (engine/src/Audio/VorbisDecoder.cpp, included here once) against its OkayScript port
// (okayscript/engine/audio/vorbis.okay through vorbis_c.okay): the decoder's float tables bit for bit, DecodeVorbis
// (result or error text, format, stream counts, the truncated flag, every sample's bits) and VorbisStream (open, then a
// random mix of Read and Seek calls with the same answers). Our own code.
#include "c_abi.hpp"
#include "../../../engine/src/Audio/AudioByteSource.cpp"   // the memory source VorbisStream reads (standard library only)
#include "../../../engine/src/Audio/VorbisDecoder.cpp"     // the decoder (standard library only)

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

struct VorbisInfo {
    int32_t sampleRate, channels;
    int64_t samples;
    int32_t streamsFound, streamsDecoded, truncated;
};

extern "C" {
OKAY_C int32_t okay_vorbis_decode(const uint8_t* data, uint64_t n, bool allStreams, uint64_t maxSamples, float* out,
                                  uint64_t room, VorbisInfo* info);
OKAY_C uint64_t okay_vorbis_message(int32_t code, char* buf, uint64_t cap);
OKAY_C uint64_t okay_vorbis_stream_open(const uint8_t* data, uint64_t n, int32_t* error);
OKAY_C void okay_vorbis_stream_close(uint64_t h);
OKAY_C void okay_vorbis_stream_info(uint64_t h, VorbisInfo* info);
OKAY_C uint64_t okay_vorbis_stream_read(uint64_t h, float* dst, uint64_t room, uint64_t maxFrames);
OKAY_C bool okay_vorbis_stream_seek(uint64_t h, int64_t frame);
OKAY_C uint64_t okay_vorbis_tables(int32_t blockExp, float* out, uint64_t room);
OKAY_C void okay_vorbis_bark_map(int32_t rate, int32_t mapSize, int32_t n, int32_t* out, uint64_t room);
}

namespace vorbiscmp {

using Bytes = std::vector<unsigned char>;

inline std::string Message(int32_t code) {
    char buf[128];
    const uint64_t n = okay_vorbis_message(code, buf, sizeof buf);
    return std::string(buf, size_t(n < sizeof buf ? n : sizeof buf));
}

// The floor dB table and the MDCT twiddles of every block size (64 .. 8192), then Bark maps for floor 0 at the given
// rates and map sizes; the count that differ.
inline int CompareTables(int& compared) {
    int bad = 0;
    compared = 0;
    for (int b = 6; b <= 13; ++b) {
        std::vector<float> c(okay::FloorDbTable(), okay::FloorDbTable() + 256);
        okay::Mdct m;
        m.Init((1 << b) / 2);
        c.insert(c.end(), m.tw.begin(), m.tw.end());
        c.insert(c.end(), m.ftw.begin(), m.ftw.end());
        std::vector<float> o(c.size());
        const uint64_t n = okay_vorbis_tables(b, o.data(), o.size());
        if (n != c.size()) { std::printf("  table size differs for block 2^%d\n", b); ++bad; continue; }
        for (size_t i = 0; i < c.size(); ++i) bad += SameBits(c[i], o[i], "table entry", int(i)) ? 0 : 1;
        compared += int(c.size());
    }
    return bad;
}

inline int CompareBarkMaps(InputRandom& r, int count, int& compared) {
    int bad = 0;
    compared = 0;
    for (int k = 0; k < count; ++k) {
        okay::Floor0 f;
        const uint32_t pickRate = r.Below(4);
        f.rate = pickRate == 0 ? int(1 + r.Below(65535)) : (pickRate == 1 ? 44100 : (pickRate == 2 ? 22050 : 8000));
        f.barkMapSize = int(1 + r.Below(pickRate == 0 ? 65535 : 512));
        const int n = 1 << (5 + r.Below(8));
        okay::BuildBarkMap(f, 0, n);
        std::vector<int32_t> o(size_t(n) + 1);
        okay_vorbis_bark_map(f.rate, f.barkMapSize, n, o.data(), o.size());
        for (int i = 0; i <= n; ++i)
            if (f.map[0][size_t(i)] != o[size_t(i)]) {
                if (bad < 10)
                    std::printf("  bark map rate %d size %d n %d [%d]: C++ %d, OkayScript %d\n", f.rate, f.barkMapSize, n,
                                i, f.map[0][size_t(i)], o[size_t(i)]);
                ++bad;
            }
        compared += n + 1;
    }
    return bad;
}

// The Ogg CRC-32 (polynomial 0x04C11DB7, no reflection, zero start), one bit at a time.
// Not okay::ImageWrite::Crc32: that is the reflected zlib CRC. The tests keep their own so a wrong decoder table shows
// (vorbis_compare.cpp's writer pages, vorbis_files_compare.cpp's damaged pages made valid again).
inline uint32_t OggCrc(const unsigned char* p, size_t n) {
    uint32_t crc = 0;
    for (size_t i = 0; i < n; ++i) {
        crc ^= uint32_t(p[i]) << 24;
        for (int k = 0; k < 8; ++k) crc = (crc & 0x80000000u) != 0 ? (crc << 1) ^ 0x04C11DB7u : crc << 1;  // dup-allow: Ogg's unreflected CRC
    }
    return crc;
}

struct Counts {
    int files = 0, decoded = 0, refused = 0, truncated = 0, chained = 0, bad = 0;
    long long samples = 0;
    int streams = 0, calls = 0;
    long long streamSamples = 0;
};

inline bool CompareDecode(const Bytes& f, bool allStreams, uint64_t maxSamples, Counts& n, int i) {
    okay::VorbisAudio a;
    okay::VorbisOptions opt;
    opt.allStreams = allStreams;
    opt.maxSamples = size_t(maxSamples);
    DecodeSides d;
    d.okC = okay::DecodeVorbis(f.data(), f.size(), a, &d.err, &opt);
    VorbisInfo info{};
    const int start = d.AskPort(
        [&](float* out, uint64_t room) {
            return okay_vorbis_decode(f.data(), f.size(), allStreams, maxSamples, out, room, &info);
        },
        [&] { return info.samples; }, Message, a.samples.size(), i, f.size(), n.files, n.refused);
    if (start <= 0) return start == 0;  // dup-allow: the FLAC test's DecodeSides glue, around this port's own C call
    ++n.decoded;
    if (a.sampleRate != info.sampleRate || a.channels != info.channels) return d.Show("format differs");
    if (a.streamsFound != info.streamsFound || a.streamsDecoded != info.streamsDecoded) return d.Show("stream counts differ");
    if (int(a.truncated) != info.truncated) return d.Show("truncated flag differs");
    if (a.samples.size() != d.s.size()) return d.Show("sample count differs");
    if (!SameSamples(a.samples.data(), d.s.data(), d.s.size(), "sample")) return d.Show("samples differ");
    n.samples += (long long)d.s.size();
    if (a.truncated) ++n.truncated;
    if (a.streamsFound > 1) ++n.chained;
    return true;
}

// The stream: open, then `ops` calls drawn from `r`.
inline bool CompareStream(const Bytes& f, InputRandom& r, int ops, Counts& n, int i) {
    okay::VorbisStream c;
    std::string err;
    const bool okC = c.Open(okay::AudioByteSource::FromPointer(f.data(), f.size()), &err);
    int32_t code = -1;
    const uint64_t h = okay_vorbis_stream_open(f.data(), f.size(), &code);
    static int shown = 0;
    auto fail = [&](const char* what) {
        if (shown++ < 10)
            std::printf("  stream #%d (%zu bytes): %s (C++ \"%s\", OkayScript %d \"%s\")\n", i, f.size(), what,
                        err.c_str(), code, Message(code).c_str());
        okay_vorbis_stream_close(h);
        return false;
    };
    if (okC != (h != 0)) return fail("open differs");
    if (!okC) return err == Message(code) ? true : fail("open error text differs");
    ++n.streams;
    VorbisInfo info{};
    okay_vorbis_stream_info(h, &info);
    if (c.SampleRate() != info.sampleRate || c.Channels() != info.channels || c.TotalFrames() != info.samples)
        return fail("format differs");
    const size_t ch = size_t(c.Channels());
    const int64_t total = c.TotalFrames();
    for (int op = 0; op < ops; ++op) {
        ++n.calls;
        const uint32_t kind = r.Below(10);
        if (kind < 3) {
            const int64_t frame = RandomSeekFrame(r, total);
            if (c.Seek(frame) != okay_vorbis_stream_seek(h, frame)) return fail("seek answer differs");
        } else {
            const char* bad = ReadBoth(
                r, 9000, ch, [&](float* dst, size_t want) { return c.Read(dst, want); },
                [&](float* dst, uint64_t room, uint64_t want) { return okay_vorbis_stream_read(h, dst, room, want); }, n.streamSamples);
            if (bad) return fail(bad);
        }
    }
    okay_vorbis_stream_close(h);
    return true;
}

} // namespace vorbiscmp
