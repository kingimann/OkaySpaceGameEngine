// The engine's Ogg Vorbis decoder against its OkayScript port (vorbis_compare_common.hpp) on the repository's Ogg
// files (tests/data/audio/ogg and tone_stereo.ogg: encoder output at many rates, qualities and channel counts, and the
// syn_* streams with floor 0, residue types 0, 1 and 2, coupling, submaps, lookup type 2, ordered and sparse books,
// block sizes 64 to 8192, granule trims and cut packets), whole and with the first stream only, then cut at many
// lengths, with bits flipped and runs of bytes overwritten. Every file also as a stream, read and seeked at random.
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

} // namespace

int main() {
    using namespace vorbiscmp;
    InputRandom rnd(0x0B5E11ULL);
    Counts n;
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
            const uint32_t how = rnd.Below(3);
            if (how == 0) {
                const uint32_t keep = rnd.Below(uint32_t(g.size()));
                g.resize(keep);
            } else if (how == 1) {
                const uint32_t flips = 1 + rnd.Below(20);
                for (uint32_t j = 0; j < flips; ++j) {
                    const uint32_t at = rnd.Below(uint32_t(g.size()));
                    const uint32_t bit = rnd.Below(8);
                    g[at] ^= (unsigned char)(1u << bit);
                }
            } else {
                const uint32_t at = rnd.Below(uint32_t(g.size()));
                const uint32_t len = rnd.Below(400);
                for (uint32_t j = 0; j < len && at + j < g.size(); ++j) {
                    const uint32_t v = rnd.Below(256);
                    g[at + j] = (unsigned char)v;
                }
            }
            ++damaged;
            const uint32_t cap = rnd.Below(6);
            const uint64_t maxSamples = cap == 0 ? uint64_t(1000 + rnd.Below(50000)) : (uint64_t(1) << 28);
            if (!CompareDecode(g, true, maxSamples, n, n.files)) ++n.bad;
            if (!CompareStream(g, rnd, 20, n, n.files)) ++n.bad;
        }
    }
    std::printf("vorbis repository files: %zu files, %d decodes (%d whole, %d of damaged copies; %d decoded, %d refused, "
                "%d truncated, %d chained; %lld samples), %d missing, %d differ\n",
                files.size(), n.files, whole, damaged, n.decoded, n.refused, n.truncated, n.chained, n.samples, missing,
                n.bad);
    std::printf("vorbis repository streams: %d opened, %d calls, %lld samples\n", n.streams, n.calls, n.streamSamples);
    DifferTotal() += n.bad + missing;
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
