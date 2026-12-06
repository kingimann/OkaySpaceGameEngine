// The engine's MP3 decoder (engine/src/Audio/Mp3Decoder.cpp: DecodeMp3, Mp3Stream) against its OkayScript port
// (okayscript/engine/audio/mp3.okay through mp3_c.okay; the comparisons are in mp3_compare_common.hpp). First the
// decoder's float tables, entry by entry. Then streams made up here by a small Layer III writer of our own, written from
// ISO/IEC 11172-3 and 13818-3 (the frame header, side information, scalefactor bit counts, the big-value Huffman
// pairs with linbits and signs, count1 quads with table A or B, the bit reservoir through main_data_begin) and the
// Xing/Info/LAME and VBRI header layouts: MPEG-1, 2 and 2.5 at every rate, mono, stereo, joint (mid/side, intensity)
// and dual channel, CRC words, long, start, short, stop and mixed blocks, every table selector (the unused ones too),
// scfsi, preflag, scalefactor scale, sub-block gains; with ID3v2 tags, junk between frames, frames of another format,
// wrong part2_3 lengths and main_data_begin pointing before the reservoir; and damaged: cut, bits flipped, noise. The
// samples are noise, not music: the point is that every path of the decoder runs on both sides. DecodeMp3 (with and
// without the gapless trim) and the stream (with and without the index, read, seeked, rewound and stepped a frame at a
// time) must give the same answers, sample bits included. mp3_files_compare.cpp does the same on the repository's real
// MP3 files. With OKAY_INTEROP_TIMING=1 it also times decoding on both sides. Our own code.
#include "mp3_compare_common.hpp"
#include "okay/Audio/PiFractionTrig.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace {

using mp3cmp::Bytes;

InputRandom rnd(0x3B3DEC0DEULL);

// Bits, most significant first, kept one to an element until the end (a frame is a few thousand bits).
struct BitList {
    std::vector<unsigned char> bits;
    void Put(uint32_t v, int n) {
        for (int i = n - 1; i >= 0; --i) bits.push_back((unsigned char)((v >> i) & 1u));
    }
    size_t Count() const { return bits.size(); }
    // Bytes from bit `from`, `count` whole bytes (zero bits past the end).
    Bytes ToBytes(size_t from, size_t count) const {
        Bytes out(count, 0);
        for (size_t k = 0; k < count * 8; ++k)
            if (from + k < bits.size() && bits[from + k]) out[k >> 3] |= (unsigned char)(0x80u >> (k & 7));
        return out;
    }
};

// The pair tables of Table B.7 by table number (the decoder's own copy of the standard's data): lengths, codes and
// the side of the x, y square; null where the table has no codes (0, 4, 14).
struct PairTable {
    const std::uint8_t* len;
    const std::uint32_t* code;
    int dim;
};
PairTable TableFor(int t) {
    using namespace okay::mp3tab;
    switch (t) {
    case 1: return {kLen1, kCode1, 2};
    case 2: return {kLen2, kCode2, 3};
    case 3: return {kLen3, kCode3, 3};
    case 5: return {kLen5, kCode5, 4};
    case 6: return {kLen6, kCode6, 4};
    case 7: return {kLen7, kCode7, 6};
    case 8: return {kLen8, kCode8, 6};
    case 9: return {kLen9, kCode9, 6};
    case 10: return {kLen10, kCode10, 8};
    case 11: return {kLen11, kCode11, 8};
    case 12: return {kLen12, kCode12, 8};
    case 13: return {kLen13, kCode13, 16};
    case 15: return {kLen15, kCode15, 16};
    case 16: return {kLen16, kCode16, 16};
    case 24: return {kLen24, kCode24, 16};
    default: return {nullptr, nullptr, 0};
    }
}
// A table selector's table number and linbits (selectors 16-23 use table 16, 24-31 table 24).
int SelTable(int sel) { return sel == 4 || sel == 14 ? 0 : sel < 16 ? sel : sel < 24 ? 16 : 24; }
int SelLinbits(int sel) {
    static const int l16[8] = {1, 2, 3, 4, 6, 8, 10, 13}, l24[8] = {4, 5, 6, 7, 8, 9, 11, 13};
    return sel < 16 ? 0 : sel < 24 ? l16[sel - 16] : l24[sel - 24];
}

