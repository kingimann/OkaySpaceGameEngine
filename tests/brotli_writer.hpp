#pragma once
// Tests only: a small Brotli WRITER (RFC 7932), so the tests can build streams by hand and know exactly what each one says.
// Written from the RFC's text (section 1.5.1 bit packing, 3.2 canonical codes, 3.4 / 3.5 prefix code formats, 4 distances,
// 5 insert-and-copy codes, 9 the stream and meta-block headers). It does not search for matches: the caller lists the
// commands. Its own tables are typed in from the RFC's printed tables (not taken from the decoder), so a decoder table that
// was worked out wrongly does not agree with them. Used by tests/test_brotli.cpp and tests/test_browser_webfont.cpp.
#include <cstddef>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace brw {

struct BitWriter {
    std::vector<std::uint8_t> bytes;
    int used = 0;   // bits used in the last byte (0 = the next bit starts a new byte)
    void Bit(unsigned b) {
        if (used == 0) bytes.push_back(0);
        if (b & 1u) bytes.back() = std::uint8_t(bytes.back() | (1u << used));
        used = (used + 1) & 7;
    }
    // an integer value: least significant bit first (section 1.5.1)
    void Put(std::uint64_t v, int bits) { for (int i = 0; i < bits; ++i) Bit(unsigned(v >> i) & 1u); }
    // a prefix code: most significant bit first
    void PutCode(std::uint32_t code, int len) { for (int i = len - 1; i >= 0; --i) Bit((code >> i) & 1u); }
    void ToByte() { while (used) Bit(0); }
    void Bytes(const std::uint8_t* p, std::size_t n) { ToByte(); bytes.insert(bytes.end(), p, p + n); }
};

// Section 3.2: the canonical codes of a list of lengths (0 = no code).
inline std::vector<std::uint32_t> CanonicalCodes(const std::vector<int>& lens) {
    int count[16] = {0};
    for (int l : lens) if (l) ++count[l];
    std::uint32_t next[16] = {0}, code = 0;
    for (int b = 1; b < 16; ++b) { code = (code + std::uint32_t(count[b - 1])) << 1; next[b] = code; }
    std::vector<std::uint32_t> out(lens.size(), 0);
    for (std::size_t s = 0; s < lens.size(); ++s) if (lens[s]) out[s] = next[lens[s]]++;
    return out;
}

// Lengths of a complete code over `used` symbols of an alphabet: as equal as possible (2^L - k of length L - 1, the rest L).
inline std::vector<int> FlatLengths(int alphabet, const std::vector<int>& used) {
    std::vector<int> lens(std::size_t(alphabet), 0);
    const int k = int(used.size());
    if (k < 2) return lens;
    int L = 0;
    while ((1 << L) < k) ++L;
    int shorter = (1 << L) - k;
    for (int s : used) lens[std::size_t(s)] = shorter-- > 0 ? L - 1 : L;
    return lens;
}

struct Code {
    std::vector<int> lens;
    std::vector<std::uint32_t> codes;
    bool zeroBits = false;   // one symbol: no bits
    void Emit(BitWriter& w, int sym) const { if (!zeroBits) w.PutCode(codes[std::size_t(sym)], lens[std::size_t(sym)]); }
};

inline int WidthFor(int alphabet) { int w = 0; while ((1 << w) < alphabet) ++w; return w; }

// Section 3.4: a simple prefix code over 1..4 symbols (in the order given; treeSelect for 4 symbols).
inline Code WriteSimple(BitWriter& w, int alphabet, const std::vector<int>& syms, int treeSelect = 0) {
    Code c;
    c.lens.assign(std::size_t(alphabet), 0);
    w.Put(1, 2);
    w.Put(syms.size() - 1, 2);
    for (int s : syms) w.Put(std::uint64_t(s), WidthFor(alphabet));
    static const int kShapes[5][4] = {{0, 0, 0, 0}, {1, 1, 0, 0}, {1, 2, 2, 0}, {2, 2, 2, 2}, {1, 2, 3, 3}};
    const int shape = syms.size() == 4 ? 3 + treeSelect : int(syms.size()) - 1;
    if (syms.size() == 4) w.Put(std::uint64_t(treeSelect), 1);
    for (std::size_t i = 0; i < syms.size(); ++i) c.lens[std::size_t(syms[i])] = kShapes[shape][i];
    c.zeroBits = syms.size() == 1;
    c.codes = CanonicalCodes(c.lens);
    return c;
}

// One entry of the code-length sequence of a complex code: a length 0..15, or 16 / 17 with the value of its extra bits.
struct Token { int sym; int extra; };

