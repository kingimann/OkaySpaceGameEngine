#pragma once

#include "ir/ir.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace okaycodegen {

// One module assembled into bytes: the code (.text, [0, textEnd)), then the read-only data
// [roStart, roEnd) and the writable data [dataStart, dataEnd), the labels (functions, blocks,
// globals) and the places still to fill in (fixes). The target's instruction selection fills
// the code (x64/select.hpp), layoutData the data; an object writer (obj/elf.hpp) turns it into a
// file. Moved here from okay-cc's elf.cpp (OkayCodegen stage 1).
// x86-64: a 32-bit relative jump or call (Rel32 inside the image, Plt32 to a symbol), a 32-bit
// rip-relative operand (Pc32), a 64-bit address (Abs64). AArch64 (arm64/encode.hpp; `at` is the
// instruction's offset): A64Jump26 a B to a label of the image (filled in locally), A64Call26 a BL to
// a symbol, A64Branch19 a B.cond or CBZ/CBNZ to a label of the image, A64AdrpHi21 an ADRP of a
// symbol's page, A64AddLo12 an ADD of the symbol's offset in its page, A64Ldst8/16/32/64 a load or
// store through that offset (scaled by the access size). Abs64 is shared.
// Thread-local data (Global::tls, Inst::tls): TlsIe32 the 32-bit rip-relative operand of a load of the symbol's offset
// from the thread pointer (R_X86_64_GOTTPOFF, initial exec); SecRel32 a 32-bit offset of the symbol from the start of the
// program's .tls section (IMAGE_REL_AMD64_SECREL); A64TlsIeHi21 and A64TlsIeLo12 the ADRP and the 64-bit LDR of the
// symbol's GOT entry that holds that offset (R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21, TLSIE_LD64_GOTTPREL_LO12_NC). They are
// written only into objects.
enum class FixKind {
    Rel32, Plt32, Pc32, Abs64, TlsIe32, SecRel32,
    A64Jump26, A64Call26, A64Branch19, A64AdrpHi21, A64AddLo12, A64Ldst8, A64Ldst16, A64Ldst32, A64Ldst64,
    A64TlsIeHi21, A64TlsIeLo12
};

// The machine an Image holds code for; the ELF writers (obj/elf.hpp) set e_machine and the
// relocation types from it.
enum class Arch { X64, Arm64 };

struct Fix {
    FixKind kind;
    std::size_t at = 0;
    std::string target;
};