struct Format {
    int ver = 3;        // 3 MPEG-1, 2 MPEG-2, 0 MPEG-2.5
    int srIdx = 0;
    int mode = 0;       // 0 stereo, 1 joint, 2 dual, 3 mono
    bool crc = false;
    bool Lsf() const { return ver != 3; }
    int Channels() const { return mode == 3 ? 1 : 2; }
    int Rate() const { static const int r[3] = {44100, 48000, 32000}; return r[srIdx] >> (ver == 3 ? 0 : ver == 2 ? 1 : 2); }
    int BandSet() const { return (ver == 3 ? 0 : ver == 2 ? 3 : 6) + srIdx; }
    int SideBytes() const { return Lsf() ? (Channels() == 1 ? 9 : 17) : (Channels() == 1 ? 17 : 32); }
    int Bitrate(int idx) const {
        static const int b1[15] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
        static const int b2[15] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
        return Lsf() ? b2[idx] : b1[idx];
    }
    int FrameBytes(int idx, int pad) const { return (Lsf() ? 72000 : 144000) * Bitrate(idx) / Rate() + pad; }
};

struct Granule {
    int part23 = 0, bigValues = 0, globalGain = 0, sfCompress = 0;
    bool ws = false;
    int blockType = 0;
    bool mixed = false;
    int tableSel[3] = {0, 0, 0}, sbGain[3] = {0, 0, 0};
    int region0 = 0, region1 = 0;
    bool preflag = false;
    int sfScale = 0, count1Table = 0;
};

// The scalefactor bits the standard gives this granule (what the decoder reads before the Huffman data).
int Part2Bits(const Format& f, int modeExt, const Granule& g, int gr, int ch, const int scfsi[2][4]) {
    const bool shortBlock = g.ws && g.blockType == 2;
    if (!f.Lsf()) {
        static const int s1[16] = {0, 0, 0, 0, 3, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4};
        static const int s2[16] = {0, 1, 2, 3, 0, 1, 2, 3, 1, 2, 3, 1, 2, 3, 2, 3};
        const int a = s1[g.sfCompress & 15], b = s2[g.sfCompress & 15];
        if (shortBlock) return g.mixed ? 8 * a + 9 * a + 18 * b : 18 * a + 18 * b;
        static const int bands[4] = {6, 5, 5, 5};
        int bits = 0;
        for (int grp = 0; grp < 4; ++grp)
            if (!(gr == 1 && scfsi[ch][grp])) bits += bands[grp] * (grp < 2 ? a : b);
        return bits;
    }
    // MPEG-2: the scalefactor_compress value picks the lengths and one of six partitions (13818-3, 2.4.3.2).
    int sc = g.sfCompress, len[4] = {0, 0, 0, 0}, table = 0;
    if ((modeExt & 1) && f.mode == 1 && ch == 1) {
        sc >>= 1;
        if (sc < 180) { len[0] = sc / 36; len[1] = (sc % 36) / 6; len[2] = sc % 6; table = 3; }
        else if (sc < 244) { sc -= 180; len[0] = sc >> 4; len[1] = (sc >> 2) & 3; len[2] = sc & 3; table = 4; }
        else { sc -= 244; len[0] = sc / 3; len[1] = sc % 3; table = 5; }
    } else if (sc < 400) { len[0] = (sc >> 4) / 5; len[1] = (sc >> 4) % 5; len[2] = (sc >> 2) & 3; len[3] = sc & 3; }
    else if (sc < 500) { sc -= 400; len[0] = (sc >> 2) / 5; len[1] = (sc >> 2) % 5; len[2] = sc & 3; table = 1; }
    else { sc -= 500; len[0] = sc / 3; len[1] = sc % 3; table = 2; }
    // dup-allow: the writer keeps its own copy of the standard's MPEG-2 partition table, so a wrong entry in the decoder's copy shows.
    static const int parts[6][3][4] = {
        {{6, 5, 5, 5}, {9, 9, 9, 9}, {6, 9, 9, 9}},     {{6, 5, 7, 3}, {9, 9, 12, 6}, {6, 9, 12, 6}},
        {{11, 10, 0, 0}, {18, 18, 0, 0}, {15, 18, 0, 0}}, {{7, 7, 7, 0}, {12, 12, 12, 0}, {6, 15, 12, 0}},
        {{6, 6, 6, 3}, {12, 9, 9, 6}, {6, 12, 9, 6}},   {{8, 8, 5, 0}, {15, 12, 9, 0}, {6, 18, 9, 0}},
    };
    const int kind = shortBlock ? (g.mixed ? 2 : 1) : 0;
    int bits = 0;
    for (int p = 0; p < 4; ++p) bits += parts[table][kind][p] * len[p];
    return bits;
}

