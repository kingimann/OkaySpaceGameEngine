// The engine's Ogg Vorbis decoder against its OkayScript port (vorbis_compare_common.hpp) on streams this program writes
// itself from the Vorbis I specification and the Ogg framing document: identification, comment and setup headers with
// random but valid codebooks (complete Huffman trees given as sparse, dense or ordered length lists, a single-entry
// book, lookup types 0, 1 and 2 with packed floats, sequence flags), floor 1 (partitions, classes, subclasses, master
// and sub books, every multiplier) and floor 0, residues of types 0, 1 and 2 with cascades, mappings with submaps and
// channel coupling, modes of both block sizes (64 to 8192), then audio packets of random bits (so every decoding path
// meets every kind of input), laced into Ogg pages with their CRC, continued packets, granule positions, chained and
// interleaved streams; and damaged: headers with a bad field, lost pages, cuts, flipped bits, noise. The decoder's
// float tables (floor dB, MDCT twiddles of every block size) and floor 0's Bark maps are compared bit for bit first.
// Every third file is also read as a stream with random reads and seeks. With OKAY_INTEROP_TIMING=1 it also times
// decoding on both sides. Our own code.
#include "vorbis_compare_common.hpp"

#include <algorithm>
#include <utility>

namespace {

using vorbiscmp::Bytes;

InputRandom rnd(0x0E5B11ULL);

// Bits packed from the least significant bit of each byte, as Vorbis packs them.
struct BitOut {
    Bytes bytes;
    size_t bits = 0;
    void Put(uint64_t v, int n) {
        for (int i = 0; i < n; ++i) {
            if ((bits & 7) == 0) bytes.push_back(0);
            if ((v >> i) & 1) bytes.back() |= (unsigned char)(1u << (bits & 7));
            ++bits;
        }
    }
};

int BitsFor(uint32_t x) {   // the number of bits x needs (0 for 0)
    int n = 0;
    for (; x != 0; x >>= 1) ++n;
    return n;
}

// The largest v with v^dims <= entries, counted up from 0.
uint32_t LookupOneCount(uint32_t entries, int dims) {
    uint32_t v = 0;
    for (;;) {
        uint64_t p = 1;
        bool over = false;
        for (int i = 0; i < dims && !over; ++i) {
            p *= uint64_t(v + 1);
            over = p > entries;
        }
        if (over) return v;
        ++v;
    }
}

// Codeword lengths of a complete binary tree with `used` leaves (random splits of random leaves), at most `maxLen`.
std::vector<int> TreeLengths(uint32_t used, int maxLen) {
    std::vector<int> leaves{0};
    while (leaves.size() < used) {
        const uint32_t pick = rnd.Below(uint32_t(leaves.size()));
        if (leaves[pick] >= maxLen) {
            // split the shortest leaf instead
            size_t s = 0;
            for (size_t i = 1; i < leaves.size(); ++i)
                if (leaves[i] < leaves[s]) s = i;
            if (leaves[s] >= maxLen) break;
            leaves[s] += 1;
            leaves.push_back(leaves[s]);
            continue;
        }
        leaves[pick] += 1;
        leaves.push_back(leaves[pick]);
    }
    return leaves;
}

struct BookPlan {
    int dims = 1;
    uint32_t entries = 0;
    int lookup = 0;
};

// One codebook; `needLookup` asks for a lookup table (residue and floor 0 books).
BookPlan PutBook(BitOut& b, bool needLookup, bool& broken) {
    BookPlan p;
    p.dims = 1 + int(rnd.Below(rnd.Below(3) == 0 ? 8 : 3));
    const uint32_t shape = rnd.Below(12);
    uint32_t used = shape == 0 ? 1 : 2 + rnd.Below(shape < 4 ? 6 : (shape < 9 ? 60 : 1500));
    std::vector<int> lens = TreeLengths(used, 24);
    for (int& l : lens) l = std::max(l, 1);   // a lone entry still has a codeword length
    used = uint32_t(lens.size());
    for (size_t i = lens.size(); i > 1; --i) std::swap(lens[i - 1], lens[rnd.Below(uint32_t(i))]);
    const uint32_t kind = rnd.Below(3);     // 0 dense, 1 sparse, 2 ordered
    std::vector<int> entryLen;
    if (kind == 1) {
        for (int l : lens) {
            const uint32_t gap = rnd.Below(3);
            for (uint32_t g = 0; g < gap; ++g) entryLen.push_back(0);
            entryLen.push_back(l);
        }
    } else {
        entryLen = lens;
        if (kind == 2) std::sort(entryLen.begin(), entryLen.end());
    }
    p.entries = uint32_t(entryLen.size());
    b.Put(0x564342, 24);
    b.Put(uint64_t(p.dims), 16);
    b.Put(p.entries, 24);
    b.Put(kind == 2 ? 1 : 0, 1);
    if (kind == 2) {
        int cur = entryLen.empty() ? 1 : entryLen[0];
        b.Put(uint64_t(cur - 1), 5);
        uint32_t at = 0;
        while (at < p.entries) {
            uint32_t run = 0;
            while (at + run < p.entries && entryLen[at + run] == cur) ++run;
            b.Put(run, BitsFor(p.entries - at));
            at += run;
            ++cur;
        }
    } else {
        b.Put(kind == 1 ? 1 : 0, 1);
        for (int l : entryLen) {
            if (kind == 1) b.Put(l != 0 ? 1 : 0, 1);
            if (l != 0) b.Put(uint64_t(l - 1), 5);
        }
    }
    const uint32_t lookChoice = rnd.Below(3);
    p.lookup = needLookup ? 1 + int(rnd.Below(2)) : int(lookChoice);
    if (rnd.Below(200) == 0) {     // a reserved lookup type
        p.lookup = 3;
        broken = true;
    }
    b.Put(uint64_t(p.lookup), 4);
    if (p.lookup == 1 || p.lookup == 2) {
        auto packed = [&](bool small) {
            const uint32_t mant = rnd.Below(1u << 21);
            const uint32_t sign = rnd.Below(2);
            const uint32_t wild = rnd.Below(60);
            const uint32_t e = wild == 0 ? rnd.Below(1024) : uint32_t(788 - 21 - (small ? 8 : 0) + int(rnd.Below(6)));
            return (sign << 31) | (e << 21) | mant;
        };
        b.Put(packed(false), 32);
        b.Put(packed(true), 32);
        const int valueBits = 1 + int(rnd.Below(8));
        b.Put(uint64_t(valueBits - 1), 4);
        b.Put(rnd.Below(2), 1);
        const uint64_t values = p.lookup == 1 ? LookupOneCount(p.entries, p.dims) : uint64_t(p.entries) * uint64_t(p.dims);
        for (uint64_t k = 0; k < values; ++k) b.Put(rnd.Below(1u << valueBits), valueBits);
    }
    return p;
}

struct Format {
    int channels = 1, rate = 8000, b0 = 8, b1 = 11;
};

// The identification header, sometimes with one bad field.
Bytes IdentHeader(const Format& f, bool& broken) {
    BitOut b;
    b.Put(1, 8);
    for (const char* c = "vorbis"; *c; ++c) b.Put(uint64_t(*c), 8);
    const uint32_t bad = rnd.Below(60);
    b.Put(bad == 0 ? 1 : 0, 32);                        // version
    b.Put(uint64_t(bad == 1 ? 0 : (bad == 2 ? 33 + rnd.Below(200) : f.channels)), 8);
    b.Put(uint64_t(bad == 3 ? 0 : f.rate), 32);
    for (int k = 0; k < 3; ++k) b.Put(rnd.Next() & 0xFFFFFFFFu, 32);
    b.Put(uint64_t(bad == 4 ? 5 : f.b0), 4);
    b.Put(uint64_t(bad == 5 ? f.b0 - 1 : f.b1), 4);
    b.Put(bad == 6 ? 0 : 1, 1);
    broken = broken || (bad >= 1 && bad <= 6) || bad == 0;
    return b.bytes;
}

Bytes CommentHeader() {
    Bytes c = {3, 'v', 'o', 'r', 'b', 'i', 's'};
    const uint32_t extra = rnd.Below(40);
    for (uint32_t k = 0; k < extra; ++k) {
        const uint32_t v = rnd.Below(256);
        c.push_back((unsigned char)v);
    }
    return c;
}

// The setup header.
Bytes SetupHeader(const Format& f, bool& broken) {
    BitOut b;
    b.Put(5, 8);
    for (const char* c = "vorbis"; *c; ++c) b.Put(uint64_t(*c), 8);
    const int nbooks = 2 + int(rnd.Below(7));
    b.Put(uint64_t(nbooks - 1), 8);
    std::vector<BookPlan> books;
    for (int i = 0; i < nbooks; ++i) books.push_back(PutBook(b, i >= 2 || rnd.Below(2) == 0, broken));
    std::vector<int> withLookup;
    for (int i = 0; i < nbooks; ++i)
        if (books[size_t(i)].lookup == 1 || books[size_t(i)].lookup == 2) withLookup.push_back(i);
    if (withLookup.empty()) withLookup.push_back(0);   // a residue naming it is then refused
    auto anyBook = [&] { return int(rnd.Below(uint32_t(nbooks))); };
    auto lookupBook = [&] { return withLookup[rnd.Below(uint32_t(withLookup.size()))]; };
    b.Put(0, 6);                                        // one time domain transform
    b.Put(rnd.Below(300) == 0 ? 1 : 0, 16);
    const int nfloors = 1 + int(rnd.Below(3));
    b.Put(uint64_t(nfloors - 1), 6);
    for (int i = 0; i < nfloors; ++i) {
        const bool zero = rnd.Below(5) == 0;
        b.Put(zero ? 0 : 1, 16);
        if (zero) {
            b.Put(1 + rnd.Below(rnd.Below(3) == 0 ? 255 : 24), 8);      // order
            b.Put(1 + rnd.Below(48000), 16);                             // rate
            b.Put(1 + rnd.Below(rnd.Below(4) == 0 ? 65535 : 256), 16);   // Bark map size
            b.Put(rnd.Below(40), 6);                                     // amplitude bits
            b.Put(rnd.Below(256), 8);                                    // amplitude offset
            const int nb = 1 + int(rnd.Below(4));
            b.Put(uint64_t(nb - 1), 4);
            for (int k = 0; k < nb; ++k) b.Put(uint64_t(lookupBook()), 8);
            continue;
        }
        const int partitions = int(rnd.Below(rnd.Below(4) == 0 ? 32 : 8));
        b.Put(uint64_t(partitions), 5);
        const int classes = 1 + int(rnd.Below(4));
        std::vector<int> partClass = std::vector<int>(size_t(partitions));
        int maxClass = -1;
        for (int k = 0; k < partitions; ++k) {
            partClass[size_t(k)] = int(rnd.Below(uint32_t(classes)));
            maxClass = std::max(maxClass, partClass[size_t(k)]);
            b.Put(uint64_t(partClass[size_t(k)]), 4);
        }
        std::vector<int> classDim = std::vector<int>(size_t(maxClass + 1));
        for (int c = 0; c <= maxClass; ++c) {
            classDim[size_t(c)] = 1 + int(rnd.Below(8));
            b.Put(uint64_t(classDim[size_t(c)] - 1), 3);
            const int sub = int(rnd.Below(4));
            b.Put(uint64_t(sub), 2);
            if (sub != 0) b.Put(uint64_t(anyBook()), 8);
            for (int j = 0; j < (1 << sub); ++j) b.Put(rnd.Below(4) == 0 ? 0 : uint64_t(anyBook() + 1), 8);
        }
        b.Put(rnd.Below(4), 2);                                          // multiplier - 1
        int points = 0;
        for (int k = 0; k < partitions; ++k) points += classDim[size_t(partClass[size_t(k)])];
        int rangeBits = 0;
        while ((1 << rangeBits) < points + 2 + int(rnd.Below(64))) ++rangeBits;
        if (rangeBits > 15) rangeBits = 15;
        b.Put(uint64_t(rangeBits), 4);
        std::vector<int> xs;
        const int span = 1 << rangeBits;
        const bool duplicate = rnd.Below(60) == 0;                      // one point twice: refused
        for (int k = 0; k < points; ++k) {
            int x = 1 + int(rnd.Below(uint32_t(span > 1 ? span - 1 : 1)));
            for (int tries = 0; tries < 64 && std::find(xs.begin(), xs.end(), x) != xs.end(); ++tries)
                x = 1 + int(rnd.Below(uint32_t(span > 1 ? span - 1 : 1)));
            if (duplicate && k == points - 1 && !xs.empty()) x = xs[0];
            xs.push_back(x);
            b.Put(uint64_t(x), rangeBits);
        }
    }
    const int nres = 1 + int(rnd.Below(3));
    b.Put(uint64_t(nres - 1), 6);
    const int half1 = (1 << f.b1) / 2;
    for (int i = 0; i < nres; ++i) {
        b.Put(rnd.Below(rnd.Below(300) == 0 ? 4 : 3), 16);             // type (3 is refused)
        const uint32_t limit = uint32_t(half1 * f.channels + 64);
        const uint32_t begin = rnd.Below(4) == 0 ? rnd.Below(limit) : rnd.Below(64);
        const uint32_t end = begin + rnd.Below(limit);
        b.Put(begin, 24);
        b.Put(end, 24);
        b.Put(rnd.Below(rnd.Below(3) == 0 ? 64 : 32), 24);              // partition size - 1
        const int classes = 1 + int(rnd.Below(rnd.Below(3) == 0 ? 64 : 6));
        b.Put(uint64_t(classes - 1), 6);
        b.Put(uint64_t(anyBook()), 8);                                   // classbook
        std::vector<int> cascade = std::vector<int>(size_t(classes));
        for (int c = 0; c < classes; ++c) {
            cascade[size_t(c)] = int(rnd.Below(256)) & (rnd.Below(3) == 0 ? 0xFF : 0x07);
            b.Put(uint64_t(cascade[size_t(c)] & 7), 3);
            const bool high = (cascade[size_t(c)] >> 3) != 0;
            b.Put(high ? 1 : 0, 1);
            if (high) b.Put(uint64_t(cascade[size_t(c)] >> 3), 5);
        }
        for (int c = 0; c < classes; ++c)
            for (int j = 0; j < 8; ++j)
                if (cascade[size_t(c)] & (1 << j)) b.Put(uint64_t(lookupBook()), 8);
    }
    const int nmaps = 1 + int(rnd.Below(2));
    b.Put(uint64_t(nmaps - 1), 6);
    for (int i = 0; i < nmaps; ++i) {
        b.Put(0, 16);
        const int submaps = rnd.Below(3) == 0 ? 1 + int(rnd.Below(std::min(4, f.channels) + 1)) : 1;
        b.Put(submaps > 1 ? 1 : 0, 1);
        if (submaps > 1) b.Put(uint64_t(submaps - 1), 4);
        const bool coupling = f.channels > 1 && rnd.Below(2) == 0;
        b.Put(coupling ? 1 : 0, 1);
        if (coupling) {
            const int steps = 1 + int(rnd.Below(uint32_t(f.channels)));
            b.Put(uint64_t(steps - 1), 8);
            const int bits = BitsFor(uint32_t(f.channels - 1));
            for (int k = 0; k < steps; ++k) {
                const int mag = int(rnd.Below(uint32_t(f.channels)));
                int ang = int(rnd.Below(uint32_t(f.channels)));
                if (ang == mag && rnd.Below(100) != 0) ang = (mag + 1) % f.channels;
                b.Put(uint64_t(mag), bits);
                b.Put(uint64_t(ang), bits);
            }
        }
        b.Put(0, 2);
        if (submaps > 1)
            for (int c = 0; c < f.channels; ++c) b.Put(rnd.Below(uint32_t(submaps)), 4);
        for (int k = 0; k < submaps; ++k) {
            b.Put(0, 8);
            b.Put(rnd.Below(uint32_t(nfloors)), 8);
            b.Put(rnd.Below(uint32_t(nres)), 8);
        }
    }
    const int nmodes = 1 + int(rnd.Below(4));
    b.Put(uint64_t(nmodes - 1), 6);
    for (int i = 0; i < nmodes; ++i) {
        b.Put(i == 0 ? 0 : (i == 1 ? 1 : rnd.Below(2)), 1);
        b.Put(0, 16);
        b.Put(0, 16);
        b.Put(rnd.Below(uint32_t(nmaps)), 8);
    }
    b.Put(rnd.Below(300) == 0 ? 0 : 1, 1);                             // framing
    return b.bytes;
}

// An audio packet: a zero bit, then random bits (a mode, block flags, floors, residues: whatever they say).
Bytes AudioPacket() {
    const uint32_t sizePick = rnd.Below(10);
    const uint32_t n = sizePick == 0 ? rnd.Below(4) : (sizePick < 7 ? 8 + rnd.Below(200) : 200 + rnd.Below(2000));
    Bytes p(n);
    for (auto& c : p) {
        const uint32_t v = rnd.Below(256);
        c = (unsigned char)v;
    }
    if (!p.empty() && rnd.Below(30) != 0) p[0] &= 0xFE;
    return p;
}

// The Ogg CRC-32 (polynomial 0x04C11DB7, no reflection, zero start), one bit at a time.
// Not okay::ImageWrite::Crc32: that is the reflected zlib CRC. The writer keeps its own so a wrong decoder table shows.
uint32_t OggCrc(const unsigned char* p, size_t n) {
    uint32_t crc = 0;
    for (size_t i = 0; i < n; ++i) {
        crc ^= uint32_t(p[i]) << 24;
        for (int k = 0; k < 8; ++k) crc = (crc & 0x80000000u) != 0 ? (crc << 1) ^ 0x04C11DB7u : crc << 1;  // dup-allow: Ogg's unreflected CRC
    }
    return crc;
}

struct OggOut {
    Bytes& out;
    uint32_t serial;
    uint32_t seq = 0;
    std::vector<unsigned char> lacing;
    Bytes body;
    bool contFirst = false;     // the page starts inside a packet
    bool bos = true;
    // Writes the page; `nextContinues` when the next page starts inside a packet.
    void Flush(int64_t granule, bool eos, bool nextContinues = false) {
        if (lacing.empty() && !eos) return;
        const size_t at = out.size();
        const unsigned char head[27] = {'O', 'g', 'g', 'S', 0,
                                        (unsigned char)((contFirst ? 1 : 0) | (bos ? 2 : 0) | (eos ? 4 : 0)), 0, 0, 0,
                                        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                        (unsigned char)lacing.size()};
        out.insert(out.end(), head, head + 27);
        for (int i = 0; i < 8; ++i) out[at + 6 + size_t(i)] = (unsigned char)(uint64_t(granule) >> (8 * i));
        for (int i = 0; i < 4; ++i) out[at + 14 + size_t(i)] = (unsigned char)(serial >> (8 * i));
        const uint32_t s = rnd.Below(200) == 0 ? seq + 2 : seq;      // now and then a gap: a lost page
        for (int i = 0; i < 4; ++i) out[at + 18 + size_t(i)] = (unsigned char)(s >> (8 * i));
        out.insert(out.end(), lacing.begin(), lacing.end());
        out.insert(out.end(), body.begin(), body.end());
        const uint32_t crc = OggCrc(out.data() + at, out.size() - at);
        for (int i = 0; i < 4; ++i) out[at + 22 + size_t(i)] = (unsigned char)(crc >> (8 * i));
        seq = s + 1;
        bos = false;
        contFirst = nextContinues;
        lacing.clear();
        body.clear();
    }
    // Adds a packet; pages end at random points (also inside a packet: the next page continues it).
    void Packet(const Bytes& p, int64_t granule, uint32_t pageEvery) {
        size_t at = 0;
        for (;;) {
            const size_t seg = std::min<size_t>(255, p.size() - at);
            if (lacing.size() == 255) Flush(granule, false, at > 0);
            lacing.push_back((unsigned char)seg);
            body.insert(body.end(), p.begin() + std::ptrdiff_t(at), p.begin() + std::ptrdiff_t(at + seg));
            at += seg;
            if (seg < 255) break;
            if (rnd.Below(6) == 0) Flush(granule, false, true);
        }
        if (rnd.Below(pageEvery) == 0) Flush(granule, false);
    }
};

Format RandomFormat() {
    Format f;
    const uint32_t chPick = rnd.Below(10);
    f.channels = chPick < 4 ? 1 : (chPick < 8 ? 2 : 3 + int(rnd.Below(6)));
    static const int rates[] = {8000, 11025, 16000, 22050, 32000, 44100, 48000, 96000};
    f.rate = rates[rnd.Below(8)];
    f.b0 = 6 + int(rnd.Below(4));
    f.b1 = f.b0 + int(rnd.Below(uint32_t(14 - f.b0 > 4 ? 4 : 14 - f.b0)));
    return f;
}

// One logical stream into `out`.
void PutStream(Bytes& out, uint32_t serial, const Format& f, bool& broken) {
    OggOut o{out, serial};
    const Bytes ident = IdentHeader(f, broken);
    o.Packet(ident, 0, 1);
    o.Flush(0, false);
    o.Packet(CommentHeader(), 0, 3);
    o.Packet(SetupHeader(f, broken), 0, 1);
    o.Flush(0, false);
    const int packets = int(rnd.Below(rnd.Below(5) == 0 ? 60 : 16)) + (rnd.Below(10) == 0 ? 0 : 2);
    int64_t granule = 0;
    for (int k = 0; k < packets; ++k) {
        granule += int64_t(rnd.Below(uint32_t(1 << f.b1)));
        o.Packet(AudioPacket(), granule, 3);
    }
    const uint32_t ending = rnd.Below(8);
    if (ending == 0) {
        o.Flush(granule, false);                                // no end-of-stream page: cut off
    } else {
        const int64_t last = ending == 1 ? int64_t(rnd.Below(4000)) : granule + int64_t(rnd.Below(3000));
        o.Flush(last, true);
    }
}

Bytes MakeFile(bool& broken) {
    Bytes out;
    broken = false;
    if (rnd.Below(40) == 0) {                                   // noise
        const uint32_t n = rnd.Below(3000);
        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t b = rnd.Below(256);
            out.push_back((unsigned char)b);
        }
        return out;
    }
    if (rnd.Below(10) == 0) {                                   // junk before the first page
        const uint32_t n = rnd.Below(300);
        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t b = rnd.Below(256);
            out.push_back((unsigned char)b);
        }
    }
    if (rnd.Below(12) == 0) {                                   // another (not Vorbis) stream's first page
        OggOut o{out, 0xABCD};
        Bytes junk = {0x80, 't', 'h', 'e', 'o', 'r', 'a'};
        o.Packet(junk, 0, 1);
        o.Flush(0, false);
    }
    const Format f = RandomFormat();
    PutStream(out, 0x1000 + rnd.Below(1000), f, broken);
    if (rnd.Below(6) == 0) {                                    // chained: a second stream, often of the same format
        const Format g = rnd.Below(3) == 0 ? RandomFormat() : f;
        bool b2 = false;
        PutStream(out, 0x3000 + rnd.Below(1000), g, b2);
    }
    const uint32_t damage = rnd.Below(8);
    if (damage == 0 && !out.empty()) {
        const uint32_t keep = rnd.Below(uint32_t(out.size()));
        out.resize(keep);
    } else if (damage == 1 && !out.empty()) {
        const uint32_t flips = 1 + rnd.Below(6);
        for (uint32_t k = 0; k < flips; ++k) {
            const uint32_t at = rnd.Below(uint32_t(out.size()));
            const uint32_t bit = rnd.Below(8);
            out[at] ^= (unsigned char)(1u << bit);
        }
    } else if (damage == 2 && !out.empty()) {
        const uint32_t at = rnd.Below(uint32_t(out.size()));
        const uint32_t len = rnd.Below(200);
        for (uint32_t j = 0; j < len && at + j < out.size(); ++j) {
            const uint32_t v = rnd.Below(256);
            out[at + j] = (unsigned char)v;
        }
    }
    return out;
}

} // namespace