struct Image {
    Arch arch = Arch::X64;
    // layoutData starts the read-only and the writable data at a multiple of this. 8, so every item is 8-aligned: with
    // 1 the first writable item followed the read-only bytes at any offset, and a lock or futex word there was
    // misaligned (futex(2) refuses it with EINVAL; a lock cmpxchg across a cache line is a split lock).
    std::size_t dataAlign = 8;
    std::vector<unsigned char> bytes;
    std::map<std::string, std::size_t> labels;
    std::vector<Fix> fixes;
    bool bad = false;
    std::string why;
    std::size_t textEnd = 0;
    std::size_t roStart = 0;
    std::size_t roEnd = 0;
    std::size_t dataStart = 0;
    std::size_t dataEnd = 0;
    // The thread-local items (Global::tls), after the writable data: their starting values, [tlsStart, tlsEnd). Their
    // symbols have Pub::sec 4. An object writer makes them .tdata (ELF) or .tls$ (COFF).
    std::size_t tlsStart = 0;
    std::size_t tlsEnd = 0;
    // How the x86-64 selector reaches a thread-local symbol: the ELF initial-exec sequence (fs) or, for a Windows COFF
    // object, _tls_index and the TLS array at gs:[0x58] (set before selecting).
    bool coffTls = false;
    struct Pub {
        std::string name;
        std::size_t off = 0;
        int sec = 1;
        int size = 0;
        bool func = false;
        bool global = true;
        bool weak = false;  // STB_WEAK (ELF gABI): a duplicate definition in another object is allowed
        bool hidden = false;  // STV_HIDDEN (ELF gABI): global inside its program or shared library only (hiddenSym)
    };
    std::vector<Pub> pubs;
    std::vector<std::string> hiddenRefs;  // Module::hiddenRefs (layoutData copies them)
    // The listing (okay-cc --asm): with `listing` on, the encoder notes the text of each
    // instruction at the offset where it starts (x64/listing.hpp prints them). Off, nothing is
    // recorded and the bytes are the same either way.
    bool listing = false;
    std::vector<std::pair<std::size_t, std::string>> notes;
    // The source position of the code from `addr` on (where `addr` is an offset into `bytes`), one row each time the
    // position of the IR instruction being selected changes. The selector fills it from Inst::pos (line 0 = unknown, no
    // row). It does not change the bytes. A front end that wants a trace table or a line table reads it (obj/elf.hpp).
    struct LineRow {
        std::size_t addr = 0;
        int file = -1;
        int line = 0;
        int col = 0;
    };
    std::vector<LineRow> lines;
    // writeElfObject adds an empty ".note.GNU-stack" section: the GNU linkers then mark the program's stack as not
    // executable (without it they assume the object needs an executable stack). Off by default, so okay-cc's objects
    // keep their bytes; OkayScript's `--emit obj` turns it on.
    bool noteGnuStack = false;
    // How each function changes the stack, for the Windows x64 unwind tables (.pdata/.xdata, written by
    // x64/windows_pe.cpp; Microsoft Learn "x64 exception handling") and the DWARF .eh_frame of ELF objects
    // (obj/eh_frame.hpp, both machines). The selectors record it for every function; it does not change the bytes.
    //  - prolog: what the prolog did, in order, each step with the offset just past its instruction: a push of a
    //    register, an allocation of `bytes`, or a store of a general or xmm register at `bytes` above the stack pointer
    //    the prolog ends with.
    //  - adjusts: a stretch [from, to) of the body where the stack pointer is `bytes` lower than at the end of the prolog
    //    (the stack arguments of a call, pushed before it and popped after it). A return address lies inside one.
    struct FrameStep {
        enum Kind { Push, Alloc, SaveGp, SaveXmm } kind = Push;
        std::size_t end = 0;
        int reg = 0;
        int bytes = 0;
    };
    struct FrameAdjust {
        std::size_t from = 0, to = 0;
        int bytes = 0;
    };
    //  - frameReg, frameRegAt: from frameRegAt on (up to epilog) the frame pointer `frameReg` holds the stack pointer as it
    //    was at frameRegAt, so the canonical frame address is that register plus a fixed amount (DWARF .eh_frame,
    //    obj/eh_frame.hpp; the Windows tables do not use it). -1: no frame register.
    //  - epilog: where the return instruction starts: the frame is gone there (the stack pointer is back where it was at
    //    the entry and every saved register holds its caller's value). 0: not recorded.
    // AArch64 (arm64/select.cpp, arm64/c_edge.cpp) records the same kinds: `stp x29, x30, [sp, #-16]!` is an Alloc of 16
    // and two SaveGp steps; SaveXmm there is the low 64 bits of a V register (AAPCS64 keeps only those).
    struct Frame {
        std::size_t start = 0, prologEnd = 0, end = 0;
        std::vector<FrameStep> prolog;
        std::vector<FrameAdjust> adjusts;
        int frameReg = -1;
        std::size_t frameRegAt = 0;
        std::size_t epilog = 0;
        // The program's start code, which no one called: its return address is undefined (DW_CFA_undefined), so an
        // unwinder stops there instead of guessing a caller. Only the ELF executable writers add one (x64 and arm64
        // linux_elf.cpp).
        bool outermost = false;
    };
    std::vector<Frame> frames;
    // writeElfObject adds .eh_frame (a CIE and one FDE per entry of `frames`, obj/eh_frame.hpp) and its relocations:
    // C++ exceptions, debuggers and profilers then walk through this code. Off by default (okay-cc's objects keep their
    // bytes); OkayScript's `--emit obj` turns it on.
    bool unwindTables = false;
    // Debug information for outside debuggers (obj/debug_info.hpp, written into executables with .debug_line): each
    // function's code range, its frame base and where each of its named variables lives, as DWARF 5 location
    // expressions the target's selector writes (section 2.5, 2.6; empty: no location, a debugger shows "optimized out");
    // and the types they name (Module::debugTypes). The x86-64 and AArch64 selectors record them (recordDebugFunction,
    // obj/debug_info.hpp); the PE writer turns them into a PDB (obj/pdb.hpp). No bytes change.
    struct DebugVarLoc {
        std::string name;
        int type = -1;
        bool param = false;
        int line = 0;
        std::vector<unsigned char> loc;
        std::size_t from = 0, to = 0;  // to > from: `loc` holds only in [from, to) of the code (a location list)
    };
    struct DebugFunc {
        std::string name;
        std::size_t start = 0, end = 0;
        int file = -1;
        int line = 0;
        std::vector<unsigned char> frameBase;
        std::vector<DebugVarLoc> vars;
        int result = -1;  // Function::debugResult
    };
    std::vector<DebugFunc> debugFuncs;
    std::vector<DebugType> debugTypes;
    // Where each instruction of the function selectBlocks last selected starts in the code (in block order).
    std::vector<std::size_t> instStarts;
    // A hosted executable (ExecutableOptions::needed, obj/elf.hpp): each C function the code calls that the program does
    // not define, with the offset of its 8-byte slot in `bytes` that the system's loader fills with its address (a GOT
    // entry, R_X86_64_GLOB_DAT); the code calls it through a stub that jumps through the slot.
    std::vector<std::pair<std::string, std::size_t>> imports;
};