// A value of a big-value pair for a table of side `dim` with `lin` linbits.
int PairValue(int dim, int lin) {
    const uint32_t pick = rnd.Below(8);
    if (pick < 4) return int(rnd.Below(uint32_t(dim < 3 ? dim : 3)));
    if (pick < 7 || lin == 0) return int(rnd.Below(uint32_t(dim)));
    const uint32_t extra = rnd.Below(1u << (lin < 10 ? lin : 10));
    return 15 + int(extra);
}

// One granule's Huffman bits (the scalefactors are random bits of the right count before them).
void PutGranule(BitList& w, const Format& f, int modeExt, Granule& g, int gr, int ch, const int scfsi[2][4]) {
    const size_t start = w.Count();
    const int part2 = Part2Bits(f, modeExt, g, gr, ch, scfsi);
    for (int k = 0; k < part2; ++k) w.Put(rnd.Below(2), 1);
    // The big-value regions as the standard bounds them.
    const int* bandLong = okay::kBandLong[f.BandSet()];
    const int bigLines = std::min(g.bigValues * 2, 576);
    // Block type 0 with the window-switching flag is reserved: read as a normal block with regions 7 and 13.
    const bool ws = g.ws && g.blockType != 0;
    const int region0 = g.ws ? 7 : g.region0, region1 = g.ws ? 13 : g.region1;
    int r0, r1;
    if (ws) {
        r0 = g.blockType == 2 ? 3 * okay::kBandShort[f.BandSet()][3] : bandLong[8];
        r1 = 576;
    } else {
        r0 = bandLong[std::min(region0 + 1, 22)];
        r1 = bandLong[std::min(region0 + region1 + 2, 22)];
    }
    r0 = std::min(r0, bigLines);
    r1 = std::min(std::max(r1, r0), bigLines);
    int line = 0;
    for (; line < bigLines; line += 2) {
        const int region = line < r0 ? 0 : line < r1 ? 1 : 2;
        const int sel = region == 2 && g.ws ? 0 : g.tableSel[region];   // no third selector when the window switches
        const PairTable t = TableFor(SelTable(sel));
        if (!t.len) continue;
        const int lin = SelLinbits(sel);
        const int x = PairValue(t.dim, lin);
        const int y = PairValue(t.dim, lin);
        const int sx = x > t.dim - 1 ? t.dim - 1 : x, sy = y > t.dim - 1 ? t.dim - 1 : y;
        const int sym = sx * t.dim + sy;
        w.Put(t.code[sym], t.len[sym]);
        if (lin > 0 && sx == 15) w.Put(uint32_t(x - 15), lin);
        if (sx != 0) w.Put(rnd.Below(2), 1);
        if (lin > 0 && sy == 15) w.Put(uint32_t(y - 15), lin);
        if (sy != 0) w.Put(rnd.Below(2), 1);
    }
    // count1 quads of -1, 0 and 1.
    const uint32_t room = uint32_t((576 - std::min(line, 576)) / 4);
    const uint32_t quads = rnd.Below(room < 40 ? room + 1 : 41);
    for (uint32_t q = 0; q < quads; ++q) {
        const uint32_t idx = rnd.Below(16);
        if (g.count1Table == 0) w.Put(okay::kQuadCodeA[idx], okay::kQuadLenA[idx]);
        else w.Put(15 - idx, 4);
        for (int k = 3; k >= 0; --k)
            if ((idx >> k) & 1) w.Put(rnd.Below(2), 1);
    }
    g.part23 = int(w.Count() - start);
}

