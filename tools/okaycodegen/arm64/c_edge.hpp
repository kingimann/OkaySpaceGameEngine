#pragma once

#include "obj/image.hpp"

#include <string>

namespace okaycodegen {
namespace arm64 {

// The AAPCS64 edge of an object that C and C++ programs link (OkayScript's `export "C"` and `extern "C"`, design note
// 37): the two parts of the convention that the IR cannot say, done by a small function each, written here.
//  - A composite result over 16 bytes goes to memory the caller provides, its address in x8 (AAPCS64 6.9, "indirect
//    result location register").
//  - A homogeneous floating-point aggregate result of 2 to 4 members (AAPCS64 5.9.5: one float type throughout) comes
//    back in v0..v3, one member each. (One member is an ordinary float result: no edge needed.)
// Everything else (x0-x7, v0-v7, HFA arguments, composites in x registers, copies on the stack) the front end lowers to
// ordinary IR calls and functions.
//
// Export (`name` is the C symbol, `other` the body the front end wrote, a local symbol): the stub keeps x8 and x30 and
// 32 bytes of result space in a 48-byte frame, then calls the body with every argument register and the stack as the
// caller left them:
//     stp x8, x30, [sp, #-48]!     x8 (the result address) at [sp], x30 at [sp + 8], result space [sp + 16, sp + 48)
//     bl  other                    the body: its frame record at x29, so x8's copy is at x29 + 16, the result space at
//                                  x29 + 32, the caller's stack arguments at x29 + 16 + 48 (kExportEdgeFrame)
//     ldr s0..s3 / d0..d3, [sp, #16 + k * width]   (an HFA result: the body wrote it to the result space)
//     ldp x8, x30, [sp], #48
//     ret
// Extern (`name` the C function, `other` the stub's own local name, which the front end calls instead): the front end
// passes the call's stack arguments as usual and two more 8-byte words after them (at word `stackWords`, an even
// number): the address of the result's memory, and a word the stub keeps x30 in. The stack pointer never moves, so the C
// function finds its stack arguments where the convention puts them:
//     str x30, [sp, #K + 8]        K = 8 * stackWords
//     ldr x8, [sp, #K]
//     bl  name
//     ldr x30, [sp, #K + 8]
//     ldr x16, [sp, #K]; str s0..s3 / d0..d3, [x16, #k * width]   (an HFA result)
//     ret
// Each stub has its symbol (the export's global, the extern stub local) and its unwind record (Image::frames).
// Written from the Procedure Call Standard for the Arm 64-bit Architecture (AAPCS64) and the A64 instruction set in the
// Arm Architecture Reference Manual. Our own code.
struct CEdge {
    enum Kind { Export, Extern } kind = Export;
    std::string name;
    std::string other;
    int hfaMembers = 0;  // 0: the result goes through x8; else 2 to 4 members of hfaWidth (4 or 8) bytes in v0..v3
    int hfaWidth = 0;
    int stackWords = 0;  // Extern: the call's own stack argument words before the stub's two (even)
};

constexpr int kExportEdgeFrame = 48;  // the export stub's frame (see above)
extern const char* const kExternEdgePrefix;  // "__okay_ccall.": the extern stub of C function F is __okay_ccall.F

// Append the stub to im (code, symbol, unwind record); im.bad when an offset does not fit an instruction.
void writeCEdge(Image& im, const CEdge& e);

}  // namespace arm64
}  // namespace okaycodegen