// Bytes, little-endian.
inline void u8(Image& im, unsigned v) { im.bytes.push_back(static_cast<unsigned char>(v)); }

inline void u32(Image& im, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) u8(im, (v >> (8 * i)) & 0xffu);
}

inline void u64(Image& im, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) u8(im, static_cast<unsigned>(v >> (8 * i)) & 0xffu);
}

inline void i32(Image& im, std::int32_t v) { u32(im, static_cast<std::uint32_t>(v)); }

// The symbol of a function whose code was just appended to im.bytes, starting at `start`. (The
// x86-64 selector writes the same fields out by hand at the end of selectFunction; it can call this.)
inline void addFunctionSymbol(Image& im, const Function& f, std::size_t start) {
    im.pubs.push_back(Image::Pub{f.name, start, 1, static_cast<int>(im.bytes.size() - start), true, !f.localSym, f.weakSym, f.hiddenSym});
}

// The label of block `block` of function `func`: every target names its blocks the same way.
inline std::string blockLabel(const std::string& func, const std::string& block) { return func + "_" + block; }

// Local, Lea, LeaSym, Load, Store, GLoad and GStore: the instructions a selector turns into memory accesses.
inline bool isMemoryOp(Inst::Op op) {
    return op == Inst::Op::Local || op == Inst::Op::Lea || op == Inst::Op::LeaSym || op == Inst::Op::Load ||
           op == Inst::Op::Store || op == Inst::Op::GLoad || op == Inst::Op::GStore;
}