Granule MakeGranuleFields(const Format& f) {
    Granule g;
    const uint32_t big = rnd.Below(6);
    g.bigValues = big == 0 ? int(rnd.Below(289)) : big == 1 ? int(rnd.Below(512)) : int(rnd.Below(60));
    const uint32_t loud = rnd.Below(5);
    g.globalGain = loud == 0 ? int(rnd.Below(256)) : 120 + int(rnd.Below(80));
    g.sfCompress = int(rnd.Below(f.Lsf() ? 512 : 16));
    g.ws = rnd.Below(3) == 0;
    if (g.ws) {
        g.blockType = int(rnd.Below(4));
        g.mixed = rnd.Below(3) == 0;
        g.tableSel[0] = int(rnd.Below(32));
        g.tableSel[1] = int(rnd.Below(32));
        for (int w = 0; w < 3; ++w) g.sbGain[w] = int(rnd.Below(8));
    } else {
        for (int r = 0; r < 3; ++r) g.tableSel[r] = int(rnd.Below(32));
        g.region0 = int(rnd.Below(16));
        g.region1 = int(rnd.Below(8));
    }
    g.preflag = rnd.Below(4) == 0;
    g.sfScale = int(rnd.Below(2));
    g.count1Table = int(rnd.Below(2));
    return g;
}

void PutSide(BitList& s, const Format& f, int begin, const int scfsi[2][4], const Granule gs[2][2], int ngr) {
    const int nch = f.Channels();
    s.Put(uint32_t(begin), f.Lsf() ? 8 : 9);
    s.Put(rnd.Below(4), f.Lsf() ? (nch == 1 ? 1 : 2) : (nch == 1 ? 5 : 3));   // private bits
    if (!f.Lsf())
        for (int ch = 0; ch < nch; ++ch)
            for (int b = 0; b < 4; ++b) s.Put(uint32_t(scfsi[ch][b]), 1);
    for (int gr = 0; gr < ngr; ++gr)
        for (int ch = 0; ch < nch; ++ch) {
            const Granule& g = gs[gr][ch];
            s.Put(uint32_t(g.part23 & 4095), 12);
            s.Put(uint32_t(g.bigValues), 9);
            s.Put(uint32_t(g.globalGain), 8);
            s.Put(uint32_t(g.sfCompress), f.Lsf() ? 9 : 4);
            s.Put(g.ws ? 1 : 0, 1);
            if (g.ws) {
                s.Put(uint32_t(g.blockType), 2);
                s.Put(g.mixed ? 1 : 0, 1);
                s.Put(uint32_t(g.tableSel[0]), 5);
                s.Put(uint32_t(g.tableSel[1]), 5);
                for (int w = 0; w < 3; ++w) s.Put(uint32_t(g.sbGain[w]), 3);
            } else {
                for (int r = 0; r < 3; ++r) s.Put(uint32_t(g.tableSel[r]), 5);
                s.Put(uint32_t(g.region0), 4);
                s.Put(uint32_t(g.region1), 3);
            }
            if (!f.Lsf()) s.Put(g.preflag ? 1 : 0, 1);
            s.Put(uint32_t(g.sfScale), 1);
            s.Put(uint32_t(g.count1Table), 1);
        }
}

void PutHeader(Bytes& out, const Format& f, int brIdx, int pad, int modeExt) {
    out.push_back(0xFF);
    out.push_back((unsigned char)(0xE0 | (f.ver << 3) | (1 << 1) | (f.crc ? 0 : 1)));
    const uint32_t priv = rnd.Below(2);
    out.push_back((unsigned char)((brIdx << 4) | (f.srIdx << 2) | (pad << 1) | int(priv)));
    const uint32_t low = rnd.Below(16);
    out.push_back((unsigned char)((f.mode << 6) | (modeExt << 4) | int(low)));
    if (f.crc) {
        const uint32_t c = rnd.Below(65536);
        out.push_back((unsigned char)(c >> 8));
        out.push_back((unsigned char)c);
    }
}

// The writer's place in the stream: where the last audio frame's main data ended and how many bytes at its end are
// free for the next frame to borrow through main_data_begin.
struct Reservoir {
    size_t slotEnd = 0;
    int free = 0;
};