// Section 3.5: a complex prefix code written from its code-length tokens; `lens` is what the tokens expand to (the caller
// works it out; WriteComplex below does it for plain lengths).
inline Code WriteComplexTokens(BitWriter& w, const std::vector<Token>& tokens, const std::vector<int>& lens, int hskip = 0) {
    static const int kOrder[18] = {1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    std::vector<int> usedSyms;
    for (const Token& t : tokens) {
        bool seen = false;
        for (int u : usedSyms) seen = seen || u == t.sym;
        if (!seen) usedSyms.push_back(t.sym);
    }
    std::vector<int> clens = FlatLengths(18, usedSyms);
    const bool single = usedSyms.size() == 1;
    if (single) clens[std::size_t(usedSyms[0])] = 1;   // (written as a length; it takes no bits when it is the only one)
    w.Put(std::uint64_t(hskip), 2);
    int space = 32;
    for (int i = hskip; i < 18; ++i) {
        const int v = clens[std::size_t(kOrder[i])];
        // the fixed code for the lengths 0..5, in the order the bits are read
        static const int kBits[6][5] = {{2, 0, 0}, {4, 1, 1, 1, 0}, {3, 1, 1, 0}, {2, 0, 1}, {2, 1, 0}, {4, 1, 1, 1, 1}};
        for (int b = 1; b <= kBits[v][0]; ++b) w.Bit(unsigned(kBits[v][b]));
        if (v) space -= 32 >> v;
        if (!single && space == 0) break;
    }
    Code clc;
    clc.lens = clens;
    clc.codes = CanonicalCodes(clens);
    clc.zeroBits = single;
    for (const Token& t : tokens) {
        clc.Emit(w, t.sym);
        if (t.sym == 16) w.Put(std::uint64_t(t.extra), 2);
        if (t.sym == 17) w.Put(std::uint64_t(t.extra), 3);
    }
    Code c;
    c.lens = lens;
    c.codes = CanonicalCodes(lens);
    return c;
}

// A complex code from plain lengths: each length written as itself, up to the last non-zero one.
inline Code WriteComplex(BitWriter& w, const std::vector<int>& lens, int hskip = 0) {
    std::size_t last = 0;
    for (std::size_t s = 0; s < lens.size(); ++s) if (lens[s]) last = s;
    std::vector<Token> tokens;
    for (std::size_t s = 0; s <= last; ++s) tokens.push_back({lens[s], 0});
    return WriteComplexTokens(w, tokens, lens, hskip);
}

// A code for the symbols `used`: simple when allowed and possible, otherwise complex.
inline Code WriteCodeFor(BitWriter& w, int alphabet, std::vector<int> used, bool preferSimple) {
    std::vector<int> uniq;
    for (int s : used) { bool seen = false; for (int u : uniq) seen = seen || u == s; if (!seen) uniq.push_back(s); }
    if (uniq.empty()) uniq.push_back(0);
    if (uniq.size() == 1 || (preferSimple && uniq.size() <= 4)) return WriteSimple(w, alphabet, uniq, uniq.size() == 4 ? 1 : 0);
    return WriteComplex(w, FlatLengths(alphabet, uniq));
}

// ---- headers (section 9) ---------------------------------------------------------------------------------------------------
inline void WriteWindow(BitWriter& w, int wbits) {
    if (wbits == 16) { w.Put(0, 1); return; }
    if (wbits >= 18) { w.Put(1, 1); w.Put(std::uint64_t(wbits - 17), 3); return; }
    w.Put(1, 1); w.Put(0, 3);
    w.Put(wbits == 17 ? 0 : std::uint64_t(wbits - 8), 3);
}
inline void WriteMlen(BitWriter& w, std::size_t mlen) {
    const std::size_t v = mlen - 1;
    int nibbles = 4;
    while (nibbles < 6 && (v >> (4 * nibbles)) != 0) ++nibbles;
    w.Put(std::uint64_t(nibbles - 4), 2);
    w.Put(v, 4 * nibbles);
}
inline void WriteStoredBlock(BitWriter& w, const std::uint8_t* p, std::size_t n) {   // ISLAST 0, uncompressed
    w.Put(0, 1);
    WriteMlen(w, n);
    w.Put(1, 1);
    w.Bytes(p, n);
}
inline void WriteLastEmpty(BitWriter& w) { w.Put(1, 1); w.Put(1, 1); w.ToByte(); }
/// Header of a compressed meta-block with one block type per category, one literal and one distance tree.
inline void WritePlainHeader(BitWriter& w, bool isLast, std::size_t mlen, int npostfix, int ndirect, int contextMode) {
    w.Put(isLast ? 1 : 0, 1);
    if (isLast) w.Put(0, 1);
    WriteMlen(w, mlen);
    if (!isLast) w.Put(0, 1);
    w.Put(0, 1); w.Put(0, 1); w.Put(0, 1);   // NBLTYPESL, NBLTYPESI, NBLTYPESD = 1
    w.Put(std::uint64_t(npostfix), 2);
    w.Put(std::uint64_t(ndirect >> npostfix), 4);
    w.Put(std::uint64_t(contextMode), 2);
    w.Put(0, 1); w.Put(0, 1);                // NTREESL, NTREESD = 1
}

/// A whole stream of uncompressed meta-blocks (at most `chunk` bytes each), as the RFC's trivial compressor lays them out.
inline std::vector<std::uint8_t> StoredStream(const std::uint8_t* p, std::size_t n, std::size_t chunk = 65536) {
    BitWriter w;
    WriteWindow(w, 16);
    for (std::size_t at = 0; at < n; at += chunk) WriteStoredBlock(w, p + at, n - at < chunk ? n - at : chunk);
    WriteLastEmpty(w);
    return w.bytes;
}

// ---- commands (sections 4 and 5), with the RFC's printed tables -------------------------------------------------------------
const std::uint32_t kInsFirst[24] = {0, 1, 2, 3, 4, 5, 6, 8, 10, 14, 18, 26, 34, 50, 66, 98, 130, 194, 322, 578, 1090, 2114, 6210, 22594};
const int kInsBits[24] = {0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 7, 8, 9, 10, 12, 14, 24};
const std::uint32_t kCopyFirst[24] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 18, 22, 30, 38, 54, 70, 102, 134, 198, 326, 582, 1094, 2118};
const int kCopyBits[24] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 7, 8, 9, 10, 24};
// section 6: the block count codes, as printed
const std::uint32_t kBlkFirst[26] = {1, 5, 9, 13, 17, 25, 33, 41, 49, 65, 81, 97, 113, 145, 177, 209, 241, 305, 369, 497, 753, 1265, 2289, 4337, 8433, 16625};
const int kBlkBits[26] = {2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 7, 8, 9, 10, 11, 12, 13, 24};

