// The AAPCS64 edge stubs (arm64/c_edge.hpp). Written from AAPCS64 (6.9 result return, 5.9.5 homogeneous aggregates) and
// the A64 encodings of the Arm Architecture Reference Manual (through arm64/encode.hpp). Our own code.
#include "arm64/c_edge.hpp"

#include "arm64/encode.hpp"

namespace okaycodegen {
namespace arm64 {

const char* const kExternEdgePrefix = "__okay_ccall.";

void writeCEdge(Image& im, const CEdge& e) {
    using Step = Image::FrameStep;
    const std::string sym = e.kind == CEdge::Export ? e.name : e.other;
    const std::size_t start = im.bytes.size();
    im.labels[sym] = start;
    Image::Frame frame;
    frame.start = start;
    const int w = e.hfaWidth;
    if (e.kind == CEdge::Export) {
        stp(im, X8, X30, Sp, -kExportEdgeFrame, 1);
        frame.prolog.push_back({Step::Alloc, im.bytes.size(), 0, kExportEdgeFrame});
        frame.prolog.push_back({Step::SaveGp, im.bytes.size(), X30, 8});
        frame.prologEnd = im.bytes.size();
        bl(im, e.other);
        for (int k = 0; k < e.hfaMembers; ++k) ldrF(im, k, Sp, 16 + k * w, w);
        ldp(im, X8, X30, Sp, kExportEdgeFrame, 2);
        frame.epilog = im.bytes.size();
        ret(im);
    } else {
        const int k8 = 8 * e.stackWords;
        if (e.stackWords % 2 || k8 + 8 > 8 * 4095) {
            im.bad = true;
            im.why = "the C call of " + e.name + " has too many stack arguments for its result stub";
            return;
        }
        arm64::str(im, X30, Sp, k8 + 8, 8);
        frame.prolog.push_back({Step::SaveGp, im.bytes.size(), X30, k8 + 8});
        frame.prologEnd = im.bytes.size();
        ldr(im, X8, Sp, k8, 8);
        bl(im, e.name);
        ldr(im, X30, Sp, k8 + 8, 8);
        frame.epilog = im.bytes.size();
        if (e.hfaMembers > 0) {
            ldr(im, X16, Sp, k8, 8);
            for (int k = 0; k < e.hfaMembers; ++k) strF(im, k, X16, k * w, w);
        }
        ret(im);
    }
    frame.end = im.bytes.size();
    im.frames.push_back(frame);
    im.pubs.push_back(Image::Pub{sym, start, 1, static_cast<int>(im.bytes.size() - start), true,
                                 e.kind == CEdge::Export, false});
}

}  // namespace arm64
}  // namespace okaycodegen