void PutAudioFrame(Bytes& out, const Format& f, Reservoir& res) {
    const int nch = f.Channels(), ngr = f.Lsf() ? 1 : 2;
    const int modeExt = int(rnd.Below(4));
    int scfsi[2][4] = {};
    if (!f.Lsf())
        for (int ch = 0; ch < nch; ++ch)
            for (int b = 0; b < 4; ++b) scfsi[ch][b] = int(rnd.Below(2));
    Granule g[2][2];
    BitList main;
    for (int gr = 0; gr < ngr; ++gr)
        for (int ch = 0; ch < nch; ++ch) {
            g[gr][ch] = MakeGranuleFields(f);
            PutGranule(main, f, modeExt, g[gr][ch], gr, ch, scfsi);
            if (rnd.Below(25) == 0) g[gr][ch].part23 += int(rnd.Below(40)) - 20;   // a wrong length
            if (g[gr][ch].part23 < 0) g[gr][ch].part23 = 0;
        }
    const int dataBytes = int((main.Count() + 7) / 8);
    // main_data_begin may reach further back than this frame's data is long (the data then lies wholly in the
    // reservoir, the rest of the borrowed bytes are zeros), up to the full 511 (MPEG-1) or 255 bytes.
    const int maxBegin = std::min(res.free, f.Lsf() ? 255 : 511);
    int begin = 0;
    const uint32_t how = rnd.Below(30);
    if (how < 16) begin = int(rnd.Below(uint32_t(std::min(maxBegin, dataBytes) + 1)));
    else if (how < 18) begin = maxBegin;
    else if (how == 29) begin = int(rnd.Below(f.Lsf() ? 256 : 512));   // perhaps before the reservoir: silence
    const int fixedBytes = 4 + (f.crc ? 2 : 0) + f.SideBytes();
    const int pad = int(rnd.Below(2));
    int brIdx = 14;
    for (int idx = 1; idx <= 14; ++idx)
        if (f.FrameBytes(idx, pad) - fixedBytes >= dataBytes - std::min(begin, maxBegin)) { brIdx = idx; break; }
    const uint32_t bump = rnd.Below(16);
    if (bump < 4 && brIdx < 14) ++brIdx;
    if (bump == 15) brIdx = 14;   // a large frame with room to spare: a full reservoir for the next one
    const int frameBytes = f.FrameBytes(brIdx, pad);
    const int mainLen = frameBytes - fixedBytes;
    BitList side;
    PutSide(side, f, begin, scfsi, g, ngr);
    PutHeader(out, f, brIdx, pad, modeExt);
    const Bytes sideBytes = side.ToBytes(0, size_t(f.SideBytes()));
    out.insert(out.end(), sideBytes.begin(), sideBytes.end());
    // The first `borrow` bytes of the data go to the end of the last frame's main data (when begin is honest).
    const int borrow = begin <= maxBegin ? begin : 0;
    if (borrow > 0) {
        const Bytes head = main.ToBytes(0, size_t(borrow));
        std::copy(head.begin(), head.end(), out.begin() + std::ptrdiff_t(res.slotEnd - size_t(borrow)));
    }
    const int own = std::min(dataBytes - borrow, mainLen);
    const Bytes body = main.ToBytes(size_t(borrow) * 8, size_t(own > 0 ? own : 0));
    out.insert(out.end(), body.begin(), body.end());
    for (int k = own > 0 ? own : 0; k < mainLen; ++k) {
        const uint32_t v = rnd.Below(256);
        out.push_back((unsigned char)v);
    }
    res.slotEnd = out.size();
    res.free = mainLen - (own > 0 ? own : 0);
}