inline int LengthCode(const std::uint32_t* first, std::uint32_t len) { int c = 23; while (first[c] > len) --c; return c; }

/// The insert-and-copy symbol for an insert code and a copy code (the table in section 5); implicit = distance symbol 0.
inline int CommandSymbol(int ins, int copy, bool implicit) {
    if (implicit && ins < 8 && copy < 16) return (copy < 8 ? 0 : 64) + (ins << 3) + (copy & 7);
    static const int kCells[9][3] = {{128, 0, 0}, {192, 0, 8}, {256, 8, 0}, {320, 8, 8}, {384, 0, 16}, {448, 16, 0}, {512, 8, 16}, {576, 16, 8}, {640, 16, 16}};
    for (const auto& c : kCells)
        if (ins >= c[1] && ins < c[1] + 8 && copy >= c[2] && copy < c[2] + 8) return c[0] + ((ins - c[1]) << 3) + (copy - c[2]);
    return -1;
}

struct Dist { int sym; std::uint32_t extra; int bits; };
/// Section 4, the other way round: a distance symbol >= 16 and its extra bits for a distance (sym -1 if none can say it).
inline Dist DistanceFor(std::uint64_t dist, int npostfix, int ndirect) {
    if (dist >= 1 && dist <= std::uint64_t(ndirect)) return {15 + int(dist), 0, 0};
    const int count = 48 << npostfix;
    for (int k = 0; k < count; ++k) {
        const int nbits = 1 + (k >> (npostfix + 1));
        const std::uint64_t h = std::uint64_t(k) >> npostfix, l = std::uint64_t(k) & ((1u << npostfix) - 1);
        const std::uint64_t offset = ((2 + (h & 1)) << nbits) - 4;
        if (dist < std::uint64_t(ndirect) + 1 + l) continue;
        const std::uint64_t rest = dist - std::uint64_t(ndirect) - 1 - l;
        if (rest & ((1u << npostfix) - 1)) continue;
        const std::uint64_t q = rest >> npostfix;
        if (q >= offset && q - offset < (std::uint64_t(1) << nbits)) return {16 + ndirect + k, std::uint32_t(q - offset), nbits};
    }
    return {-1, 0, 0};
}

