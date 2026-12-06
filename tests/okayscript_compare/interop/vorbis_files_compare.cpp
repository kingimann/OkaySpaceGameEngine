// The engine's Ogg Vorbis decoder against its OkayScript port (vorbis_compare_common.hpp) on the repository's Ogg
// files (tests/data/audio/ogg and tone_stereo.ogg: encoder output at many rates, qualities and channel counts, and the
// syn_* streams with floor 0, residue types 0, 1 and 2, coupling, submaps, lookup type 2, ordered and sparse books,
// block sizes 64 to 8192, granule trims and cut packets), whole and with the first stream only, then cut at many
// lengths, with bits flipped and runs of bytes overwritten; then copies damaged only after the three headers (bits
// flipped and noise with the page CRCs made right again, so the audio decoder meets the damage; cuts; lost pages).
// Every file also as a stream, read and seeked at random.
// Linux only (its .only file): the Windows job runs the programs without the repository's files; vorbis_compare.cpp,
// which makes its own streams, runs everywhere. Our own code.
#include "vorbis_compare_common.hpp"

#include <dirent.h>

#include <algorithm>
#include <fstream>
#include <iterator>

namespace {

// The repository root from this file's path (tests/okayscript_compare/interop/vorbis_files_compare.cpp).
std::string Root() {
    std::string p = __FILE__;
    for (int up = 0; up < 4; ++up) {
        const size_t slash = p.find_last_of("/\\");
        p = slash == std::string::npos ? std::string(".") : p.substr(0, slash);
    }
    return p;
}

std::vector<std::string> Files() {
    std::vector<std::string> list;
    const std::string dir = Root() + "/tests/data/audio/ogg/";
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (name.size() > 4 && name.compare(name.size() - 4, 4, ".ogg") == 0) list.push_back(dir + name);
        }
        closedir(d);
    }
    std::sort(list.begin(), list.end());
    list.push_back(Root() + "/tests/data/audio/tone_stereo.ogg");
    return list;
}


using vorbiscmp::Bytes;
using vorbiscmp::OggCrc;

// The Ogg pages of a file, in order from the start (stops at the first byte that does not begin a whole page).
struct PageAt {
    size_t off = 0, body = 0, end = 0;    // the page's first byte, its first data byte, one past its last byte
    uint32_t serial = 0;
};
std::vector<PageAt> Pages(const Bytes& f) {
    std::vector<PageAt> list;
    size_t at = 0;
    while (at + 27 <= f.size() && f[at] == 'O' && f[at + 1] == 'g' && f[at + 2] == 'g' && f[at + 3] == 'S') {
        const size_t nseg = f[at + 26];
        if (at + 27 + nseg > f.size()) break;
        size_t len = 0;
        for (size_t s = 0; s < nseg; ++s) len += f[at + 27 + s];
        PageAt p;
        p.off = at;
        p.body = at + 27 + nseg;
        p.end = p.body + len;
        if (p.end > f.size()) break;
        p.serial = uint32_t(f[at + 14]) | uint32_t(f[at + 15]) << 8 | uint32_t(f[at + 16]) << 16 | uint32_t(f[at + 17]) << 24;
        list.push_back(p);
        at = p.end;
    }
    return list;
}
// The index of the first page after the one that ends the first stream's third packet (the setup header): pages from
// there on hold only audio packets of that stream (or later streams). pages.size() when there is none.
size_t FirstAudioPage(const Bytes& f, const std::vector<PageAt>& pages) {
    if (pages.empty()) return 0;
    int packets = 0;
    for (size_t i = 0; i < pages.size(); ++i) {
        if (pages[i].serial != pages[0].serial) continue;
        const size_t nseg = f[pages[i].off + 26];
        for (size_t s = 0; s < nseg; ++s)
            if (f[pages[i].off + 27 + s] < 255) ++packets;
        if (packets >= 3) return i + 1;
    }
    return pages.size();
}
// Writes a page's CRC again after its bytes were changed, so the reader keeps the page and the decoder sees the damage.
void FixCrc(Bytes& g, const PageAt& p) {
    for (size_t k = 22; k < 26; ++k) g[p.off + k] = 0;
    const uint32_t crc = OggCrc(g.data() + p.off, p.end - p.off);
    for (size_t k = 0; k < 4; ++k) g[p.off + 22 + k] = (unsigned char)(crc >> (8 * k));
}
// A damaged copy with the three headers left whole, so the damage reaches the audio decoder. One of: cut somewhere in
// the audio (1 in 10); 1 to 20 bits flipped in audio packet data, the pages' CRCs made right again (6 in 10); a run of
// up to 400 bytes of noise in one page's data, its CRC made right (2 in 10); one audio page dropped, or bits flipped
// with the CRC left wrong so the page is lost (1 in 10). Returns false when the file has no audio page to damage.
bool DamageAudio(InputRandom& r, const Bytes& f, Bytes& g) {
    const std::vector<PageAt> pages = Pages(f);
    const size_t first = FirstAudioPage(f, pages);
    if (first >= pages.size()) return false;
    g = f;
    const size_t audioPages = pages.size() - first;
    auto pick = [&]() -> const PageAt& {
        const uint32_t k = r.Below(uint32_t(audioPages));
        return pages[first + k];
    };
    // Most copies keep every page (CRCs made right again), as the repository's files often have one audio page only.
    const uint32_t pickHow = r.Below(10);
    const uint32_t how = pickHow == 0 ? 0 : (pickHow <= 6 ? 1 : (pickHow <= 8 ? 2 : 3 + r.Below(2)));
    if (how == 0) {
        const size_t from = pages[first].off;
        const uint32_t keep = r.Below(uint32_t(f.size() - from));
        g.resize(from + keep);
    } else if (how == 1 || how == 4) {
        const uint32_t flips = 1 + r.Below(20);
        std::vector<size_t> touched;
        for (uint32_t j = 0; j < flips; ++j) {
            const PageAt& p = pick();
            if (p.end == p.body) continue;
            const uint32_t at = r.Below(uint32_t(p.end - p.body));
            const uint32_t bit = r.Below(8);
            g[p.body + at] ^= (unsigned char)(1u << bit);
            touched.push_back(size_t(&p - pages.data()));
        }
        if (how == 1)
            for (size_t t : touched) FixCrc(g, pages[t]);
    } else if (how == 2) {
        const PageAt& p = pick();
        if (p.end > p.body) {
            const uint32_t at = r.Below(uint32_t(p.end - p.body));
            const uint32_t len = 1 + r.Below(400);
            for (uint32_t j = 0; j < len && p.body + at + j < p.end; ++j) {
                const uint32_t v = r.Below(256);
                g[p.body + at + j] = (unsigned char)v;
            }
            FixCrc(g, p);
        }
    } else {
        const PageAt& p = pick();
        g.erase(g.begin() + long(p.off), g.begin() + long(p.end));
    }
    return true;
}

} // namespace