// A Xing/Info (or VBRI) header frame, which carries no audio. Now and then its size is picked so that the LAME tag's
// delay and padding word ends exactly at the frame's end, or one byte past it.
void PutHeaderFrame(Bytes& out, const Format& f, int frames) {
    int brIdx = f.Lsf() ? 8 : 9, pad = 0;
    const uint32_t flags = rnd.Below(16);
    const int tagAt = 4 + (f.crc ? 2 : 0) + f.SideBytes() + 8 + ((flags & 1) ? 4 : 0) + ((flags & 2) ? 4 : 0) +
                      ((flags & 4) ? 100 : 0) + ((flags & 8) ? 4 : 0);
    if (rnd.Below(3) == 0) {
        std::vector<std::pair<int, int>> fits;
        for (int idx = 1; idx <= 14; ++idx)
            for (int pd = 0; pd < 2; ++pd) {
                const int room = f.FrameBytes(idx, pd) - tagAt;
                if (room == 24 || room == 23) fits.push_back({idx, pd});
            }
        if (!fits.empty()) {
            const auto pick = fits[rnd.Below(uint32_t(fits.size()))];
            brIdx = pick.first;
            pad = pick.second;
        }
    }
    PutHeader(out, f, brIdx, pad, 0);
    const size_t frameStart = out.size() - 4 - (f.crc ? 2 : 0);
    const int frameBytes = f.FrameBytes(brIdx, pad);
    while (out.size() < frameStart + size_t(frameBytes)) out.push_back(0);
    const uint32_t kind = rnd.Below(8);
    const size_t at = frameStart + 4 + (f.crc ? 2 : 0) + size_t(f.SideBytes());
    auto put4 = [&](size_t p, const char* t) { for (int k = 0; k < 4; ++k) if (p + k < out.size()) out[p + k] = (unsigned char)t[k]; };
    auto putBe = [&](size_t p, uint32_t v) { for (int k = 0; k < 4; ++k) if (p + k < out.size()) out[p + k] = (unsigned char)(v >> (24 - 8 * k)); };
    if (kind == 7) {
        put4(frameStart + 36, "VBRI");
        return;
    }
    put4(at, kind < 4 ? "Xing" : "Info");
    putBe(at + 4, flags);
    size_t p = at + 8;
    if (flags & 1) { putBe(p, uint32_t(frames)); p += 4; }
    if (flags & 2) p += 4;
    if (flags & 4) p += 100;
    if (flags & 8) p += 4;
    static const char* const tags[5] = {"LAME", "Lavf", "Lavc", "GOGO", "XXXX"};
    const uint32_t tag = rnd.Below(5);
    put4(p, tags[tag]);
    const uint32_t delay = rnd.Below(4096);
    const uint32_t padding = rnd.Below(4096);
    const unsigned char word[3] = {(unsigned char)(delay >> 4), (unsigned char)(((delay & 15) << 4) | (padding >> 8)),
                                   (unsigned char)padding};
    for (int k = 0; k < 3; ++k)
        if (p + 21 + k < frameStart + size_t(frameBytes)) out[p + 21 + k] = word[k];
}

Format RandomFormat() {
    Format f;
    const uint32_t v = rnd.Below(3);
    f.ver = v == 0 ? 3 : v == 1 ? 2 : 0;
    f.srIdx = int(rnd.Below(3));
    f.mode = int(rnd.Below(4));
    f.crc = rnd.Below(4) == 0;
    return f;
}

// A run of junk longer than the decoder's 8 KiB read window can be (6,000 to 20,000 bytes, none 0xFF so no frame
// header appears in it): the frame search must read on past the window's end.
void PutLongJunk(Bytes& out) {
    const uint32_t n = 6000 + rnd.Below(14000);
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t b = rnd.Below(255);
        out.push_back((unsigned char)b);
    }
}

Bytes MakeFile() {
    Bytes out;
    const uint32_t noise = rnd.Below(40);
    if (noise == 0) {
        const uint32_t n = rnd.Below(3000);
        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t b = rnd.Below(256);
            out.push_back((unsigned char)b);
        }
        return out;
    }
    if (rnd.Below(8) == 0) {   // an ID3v2 tag (sometimes with a footer)
        const uint32_t len = rnd.Below(300);
        const uint32_t footer = rnd.Below(4);
        const unsigned char head[10] = {'I', 'D', '3', 4, 0, (unsigned char)(footer == 0 ? 0x10 : 0), 0, 0,
                                        (unsigned char)(len >> 7), (unsigned char)(len & 0x7F)};
        out.insert(out.end(), head, head + 10);
        for (uint32_t k = 0; k < len + (footer == 0 ? 10 : 0); ++k) {
            const uint32_t b = rnd.Below(256);
            out.push_back((unsigned char)b);
        }
    }
    if (rnd.Below(30) == 0) PutLongJunk(out);
    const Format f = RandomFormat();
    const int frames = 1 + int(rnd.Below(10));
    if (rnd.Below(4) == 0) {
        const uint32_t off = rnd.Below(5);
        PutHeaderFrame(out, f, frames + int(off) - 2);
    }
    Reservoir res;
    for (int k = 0; k < frames; ++k) {
        const uint32_t extra = rnd.Below(15);
        if (extra == 0) {   // junk between frames: the reservoir does not see it
            if (rnd.Below(6) == 0) {
                PutLongJunk(out);
            } else {
                const uint32_t n = rnd.Below(60);
                for (uint32_t j = 0; j < n; ++j) {
                    const uint32_t b = rnd.Below(256);
                    out.push_back((unsigned char)b);
                }
            }
            res.free = 0;
        } else if (extra == 1) {   // a frame of another format (skipped once the first frame is known)
            Reservoir other;
            PutAudioFrame(out, RandomFormat(), other);
            res.free = 0;
        }
        PutAudioFrame(out, f, res);
    }
    const uint32_t damage = rnd.Below(8);
    if (damage == 0 && !out.empty()) {
        const uint32_t keep = rnd.Below(uint32_t(out.size()));
        out.resize(keep);
    } else if (damage == 1 && !out.empty()) {
        const uint32_t flips = 1 + rnd.Below(10);
        for (uint32_t j = 0; j < flips; ++j) {
            const uint32_t at = rnd.Below(uint32_t(out.size()));
            const uint32_t bit = rnd.Below(8);
            out[at] ^= (unsigned char)(1u << bit);
        }
    }
    return out;
}