struct Command {
    std::vector<std::uint8_t> literals;
    std::uint32_t copy = 4;     // copy length (ignored for the last command when the literals end the meta-block)
    bool implicit = false;      // distance symbol 0 through the insert-and-copy code
    Dist dist{0, 0, 0};         // the distance symbol (0..15 special, then direct / coded) and its extra bits
    bool last = false;          // ends the meta-block after its literals: no distance written
};

/// One compressed meta-block (one block type each, one literal / distance tree) with these commands.
inline void WriteCommands(BitWriter& w, const std::vector<Command>& cmds, bool isLast, std::size_t mlen, int npostfix = 0, int ndirect = 0,
                          int contextMode = 0, bool preferSimple = false) {
    WritePlainHeader(w, isLast, mlen, npostfix, ndirect, contextMode);
    std::vector<int> lits, syms, dists;
    std::vector<int> cmdSym;
    for (const Command& c : cmds) {
        for (std::uint8_t b : c.literals) lits.push_back(b);
        const int ic = LengthCode(kInsFirst, std::uint32_t(c.literals.size())), cc = LengthCode(kCopyFirst, c.copy);
        cmdSym.push_back(CommandSymbol(ic, cc, c.implicit));
        syms.push_back(cmdSym.back());
        if (!c.implicit && !c.last) dists.push_back(c.dist.sym);
    }
    const Code lit = WriteCodeFor(w, 256, lits, preferSimple);
    const Code ins = WriteCodeFor(w, 704, syms, preferSimple);
    const Code dst = WriteCodeFor(w, 16 + ndirect + (48 << npostfix), dists, preferSimple);
    for (std::size_t i = 0; i < cmds.size(); ++i) {
        const Command& c = cmds[i];
        const int ic = LengthCode(kInsFirst, std::uint32_t(c.literals.size())), cc = LengthCode(kCopyFirst, c.copy);
        ins.Emit(w, cmdSym[i]);
        w.Put(c.literals.size() - kInsFirst[ic], kInsBits[ic]);
        w.Put(c.copy - kCopyFirst[cc], kCopyBits[cc]);
        for (std::uint8_t b : c.literals) lit.Emit(w, b);
        if (c.implicit || c.last) continue;
        dst.Emit(w, c.dist.sym);
        w.Put(c.dist.extra, c.dist.bits);
    }
}

// ---- random streams (for comparing two decoders, and for timing) -------------------------------------------------------------
// Code lengths for symbol frequencies (0 = unused) that make a complete prefix code of at most 15 bits: first about
// -log2(p) each, then lengthened (the rarest first) while the code is over-full, then shortened (the most frequent first)
// while it has room. Each step changes the Kraft sum by one term, and a longest code can always be shortened while there
// is room (the room is a multiple of its term), so this ends complete. At least two used symbols.
inline std::vector<int> LengthsFor(const std::vector<std::uint64_t>& freq) {
    std::uint64_t total = 0;
    for (std::uint64_t f : freq) total += f;
    std::vector<int> lens(freq.size(), 0);
    std::int64_t kraft = 0;
    const std::int64_t kFull = 1 << 15;
    for (std::size_t s = 0; s < freq.size(); ++s) {
        if (!freq[s]) continue;
        int l = 1;
        while (l < 15 && (freq[s] << l) < total) ++l;
        lens[s] = l;
        kraft += kFull >> l;
    }
    while (kraft > kFull) {   // lengthen the rarest symbol that can be
        std::size_t pick = freq.size();
        for (std::size_t s = 0; s < freq.size(); ++s)
            if (lens[s] && lens[s] < 15 && (pick == freq.size() || freq[s] < freq[pick])) pick = s;
        kraft -= kFull >> (lens[pick] + 1);
        ++lens[pick];
    }
    while (kraft < kFull) {   // shorten the most frequent symbol whose term still fits
        std::size_t pick = freq.size();
        for (std::size_t s = 0; s < freq.size(); ++s)
            if (lens[s] > 1 && (kFull >> lens[s]) <= kFull - kraft && (pick == freq.size() || freq[s] > freq[pick])) pick = s;
        kraft += kFull >> lens[pick];
        --lens[pick];
    }
    return lens;
}

// A code for symbols with these frequencies: one symbol (no bits), a simple code when asked and possible, else complex.
inline Code WriteCodeForCounts(BitWriter& w, const std::vector<std::uint64_t>& freq, bool preferSimple) {
    std::vector<int> used;
    for (std::size_t s = 0; s < freq.size(); ++s) if (freq[s]) used.push_back(int(s));
    if (used.size() <= 1 || (preferSimple && used.size() <= 4)) return WriteCodeFor(w, int(freq.size()), used, preferSimple);
    return WriteComplex(w, LengthsFor(freq));
}

