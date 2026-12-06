// The engine's MP3 decoder against its OkayScript port (mp3_compare_common.hpp) on the repository's MP3 files
// (tests/data/audio/mp3: LAME encodes at every MPEG version and many rates and modes, CRC, ID3v2, VBR and ABR, a file
// without a Xing header, and streams that use intensity stereo, mid/side, short and mixed blocks and scfsi), each with
// and without the gapless trim, and then cut at many lengths and with bits flipped. Every file also as a stream, with
// and without the index, read and seeked at random. Linux only (its .only file): the Windows job runs the programs
// without the repository's files; mp3_compare.cpp, which makes its own streams, runs everywhere. Our own code.
#include "mp3_compare_common.hpp"

#include <fstream>
#include <iterator>

namespace {

const char* const kFiles[] = {
    "abr_44k", "crc_44k", "id3v2_44k", "joint_48k_cbr192", "mono_11k_mpeg25", "mono_16k_mpeg2", "mono_44k_cbr64",
    "mono_8k_mpeg25", "noxing_44k", "stereo_22k_mpeg2", "stereo_32k_vbr", "stereo_44k_cbr128",
    "synth_mpeg1_dual_scfsi", "synth_mpeg1_intensity", "synth_mpeg1_ms_intensity_mixed", "synth_mpeg1_ms_short",
    "synth_mpeg25_11k_intensity", "synth_mpeg25_8k_mixed_stereo", "synth_mpeg2_intensity", "synth_mpeg2_mixed_mono",
};

// The repository root from this file's path (tests/okayscript_compare/interop/mp3_files_compare.cpp).
std::string DataDir() {
    std::string p = __FILE__;
    for (int up = 0; up < 4; ++up) {
        const size_t slash = p.find_last_of("/\\");
        p = slash == std::string::npos ? std::string(".") : p.substr(0, slash);
    }
    return p + "/tests/data/audio/mp3/";
}

} // namespace

int main() {
    using namespace mp3cmp;
    InputRandom rnd(0x3E9F11E5ULL);
    Counts n;
    int damaged = 0, missing = 0;
    for (const char* name : kFiles) {
        std::ifstream in(DataDir() + name + ".mp3", std::ios::binary);
        const Bytes f((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (f.empty()) {
            ++missing;
            std::printf("  missing %s.mp3\n", name);
            continue;
        }
        for (int trim = 0; trim < 2; ++trim) {
            if (!CompareDecode(f, trim != 0, n, n.files)) ++n.bad;
            for (int index = 0; index < 2; ++index)
                if (!CompareStream(f, trim != 0, index != 0, rnd, 40, n, n.files)) ++n.bad;
        }
        // Damaged copies: cut, bits flipped, a run of bytes overwritten.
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
            const uint32_t trim = rnd.Below(2);
            if (!CompareDecode(g, trim != 0, n, n.files)) ++n.bad;
            if (!CompareStream(g, trim != 0, true, rnd, 20, n, n.files)) ++n.bad;
        }
    }
    std::printf("mp3 repository files: %d decodes (%d of the files with and without the gapless trim, %d of damaged "
                "copies; %d decoded, %d refused, %d with a LAME tag; %lld frames, %lld as silence; %lld samples), "
                "%d missing, %d differ\n",
                n.files, n.files - damaged, damaged, n.decoded, n.refused, n.lame, n.framesDecoded, n.framesSkipped,
                n.samples, missing, n.bad);
    std::printf("mp3 repository streams: %d opened, %d calls, %lld samples\n", n.streams, n.calls, n.streamSamples);
    DifferTotal() += n.bad + missing;
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