void TimeDecode() {
    // A long stereo MPEG-1 stream of the writer's frames.
    Bytes f;
    Format fmt;
    fmt.ver = 3;
    fmt.mode = 1;
    Reservoir res;
    for (int k = 0; k < 200; ++k) PutAudioFrame(f, fmt, res);
    okay::Mp3Audio a;
    Mp3Info info{};
    okay_mp3_decode(f.data(), f.size(), true, nullptr, 0, &info);
    std::vector<float> out(size_t(info.samples));
    const double tc = BestSeconds([&] { okay::DecodeMp3(f.data(), f.size(), a); });
    const double to = BestSeconds([&] { okay_mp3_decode(f.data(), f.size(), true, out.data(), out.size(), &info); });
    TimingLine("mp3", tc, to, double(out.size()), "sample");
}

} // namespace

// okay::SinCosPiFraction (PiFractionTrig.hpp, which builds the tables above) against pi_trig.okay, as doubles: every
// num in -600 .. 600 over every den in 1 .. 160, then 20,000 random pairs with num up to 2^40. The float tables hide a
// last-bit change in a double; this does not.
int ComparePiTrig() {
    int compared = 0, bad = 0;
    auto one = [&](long long num, long long den) {
        double s = 0, c = 0, ps = 0, pc = 0;
        okay::SinCosPiFraction(num, den, s, c);
        okay_mp3_sin_cos_pi(num, den, &ps, &pc);
        ++compared;
        uint64_t a[4];
        std::memcpy(&a[0], &s, 8);
        std::memcpy(&a[1], &ps, 8);
        std::memcpy(&a[2], &c, 8);
        std::memcpy(&a[3], &pc, 8);
        if (a[0] != a[1] || a[2] != a[3]) {
            if (++bad <= 10)
                std::printf("  sin/cos of %lld pi / %lld: C++ %.17g %.17g, OkayScript %.17g %.17g\n", num, den, s, c, ps, pc);
        }
    };
    for (long long den = 1; den <= 160; ++den)
        for (long long num = -600; num <= 600; ++num) one(num, den);
    InputRandom r(0x7121A7ULL);
    for (int i = 0; i < 20000; ++i) {
        const long long den = 1 + (long long)r.Below(5000);
        const long long num = (long long)(r.Next() >> 23) - (1LL << 40);
        one(num, den);
    }
    std::printf("pi fraction sin and cos: %d compared, %d differ\n", compared, bad);
    return bad;
}

int main() {
    using namespace mp3cmp;
    int tableCount = 0;
    const int tableBad = CompareTables(tableCount);
    std::printf("mp3 tables: %d entries compared, %d differ\n", tableCount, tableBad);
    DifferTotal() += tableBad;
    const int trigBad = ComparePiTrig();
    DifferTotal() += trigBad;

    Counts n;
    InputRandom streamRnd(0x57AE11ULL);
    for (int i = 0; i < 1500; ++i) {
        const Bytes f = MakeFile();
        const uint32_t trim = rnd.Below(2);
        bool ok = CompareDecode(f, trim != 0, n, i);
        if (i % 3 == 0) {
            const uint32_t index = rnd.Below(4);
            ok = CompareStream(f, trim != 0, index != 0, streamRnd, 24, n, i) && ok;
        }
        if (!ok) ++n.bad;
    }
    std::printf("mp3 made-up files: %d compared (%d decoded, %d refused, %d with a LAME tag; %lld frames, %lld as "
                "silence; %lld samples), %d differ\n",
                n.files, n.decoded, n.refused, n.lame, n.framesDecoded, n.framesSkipped, n.samples, n.bad);
    std::printf("mp3 streams: %d opened, %d calls, %lld samples\n", n.streams, n.calls, n.streamSamples);
    DifferTotal() += n.bad;
    if (TimingWanted()) TimeDecode();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