// What the random stream writer takes from the decoder under test instead of typing it in again: the static dictionary
// (section 8, Appendix A / B): WordBits(length) is NDBITS, Word(length, wordId, dst) writes the transformed word and
// gives its length (negative when there is no such word); and the literal context lookups (section 7.1, checked against
// the RFC by tests/test_brotli.cpp).
struct DecoderTables {
    int (*WordBits)(int length);
    int (*Word)(int length, std::uint64_t wordId, std::uint8_t* dst);
    std::uint8_t (*ContextLut)(int table, int i);
};

struct StreamRandom {
    std::uint64_t s;
    std::uint64_t Next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 0x2545F4914F6CDD1DULL; }
    std::uint32_t Below(std::uint32_t n) { return std::uint32_t(Next() % n); }
};

struct StreamShape {
    std::size_t bytes = 3000;     // about this many output bytes in all
    int metaBlocks = 3;           // at most this many meta-blocks
    int literalPercent = 50;      // about this share of the commands start with literals
    bool blockSwitches = true;    // up to 3 block types per category
    bool onlyCompressed = false;  // no metadata or uncompressed meta-blocks (for timing)
};

// Section 9.2: a count of block types or trees, 1..256.
inline void WriteCount256(BitWriter& w, int v) {
    if (v == 1) { w.Put(0, 1); return; }
    w.Put(1, 1);
    if (v == 2) { w.Put(0, 3); return; }
    int n = 0;
    while ((2 << n) <= v - 1) ++n;
    w.Put(std::uint64_t(n), 3);
    w.Put(std::uint64_t(v - 1 - (1 << n)), n);
}

// Section 7.3: a context map, with runs of zeros (when rleMax > 0) and the move-to-front transform (when mtf).
inline void WriteContextMap(BitWriter& w, const std::vector<std::uint8_t>& map, int trees, int rleMax, bool mtf) {
    if (trees < 2) return;
    std::vector<int> values(map.begin(), map.end());
    if (mtf) {   // each value as its position in a list that starts 0..255 and moves each value used to the front
        std::vector<int> order(256);
        for (int k = 0; k < 256; ++k) order[std::size_t(k)] = k;
        for (int& v : values) {
            int pos = 0;
            while (order[std::size_t(pos)] != v) ++pos;
            order.erase(order.begin() + pos);
            order.insert(order.begin(), v);
            v = pos;
        }
    }
    struct Tok { int sym; std::uint64_t extra; int bits; };
    std::vector<Tok> toks;
    for (std::size_t i = 0; i < values.size();) {
        if (values[i] != 0) { toks.push_back({values[i] + rleMax, 0, 0}); ++i; continue; }
        std::size_t run = 0;
        while (i + run < values.size() && values[i + run] == 0) ++run;
        i += run;
        while (run > 0) {
            if (run == 1 || rleMax == 0) { toks.push_back({0, 0, 0}); --run; continue; }
            int sbits = 0;
            while (sbits < rleMax && (std::size_t(2) << sbits) <= run) ++sbits;
            const std::size_t take = std::min(run, (std::size_t(2) << sbits) - 1);
            toks.push_back({sbits, take - (std::size_t(1) << sbits), sbits});
            run -= take;
        }
    }
    if (rleMax) { w.Put(1, 1); w.Put(std::uint64_t(rleMax - 1), 4); }
    else w.Put(0, 1);
    std::vector<std::uint64_t> freq(std::size_t(trees + rleMax), 0);
    for (const Tok& t : toks) ++freq[std::size_t(t.sym)];
    const Code c = WriteCodeForCounts(w, freq, toks.size() % 2 == 0);
    for (const Tok& t : toks) { c.Emit(w, t.sym); w.Put(t.extra, t.bits); }
    w.Put(mtf ? 1 : 0, 1);
}