int main() {
    using namespace vorbiscmp;
    int compared = 0;
    const int badTables = CompareTables(compared);
    std::printf("vorbis tables: %d entries compared, %d differ\n", compared, badTables);
    InputRandom barkRnd(0xBA4C);
    int barkCompared = 0;
    const int badBark = CompareBarkMaps(barkRnd, 400, barkCompared);
    std::printf("vorbis floor 0 Bark maps: 400 maps, %d entries compared, %d differ\n", barkCompared, badBark);
    DifferTotal() += badTables + badBark;

    InputRandom streamRnd(0x5E11);
    Counts n;
    const int files = 1500;
    for (int i = 0; i < files; ++i) {
        bool broken = false;
        const Bytes f = MakeFile(broken);
        const uint32_t all = rnd.Below(2);
        const uint32_t cap = rnd.Below(10);
        const uint64_t maxSamples = cap == 0 ? uint64_t(500 + rnd.Below(40000)) : (uint64_t(1) << 28);
        if (!CompareDecode(f, all != 0, maxSamples, n, i)) ++n.bad;
        if (i % 3 == 0 && !CompareStream(f, streamRnd, 24, n, i)) ++n.bad;
    }
    std::printf("vorbis made-up files: %d compared (%d decoded, %d refused, %d truncated, %d chained; %lld samples), "
                "%d differ\n",
                n.files, n.decoded, n.refused, n.truncated, n.chained, n.samples, n.bad);
    std::printf("vorbis streams: %d opened, %d calls, %lld samples\n", n.streams, n.calls, n.streamSamples);
    DifferTotal() += n.bad;

    if (TimingWanted()) {
        // A stereo stream of long blocks, decoded on both sides.
        InputRandom keep = rnd;
        Bytes f;
        Format fm;
        fm.channels = 2;
        fm.rate = 44100;
        fm.b0 = 8;
        fm.b1 = 11;
        for (int tries = 0; tries < 200; ++tries) {
            bool broken = false;
            f.clear();
            PutStream(f, 77, fm, broken);
            okay::VorbisAudio a;
            if (okay::DecodeVorbis(f.data(), f.size(), a) && a.samples.size() > 20000) break;
        }
        rnd = keep;
        okay::VorbisAudio a;
        okay::DecodeVorbis(f.data(), f.size(), a);
        std::vector<float> o(a.samples.size());
        VorbisInfo info{};
        const double cpp = BestSeconds([&] { okay::VorbisAudio t; okay::DecodeVorbis(f.data(), f.size(), t); });
        const double okayS = BestSeconds([&] { okay_vorbis_decode(f.data(), f.size(), false, uint64_t(1) << 28, o.data(), o.size(), &info); });
        TimingLine("vorbis", cpp, okayS, double(a.samples.size()), "sample");
    }
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