// The walk every target's instruction selection makes over a function's code: each block's label is set at its first
// byte, then each instruction goes to `mem(in, localOffset)` if it is a memory instruction (a Local gets the next of
// `localOff`, in order) or else to `other(in, spill, reload)` with its register homes' spill and reload lists. Ends by
// setting the label "<function>_epilogue" where the target then writes its return sequence.
// Each instruction with a source position that differs from the last row (or the first one of this function, which
// starts at byte `start`) adds a row to im.lines: the address-to-line table of panic traces and DWARF .debug_line.
template <class Homes, class Mem, class Other>
void selectBlocks(Image& im, const Function& f, std::size_t start, const std::vector<int>& localOff, const Homes& homes,
                  Mem mem, Other other) {
    std::size_t localIndex = 0;
    im.instStarts.clear();
    for (std::size_t bi = 0; bi < f.blocks.size(); ++bi) {
        const Block& b = f.blocks[bi];
        im.labels[blockLabel(f.name, b.name)] = im.bytes.size();
        for (std::size_t ii = 0; ii < b.code.size(); ++ii) {
            const Inst& in = b.code[ii];
            im.instStarts.push_back(im.bytes.size());
            if (in.pos.line > 0 && (im.lines.empty() || im.lines.back().addr < start || im.lines.back().file != in.pos.file ||
                                    im.lines.back().line != in.pos.line || im.lines.back().col != in.pos.col)) {
                Image::LineRow row;
                row.addr = im.bytes.size();
                row.file = in.pos.file;
                row.line = in.pos.line;
                row.col = in.pos.col;
                im.lines.push_back(row);
            }
            if (isMemoryOp(in.op)) {
                int off = 0;
                if (in.op == Inst::Op::Local) off = localOff[localIndex++];
                mem(in, off);
            } else {
                other(in, homes.spill[bi][ii], homes.reload[bi][ii]);
            }
        }
    }
    im.labels[f.name + "_epilogue"] = im.bytes.size();
}

// A jump table in the code (a Switch, ir/ir.hpp): at `at`, one 32-bit entry per block, the block's offset from `at`.
// Offsets from the table need no relocation, so the code stays position-independent on every target. A selector
// appends the entries as zeros and lists the table; fillJumpTables writes them once every block of the function has
// its label (after selectBlocks), then empties the list.
struct JumpTable {
    std::size_t at = 0;
    std::vector<std::string> blocks;
};
void fillJumpTables(Image& im, std::vector<JumpTable>& tables);

// The module's globals after the code: the read-only ones, then the writable ones.
void layoutData(Image& im, const Module& m);

// The first step of every executable's start code: false, with "missing main" in `error`, when the code has no main;
// else the label "_start" at the end of the code so far (its offset in `entry`), the __okay_init_* functions to call
// before main (in name order) and the __okay_fini_* functions to call after it (in the reverse order).
// `mainName` is the function the start code calls (a freestanding program's entry, ExecutableOptions::entry).
bool beginStart(Image& im, std::string& error, std::size_t& entry, std::vector<std::string>& inits,
                std::vector<std::string>& finis, const std::string& mainName = "main");

// ---- The trace table (a stack trace with function names and source lines while a program runs; every target)
// A module global named kTraceGlobal ("__okay_trace": read-only data, 8-byte aligned, with an 8-byte relocation at
// offset 0 to the symbol "_start") is filled in with the trace table once the code is laid out: the function ranges, the
// source rows (Image::lines) and the file names, as offsets into the code image, so a program can find the function and
// the line of a return address. Layout (docs/scripting/okayscript_systems_design.md section 17), all numbers
// little-endian u32 unless said, all offsets from the start of the table:
//   0  u64  address of `_start` (the loader's relocation fills it in)
//   8  "OKTR", 12 u32 version 1, 16 u32 offset of `_start` in the image, 20 u32 function count, 24 u32 row count,
//   28 u32 file count, 32 u32 functions offset, 36 u32 rows offset, 40 u32 files offset, 44 u32 end of the code
//   functions: { start, end, name offset, name length } in the order of Image::pubs
//   rows:      { address, file, line, column } sorted by address
//   files:     { name offset, name length }, then the bytes of the names
extern const char* const kTraceGlobal;

// The module's globals with the trace table global (if the module has one) filled in from the code already in `im`:
// `startOff` is where `_start` is, `codeEnd` where the code ends. Call it after the code and before layoutData.
Module withTraceTable(const Image& im, const Module& m, std::size_t startOff, std::size_t codeEnd);

}  // namespace okaycodegen