// A valid Brotli stream with random contents in every part of the format: window sizes, metadata and uncompressed
// meta-blocks, up to three block types per category with block switches of all three kinds, the four context modes,
// literal and distance context maps (runs of zeros, move-to-front), NPOSTFIX / NDIRECT, simple and complex codes, every
// kind of distance (the last ones, the twelve near the last two, direct, coded) and static dictionary words. Each
// compressed meta-block is planned first, in the order a decoder reads it (section 9.3), working out the output as it
// goes (so every literal is written with the tree its context selects); then its header, codes and elements are
// written. `decoded` gets the output.
inline std::vector<std::uint8_t> RandomStream(StreamRandom& rnd, const StreamShape& shape, const DecoderTables& tab,
                                              std::vector<std::uint8_t>* decoded = nullptr) {
    BitWriter w;
    static const int kWindows[8] = {10, 12, 16, 17, 18, 20, 22, 24};
    const int wbits = kWindows[rnd.Below(8)];
    WriteWindow(w, wbits);
    const std::uint64_t window = (std::uint64_t(1) << wbits) - 16;
    std::vector<std::uint8_t> out;
    std::uint32_t ring[4] = {16, 15, 11, 4};
    int last = 3;
    static const int kDelta[6] = {-1, 1, -2, 2, -3, 3};
    static const char* const kWords[8] = {"the ", "and ", "brotli ", "data ", "<div>", "font ", "glyph ", "of "};
    const int metas = 1 + int(rnd.Below(std::uint32_t(shape.metaBlocks)));
    bool ended = false;
    for (int m = 0; m < metas; ++m) {
        const bool isLast = m == metas - 1 && rnd.Below(4) != 0;
        const std::size_t target = 1 + rnd.Below(std::uint32_t(2 * shape.bytes / std::size_t(metas) + 1));
        const std::uint32_t kind = shape.onlyCompressed ? 9 : rnd.Below(10);
        if (!isLast && kind == 0) {   // metadata: skipped by the decoder
            const std::uint32_t skip = rnd.Below(40);
            w.Put(0, 1); w.Put(3, 2); w.Put(0, 1);
            if (skip == 0) w.Put(0, 2);
            else { w.Put(1, 2); w.Put(skip - 1, 8); }
            w.ToByte();
            for (std::uint32_t k = 0; k < skip; ++k) w.bytes.push_back(std::uint8_t(rnd.Next()));
            continue;
        }
        if (!isLast && kind == 1) {   // uncompressed
            std::vector<std::uint8_t> raw(target);
            for (auto& b : raw) b = std::uint8_t(rnd.Next());
            WriteStoredBlock(w, raw.data(), raw.size());
            out.insert(out.end(), raw.begin(), raw.end());
            continue;
        }
        // ---- a compressed meta-block: its shape
        int types[3];
        for (int& t : types) t = shape.blockSwitches ? 1 + int(rnd.Below(3)) : 1;
        const int npostfix = int(rnd.Below(4));
        const int ndirect = int(rnd.Below(16)) << npostfix;
        const int distAlphabet = 16 + ndirect + (48 << npostfix);
        std::vector<int> modes(static_cast<std::size_t>(types[0]));
        for (int& md : modes) md = int(rnd.Below(4));
        const int litTrees = 1 + int(rnd.Below(5)), distTrees = 1 + int(rnd.Below(3));
        std::vector<std::uint8_t> litMap(std::size_t(64 * types[0])), distMap(std::size_t(4 * types[2]));
        const bool flatMap = rnd.Below(3) == 0;   // long runs of one tree
        for (auto& v : litMap) v = std::uint8_t(flatMap && rnd.Below(8) ? 0 : rnd.Below(std::uint32_t(litTrees)));
        for (auto& v : distMap) v = std::uint8_t(rnd.Below(std::uint32_t(distTrees)));
        std::vector<int> countCodes[3];   // the block count codes each category uses
        for (auto& cc : countCodes) {
            const int k = 1 + int(rnd.Below(4));
            for (int i = 0; i < k; ++i) cc.push_back(int(rnd.Below(i == 0 ? 6 : 12)));
        }
        // ---- the plan: each element as (code, tree, symbol, extra bits); code 0..2 the literal / command / distance
        // trees, 3..5 the block type codes, 6..8 the block count codes, 9 bits alone
        struct Item { int code, tree, sym; std::uint64_t extra; int bits; };
        std::vector<Item> items;
        struct Block { int type = 0, previous = 1; std::uint64_t left = 0; } blk[3];
        Item firstCount[3] = {};
        auto pickCount = [&](int c) {
            const int code = countCodes[c][rnd.Below(std::uint32_t(countCodes[c].size()))];
            std::uint64_t extra = rnd.Next() & ((std::uint64_t(1) << kBlkBits[code]) - 1);
            if (kBlkBits[code] > 6) extra &= 63;   // short blocks: many switches
            blk[c].left = kBlkFirst[code] + extra;
            return Item{6 + c, 0, code, extra, kBlkBits[code]};
        };
        for (int c = 0; c < 3; ++c) {
            if (types[c] < 2) blk[c].left = ~std::uint64_t(0);
            else firstCount[c] = pickCount(c);
        }
        auto nextInBlock = [&](int c) {
            if (types[c] < 2) return;
            if (blk[c].left == 0) {
                const int t = int(rnd.Below(std::uint32_t(types[c])));
                int sym = t + 2;
                if (t == blk[c].previous && rnd.Below(2)) sym = 0;
                else if (t == (blk[c].type + 1) % types[c] && rnd.Below(2)) sym = 1;
                items.push_back({3 + c, 0, sym, 0, 0});
                items.push_back(pickCount(c));
                blk[c].previous = blk[c].type;
                blk[c].type = t;
            }
            --blk[c].left;
        };
        const std::size_t start = out.size(), end = start + target;
        const int style = int(rnd.Below(3));
        auto literal = [&]() -> std::uint8_t {
            if (style == 0) return std::uint8_t(rnd.Next());
            if (style == 1) return std::uint8_t('a' + rnd.Below(1 + rnd.Below(26)));
            const char* wd = kWords[rnd.Below(8)];
            return std::uint8_t(wd[rnd.Below(std::uint32_t(std::char_traits<char>::length(wd)))]);
        };
        while (out.size() < end) {
            const std::size_t room = end - out.size();
            std::uint64_t insert = rnd.Below(100) < std::uint32_t(shape.literalPercent) ? 1 + rnd.Below(rnd.Below(8) == 0 ? 300 : 12) : rnd.Below(3);
            std::uint32_t copy = 2 + rnd.Below(rnd.Below(6) == 0 ? 200 : 20);
            bool lastCommand = insert >= room || room < 30;
            if (lastCommand) insert = room;
            const std::uint64_t reach = std::min<std::uint64_t>(out.size() + insert, window);
            bool implicit = false;
            int dcode = -1;
            Dist d{0, 0, 0};
            std::uint64_t dist = 0;
            std::vector<std::uint8_t> word;
            bool isWord = false;
            if (!lastCommand) {
                const std::uint32_t how = rnd.Below(10);   // 0..1 the last distance, 2..3 the other special codes, 4 a word
                if (how <= 1 && ring[last] <= reach) {
                    dcode = 0;
                    dist = ring[last];
                    implicit = how == 0;
                } else if (how <= 3) {
                    const int c = 1 + int(rnd.Below(15));
                    const std::int64_t v = c < 4 ? std::int64_t(ring[(last - c) & 3])
                                                 : std::int64_t(ring[c < 10 ? last : (last - 1) & 3]) + kDelta[(c - 4) % 6];
                    if (v > 0 && std::uint64_t(v) <= reach) { dcode = c; d = {c, 0, 0}; dist = std::uint64_t(v); }
                } else if (how == 4) {
                    const std::uint32_t len = 4 + rnd.Below(21);
                    const int wb = tab.WordBits(int(len));
                    const std::uint64_t id = (std::uint64_t(rnd.Below(121)) << wb) | (rnd.Next() & ((std::uint64_t(1) << wb) - 1));
                    word.resize(64);
                    const int got = tab.Word(int(len), id, word.data());
                    const Dist wd = DistanceFor(reach + 1 + id, npostfix, ndirect);
                    if (got >= 0 && std::size_t(got) + insert <= room && wd.sym >= 0) {
                        word.resize(std::size_t(got));
                        isWord = true;
                        copy = len;
                        d = wd;
                        dcode = wd.sym;
                    }
                }
                if (dcode < 0 && reach > 0) {
                    const std::uint64_t far = rnd.Below(4) ? std::min<std::uint64_t>(reach, 64) : reach;
                    const std::uint64_t pick = 1 + rnd.Next() % far;
                    const Dist pd = DistanceFor(pick, npostfix, ndirect);
                    if (pd.sym >= 0) { d = pd; dcode = pd.sym; dist = pick; }
                }
                if (!isWord && dcode >= 0 && copy > room - insert) copy = std::uint32_t(room - insert);
                if (dcode < 0 || (!isWord && copy < 2)) { lastCommand = true; insert = room; }
            }
            if (copy < 2) copy = 2;   // (a last command's copy length is read but not used)
            const int ic = LengthCode(kInsFirst, std::uint32_t(insert));
            const int cc = LengthCode(kCopyFirst, copy);
            if (implicit && (ic >= 8 || cc >= 16)) implicit = false;
            nextInBlock(1);
            items.push_back({1, blk[1].type, CommandSymbol(ic, cc, implicit && !lastCommand), 0, 0});
            items.push_back({9, 0, 0, insert - kInsFirst[ic], kInsBits[ic]});
            items.push_back({9, 0, 0, copy - kCopyFirst[cc], kCopyBits[cc]});
            for (std::uint64_t k = 0; k < insert; ++k) {
                nextInBlock(0);
                const int p1 = out.empty() ? 0 : out.back(), p2 = out.size() > 1 ? out[out.size() - 2] : 0;
                const int t = blk[0].type, md = modes[std::size_t(t)];
                const int ctx = md == 0 ? p1 & 63 : md == 1 ? p1 >> 2 : md == 2 ? tab.ContextLut(0, p1) | tab.ContextLut(1, p2)
                                                                               : tab.ContextLut(2, p1) << 3 | tab.ContextLut(2, p2);
                const std::uint8_t b = literal();
                items.push_back({0, litMap[std::size_t(64 * t + ctx)], b, 0, 0});
                out.push_back(b);
            }
            if (lastCommand) break;
            if (!implicit) {
                nextInBlock(2);
                const int ctx = copy > 4 ? 3 : int(copy) - 2;
                items.push_back({2, distMap[std::size_t(4 * blk[2].type + ctx)], dcode, d.extra, d.bits});
            }
            if (isWord) {
                out.insert(out.end(), word.begin(), word.end());
                continue;
            }
            if (dcode != 0) { last = (last + 1) & 3; ring[last] = std::uint32_t(dist); }
            for (std::uint32_t k = 0; k < copy; ++k) out.push_back(out[out.size() - std::size_t(dist)]);
        }
        // ---- the header (section 9.2) and the codes
        const std::size_t mlen = out.size() - start;
        w.Put(isLast ? 1 : 0, 1);
        if (isLast) w.Put(0, 1);
        WriteMlen(w, mlen);
        if (!isLast) w.Put(0, 1);
        Code typeCode[3], countCode[3];
        for (int c = 0; c < 3; ++c) {
            WriteCount256(w, types[c]);
            if (types[c] < 2) continue;
            std::vector<int> all;
            for (int k = 0; k < types[c] + 2; ++k) all.push_back(k);
            typeCode[c] = WriteCodeFor(w, types[c] + 2, all, rnd.Below(2) != 0);
            countCode[c] = WriteCodeFor(w, 26, countCodes[c], rnd.Below(2) != 0);
            countCode[c].Emit(w, firstCount[c].sym);
            w.Put(firstCount[c].extra, firstCount[c].bits);
        }
        w.Put(std::uint64_t(npostfix), 2);
        w.Put(std::uint64_t(ndirect >> npostfix), 4);
        for (int md : modes) w.Put(std::uint64_t(md), 2);
        WriteCount256(w, litTrees);
        WriteContextMap(w, litMap, litTrees, rnd.Below(2) ? int(rnd.Below(7)) : 0, rnd.Below(2) != 0);
        WriteCount256(w, distTrees);
        WriteContextMap(w, distMap, distTrees, rnd.Below(2) ? int(rnd.Below(3)) : 0, rnd.Below(2) != 0);
        std::vector<std::vector<std::uint64_t>> freq[3];
        freq[0].assign(std::size_t(litTrees), std::vector<std::uint64_t>(256, 0));
        freq[1].assign(std::size_t(types[1]), std::vector<std::uint64_t>(704, 0));
        freq[2].assign(std::size_t(distTrees), std::vector<std::uint64_t>(std::size_t(distAlphabet), 0));
        for (const Item& it : items)
            if (it.code <= 2) ++freq[it.code][std::size_t(it.tree)][std::size_t(it.sym)];
        std::vector<Code> codes[3];
        const bool simple = rnd.Below(3) == 0;
        for (int c = 0; c < 3; ++c)
            for (const auto& f : freq[c]) codes[c].push_back(WriteCodeForCounts(w, f, simple));
        for (const Item& it : items) {
            if (it.code <= 2) codes[it.code][std::size_t(it.tree)].Emit(w, it.sym);
            else if (it.code <= 5) typeCode[it.code - 3].Emit(w, it.sym);
            else if (it.code <= 8) countCode[it.code - 6].Emit(w, it.sym);
            w.Put(it.extra, it.bits);
        }
        if (isLast) { ended = true; break; }
    }
    if (!ended) WriteLastEmpty(w);
    w.ToByte();
    if (decoded) *decoded = out;
    return w.bytes;
}

} // namespace brw