int main() {
    using namespace vorbiscmp;
    InputRandom rnd(0x0B5E11ULL);
    InputRandom audioRnd(0xA0D10ULL);
    Counts n, na;
    int aimed = 0;
    int damaged = 0, missing = 0, whole = 0;
    const std::vector<std::string> files = Files();
    for (const std::string& path : files) {
        std::ifstream in(path, std::ios::binary);
        const Bytes f((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (f.empty()) {
            ++missing;
            std::printf("  missing %s\n", path.c_str());
            continue;
        }
        for (int all = 0; all < 2; ++all) {
            ++whole;
            if (!CompareDecode(f, all != 0, uint64_t(1) << 28, n, n.files)) ++n.bad;
        }
        if (!CompareStream(f, rnd, 40, n, n.files)) ++n.bad;
        // Damaged copies: cut, bits flipped, a run of bytes overwritten; now and then a small sample cap.
        for (int k = 0; k < 12; ++k) {
            Bytes g = f;
            DamageCopy(rnd, g);
            ++damaged;
            const uint32_t cap = rnd.Below(6);
            const uint64_t maxSamples = cap == 0 ? uint64_t(1000 + rnd.Below(50000)) : (uint64_t(1) << 28);
            if (!CompareDecode(g, true, maxSamples, n, n.files)) ++n.bad;
            if (!CompareStream(g, rnd, 20, n, n.files)) ++n.bad;
        }
        // Damaged copies with the headers whole (their own random sequence, so the copies above stay as they were).
        for (int k = 0; k < 12; ++k) {
            Bytes g;
            if (!DamageAudio(audioRnd, f, g)) break;
            ++aimed;
            const uint32_t all = audioRnd.Below(2);
            if (!CompareDecode(g, all != 0, uint64_t(1) << 28, na, na.files)) ++na.bad;
            if (!CompareStream(g, audioRnd, 20, na, na.files)) ++na.bad;
        }
    }
    std::printf("vorbis repository files: %zu files, %d decodes (%d whole, %d of damaged copies; %d decoded, %d refused, "
                "%d truncated, %d chained; %lld samples), %d missing, %d differ\n",
                files.size(), n.files, whole, damaged, n.decoded, n.refused, n.truncated, n.chained, n.samples, missing,
                n.bad);
    std::printf("vorbis repository streams: %d opened, %d calls, %lld samples\n", n.streams, n.calls, n.streamSamples);
    std::printf("vorbis repository copies damaged past the headers: %d decodes (%d decoded, %d refused, %d truncated; "
                "%lld samples), %d streams (%d calls, %lld samples), %d differ\n",
                aimed, na.decoded, na.refused, na.truncated, na.samples, na.streams, na.calls, na.streamSamples, na.bad);
    DifferTotal() += n.bad + na.bad + missing;
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
