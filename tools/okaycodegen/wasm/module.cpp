// OkayCodegen's wasm32 target (wasm/module.hpp): the IR to a WebAssembly module. Our own code, written from the
// WebAssembly Core Specification 2.0 and Ramsey's "Beyond Relooper" (ICFP 2022) for the structured control flow; the
// dominators from Cooper, Harvey and Kennedy, "A Simple, Fast Dominance Algorithm" (2001).
#include "wasm/module.hpp"

#include "obj/image.hpp"
#include "wasm/binary.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>

namespace okaycodegen {
namespace wasm {

namespace {

using Op = Inst::Op;
using Bytes = std::vector<unsigned char>;

const std::uint32_t kLowReserved = 1024;  // addresses below this are never given out: 0 stays the null address
const int kSpGlobal = 0;
const int kCanWaitGlobal = 2;     // ModuleState::suspends
const int kAsyncStateGlobal = 3;  // ModuleState::unwinds: 0 running, 1 unwinding, 2 rewinding
const std::uint32_t kUnwindCur = 992;  // in the reserved low memory: the unwind buffer's next free address (i32)
const std::uint32_t kUnwindEnd = 996;  // and its end (i32)
const int kTpGlobal = 1;
const std::uint32_t kSharedMaxPages = 16384;  // a shared memory's maximum: 1 GiB

void section(Bytes& out, unsigned char id, const Bytes& body) {
    out.push_back(id);
    uleb(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
}

// A function type (5.3.6): its parameter and result types.
struct Sig {
    std::vector<unsigned char> params, results;
    // `p` i64 parameters and `r` i64 results: the IR's own functions take and give only those
    static Sig i64s(int p, int r) {
        Sig s;
        s.params.assign(static_cast<std::size_t>(p), kI64);
        s.results.assign(static_cast<std::size_t>(r), kI64);
        return s;
    }
    bool operator<(const Sig& o) const { return params != o.params ? params < o.params : results < o.results; }
};

// A JavaScript-boundary kind (WasmOptions::Boundary) as a wasm value type.
unsigned char boundaryType(char k) {
    switch (k) {
    case 'I': return kI64;
    case 'f': return kF32;
    case 'd': return kF64;
    default: return kI32;
    }
}
Sig boundarySig(const WasmOptions::Boundary& b) {
    Sig s;
    for (char k : b.params) s.params.push_back(boundaryType(k));
    if (b.result == 's') s.results = {kI32, kI32};  // a string_view: its address and length
    else if (b.result != 'v') s.results.push_back(boundaryType(b.result));
    return s;
}
// A string_view parameter ('s') is two integer-class values in the IR (System V: its address, then its length) and two
// i32 at the boundary, so for the module it is the same as two 'u' parameters; the kinds as written go to the loader
// in the okay.js section (it turns the pair into a JavaScript string and back).
WasmOptions::Boundary splitStrings(WasmOptions::Boundary b) {
    std::string ps;
    // a string_view ('s') and a slice of numbers (one of "bBhHwWlLFD", its element) cross as an address and a length
    for (char k : b.params) ps += (k == 's' || std::strchr("bBhHwWlLFD", k)) ? std::string("uu") : std::string(1, k == 'S' ? 'u' : k);
    // a struct ('S') crosses as its address; a struct result through a hidden first address, which comes back
    if (b.result == 'S') {
        ps = "u" + ps;
        b.result = 'u';
    }
    b.params = ps;
    return b;
}
// The IR's 64-bit form of a boundary value on the stack, from its wasm type, and back.
void boundaryToIr(std::vector<unsigned char>& c, char k) {
    switch (k) {
    case 'i': c.push_back(kI64ExtendI32S); break;
    case 'u': c.push_back(kI64ExtendI32U); break;
    case 'f': c.push_back(kI32ReinterpretF32); c.push_back(kI64ExtendI32U); break;
    case 'd': c.push_back(kI64ReinterpretF64); break;
    default: break;  // I: already i64
    }
}
void irToBoundary(std::vector<unsigned char>& c, char k) {
    switch (k) {
    case 'i': case 'u': c.push_back(kI32WrapI64); break;
    case 'f': c.push_back(kI32WrapI64); c.push_back(kF32ReinterpretI32); break;
    case 'd': c.push_back(kF64ReinterpretI64); break;
    default: break;
    }
}

struct ModuleState {
    bool wantLines = false;      // WasmOptions::lines is set
    std::vector<Image::LineRow> rows;   // its rows, offsets from the start of the code section's contents
    std::map<Sig, std::uint32_t> types;
    std::vector<Sig> typeList;
    std::map<std::string, std::uint32_t> funcIndex;  // IR name (or import name) to wasm function index
    std::map<std::string, std::pair<int, int>> paramCounts;  // defined functions: integer and float parameters
    std::map<std::string, std::uint32_t> tableIndex;  // functions whose address is taken
    std::map<std::string, std::uint64_t> dataAddr;    // globals
    std::uint32_t syscallIndex = 0;
    // env.syscall_wait: the same calls, for the ones that can wait (blockingCall); a loader whose host has JavaScript
    // Promise Integration suspends the module there while a promise (a timer, a socket, a fetch) settles
    std::uint32_t syscallWaitIndex = 0;
    bool waits = false;
    // Only main and the loader's `waiting` exports run under WebAssembly.promising; a suspending import called from
    // anything else (an okay.web handler, a plain export) traps in the engine even when it does not suspend. So the
    // module has a flag, global 2 exported as __okay_can_wait, that the loader sets to 1 only while such a call runs,
    // and every suspending call is guarded by it: a system call goes through the guard function syscallGuardIndex
    // (env.syscall_wait when the flag is set, env.syscall when not: a sleep then waits in place), and a JavaScript
    // import whose name ends in "_wait" answers -38 (ENOSYS, "it cannot wait here") when the flag is not set.
    bool suspends = false;
    std::uint32_t syscallGuardIndex = 0;
    // Waiting without JSPI (WasmOptions::unwind, docs/design/okayscript_wasm.md 4b): the functions that can reach a
    // call that waits. Global 3 (exported as __okay_async_state) is 0 running, 1 unwinding, 2 rewinding; the saved
    // values go to a buffer whose next free address is the i32 at kUnwindCur and whose end is the i32 at kUnwindEnd
    // (both written by the loader).
    std::set<std::string> unwinds;
    // calls through a function value: every one has the same type, MAXI integer and MAXF float arguments (missing ones
    // 0), and reaches the function through a forwarding function of that type (so a function value called with fewer
    // or more arguments than its function takes, as a closure's unused env, still works)
    int maxInts = 0, maxFps = 0;
    // A module with threads (it calls __okay_thread_start): its memory is shared and imported (env.memory), its data
    // passive (written once by _start), its atomics wasm's atomic instructions, and it exports __okay_thread_entry
    // for the loader's thread workers.
    bool threads = false;
    std::uint32_t threadStartIndex = 0;
    std::string error;

    std::uint32_t type(Sig s) {
        auto it = types.find(s);
        if (it != types.end()) return it->second;
        const std::uint32_t i = static_cast<std::uint32_t>(typeList.size());
        types[s] = i;
        typeList.push_back(s);
        return i;
    }
    bool fail(const std::string& why) {
        if (error.empty()) error = why;
        return false;
    }
};

bool isAtomic(const std::string& n, std::string& kind, int& width) {
    static const char* const kinds[] = {"load", "store", "xchg", "xadd", "cas"};
    const std::string prefix = "__okay_atomic_";
    if (n.compare(0, prefix.size(), prefix) != 0) return false;
    const std::string rest = n.substr(prefix.size());
    for (const char* k : kinds) {
        const std::size_t len = std::strlen(k);
        if (rest.compare(0, len, k) == 0 && rest.size() == len + 1 && rest[len] >= '1' && rest[len] <= '8') {
            kind = k;
            width = rest[len] - '0';
            return width == 1 || width == 2 || width == 4 || width == 8;
        }
    }
    return false;
}

// The system calls that can wait for the world outside (Linux x86-64 numbers: read, nanosleep, connect, accept4,
// sendto, recvfrom, ppoll, epoll_pwait, wait4): a call of one of them goes to env.syscall_wait, which a host that can
// suspend the module answers with a promise. A number not known while compiling also goes there.
bool blockingCall(const Inst& in) {
    if (in.args.empty() || in.args[0].kind != Operand::Kind::Imm) return true;
    switch (in.args[0].imm) {
    case 0: case 35: case 42: case 288: case 44: case 45: case 271: case 281: case 61:
        return true;
    default:
        return false;
    }
}

// ---- One function's code

class FuncWriter {
public:
    FuncWriter(ModuleState& ms, const Function& f) : ms_(ms), f_(f) {}

    bool write(Bytes& body);

private:
    ModuleState& ms_;
    const Function& f_;
    Bytes code_;
    std::vector<Image::LineRow> rows_;  // WasmOptions::lines: offsets in code_ where an instruction's source position starts
    int nregs_ = 0;
    int nfp_ = 0;
    std::uint32_t scratchBase_ = 0;  // first local after the values: i64 frame base, i64 saved sp, i64 t0, t1, t2,
                                     // i32 pc, f64 d, f32 s
    std::uint32_t frameSize_ = 0;
    std::vector<std::uint32_t> localOff_;
    std::map<const Inst*, std::uint32_t> localAt_;
    // the blocks
    std::vector<int> order_;     // reachable blocks in reverse postorder
    std::vector<int> rpo_;       // block -> its number in order_ (-1: unreachable)
    std::vector<std::vector<int>> succ_;
    std::vector<int> idom_;
    std::vector<char> merge_, loopHead_;
    std::vector<std::vector<int>> domKids_;
    std::map<std::string, int> blockId_;
    bool dispatch_ = false;
    // the structured context (Ramsey's "context"): what a br of each depth reaches
    struct Ctx {
        enum Kind { If, Loop, Block } kind;
        int node;
    };
    std::vector<Ctx> ctx_;

    // each value's wasm local: integer parameters are wasm parameters 0..params-1, float parameters follow; the other
    // values share the locals after them (shareLocals)
    std::vector<std::uint32_t> slot_;
    // each value's class (classify): kInt values are i64 locals; a value only ever used as a double (kF64) or only
    // as a float (kF32) is an f64 or f32 local, so float code needs no reinterpreting between its operations
    enum Cls : unsigned char { kInt = 0, kF64Cls = 1, kF32Cls = 2, kV128Cls = 3 };  // kV128Cls: a SIMD vector
    std::vector<unsigned char> cls_;
    std::uint32_t nInt_ = 0, nF64_ = 0, nF32_ = 0, nV128_ = 0;  // how many locals the other values share, per class
    unsigned char clsOf(int v) const {
        return v >= 0 && static_cast<std::size_t>(v) < cls_.size() ? cls_[static_cast<std::size_t>(v)] : static_cast<unsigned char>(kInt);
    }
    void classify();
    std::uint32_t loc(int v) const {
        if (v < f_.params) return static_cast<std::uint32_t>(v);
        return slot_[static_cast<std::size_t>(v)];
    }
    void shareLocals();
    std::uint32_t fb() const { return scratchBase_; }
    std::uint32_t savedSp() const { return scratchBase_ + 1; }
    // Waiting without JSPI (ModuleState::unwinds): this function saves all its values in a frame of the unwind buffer
    // when it stops, and takes them back when it goes on. One frame: every parameter and value, the frame base and the
    // saved stack pointer (8 bytes each; a SIMD vector 16), then the number of the call it stopped in (8 bytes, last).
    bool unwinds_ = false;
    std::uint32_t unwindBytes_ = 0;
    int unwindLevel_ = 0;  // open_ inside the block around the body that a stop to wait branches out of
    std::uint32_t unwindCall() const { return scratchBase_ + 9; }  // the i64 local: the number of the call that stops
    std::uint32_t unwindAt() const { return scratchBase_ + 10; }   // the i32 local: the frame's address in the buffer
    void unwindFrame(bool save, std::int64_t call = 0);  // save: the call's number is in unwindCall()
    std::uint32_t t(int i) const { return scratchBase_ + 2 + static_cast<std::uint32_t>(i); }
    std::uint32_t pc() const { return scratchBase_ + 5; }
    std::uint32_t dtmp() const { return scratchBase_ + 6; }
    std::uint32_t stmp() const { return scratchBase_ + 7; }
    std::uint32_t vtmp() const { return scratchBase_ + 8; }  // v128, for the lane-by-lane forms
    bool emitVec(const Inst& in);
    void simd(unsigned code) { op(kPrefixFD); u(code); }
    void vget(const Operand& o) {
        if (o.kind == Operand::Kind::Reg && o.reg >= 0 && clsOf(o.reg) == kV128Cls) {
            localGet(loc(o.reg));
            return;
        }
        badVector_ = true;  // a vector the IR did not mark as one (vectorRegs): refused after the function
        v128Zero();
    }
    void vset(int dst) {
        if (dst >= 0 && clsOf(dst) == kV128Cls) localSet(loc(dst));
        else if (dst >= 0) badVector_ = true;
        else op(kDrop);
    }
    void v128Zero() {
        simd(kV128Const);
        for (int i = 0; i < 16; ++i) code_.push_back(0);
    }
    bool badVector_ = false;

    void op(unsigned char b) {
        code_.push_back(b);
        // how many blocks, loops and ifs are open here (every byte op writes is an opcode or a block type; data bytes go
        // into code_ directly), so a branch to an outer block can be given its depth (the unwind block, write())
        if (b == kBlock || b == kLoop || b == kIf) ++open_;
        else if (b == kEnd) --open_;
    }
    int open_ = 0;
    void u(std::uint64_t v) { uleb(code_, v); }
    void localGet(std::uint32_t i) { op(kLocalGet); u(i); }
    void localSet(std::uint32_t i) { op(kLocalSet); u(i); }
    void i64c(std::int64_t v) { op(kI64Const); sleb(code_, v); }
    void i32c(std::int32_t v) { op(kI32Const); sleb(code_, v); }
    void f64c(double d) {
        op(kF64Const);
        std::uint64_t bits;
        std::memcpy(&bits, &d, 8);
        for (int i = 0; i < 8; ++i) code_.push_back(static_cast<unsigned char>(bits >> (8 * i)));
    }
    void f32c(float s) {
        op(kF32Const);
        std::uint32_t bits;
        std::memcpy(&bits, &s, 4);
        for (int i = 0; i < 4; ++i) code_.push_back(static_cast<unsigned char>(bits >> (8 * i)));
    }
    void memarg(int align) { u(static_cast<std::uint64_t>(align)); u(0); }

    // a value as its 64 bits (an f64 or f32 local reinterpreted)
    void get(const Operand& o) {
        if (o.kind == Operand::Kind::Reg && o.reg >= 0 && clsOf(o.reg) == kV128Cls) {
            badVector_ = true;  // a vector read as a number: refused after the function
            i64c(0);
            return;
        }
        if (o.kind == Operand::Kind::Reg && o.reg >= 0) {
            localGet(loc(o.reg));
            if (clsOf(o.reg) == kF64Cls) op(kI64ReinterpretF64);
            else if (clsOf(o.reg) == kF32Cls) { op(kI32ReinterpretF32); op(kI64ExtendI32U); }
        } else if (o.kind == Operand::Kind::Imm) {
            i64c(o.imm);
        } else {
            i64c(0);
        }
    }
    // the 64 bits on the stack into a value (made a double or float for an f64 or f32 local)
    void set(int dst) {
        if (dst < 0 || clsOf(dst) == kV128Cls) {
            if (dst >= 0) badVector_ = true;
            op(kDrop);
            return;
        }
        if (clsOf(dst) == kF64Cls) op(kF64ReinterpretI64);
        else if (clsOf(dst) == kF32Cls) { op(kI32WrapI64); op(kF32ReinterpretI32); }
        localSet(loc(dst));
    }
    // the i64 on the stack cut to `width` bytes and extended back (zero or sign)
    void extend(int width, bool uns) {
        if (width == 1) {
            if (uns) { i64c(0xFF); op(kI64And); } else op(kI64Extend8S);
        } else if (width == 2) {
            if (uns) { i64c(0xFFFF); op(kI64And); } else op(kI64Extend16S);
        } else if (width == 4) {
            if (uns) { op(kI32WrapI64); op(kI64ExtendI32U); } else op(kI64Extend32S);
        }
    }
    // a float operand of `width` bytes onto the stack as f32 or f64
    void fget(const Operand& o, int width) {
        if (o.kind == Operand::Kind::Reg && o.reg >= 0 && clsOf(o.reg) == (width == 4 ? kF32Cls : kF64Cls)) {
            localGet(loc(o.reg));
            return;
        }
        if (o.kind == Operand::Kind::Imm) {  // the constant's bits as a float constant
            op(width == 4 ? kF32Const : kF64Const);
            for (int i = 0; i < width; ++i) code_.push_back(static_cast<unsigned char>(static_cast<std::uint64_t>(o.imm) >> (8 * i)));
            return;
        }
        get(o);
        if (width == 4) { op(kI32WrapI64); op(kF32ReinterpretI32); } else op(kF64ReinterpretI64);
    }
    // the f32 or f64 on the stack into value `dst`
    void fset(int dst, int width) {
        if (dst >= 0 && clsOf(dst) == (width == 4 ? kF32Cls : kF64Cls)) {
            localSet(loc(dst));
            return;
        }
        fput(width);
        set(dst);
    }
    // the f32 or f64 on the stack back to its bits
    void fput(int width) {
        if (width == 4) { op(kI32ReinterpretF32); op(kI64ExtendI32U); } else op(kI64ReinterpretF64);
    }
    void address(const Operand& a) { get(a); op(kI32WrapI64); }

    bool refuse(const std::string& why) { return ms_.fail(f_.name + ": " + why + " (wasm32 target)"); }

    bool emitInst(const Inst& in);
    // A compare whose only reader is the branch right after it (a block's last two instructions): left for the branch,
    // which tests its i32 directly instead of a 64-bit 0 or 1 kept in a local (fusedCompare, condition)
    const Inst* fused_ = nullptr;
    std::map<int, int> reads_;  // how many operands read each value, in the whole function
    static bool isCompare(const Inst& in) {
        return in.op == Op::Ceq || in.op == Op::Cne || in.op == Op::Clt || in.op == Op::Cle || in.op == Op::Cgt ||
               in.op == Op::Cge;
    }
    void compareI32(const Inst& in);  // a compare's result as an i32 on the stack
    void condition(const Inst& term);  // a branch's test as an i32 (the fused compare, or the value != 0)
    bool emitCall(const Inst& in);
    bool emitBit(const Inst& in);
    bool emitCvt(const Inst& in);
    void emitReturn(const Inst* in);
    bool analyze();
    bool doTree(int x);
    bool nodeWithin(int x, std::vector<int> ys);
    bool doBranch(int from, int to);
    bool emitBlockBody(int x, const Inst*& term);
    bool emitDispatch();
    std::uint32_t depthOf(Ctx::Kind kind, int node) const;
};

std::uint32_t FuncWriter::depthOf(Ctx::Kind kind, int node) const {
    for (std::size_t i = ctx_.size(); i-- > 0;)
        if (ctx_[i].kind == kind && ctx_[i].node == node) return static_cast<std::uint32_t>(ctx_.size() - 1 - i);
    return 0xFFFFFFFFu;
}

void FuncWriter::unwindFrame(bool save, std::int64_t call) {
    struct Slot { std::uint32_t local; unsigned char load, store; bool vec; std::uint32_t align; };
    std::vector<Slot> slots;
    const std::uint32_t values = static_cast<std::uint32_t>(f_.params + nfp_);
    for (std::uint32_t i = 0; i < values + nInt_; ++i) slots.push_back({i, kI64Load, kI64Store, false, 3});
    for (std::uint32_t i = 0; i < nF64_; ++i) slots.push_back({values + nInt_ + i, kF64Load, kF64Store, false, 3});
    for (std::uint32_t i = 0; i < nF32_; ++i) slots.push_back({values + nInt_ + nF64_ + i, kF32Load, kF32Store, false, 2});
    for (std::uint32_t i = 0; i < nV128_; ++i)
        slots.push_back({values + nInt_ + nF64_ + nF32_ + i, kV128Load, kV128Store, true, 3});
    slots.push_back({fb(), kI64Load, kI64Store, false, 3});
    slots.push_back({savedSp(), kI64Load, kI64Store, false, 3});
    auto cur = [&]() {  // the i32 at kUnwindCur
        op(kI32Const);
        sleb(code_, kUnwindCur);
        op(kI32Load);
        u(2);
        u(0);
    };
    auto setCur = [&](unsigned char by) {  // kUnwindCur = unwindAt (+ unwindBytes_ when `by` is an add)
        op(kI32Const);
        sleb(code_, kUnwindCur);
        localGet(unwindAt());
        if (by) {
            op(kI32Const);
            sleb(code_, static_cast<std::int64_t>(unwindBytes_));
            op(by);
        }
        op(kI32Store);
        u(2);
        u(0);
    };
    // the frame's address once, in unwindAt: kUnwindCur when saving, kUnwindCur - unwindBytes_ when taking it back
    cur();
    if (!save) {
        op(kI32Const);
        sleb(code_, static_cast<std::int64_t>(unwindBytes_));
        op(kI32Sub);
    }
    localSet(unwindAt());
    if (save) {
        // a buffer too small for the frame is a trap, not memory written past its end
        localGet(unwindAt());
        op(kI32Const);
        sleb(code_, static_cast<std::int64_t>(unwindBytes_));
        op(kI32Add);
        op(kI32Const);
        sleb(code_, kUnwindEnd);
        op(kI32Load);
        u(2);
        u(0);
        op(kI32GtU);
        op(kIf);
        op(kBlockEmpty);
        op(kUnreachable);
        op(kEnd);
    } else {
        setCur(0);
    }
    std::uint32_t off = 0;
    for (const Slot& sl : slots) {
        localGet(unwindAt());
        if (save) {
            localGet(sl.local);
            if (sl.vec) simd(sl.store); else op(sl.store);
        } else {
            if (sl.vec) simd(sl.load); else op(sl.load);
        }
        u(sl.align);
        u(off);
        if (!save) localSet(sl.local);
        off += sl.vec ? 16 : 8;
    }
    if (save) {
        localGet(unwindAt());
        localGet(unwindCall());
        (void)call;
        op(kI64Store);
        u(3);
        u(off);
        setCur(kI32Add);
    }
}

void FuncWriter::emitReturn(const Inst* in) {
    if (frameSize_ > 0) {
        localGet(savedSp());
        op(kGlobalSet);
        u(kSpGlobal);
    }
    if (in && in->a.kind != Operand::Kind::None) {
        get(in->a);
        if (!in->fp && in->extra < 8) extend(in->extra, in->uns);
    } else {
        i64c(0);
    }
    if (in && in->b.kind != Operand::Kind::None) get(in->b);
    else i64c(0);
    op(kReturn);
}

// A SIMD vector instruction (design note 61) as wasm SIMD128 (Core Specification 2.0, 4.4.3 and 5.4.8). Every IR
// operation keeps its meaning (ir/ir.hpp, VecOp): where SIMD128 has no instruction for it (an 8-bit multiply, 64-bit
// minimum, maximum and unsigned compares, 64-bit integer and float conversions) the lanes are worked one at a time, as
// the x86-64 back end does for what SSE2 lacks. dup-allow: one dispatch per target over the same IR vector operations
bool FuncWriter::emitVec(const Inst& in) {
    using V = Inst::VecOp;
    const int w = in.extra;
    const int n = 16 / (w > 0 ? w : 1);
    const bool fl = in.fp;
    auto lane = [&](int k) { code_.push_back(static_cast<unsigned char>(k)); };
    // the shape's opcode among {i8x16, i16x8, i32x4, i64x2} (or f32x4, f64x2 when the lanes are floats)
    auto pick = [&](unsigned i8, unsigned i16, unsigned i32, unsigned i64, unsigned f32 = 0, unsigned f64 = 0) {
        if (fl) return w == 4 ? f32 : f64;
        return w == 1 ? i8 : w == 2 ? i16 : w == 4 ? i32 : i64;
    };
    // integer lane k of the vector on the stack as an i64 (zero-extended), for the lane-by-lane forms
    auto extractInt64 = [&](int k) {
        if (w == 8) { simd(kI64x2ExtractLane); lane(k); return; }
        if (w == 4) { simd(kI32x4ExtractLane); lane(k); op(kI64ExtendI32U); return; }
        simd(w == 2 ? kI16x8ExtractLaneU : kI8x16ExtractLaneU);
        lane(k);
        op(kI64ExtendI32U);
    };
    // a 64-bit lane compare: mask = a op b, signed or (with uns) unsigned, from SIMD128's signed 64-bit compares
    // (flipping the top bit of both makes an unsigned order a signed one)
    auto cmp64 = [&](unsigned signedOp, const Operand& a, const Operand& b) {
        auto side = [&](const Operand& o) {
            vget(o);
            if (in.uns) {
                i64c(INT64_MIN);
                simd(kI64x2Splat);
                simd(kV128Xor);
            }
        };
        side(a);
        side(b);
        simd(signedOp);
    };
    switch (in.vop) {
    case V::Load:
        address(in.a);
        simd(kV128Load);
        memarg(0);
        vset(in.dst);
        return true;
    case V::Store:
        address(in.a);
        vget(in.b);
        simd(kV128Store);
        memarg(0);
        return true;
    case V::Mov:
        vget(in.a);
        vset(in.dst);
        return true;
    case V::Zero:
        v128Zero();
        vset(in.dst);
        return true;
    case V::Splat:
        if (fl) fget(in.a, w);
        else {
            get(in.a);
            if (w < 8) op(kI32WrapI64);
        }
        simd(pick(kI8x16Splat, kI16x8Splat, kI32x4Splat, kI64x2Splat, kF32x4Splat, kF64x2Splat));
        vset(in.dst);
        return true;
    case V::Lanes:
    case V::Insert: {
        const unsigned rep = pick(kI8x16ReplaceLane, kI16x8ReplaceLane, kI32x4ReplaceLane, kI64x2ReplaceLane,
                                  kF32x4ReplaceLane, kF64x2ReplaceLane);
        auto put = [&](const Operand& x, int k) {
            if (fl) fget(x, w);
            else {
                get(x);
                if (w < 8) op(kI32WrapI64);
            }
            simd(rep);
            lane(k);
        };
        if (in.vop == V::Insert) {
            vget(in.a);
            put(in.b, in.lane);
        } else {
            v128Zero();
            for (int k = 0; k < n && static_cast<std::size_t>(k) < in.args.size(); ++k) put(in.args[static_cast<std::size_t>(k)], k);
        }
        vset(in.dst);
        return true;
    }
    case V::Extract:
        vget(in.a);
        if (fl) {
            simd(w == 4 ? kF32x4ExtractLane : kF64x2ExtractLane);
            lane(in.lane);
            fset(in.dst, w);
            return true;
        }
        if (w == 8) {
            simd(kI64x2ExtractLane);
            lane(in.lane);
        } else if (w == 4) {
            simd(kI32x4ExtractLane);
            lane(in.lane);
            op(in.uns ? kI64ExtendI32U : kI64ExtendI32S);
        } else {
            const unsigned ex16 = in.uns ? kI16x8ExtractLaneU : kI16x8ExtractLaneS;
            const unsigned ex8 = in.uns ? kI8x16ExtractLaneU : kI8x16ExtractLaneS;
            simd(w == 2 ? ex16 : ex8);
            lane(in.lane);
            op(in.uns ? kI64ExtendI32U : kI64ExtendI32S);
        }
        set(in.dst);
        return true;
    case V::Add: case V::Sub: case V::Div:
        vget(in.a);
        vget(in.b);
        if (in.vop == V::Add) simd(pick(kI8x16Add, kI16x8Add, kI32x4Add, kI64x2Add, kF32x4Add, kF64x2Add));
        else if (in.vop == V::Sub) simd(pick(kI8x16Sub, kI16x8Sub, kI32x4Sub, kI64x2Sub, kF32x4Sub, kF64x2Sub));
        else if (fl) simd(w == 4 ? kF32x4Div : kF64x2Div);
        else return refuse("an integer vector division");
        vset(in.dst);
        return true;
    case V::Mul:
        if (fl || w >= 2) {
            vget(in.a);
            vget(in.b);
            simd(pick(0, kI16x8Mul, kI32x4Mul, kI64x2Mul, kF32x4Mul, kF64x2Mul));
            vset(in.dst);
            return true;
        }
        // 8-bit lanes: one at a time (SIMD128 has no 8-bit multiply)
        vget(in.a);
        localSet(vtmp());
        for (int k = 0; k < 16; ++k) {
            localGet(vtmp());
            vget(in.a);
            simd(kI8x16ExtractLaneU);
            lane(k);
            vget(in.b);
            simd(kI8x16ExtractLaneU);
            lane(k);
            op(kI32Mul);
            simd(kI8x16ReplaceLane);
            lane(k);
            localSet(vtmp());
        }
        localGet(vtmp());
        vset(in.dst);
        return true;
    case V::Min: case V::Max: {
        const bool mn = in.vop == V::Min;
        if (fl) {
            // IR: Min is a < b ? a : b, Max a > b ? a : b (NaN: b); pmin(x, y) is y < x ? y : x and pmax(x, y)
            // x < y ? y : x, so both take the operands the other way round
            vget(in.b);
            vget(in.a);
            simd(w == 4 ? (mn ? kF32x4Pmin : kF32x4Pmax) : (mn ? kF64x2Pmin : kF64x2Pmax));
        } else if (w < 8) {
            vget(in.a);
            vget(in.b);
            const unsigned base = w == 1 ? kI8x16MinS : w == 2 ? kI16x8MinS : kI32x4MinS;  // min_s, min_u, max_s, max_u
            simd(base + (mn ? 0u : 2u) + (in.uns ? 1u : 0u));
        } else {
            // bitselect(a, b, a < b) for Min, bitselect(a, b, a > b) for Max
            vget(in.a);
            vget(in.b);
            cmp64(mn ? kI64x2LtS : kI64x2GtS, in.a, in.b);
            simd(kV128Bitselect);
        }
        vset(in.dst);
        return true;
    }
    case V::And: case V::Or: case V::Xor: case V::AndNot:
        vget(in.a);
        vget(in.b);
        simd(in.vop == V::And ? kV128And : in.vop == V::Or ? kV128Or : in.vop == V::Xor ? kV128Xor : kV128AndNot);
        vset(in.dst);
        return true;
    case V::Not:
        vget(in.a);
        simd(kV128Not);
        vset(in.dst);
        return true;
    case V::Neg: case V::Abs: case V::Sqrt:
        vget(in.a);
        if (in.vop == V::Abs && !fl && in.uns) {  // an unsigned lane is its own absolute value
            vset(in.dst);
            return true;
        }
        if (in.vop == V::Neg) simd(pick(kI8x16Neg, kI16x8Neg, kI32x4Neg, kI64x2Neg, kF32x4Neg, kF64x2Neg));
        else if (in.vop == V::Abs) simd(pick(kI8x16Abs, kI16x8Abs, kI32x4Abs, kI64x2Abs, kF32x4Abs, kF64x2Abs));
        else if (fl) simd(w == 4 ? kF32x4Sqrt : kF64x2Sqrt);
        else return refuse("an integer vector square root");
        vset(in.dst);
        return true;
    case V::Eq: case V::Ne: case V::Lt: case V::Le: case V::Gt: case V::Ge: {
        const int which = in.vop == V::Eq ? 0 : in.vop == V::Ne ? 1 : in.vop == V::Lt ? 2 : in.vop == V::Gt ? 3
                        : in.vop == V::Le ? 4 : 5;  // the order of the compare opcodes: eq ne lt gt le ge
        if (fl) {
            vget(in.a);
            vget(in.b);
            simd((w == 4 ? kF32x4Eq : kF64x2Eq) + static_cast<unsigned>(which));
        } else if (w < 8) {
            vget(in.a);
            vget(in.b);
            // eq, ne, then lt_s lt_u gt_s gt_u le_s le_u ge_s ge_u
            const unsigned base = w == 1 ? kI8x16Eq : w == 2 ? kI16x8Eq : kI32x4Eq;
            simd(which < 2 ? base + static_cast<unsigned>(which)
                           : base + 2u + 2u * static_cast<unsigned>(which - 2) + (in.uns ? 1u : 0u));
        } else if (which < 2) {
            vget(in.a);
            vget(in.b);
            simd(which == 0 ? kI64x2Eq : kI64x2Ne);
        } else {
            static const unsigned ops[4] = {kI64x2LtS, kI64x2GtS, kI64x2LeS, kI64x2GeS};
            cmp64(ops[which - 2], in.a, in.b);
        }
        vset(in.dst);
        return true;
    }
    case V::Shl: case V::Shr:
        vget(in.a);
        get(in.b);
        op(kI32WrapI64);
        if (in.vop == V::Shl) simd(pick(kI8x16Shl, kI16x8Shl, kI32x4Shl, kI64x2Shl));
        else if (in.uns) simd(pick(kI8x16ShrU, kI16x8ShrU, kI32x4ShrU, kI64x2ShrU));
        else simd(pick(kI8x16ShrS, kI16x8ShrS, kI32x4ShrS, kI64x2ShrS));
        vset(in.dst);
        return true;
    case V::Shuffle: {
        // lane i takes pick[i] (of a, then of b): as bytes, lane p's bytes are p * w .. p * w + w - 1 (16 and up: b)
        vget(in.a);
        if (in.b.kind == Operand::Kind::Reg) vget(in.b);
        else vget(in.a);
        simd(kI8x16Shuffle);
        for (int i = 0; i < n; ++i) {
            const int p = static_cast<std::size_t>(i) < in.pick.size() ? in.pick[static_cast<std::size_t>(i)] : i;
            for (int k = 0; k < w; ++k) code_.push_back(static_cast<unsigned char>((p * w + k) & 31));
        }
        vset(in.dst);
        return true;
    }
    case V::Sum:
        if (fl) {
            auto ex = [&](int k) {
                vget(in.a);
                simd(w == 4 ? kF32x4ExtractLane : kF64x2ExtractLane);
                lane(k);
            };
            if (w == 4) {  // (l0 + l1) + (l2 + l3), as every target adds them
                ex(0); ex(1); op(kF32Add);
                ex(2); ex(3); op(kF32Add);
                op(kF32Add);
            } else {
                ex(0); ex(1); op(kF64Add);
            }
            fset(in.dst, w);
            return true;
        }
        // the lanes added with wrapping, then cut to the lane's width and extended (signed, or unsigned with uns)
        for (int k = 0; k < n; ++k) {
            vget(in.a);
            extractInt64(k);
            if (k > 0) op(kI64Add);
        }
        extend(w, in.uns);
        set(in.dst);
        return true;
    case V::Any:
        vget(in.a);
        simd(kV128AnyTrue);
        op(kI64ExtendI32U);
        set(in.dst);
        return true;
    case V::All:
        vget(in.a);
        simd(w == 1 ? kI8x16AllTrue : w == 2 ? kI16x8AllTrue : w == 4 ? kI32x4AllTrue : kI64x2AllTrue);
        op(kI64ExtendI32U);
        set(in.dst);
        return true;
    case V::ToFloat:
        if (w == 4) {
            vget(in.a);
            simd(in.uns ? kF32x4ConvertI32x4U : kF32x4ConvertI32x4S);
        } else {  // 64-bit lanes, one at a time
            v128Zero();
            localSet(vtmp());
            for (int k = 0; k < 2; ++k) {
                localGet(vtmp());
                vget(in.a);
                simd(kI64x2ExtractLane);
                lane(k);
                op(in.uns ? kF64ConvertI64U : static_cast<unsigned char>(kF64ConvertI64S));
                simd(kF64x2ReplaceLane);
                lane(k);
                localSet(vtmp());
            }
            localGet(vtmp());
        }
        vset(in.dst);
        return true;
    case V::ToInt:
        if (w == 4) {
            vget(in.a);
            simd(kI32x4TruncSatF32x4S);  // truncated, saturating, NaN 0: the IR's rule
        } else {
            v128Zero();
            localSet(vtmp());
            for (int k = 0; k < 2; ++k) {
                localGet(vtmp());
                vget(in.a);
                simd(kF64x2ExtractLane);
                lane(k);
                op(kPrefixFC);
                u(kI64TruncSatF64S);
                simd(kI64x2ReplaceLane);
                lane(k);
                localSet(vtmp());
            }
            localGet(vtmp());
        }
        vset(in.dst);
        return true;
    }
    return refuse("an unknown vector operation");
}

// FNeg (Lower.cpp): a float's sign bit flipped by an xor with it
static bool isSignFlip(const Inst& in) {
    return in.b.kind == Operand::Kind::Imm &&
           ((in.extra == 4 && in.b.imm == 0x80000000LL) || (in.extra == 8 && in.b.imm == INT64_MIN));
}

bool FuncWriter::emitCvt(const Inst& in) {
    if (!in.fp) return refuse("an integer Cvt");
    const int src = in.extra;
    const int code = in.b.kind == Operand::Kind::Imm ? static_cast<int>(in.b.imm) : 8;
    if (src == 0) {
        get(in.a);
        op(code <= 4 ? kF32ConvertI64S : kF64ConvertI64S);
        fset(in.dst, code <= 4 ? 4 : 8);
        return true;
    } else if (code <= 0) {
        // truncated toward zero; outside the range (and NaN) the x86-64 answer, the most negative number (Intel SDM
        // vol. 2, CVTTSD2SI), so every target prints the same
        const int dstW = -code;
        const double lim = dstW <= 4 ? 2147483648.0 : 9223372036854775808.0;
        if (src == 4) {
            fget(in.a, 4);
            op(kF64PromoteF32);  // exact: every float is a double
        } else {
            fget(in.a, 8);
        }
        localSet(dtmp());
        localGet(dtmp());
        f64c(-lim);
        op(kF64Ge);
        localGet(dtmp());
        f64c(lim);
        op(kF64Lt);
        op(kI32And);
        op(kIf);
        op(kI64);
        localGet(dtmp());
        if (dstW <= 4) { op(kI32TruncF64S); op(kI64ExtendI32S); } else op(kI64TruncF64S);
        op(kElse);
        i64c(dstW <= 4 ? INT32_MIN : INT64_MIN);
        op(kEnd);
    } else {
        fget(in.a, src);
        if (src == 4 && code == 8) op(kF64PromoteF32);
        else if (src == 8 && code <= 4) op(kF32DemoteF64);
        fset(in.dst, code <= 4 ? 4 : 8);
        return true;
    }
    set(in.dst);
    return true;
}

bool FuncWriter::emitBit(const Inst& in) {
    const Inst::BitOp k = bitOp(in);
    switch (k) {
    case Inst::BitOp::Popcnt: get(in.a); op(kI64Popcnt); break;
    case Inst::BitOp::Clz: get(in.a); op(kI64Clz); break;
    case Inst::BitOp::Ctz: get(in.a); op(kI64Ctz); break;
    case Inst::BitOp::Bswap:
        get(in.a);
        localSet(t(0));
        for (int i = 0; i < 8; ++i) {
            // byte i goes to byte 7 - i
            localGet(t(0));
            const int shift = 8 * (7 - 2 * i);
            if (shift > 0) { i64c(shift); op(kI64Shl); } else if (shift < 0) { i64c(-shift); op(kI64ShrU); }
            i64c(static_cast<std::int64_t>(0xFFull << (8 * (7 - i))));
            op(kI64And);
            if (i > 0) op(kI64Or);
        }
        break;
    case Inst::BitOp::Rotl:
    case Inst::BitOp::Rotr:
        if (bitWidth(in) == 4) {
            get(in.a);
            op(kI32WrapI64);
            get(in.b);
            op(kI32WrapI64);
            op(k == Inst::BitOp::Rotl ? kI32Rotl : kI32Rotr);
            op(kI64ExtendI32U);
        } else {
            get(in.a);
            get(in.b);
            op(k == Inst::BitOp::Rotl ? kI64Rotl : kI64Rotr);
        }
        break;
    case Inst::BitOp::AddOv:
    case Inst::BitOp::SubOv: {
        const bool add = k == Inst::BitOp::AddOv;
        get(in.a);
        localSet(t(0));
        get(in.b);
        localSet(t(1));
        if (in.uns) {
            if (add) {  // a + b < a
                localGet(t(0)); localGet(t(1)); op(kI64Add); localGet(t(0)); op(kI64LtU);
            } else {  // a < b
                localGet(t(0)); localGet(t(1)); op(kI64LtU);
            }
        } else {
            localGet(t(0)); localGet(t(1)); op(add ? kI64Add : kI64Sub); localSet(t(2));
            if (add) {  // ((a ^ r) & (b ^ r)) < 0
                localGet(t(0)); localGet(t(2)); op(kI64Xor);
                localGet(t(1)); localGet(t(2)); op(kI64Xor);
            } else {    // ((a ^ b) & (a ^ r)) < 0
                localGet(t(0)); localGet(t(1)); op(kI64Xor);
                localGet(t(0)); localGet(t(2)); op(kI64Xor);
            }
            op(kI64And);
            i64c(0);
            op(kI64LtS);
        }
        op(kI64ExtendI32U);
        break;
    }
    case Inst::BitOp::MulOv:
        get(in.a);
        localSet(t(0));
        get(in.b);
        localSet(t(1));
        // 0 when either is 0; else (unsigned) (a * b) / a != b; (signed) a = -1: b is the most negative; b = -1: a is;
        // else (a * b) / b != a (foldBit in ir/ir.hpp, the same rules)
        localGet(t(0)); op(kI64Eqz); localGet(t(1)); op(kI64Eqz); op(kI32Or);
        op(kIf); op(kI64);
        i64c(0);
        op(kElse);
        if (in.uns) {
            localGet(t(0)); localGet(t(1)); op(kI64Mul); localGet(t(0)); op(kI64DivU); localGet(t(1)); op(kI64Ne);
            op(kI64ExtendI32U);
        } else {
            localGet(t(0)); i64c(-1); op(kI64Eq);
            op(kIf); op(kI64);
            localGet(t(1)); i64c(INT64_MIN); op(kI64Eq); op(kI64ExtendI32U);
            op(kElse);
            localGet(t(1)); i64c(-1); op(kI64Eq);
            op(kIf); op(kI64);
            localGet(t(0)); i64c(INT64_MIN); op(kI64Eq); op(kI64ExtendI32U);
            op(kElse);
            localGet(t(0)); localGet(t(1)); op(kI64Mul); localGet(t(1)); op(kI64DivS); localGet(t(0)); op(kI64Ne);
            op(kI64ExtendI32U);
            op(kEnd);
            op(kEnd);
        }
        op(kEnd);
        break;
    }
    set(in.dst);
    return true;
}

bool FuncWriter::emitCall(const Inst& in) {
    // the call's two results (the stack holds result 0 under result 1) to dst and b
    auto results = [&]() {
        if (in.b.kind == Operand::Kind::Reg) set(in.b.reg);
        else op(kDrop);
        set(in.dst);
    };
    const std::string& fn = in.func;
    // waiting without JSPI (unwindable, below): after a call that can wait, stop here when the module is unwinding
    // (save this function's values and the call's number, then return at once, the stack pointer left as it is)
    if (fn == "__okay_unwind_check") {
        op(kGlobalGet);
        u(kAsyncStateGlobal);
        op(kI32Const);
        sleb(code_, 1);
        op(kI32Eq);
        op(kIf);
        op(kBlockEmpty);
        i64c(in.a.imm);
        localSet(unwindCall());
        op(kBr);
        u(static_cast<std::uint64_t>(open_ - unwindLevel_));  // out of the unwind block, to the one saving of the values
        op(kEnd);
        return true;
    }
    // okay.mem's copies on wasm32 (okay/mem.okay CopyBytes and MoveBytes call it for longer copies): one memory.copy
    // (Core Specification 2.0, 4.4.7 Memory Instructions: it copies as if through a temporary buffer, so overlapping
    // ranges are moved correctly), not a loop; no import
    if (fn == "okay_wasm_memory_copy") {
        if (in.args.size() < 3) return refuse("okay_wasm_memory_copy takes three values");
        address(in.args[0]);
        address(in.args[1]);
        address(in.args[2]);
        op(kPrefixFC);
        uleb(code_, kMemoryCopy);
        code_.push_back(0x00);
        code_.push_back(0x00);
        i64c(0);
        i64c(0);
        results();
        return true;
    }
    if (fn == "__okay_rewinding") {  // dst = 1 while the module is rewinding
        op(kGlobalGet);
        u(kAsyncStateGlobal);
        op(kI32Const);
        sleb(code_, 2);
        op(kI32Eq);
        op(kI64ExtendI32U);
        set(in.dst);
        return true;
    }
    if (fn == "__okay_rewind_k") {  // dst = the number of the call to go on at (the frame the prologue took back)
        op(kI32Const);
        sleb(code_, kUnwindCur);
        op(kI32Load);
        u(2);
        u(0);
        op(kI64Load);
        u(3);
        u(unwindBytes_ - 8);
        set(in.dst);
        return true;
    }
    if (fn.empty()) {
        for (int i = 0; i < ms_.maxInts; ++i)
            get(static_cast<std::size_t>(i) < in.args.size() ? in.args[static_cast<std::size_t>(i)] : Operand::none());
        for (int i = 0; i < ms_.maxFps; ++i)
            get(static_cast<std::size_t>(i) < in.fpArgs.size() ? in.fpArgs[static_cast<std::size_t>(i)] : Operand::none());
        address(in.a);
        op(kCallIndirect);
        u(ms_.type(Sig::i64s(ms_.maxInts + ms_.maxFps, 2)));
        u(0);
        results();
        return true;
    }
    if (!in.memArgs.empty()) return refuse("a call with stack arguments (a C call) to " + fn);
    if (fn == "syscall") {
        for (std::size_t i = 0; i < 7; ++i) get(i < in.args.size() ? in.args[i] : Operand::none());
        op(kCall);
        u(blockingCall(in) ? ms_.syscallGuardIndex : ms_.syscallIndex);
        set(in.dst);
        if (in.b.kind == Operand::Kind::Reg) { i64c(0); set(in.b.reg); }
        return true;
    }
    std::string kind;
    int width = 0;
    if (isAtomic(fn, kind, width) && ms_.threads) {
        // The threads proposal's atomic instructions (0xFE), the i64 forms of each width; the alignment is the width's.
        auto pickW = [&](unsigned w1, unsigned w2, unsigned w4, unsigned w8) {
            return width == 1 ? w1 : width == 2 ? w2 : width == 4 ? w4 : w8;
        };
        const int align = width == 8 ? 3 : width == 4 ? 2 : width == 2 ? 1 : 0;
        const Operand p = in.args.size() > 0 ? in.args[0] : Operand::none();
        const Operand x = in.args.size() > 1 ? in.args[1] : Operand::none();
        const Operand y = in.args.size() > 2 ? in.args[2] : Operand::none();
        auto atomic = [&](unsigned code) {
            op(kPrefixFE);
            u(code);
            memarg(align);
        };
        address(p);
        if (kind == "load") {
            atomic(pickW(kI64AtomicLoad8U, kI64AtomicLoad16U, kI64AtomicLoad32U, kI64AtomicLoad));
        } else if (kind == "store") {
            get(x);
            atomic(pickW(kI64AtomicStore8, kI64AtomicStore16, kI64AtomicStore32, kI64AtomicStore));
            if (in.dst >= 0) { i64c(0); set(in.dst); }
            return true;
        } else if (kind == "xchg") {
            get(x);
            atomic(pickW(kI64AtomicRmw8XchgU, kI64AtomicRmw16XchgU, kI64AtomicRmw32XchgU, kI64AtomicRmwXchg));
        } else if (kind == "xadd") {
            get(x);
            atomic(pickW(kI64AtomicRmw8AddU, kI64AtomicRmw16AddU, kI64AtomicRmw32AddU, kI64AtomicRmwAdd));
        } else {  // cas: the old value; y stored when it was x (at the width)
            get(x);
            get(y);
            atomic(pickW(kI64AtomicRmw8CmpxchgU, kI64AtomicRmw16CmpxchgU, kI64AtomicRmw32CmpxchgU, kI64AtomicRmwCmpxchg));
        }
        set(in.dst);
        return true;
    }
    if (isAtomic(fn, kind, width)) {
        // One thread: an atomic operation is the plain one.
        static const unsigned char loadOp[9] = {0, kI64Load8U, kI64Load16U, 0, kI64Load32U, 0, 0, 0, kI64Load};
        static const unsigned char storeOp[9] = {0, kI64Store8, kI64Store16, 0, kI64Store32, 0, 0, 0, kI64Store};
        const int align = width == 8 ? 3 : width == 4 ? 2 : width == 2 ? 1 : 0;
        const Operand p = in.args.size() > 0 ? in.args[0] : Operand::none();
        const Operand x = in.args.size() > 1 ? in.args[1] : Operand::none();
        const Operand y = in.args.size() > 2 ? in.args[2] : Operand::none();
        if (kind == "store") {
            address(p); get(x); op(storeOp[width]); memarg(align);
            if (in.dst >= 0) { i64c(0); set(in.dst); }
            return true;
        }
        address(p); op(loadOp[width]); memarg(align); localSet(t(0));  // the old value
        if (kind == "xchg") {
            address(p); get(x); op(storeOp[width]); memarg(align);
        } else if (kind == "xadd") {
            address(p); localGet(t(0)); get(x); op(kI64Add); op(storeOp[width]); memarg(align);
        } else if (kind == "cas") {
            // store y when the old value is x (compared at the width)
            localGet(t(0)); get(x); extend(width, true); op(kI64Eq);
            op(kIf); op(kBlockEmpty);
            address(p); get(y); op(storeOp[width]); memarg(align);
            op(kEnd);
        }
        localGet(t(0));
        set(in.dst);
        return true;
    }
    if (fn == "__okay_atomic_fence" && ms_.threads) {
        op(kPrefixFE);
        u(kAtomicFence);
        op(0x00);
        if (in.dst >= 0) { i64c(0); set(in.dst); }
        return true;
    }
    if (fn == "__okay_thread_start" && ms_.threads) {
        // (flags, stack top, the tid word, entry, argument): the loader runs entry(argument) on a new worker
        for (std::size_t i = 0; i < 5; ++i) get(i < in.args.size() ? in.args[i] : Operand::none());
        op(kCall);
        u(ms_.threadStartIndex);
        set(in.dst);
        return true;
    }
    if (fn == "__okay_thread_start") {  // a module built without threads (WasmOptions::threads): clone(2)'s EAGAIN
        i64c(-11);
        set(in.dst);
        return true;
    }
    if (fn == "__okay_atomic_fence" || fn == "__okay_spin_hint") {
        if (in.dst >= 0) { i64c(0); set(in.dst); }
        return true;
    }
    if (fn == "__okay_tp_get") {
        op(kGlobalGet);
        u(kTpGlobal);
        set(in.dst);
        return true;
    }
    if (fn == "__okay_tp_set") {
        get(in.args.empty() ? Operand::none() : in.args[0]);
        op(kGlobalSet);
        u(kTpGlobal);
        if (in.dst >= 0) { i64c(0); set(in.dst); }
        return true;
    }
    if (fn == "__okay_cpuid" || fn == "__okay_xgetbv") {
        // no x86 feature bits on wasm32: every feature test says "not there"
        if (in.dst >= 0) { i64c(0); set(in.dst); }
        if (in.b.kind == Operand::Kind::Reg) { i64c(0); set(in.b.reg); }
        return true;
    }
    auto it = ms_.funcIndex.find(fn);
    if (it == ms_.funcIndex.end()) return refuse("calls " + fn + ", which this module does not have");
    // the callee's own counts: a missing argument is 0, an extra one is not passed
    const std::pair<int, int> counts = ms_.paramCounts[fn];
    for (int i = 0; i < counts.first; ++i)
        get(static_cast<std::size_t>(i) < in.args.size() ? in.args[static_cast<std::size_t>(i)] : Operand::none());
    for (int i = 0; i < counts.second; ++i)
        get(static_cast<std::size_t>(i) < in.fpArgs.size() ? in.fpArgs[static_cast<std::size_t>(i)] : Operand::none());
    op(kCall);
    u(it->second);
    results();
    return true;
}

void FuncWriter::compareI32(const Inst& in) {
    if (in.fp) {
        // IEEE 754 compares: with a NaN only != holds (the same as the x86-64 UCOMIS sequences)
        const bool s = in.extra == 4;
        fget(in.a, in.extra);
        fget(in.b, in.extra);
        switch (in.op) {
        case Op::Ceq: op(s ? kF32Eq : kF64Eq); break;
        case Op::Cne: op(s ? kF32Ne : kF64Ne); break;
        case Op::Clt: op(s ? kF32Lt : kF64Lt); break;
        case Op::Cle: op(s ? kF32Le : kF64Le); break;
        case Op::Cgt: op(s ? kF32Gt : kF64Gt); break;
        default: op(s ? kF32Ge : kF64Ge); break;
        }
        return;
    }
    get(in.a);
    get(in.b);
    switch (in.op) {
    case Op::Ceq: op(kI64Eq); break;
    case Op::Cne: op(kI64Ne); break;
    case Op::Clt: op(in.uns ? kI64LtU : kI64LtS); break;
    case Op::Cle: op(in.uns ? kI64LeU : kI64LeS); break;
    case Op::Cgt: op(in.uns ? kI64GtU : kI64GtS); break;
    default: op(in.uns ? kI64GeU : kI64GeS); break;
    }
}

void FuncWriter::condition(const Inst& term) {
    if (fused_ && term.a.kind == Operand::Kind::Reg && term.a.reg == fused_->dst) {
        compareI32(*fused_);
        fused_ = nullptr;
        return;
    }
    get(term.a);
    i64c(0);
    op(kI64Ne);
}

bool FuncWriter::emitInst(const Inst& in) {
    if (in.op == Op::Vec) return emitVec(in);
    if (in.op == Op::Cvt) return emitCvt(in);
    if (in.fp && in.op == Op::Sqrt) {
        fget(in.a, in.extra);
        op(in.extra == 4 ? kF32Sqrt : kF64Sqrt);
        fset(in.dst, in.extra);
        return true;
    }
    if (in.fp && (in.op == Op::Add || in.op == Op::Sub || in.op == Op::Mul || in.op == Op::Div)) {
        const bool s = in.extra == 4;
        fget(in.a, in.extra);
        fget(in.b, in.extra);
        switch (in.op) {
        case Op::Add: op(s ? kF32Add : kF64Add); break;
        case Op::Sub: op(s ? kF32Sub : kF64Sub); break;
        case Op::Mul: op(s ? kF32Mul : kF64Mul); break;
        default: op(s ? kF32Div : kF64Div); break;
        }
        fset(in.dst, in.extra);
        return true;
    }
    if (in.fp && (in.op == Op::Ceq || in.op == Op::Cne || in.op == Op::Clt || in.op == Op::Cle || in.op == Op::Cgt ||
                  in.op == Op::Cge)) {
        compareI32(in);
        op(kI64ExtendI32U);
        set(in.dst);
        return true;
    }
    if (in.fp && in.op == Op::Xor && isSignFlip(in)) {
        fget(in.a, in.extra);
        op(in.extra == 4 ? kF32Neg : kF64Neg);
        fset(in.dst, in.extra);
        return true;
    }
    if (in.op == Op::Mov && in.dst >= 0 && in.a.kind == Operand::Kind::Reg && in.extra != 1 && in.extra != 2 &&
        in.extra != 4 && clsOf(in.dst) == clsOf(in.a.reg)) {
        localGet(loc(in.a.reg));  // a copy within one class
        localSet(loc(in.dst));
        return true;
    }
    if (in.op == Op::Load && in.dst >= 0 && ((clsOf(in.dst) == kF64Cls && in.extra == 8) ||
                                              (clsOf(in.dst) == kF32Cls && in.extra == 4))) {
        address(in.a);
        op(in.extra == 8 ? kF64Load : kF32Load);
        memarg(in.extra == 8 ? 3 : 2);
        localSet(loc(in.dst));
        return true;
    }
    if (in.op == Op::Store && in.b.kind == Operand::Kind::Reg && in.b.reg >= 0 &&
        ((clsOf(in.b.reg) == kF64Cls && (in.extra == 8 || in.extra == 0)) || (clsOf(in.b.reg) == kF32Cls && in.extra == 4))) {
        address(in.a);
        localGet(loc(in.b.reg));
        op(clsOf(in.b.reg) == kF64Cls ? kF64Store : kF32Store);
        memarg(clsOf(in.b.reg) == kF64Cls ? 3 : 2);
        return true;
    }
    if (in.fp && in.op != Op::Xor && in.op != Op::Mov && in.op != Op::Call && in.op != Op::Load &&
        in.op != Op::Store && in.op != Op::Ret)
        return refuse(std::string("the float operation ") + "#" + std::to_string(static_cast<int>(in.op)));
    switch (in.op) {
    case Op::Mov:
        get(in.a);
        if (in.extra == 1 || in.extra == 2 || in.extra == 4) extend(in.extra, in.uns);
        set(in.dst);
        return true;
    case Op::Add: case Op::Sub: case Op::Mul: case Op::And: case Op::Or: case Op::Xor:
    case Op::Shl: case Op::Shr: case Op::Div: case Op::Mod: {
        get(in.a);
        get(in.b);
        switch (in.op) {
        case Op::Add: op(kI64Add); break;
        case Op::Sub: op(kI64Sub); break;
        case Op::Mul: op(kI64Mul); break;
        case Op::And: op(kI64And); break;
        case Op::Or: op(kI64Or); break;
        case Op::Xor: op(kI64Xor); break;
        case Op::Shl: op(kI64Shl); break;  // the count is taken mod 64, as x86-64 and AArch64 take it
        case Op::Shr: op(in.arith ? kI64ShrS : kI64ShrU); break;
        case Op::Div: op(in.uns ? kI64DivU : kI64DivS); break;
        default: op(in.uns ? kI64RemU : kI64RemS); break;
        }
        if (in.low32) extend(4, true);
        set(in.dst);
        return true;
    }
    case Op::Neg:
        i64c(0);
        get(in.a);
        op(kI64Sub);
        set(in.dst);
        return true;
    case Op::Not:
        get(in.a);
        i64c(-1);
        op(kI64Xor);
        set(in.dst);
        return true;
    case Op::Ceq: case Op::Cne: case Op::Clt: case Op::Cle: case Op::Cgt: case Op::Cge: {
        compareI32(in);
        op(kI64ExtendI32U);
        set(in.dst);
        return true;
    }
    case Op::Select:
        get(in.b);
        get(in.args.empty() ? Operand::none() : in.args[0]);
        get(in.a);
        i64c(0);
        op(kI64Ne);
        op(kSelect);
        set(in.dst);
        return true;
    case Op::Bit:
        return emitBit(in);
    case Op::Call:
        return emitCall(in);
    case Op::Local:
        localGet(fb());
        i64c(localAt_[&in]);
        op(kI64Add);
        set(in.dst);
        return true;
    case Op::LeaFrame:
        // the frame's base: what okay.core's FramePointer gives (no trace table here, so nothing walks it)
        localGet(fb());
        i64c(in.a.kind == Operand::Kind::Imm ? in.a.imm : 0);
        op(kI64Add);
        set(in.dst);
        return true;
    case Op::Lea:
        return refuse("the address of a value (Lea)");
    case Op::LeaSym: {
        auto d = ms_.dataAddr.find(in.func);
        if (d != ms_.dataAddr.end()) {
            i64c(static_cast<std::int64_t>(d->second));
        } else {
            auto t = ms_.tableIndex.find(in.func);
            if (t == ms_.tableIndex.end()) return refuse("the address of " + in.func + ", which this module does not have");
            i64c(t->second);
        }
        set(in.dst);
        return true;
    }
    case Op::Load:
    case Op::GLoad: {
        if (in.op == Op::Load) {
            address(in.a);
        } else {
            auto d = ms_.dataAddr.find(in.func);
            if (d == ms_.dataAddr.end()) return refuse("reads " + in.func + ", which this module does not have");
            i32c(static_cast<std::int32_t>(d->second));
        }
        switch (in.extra) {
        case 1: op(in.uns ? kI64Load8U : kI64Load8S); memarg(0); break;
        case 2: op(in.uns ? kI64Load16U : kI64Load16S); memarg(1); break;
        case 4: op(in.uns || in.fp ? kI64Load32U : kI64Load32S); memarg(2); break;
        default: op(kI64Load); memarg(3); break;
        }
        set(in.dst);
        return true;
    }
    case Op::Store:
    case Op::GStore: {
        const int width = in.extra == 0 ? 8 : in.extra;
        if (in.op == Op::Store) {
            address(in.a);
            get(in.b);
        } else {
            auto d = ms_.dataAddr.find(in.func);
            if (d == ms_.dataAddr.end()) return refuse("writes " + in.func + ", which this module does not have");
            i32c(static_cast<std::int32_t>(d->second));
            get(in.a);
        }
        switch (width) {
        case 1: op(kI64Store8); memarg(0); break;
        case 2: op(kI64Store16); memarg(1); break;
        case 4: op(kI64Store32); memarg(2); break;
        default: op(kI64Store); memarg(3); break;
        }
        return true;
    }
    default:
        return refuse("the IR operation #" + std::to_string(static_cast<int>(in.op)));
    }
}

// The blocks' order, successors, dominator tree, loop headers and merge nodes (Ramsey's terms).
bool FuncWriter::analyze() {
    const int nb = static_cast<int>(f_.blocks.size());
    for (int i = 0; i < nb; ++i) blockId_[f_.blocks[static_cast<std::size_t>(i)].name] = i;
    succ_.assign(static_cast<std::size_t>(nb), {});
    std::vector<char> isSwitch(static_cast<std::size_t>(nb), 0);
    for (int i = 0; i < nb; ++i) {
        const Block& b = f_.blocks[static_cast<std::size_t>(i)];
        const Inst* term = nullptr;
        for (const Inst& in : b.code)
            if (terminatesBlock(in.op)) {
                term = &in;
                break;
            }
        auto add = [&](const std::string& l) {
            auto it = blockId_.find(l);
            if (it == blockId_.end()) return false;
            succ_[static_cast<std::size_t>(i)].push_back(it->second);
            return true;
        };
        if (!term) {
            if (i + 1 < nb) succ_[static_cast<std::size_t>(i)].push_back(i + 1);  // falls into the next block
            continue;
        }
        bool ok = true;
        if (term->op == Op::Br && term->label == term->label2) ok = add(term->label);
        else forEachSuccessor(*term, [&](const std::string& l) { ok = add(l) && ok; });
        if (!ok) return refuse("a branch to a block that does not exist");
        if (term->op == Op::Switch) isSwitch[static_cast<std::size_t>(i)] = 1;
    }
    // reverse postorder from the entry (an explicit stack: long functions must not run out of C++ stack)
    std::vector<char> seen(static_cast<std::size_t>(nb), 0);
    std::vector<int> post;
    std::vector<std::pair<int, std::size_t>> stack;
    if (nb > 0) {
        stack.push_back({0, 0});
        seen[0] = 1;
    }
    while (!stack.empty()) {
        auto& top = stack.back();
        const auto& ss = succ_[static_cast<std::size_t>(top.first)];
        if (top.second < ss.size()) {
            const int nx = ss[top.second++];
            if (!seen[static_cast<std::size_t>(nx)]) {
                seen[static_cast<std::size_t>(nx)] = 1;
                stack.push_back({nx, 0});
            }
        } else {
            post.push_back(top.first);
            stack.pop_back();
        }
    }
    order_.assign(post.rbegin(), post.rend());
    rpo_.assign(static_cast<std::size_t>(nb), -1);
    for (std::size_t k = 0; k < order_.size(); ++k) rpo_[static_cast<std::size_t>(order_[k])] = static_cast<int>(k);
    // predecessors among reachable blocks
    std::vector<std::vector<int>> pred(static_cast<std::size_t>(nb));
    for (int x : order_)
        for (int y : succ_[static_cast<std::size_t>(x)]) pred[static_cast<std::size_t>(y)].push_back(x);
    // immediate dominators (Cooper, Harvey and Kennedy)
    idom_.assign(static_cast<std::size_t>(nb), -1);
    if (!order_.empty()) idom_[static_cast<std::size_t>(order_[0])] = order_[0];
    auto intersect = [&](int a, int b) {
        while (a != b) {
            while (rpo_[static_cast<std::size_t>(a)] > rpo_[static_cast<std::size_t>(b)]) a = idom_[static_cast<std::size_t>(a)];
            while (rpo_[static_cast<std::size_t>(b)] > rpo_[static_cast<std::size_t>(a)]) b = idom_[static_cast<std::size_t>(b)];
        }
        return a;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t k = 1; k < order_.size(); ++k) {
            const int x = order_[k];
            int nd = -1;
            for (int p : pred[static_cast<std::size_t>(x)]) {
                if (idom_[static_cast<std::size_t>(p)] < 0) continue;
                nd = nd < 0 ? p : intersect(p, nd);
            }
            if (nd >= 0 && idom_[static_cast<std::size_t>(x)] != nd) {
                idom_[static_cast<std::size_t>(x)] = nd;
                changed = true;
            }
        }
    }
    auto dominates = [&](int a, int b) {  // a dominates b
        while (true) {
            if (a == b) return true;
            const int up = idom_[static_cast<std::size_t>(b)];
            if (up == b || up < 0) return false;
            b = up;
        }
    };
    merge_.assign(static_cast<std::size_t>(nb), 0);
    loopHead_.assign(static_cast<std::size_t>(nb), 0);
    std::vector<int> forwardIn(static_cast<std::size_t>(nb), 0);
    for (int x : order_)
        for (int y : succ_[static_cast<std::size_t>(x)]) {
            if (rpo_[static_cast<std::size_t>(y)] <= rpo_[static_cast<std::size_t>(x)]) {
                if (!dominates(y, x)) dispatch_ = true;  // not reducible: the dispatch loop runs this function
                loopHead_[static_cast<std::size_t>(y)] = 1;
            } else {
                ++forwardIn[static_cast<std::size_t>(y)];
                // a switch's targets are all reached by a br out of a block (br_table cannot fall into code)
                if (isSwitch[static_cast<std::size_t>(x)]) merge_[static_cast<std::size_t>(y)] = 1;
            }
        }
    for (int x : order_)
        if (forwardIn[static_cast<std::size_t>(x)] >= 2) merge_[static_cast<std::size_t>(x)] = 1;
    domKids_.assign(static_cast<std::size_t>(nb), {});
    for (std::size_t k = 1; k < order_.size(); ++k) {
        const int x = order_[k];
        domKids_[static_cast<std::size_t>(idom_[static_cast<std::size_t>(x)])].push_back(x);
    }
    return true;
}

// x's instructions up to its block end (returned in `term`, nullptr when it falls into the next block).
bool FuncWriter::emitBlockBody(int x, const Inst*& term) {
    term = nullptr;
    fused_ = nullptr;
    const std::vector<Inst>& code = f_.blocks[static_cast<std::size_t>(x)].code;
    for (std::size_t i = 0; i < code.size(); ++i) {
        const Inst& in = code[i];
        if (terminatesBlock(in.op)) {
            term = &in;
            return true;
        }
        if (ms_.wantLines && in.pos.line > 0 &&
            (rows_.empty() || rows_.back().file != in.pos.file || rows_.back().line != in.pos.line ||
             rows_.back().col != in.pos.col))
            rows_.push_back({code_.size(), in.pos.file, in.pos.line, in.pos.col});
        // the compare the branch after it is the only reader of: the branch tests it directly
        if (isCompare(in) && i + 1 < code.size() && code[i + 1].op == Op::Br && code[i + 1].a.kind == Operand::Kind::Reg &&
            code[i + 1].a.reg == in.dst && in.dst >= 0 && reads_[in.dst] == 1) {
            fused_ = &in;
            continue;
        }
        if (!emitInst(in)) return false;
    }
    return true;
}

bool FuncWriter::doTree(int x) {
    std::vector<int> ys;
    for (int k : domKids_[static_cast<std::size_t>(x)])
        if (merge_[static_cast<std::size_t>(k)]) ys.push_back(k);
    std::sort(ys.begin(), ys.end(), [&](int a, int b) { return rpo_[static_cast<std::size_t>(a)] > rpo_[static_cast<std::size_t>(b)]; });
    if (loopHead_[static_cast<std::size_t>(x)]) {
        op(kLoop);
        op(kBlockEmpty);
        ctx_.push_back(Ctx{Ctx::Loop, x});
        if (!nodeWithin(x, ys)) return false;
        ctx_.pop_back();
        op(kEnd);
        return true;
    }
    return nodeWithin(x, ys);
}

bool FuncWriter::nodeWithin(int x, std::vector<int> ys) {
    if (!ys.empty()) {
        const int y = ys.front();
        ys.erase(ys.begin());
        op(kBlock);
        op(kBlockEmpty);
        ctx_.push_back(Ctx{Ctx::Block, y});
        if (!nodeWithin(x, ys)) return false;
        ctx_.pop_back();
        op(kEnd);
        return doTree(y);
    }
    const Inst* term = nullptr;
    if (!emitBlockBody(x, term)) return false;
    const std::vector<int>& ss = succ_[static_cast<std::size_t>(x)];
    if (!term) {
        if (ss.empty()) {
            op(kUnreachable);  // the last block ends without a return: nothing can run on
            return true;
        }
        return doBranch(x, ss[0]);
    }
    switch (term->op) {
    case Op::Ret:
        emitReturn(term);
        return true;
    case Op::Jmp:
        return doBranch(x, ss[0]);
    case Op::Br:
        if (ss.size() == 1) return doBranch(x, ss[0]);
        condition(*term);
        op(kIf);
        op(kBlockEmpty);
        ctx_.push_back(Ctx{Ctx::If, -1});
        if (!doBranch(x, ss[0])) return false;
        op(kElse);
        if (!doBranch(x, ss[1])) return false;
        ctx_.pop_back();
        op(kEnd);
        return true;
    case Op::Switch: {
        // the index (unsigned) when it is below the label count, else the count: the default's slot of br_table
        const std::int64_t n = static_cast<std::int64_t>(term->labels.size());
        get(term->a);
        i64c(n);
        get(term->a);
        i64c(n);
        op(kI64LtU);
        op(kSelect);
        op(kI32WrapI64);
        auto depth = [&](int to) {
            const bool back = rpo_[static_cast<std::size_t>(to)] <= rpo_[static_cast<std::size_t>(x)];
            return depthOf(back ? Ctx::Loop : Ctx::Block, to);
        };
        std::vector<std::uint32_t> ds;
        for (std::size_t i = 1; i < ss.size(); ++i) ds.push_back(depth(ss[i]));  // ss[0] is the default (label)
        const std::uint32_t def = depth(ss[0]);
        for (std::uint32_t d : ds)
            if (d == 0xFFFFFFFFu) return refuse("a switch target outside its blocks (structuring)");
        if (def == 0xFFFFFFFFu) return refuse("a switch default outside its blocks (structuring)");
        op(kBrTable);
        u(ds.size());
        for (std::uint32_t d : ds) u(d);
        u(def);
        return true;
    }
    default:
        return refuse("an unknown block end");
    }
}

bool FuncWriter::doBranch(int from, int to) {
    if (rpo_[static_cast<std::size_t>(to)] <= rpo_[static_cast<std::size_t>(from)]) {
        const std::uint32_t d = depthOf(Ctx::Loop, to);
        if (d == 0xFFFFFFFFu) return refuse("a loop branch outside its loop (structuring)");
        op(kBr);
        u(d);
        return true;
    }
    if (merge_[static_cast<std::size_t>(to)]) {
        const std::uint32_t d = depthOf(Ctx::Block, to);
        if (d == 0xFFFFFFFFu) return refuse("a forward branch outside its block (structuring)");
        op(kBr);
        u(d);
        return true;
    }
    return doTree(to);
}

// A graph that is not reducible: loop { block_{n-1} { ... block_0 { br_table pc } code_0 } code_1 ... } where each
// block's code sets pc to the next block's number and goes back to the loop.
bool FuncWriter::emitDispatch() {
    const int n = static_cast<int>(order_.size());
    op(kLoop);
    op(kBlockEmpty);
    for (int k = 0; k < n; ++k) {
        op(kBlock);
        op(kBlockEmpty);
    }
    localGet(pc());
    op(kBrTable);
    u(static_cast<std::uint64_t>(n));
    for (int k = 0; k < n; ++k) u(static_cast<std::uint64_t>(k));
    u(static_cast<std::uint64_t>(n - 1));
    for (int k = 0; k < n; ++k) {
        op(kEnd);
        const int x = order_[static_cast<std::size_t>(k)];
        const std::uint32_t toLoop = static_cast<std::uint32_t>(n - 1 - k);
        auto go = [&](int to, std::uint32_t extra) {
            i32c(rpo_[static_cast<std::size_t>(to)]);
            localSet(pc());
            op(kBr);
            u(toLoop + extra);
        };
        const Inst* term = nullptr;
        if (!emitBlockBody(x, term)) return false;
        const std::vector<int>& ss = succ_[static_cast<std::size_t>(x)];
        if (!term) {
            if (ss.empty()) op(kUnreachable);
            else go(ss[0], 0);
            continue;
        }
        if (term->op == Op::Ret) {
            emitReturn(term);
        } else if (term->op == Op::Jmp || ss.size() == 1) {
            go(ss[0], 0);
        } else if (term->op == Op::Br) {
            condition(*term);
            op(kIf);
            op(kBlockEmpty);
            go(ss[0], 1);
            op(kElse);
            go(ss[1], 1);
            op(kEnd);
        } else {  // Switch: the default, then each index that matches
            get(term->a);
            localSet(t(0));
            i32c(rpo_[static_cast<std::size_t>(ss[0])]);
            localSet(pc());
            for (std::size_t i = 1; i < ss.size(); ++i) {
                localGet(t(0));
                i64c(static_cast<std::int64_t>(i - 1));
                op(kI64Eq);
                op(kIf);
                op(kBlockEmpty);
                i32c(rpo_[static_cast<std::size_t>(ss[i])]);
                localSet(pc());
                op(kEnd);
            }
            op(kBr);
            u(toLoop);
        }
    }
    op(kEnd);  // the loop
    return true;
}

// Each value's class: a value whose every operation reads or writes it as a double (or every one as a float) is an f64
// (f32) local; one an integer operation touches, or both widths, is i64. Copies, loads, stores, calls and returns move
// any class (converting where the two sides differ), so they do not decide it.
void FuncWriter::classify() {
    std::vector<unsigned char> f8(static_cast<std::size_t>(nregs_), 0), f4(f8), in64(f8);
    auto reg = [&](const Operand& o) { return o.kind == Operand::Kind::Reg && o.reg >= 0 && o.reg < nregs_ ? o.reg : -1; };
    auto F = [&](const Operand& o, int w) {
        const int r = reg(o);
        if (r >= 0) (w == 4 ? f4 : f8)[static_cast<std::size_t>(r)] = 1;
    };
    auto FD = [&](int d, int w) {
        if (d >= 0 && d < nregs_) (w == 4 ? f4 : f8)[static_cast<std::size_t>(d)] = 1;
    };
    auto I = [&](const Operand& o) {
        const int r = reg(o);
        if (r >= 0) in64[static_cast<std::size_t>(r)] = 1;
    };
    auto ID = [&](int d) {
        if (d >= 0 && d < nregs_) in64[static_cast<std::size_t>(d)] = 1;
    };
    const std::vector<char> vecs = vectorRegs(f_);
    for (const Block& b : f_.blocks)
        for (const Inst& in : b.code) {
            const bool cmp = in.op == Op::Ceq || in.op == Op::Cne || in.op == Op::Clt || in.op == Op::Cle ||
                             in.op == Op::Cgt || in.op == Op::Cge;
            if (in.op == Op::Vec) {
                // the vectors are v128 (below); the scalars a vector operation reads or makes: a float lane value is a
                // float of the lane's width, an integer one, an address or a shift count an integer
                using V = Inst::VecOp;
                const bool lane = in.vop == V::Splat || in.vop == V::Insert || in.vop == V::Lanes;
                if (in.vop == V::Load || in.vop == V::Store) I(in.a);
                if (in.vop == V::Shl || in.vop == V::Shr) I(in.b);
                if (lane && in.fp) {
                    if (in.vop == V::Splat) F(in.a, in.extra);
                    if (in.vop == V::Insert) F(in.b, in.extra);
                    for (const Operand& o : in.args) F(o, in.extra);
                } else if (lane) {
                    if (in.vop == V::Splat) I(in.a);
                    if (in.vop == V::Insert) I(in.b);
                    for (const Operand& o : in.args) I(o);
                }
                if (in.vop == V::Extract || in.vop == V::Sum) {
                    if (in.fp) FD(in.dst, in.extra);
                    else ID(in.dst);
                }
                if (in.vop == V::Any || in.vop == V::All) ID(in.dst);
                continue;
            }
            if (in.fp && in.op == Op::Cvt) {
                if (in.extra == 0) I(in.a);
                else F(in.a, in.extra);
                const int code = in.b.kind == Operand::Kind::Imm ? static_cast<int>(in.b.imm) : 8;
                if (code > 0) FD(in.dst, code);
                else ID(in.dst);
            } else if (in.fp && (in.op == Op::Add || in.op == Op::Sub || in.op == Op::Mul || in.op == Op::Div)) {
                F(in.a, in.extra);
                F(in.b, in.extra);
                FD(in.dst, in.extra);
            } else if (in.fp && in.op == Op::Sqrt) {
                F(in.a, in.extra);
                FD(in.dst, in.extra);
            } else if (in.fp && cmp) {
                F(in.a, in.extra);
                F(in.b, in.extra);
                ID(in.dst);
            } else if (in.fp && in.op == Op::Xor && isSignFlip(in)) {
                F(in.a, in.extra);
                FD(in.dst, in.extra);
            } else if (in.op == Op::Mov) {
                if (in.extra == 1 || in.extra == 2 || in.extra == 4) {
                    I(in.a);
                    ID(in.dst);
                }
            } else if (in.op == Op::Load || in.op == Op::Store) {
                I(in.a);
            } else if (in.op == Op::Call) {
                if (in.func.empty()) I(in.a);
            } else if (in.op == Op::Ret) {
                if (!in.fp && in.extra < 8) I(in.a);
            } else if (in.op == Op::Select || in.op == Op::Br || in.op == Op::Switch) {
                I(in.a);
            } else if (in.op == Op::GLoad || in.op == Op::GStore || in.op == Op::Jmp) {
            } else {
                I(in.a);
                I(in.b);
                for (const Operand& o : in.args) I(o);
                ID(in.dst);
            }
        }
    cls_.assign(static_cast<std::size_t>(nregs_), kInt);
    for (int v = f_.params; v < nregs_; ++v) {
        const std::size_t k = static_cast<std::size_t>(v);
        if (in64[k]) continue;
        if (f8[k] && !f4[k]) cls_[k] = kF64Cls;
        else if (f4[k] && !f8[k]) cls_[k] = kF32Cls;
    }
    for (int v = f_.params; v < nregs_; ++v)
        if (static_cast<std::size_t>(v) < vecs.size() && vecs[static_cast<std::size_t>(v)]) cls_[static_cast<std::size_t>(v)] = kV128Cls;
}

// Values whose live intervals (the register allocator's, ir/ir.hpp assignRegs: the hull of every point where each is
// live, from dataflow liveness) do not overlap never hold a value at the same time, so they share one wasm local
// (interval colouring, as in Poletto and Sarkar's linear scan with no register limit). Fewer locals make each frame of
// the browser's compiled code smaller, so deep recursion fits its stack.
void FuncWriter::shareLocals() {
    const RegHomes h = assignRegs(f_, FloatPool());
    const std::uint32_t base = static_cast<std::uint32_t>(f_.params + nfp_);
    std::vector<int> vs;
    for (int v = f_.params; v < nregs_; ++v) {
        const bool used = static_cast<std::size_t>(v) < h.liveBegin.size() && h.liveBegin[static_cast<std::size_t>(v)] >= 0;
        if (used) vs.push_back(v);
        else cls_[static_cast<std::size_t>(v)] = kInt;  // only written: the i64 local every such value shares
    }
    std::sort(vs.begin(), vs.end(), [&](int a, int b) {
        return h.liveBegin[static_cast<std::size_t>(a)] < h.liveBegin[static_cast<std::size_t>(b)];
    });
    // one interval colouring per class; colour 0 of the i64 class takes the values nothing reads
    std::vector<std::uint32_t> colour(static_cast<std::size_t>(nregs_), 0);
    std::uint32_t next[4] = {1, 0, 0, 0};
    std::vector<std::pair<int, std::uint32_t>> active[4];  // (end, colour)
    std::vector<std::uint32_t> freeLocals[4];
    for (int v : vs) {
        const int c = cls_[static_cast<std::size_t>(v)];
        const int b = h.liveBegin[static_cast<std::size_t>(v)];
        for (std::size_t i = 0; i < active[c].size();) {
            if (active[c][i].first < b) {
                freeLocals[c].push_back(active[c][i].second);
                active[c].erase(active[c].begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        std::uint32_t l;
        // a function that unwinds shares too: what is live at a stop is in its own local when the frame is saved, and
        // the waiting call's arguments are live from the entry (its resume block reads them) to after the call
        if (!freeLocals[c].empty()) {
            l = freeLocals[c].back();
            freeLocals[c].pop_back();
        } else {
            l = next[c]++;
        }
        active[c].push_back({h.liveEnd[static_cast<std::size_t>(v)], l});
        colour[static_cast<std::size_t>(v)] = l;
    }
    nInt_ = next[0];
    nF64_ = next[1];
    nF32_ = next[2];
    nV128_ = next[3];
    // the i64 locals, then the f64 ones, then the f32 ones
    const std::uint32_t start[4] = {base, base + nInt_, base + nInt_ + nF64_, base + nInt_ + nF64_ + nF32_};
    slot_.assign(static_cast<std::size_t>(nregs_), base);
    for (int v = f_.params; v < nregs_; ++v)
        slot_[static_cast<std::size_t>(v)] = start[cls_[static_cast<std::size_t>(v)]] + colour[static_cast<std::size_t>(v)];
}

bool FuncWriter::write(Bytes& body) {
    nfp_ = static_cast<int>(f_.fpParams.size());
    nregs_ = f_.params;
    auto note = [&](int r) {
        if (r + 1 > nregs_) nregs_ = r + 1;
    };
    auto noteOp = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) note(o.reg);
    };
    for (int r : f_.fpParams) note(r);
    std::uint32_t cursor = 0;
    for (const Block& b : f_.blocks)
        for (const Inst& in : b.code) {
            note(in.dst);
            noteOp(in.a);
            noteOp(in.b);
            for (const Operand& o : in.args) noteOp(o);
            for (const Operand& o : in.fpArgs) noteOp(o);
            for (const Operand& o : in.memArgs) noteOp(o);
            if (in.op == Op::Local) {
                std::int64_t sz = in.a.kind == Operand::Kind::Imm ? in.a.imm : 0;
                if (sz < 0) sz = 0;
                const std::uint32_t align = sz >= 16 ? 16 : 8;
                cursor = (cursor + align - 1) / align * align;
                localAt_[&in] = cursor;
                cursor += static_cast<std::uint32_t>((sz + 7) / 8 * 8);
            }
        }
    if (f_.varIntNamed >= 0) return refuse("a variadic function");
    reads_.clear();
    for (const Block& b : f_.blocks)
        for (const Inst& in : b.code) {
            auto r = [&](const Operand& o) {
                if (o.kind == Operand::Kind::Reg) ++reads_[o.reg];
            };
            r(in.a);
            if (in.op != Op::Call) r(in.b);
            for (const Operand& o : in.args) r(o);
            for (const Operand& o : in.fpArgs) r(o);
            for (const Operand& o : in.memArgs) r(o);
        }
    frameSize_ = (cursor + 15) / 16 * 16;
    unwinds_ = ms_.unwinds.count(f_.name) > 0;
    classify();
    shareLocals();
    scratchBase_ = static_cast<std::uint32_t>(f_.params + nfp_) + nInt_ + nF64_ + nF32_ + nV128_;
    unwindBytes_ = (static_cast<std::uint32_t>(f_.params + nfp_) + nInt_ + nF64_ + nF32_ + 2) * 8 + nV128_ * 16 + 8;
    if (!analyze()) return false;
    if (unwinds_) {  // rewinding: the values back from the saved frame instead of the prologue
        op(kGlobalGet);
        u(kAsyncStateGlobal);
        op(kI32Const);
        sleb(code_, 2);
        op(kI32Eq);
        op(kIf);
        op(kBlockEmpty);
        unwindFrame(false);
        op(kElse);
    }
    // prologue: the float parameters into their values; the frame below the stack pointer
    for (int i = 0; i < nfp_; ++i) {
        localGet(static_cast<std::uint32_t>(f_.params + i));
        set(f_.fpParams[static_cast<std::size_t>(i)]);
    }
    if (frameSize_ > 0) {
        op(kGlobalGet);
        u(kSpGlobal);
        localSet(savedSp());
        localGet(savedSp());
        i64c(frameSize_);
        op(kI64Sub);
        localSet(fb());
        localGet(fb());
        op(kGlobalSet);
        u(kSpGlobal);
    }
    if (unwinds_) {
        op(kEnd);
        op(kBlock);  // the unwind block: a stop to wait branches out of it, to the saving of the values below
        op(kBlockEmpty);
        unwindLevel_ = open_;
    }
    if (!order_.empty()) {
        if (dispatch_) {
            if (!emitDispatch()) return false;
        } else if (!doTree(order_[0])) {
            return false;
        }
    }
    op(kUnreachable);  // every path returned; the function's two results are never made here
    if (unwinds_) {
        op(kEnd);
        unwindFrame(true);
        i64c(0);
        i64c(0);
        op(kReturn);
    }
    op(kEnd);
    if (badVector_) return refuse("a SIMD vector used as a number, or a number as a vector");
    // the local declarations: the values that are not parameters, then the scratch locals
    Bytes locals;
    uleb(locals, unwinds_ ? 11 : 9);
    uleb(locals, nInt_);  // the values' shared locals per class
    locals.push_back(kI64);
    uleb(locals, nF64_);
    locals.push_back(kF64);
    uleb(locals, nF32_);
    locals.push_back(kF32);
    uleb(locals, nV128_);
    locals.push_back(kV128);
    uleb(locals, 5);  // fb, saved sp, t0, t1, t2
    locals.push_back(kI64);
    uleb(locals, 1);
    locals.push_back(kI32);  // pc
    uleb(locals, 1);
    locals.push_back(kF64);
    uleb(locals, 1);
    locals.push_back(kF32);
    uleb(locals, 1);
    locals.push_back(kV128);  // vtmp
    if (unwinds_) {  // unwindCall, unwindAt
        uleb(locals, 1);
        locals.push_back(kI64);
        uleb(locals, 1);
        locals.push_back(kI32);
    }
    // with the values first, the scratch locals start at params + nfp + the shared ones (scratchBase_)
    Bytes fn;
    fn.insert(fn.end(), locals.begin(), locals.end());
    fn.insert(fn.end(), code_.begin(), code_.end());
    uleb(body, fn.size());
    // the line table's rows, from offsets in code_ to offsets in the code section's contents
    const std::uint32_t codeStart = static_cast<std::uint32_t>(body.size() + locals.size());
    for (Image::LineRow r : rows_) {
        r.addr += codeStart;
        ms_.rows.push_back(r);
    }
    body.insert(body.end(), fn.begin(), fn.end());
    return true;
}

// Function `f` rewritten so that it can stop at each call that can wait and go on there later (WasmOptions::unwind;
// the "Asyncify" technique, done on the IR): after each such call an unwind check (the call __okay_unwind_check, its
// number in `a`), and the rest of the block in a block of its own; per call a resume block (the call again, its check,
// then the block after it); and a new entry that, while the module is rewinding, goes to the resume block whose
// number the saved frame holds (__okay_rewind_k), else to the old entry.
Function unwindable(const Function& f, const std::function<bool(const Inst&)>& waits) {
    Function g = f;
    g.blocks.clear();
    int next = f.params;
    auto note = [&](int r) { if (r >= next) next = r + 1; };
    for (int r : f.fpParams) note(r);
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            note(in.dst);
            if (in.a.kind == Operand::Kind::Reg) note(in.a.reg);
            if (in.b.kind == Operand::Kind::Reg) note(in.b.reg);
        }
    auto check = [](int k) {
        Inst c;
        c.op = Inst::Op::Call;
        c.func = "__okay_unwind_check";
        c.a = Operand::number(k);
        return c;
    };
    auto jump = [](const std::string& to) {
        Inst j;
        j.op = Inst::Op::Jmp;
        j.label = to;
        return j;
    };
    std::vector<Block> resume;
    int k = 0;
    for (const Block& b : f.blocks) {
        Block cur;
        cur.name = b.name;
        for (const Inst& in : b.code) {
            cur.code.push_back(in);
            if (!waits(in)) continue;
            const std::string after = "unwind.after." + std::to_string(k);
            cur.code.push_back(check(k));
            cur.code.push_back(jump(after));
            g.blocks.push_back(cur);
            Block r;
            r.name = "unwind.resume." + std::to_string(k);
            r.code.push_back(in);
            r.code.push_back(check(k));
            r.code.push_back(jump(after));
            resume.push_back(r);
            cur = Block();
            cur.name = after;
            ++k;
        }
        g.blocks.push_back(cur);
    }
    if (resume.empty() || f.blocks.empty()) return g;
    Block entry;
    entry.name = "unwind.entry";
    Inst t;
    t.op = Inst::Op::Call;
    t.func = "__okay_rewinding";
    t.dst = next;
    Inst br;
    br.op = Inst::Op::Br;
    br.a = Operand::vreg(next);
    br.label = "unwind.dispatch";
    br.label2 = f.blocks[0].name;
    entry.code = {t, br};
    Block dispatch;
    dispatch.name = "unwind.dispatch";
    Inst which;
    which.op = Inst::Op::Call;
    which.func = "__okay_rewind_k";
    which.dst = next + 1;
    Inst sw;
    sw.op = Inst::Op::Switch;
    sw.a = Operand::vreg(next + 1);
    for (const Block& r : resume) sw.labels.push_back(r.name);
    sw.label = resume[0].name;
    dispatch.code = {which, sw};
    g.blocks.insert(g.blocks.begin(), entry);
    g.blocks.push_back(dispatch);
    for (Block& r : resume) g.blocks.push_back(r);
    return g;
}

}  // namespace

// ---- Loops moved out of the functions that run once
//
// V8 runs a WebAssembly function first in quick baseline code and uses its optimizing compiler for the function's
// next call; a loop that is running keeps the code it started with (V8 has no on-stack replacement for WebAssembly).
// So the loops of `main`, which is called once, never ran optimized: matmul_bench took 3 times as long as with V8's
// optimizing compiler forced (tests/wasm/measure.sh). Here each outermost loop of the entry function, and of a
// function it calls once outside its loops (and so on), becomes a function of its own that runs the loop for a while
// (kLoopTurns turns of any loop in it, checked at the outer loop's back edge) and returns: called again, it runs
// optimized once V8 has compiled it. Every value the loop names goes through a frame area of the caller: stored before
// the call, read by the loop's function at its entry, written back at each way out, read back by the caller. The
// result says which way out was taken (or "not done yet"). Loops with SIMD vectors stay where they are.
namespace {
constexpr std::int64_t kLoopTurns = 50000;
// OKAY_WASM_LOOP_TURNS (tests only): a smaller number, so that every moved loop gives control back again and again
// (`OKAY_WASM_LOOP_TURNS=3 run_wasm.sh` checks that the values survive it)
std::int64_t loopTurns() {
    const char* t = std::getenv("OKAY_WASM_LOOP_TURNS");
    const long long n = t ? std::atoll(t) : 0;
    return n > 0 ? n : kLoopTurns;
}

struct Graph {
    std::map<std::string, int> id;
    std::vector<std::vector<int>> succ;
    std::vector<int> idom;  // -1: unreachable
    std::vector<int> rpo;
};

bool lastIsTerminator(const Block& b) { return !b.code.empty() && terminatesBlock(b.code.back().op); }

// The blocks' edges (a block whose code does not end with a jump, branch, switch or return falls into the next one;
// code after an earlier one never runs) and the dominator tree (Cooper, Harvey and Kennedy, "A Simple, Fast Dominance
// Algorithm", 2001).
bool buildGraph(const Function& f, Graph& g) {
    const int n = static_cast<int>(f.blocks.size());
    for (int i = 0; i < n; ++i) g.id[f.blocks[static_cast<std::size_t>(i)].name] = i;
    g.succ.assign(static_cast<std::size_t>(n), {});
    for (int i = 0; i < n; ++i) {
        const Block& b = f.blocks[static_cast<std::size_t>(i)];
        const Inst* term = nullptr;
        for (const Inst& in : b.code)
            if (terminatesBlock(in.op)) {
                term = &in;
                break;
            }
        if (term && term != &b.code.back()) return false;  // dead code after the end: left alone
        if (!term) {
            if (i + 1 < n) g.succ[static_cast<std::size_t>(i)].push_back(i + 1);
            continue;
        }
        bool ok = true;
        forEachSuccessor(*term, [&](const std::string& l) {
            auto it = g.id.find(l);
            if (it == g.id.end()) ok = false;
            else g.succ[static_cast<std::size_t>(i)].push_back(it->second);
        });
        if (!ok) return false;
    }
    std::vector<char> seen(static_cast<std::size_t>(n), 0);
    std::vector<int> post;
    std::vector<std::pair<int, std::size_t>> stack;
    if (n > 0) {
        stack.push_back({0, 0});
        seen[0] = 1;
    }
    while (!stack.empty()) {
        auto& top = stack.back();
        const auto& ss = g.succ[static_cast<std::size_t>(top.first)];
        if (top.second < ss.size()) {
            const int y = ss[top.second++];
            if (!seen[static_cast<std::size_t>(y)]) {
                seen[static_cast<std::size_t>(y)] = 1;
                stack.push_back({y, 0});
            }
        } else {
            post.push_back(top.first);
            stack.pop_back();
        }
    }
    g.rpo.assign(post.rbegin(), post.rend());
    std::vector<int> order(static_cast<std::size_t>(n), -1);
    for (std::size_t k = 0; k < g.rpo.size(); ++k) order[static_cast<std::size_t>(g.rpo[k])] = static_cast<int>(k);
    std::vector<std::vector<int>> pred(static_cast<std::size_t>(n));
    for (int x : g.rpo)
        for (int y : g.succ[static_cast<std::size_t>(x)]) pred[static_cast<std::size_t>(y)].push_back(x);
    g.idom.assign(static_cast<std::size_t>(n), -1);
    if (n == 0) return true;
    g.idom[0] = 0;
    auto meet = [&](int a, int b) {
        while (a != b) {
            while (order[static_cast<std::size_t>(a)] > order[static_cast<std::size_t>(b)]) a = g.idom[static_cast<std::size_t>(a)];
            while (order[static_cast<std::size_t>(b)] > order[static_cast<std::size_t>(a)]) b = g.idom[static_cast<std::size_t>(b)];
        }
        return a;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t k = 1; k < g.rpo.size(); ++k) {
            const int x = g.rpo[k];
            int d = -1;
            for (int p : pred[static_cast<std::size_t>(x)])
                if (g.idom[static_cast<std::size_t>(p)] >= 0) d = d < 0 ? p : meet(p, d);
            if (d != g.idom[static_cast<std::size_t>(x)]) {
                g.idom[static_cast<std::size_t>(x)] = d;
                changed = true;
            }
        }
    }
    return true;
}

bool dominates(const Graph& g, int a, int b) {
    if (g.idom[static_cast<std::size_t>(b)] < 0) return false;
    while (true) {
        if (a == b) return true;
        const int up = g.idom[static_cast<std::size_t>(b)];
        if (up == b) return false;
        b = up;
    }
}

// The natural loops, merged by header: header -> its blocks (Aho, Lam, Sethi and Ullman, "Compilers", 9.6.6).
std::map<int, std::set<int>> naturalLoops(const Graph& g) {
    std::map<int, std::set<int>> loops;
    const int n = static_cast<int>(g.succ.size());
    std::vector<std::vector<int>> pred(static_cast<std::size_t>(n));
    for (int x = 0; x < n; ++x)
        if (g.idom[static_cast<std::size_t>(x)] >= 0)
            for (int y : g.succ[static_cast<std::size_t>(x)]) pred[static_cast<std::size_t>(y)].push_back(x);
    for (int u = 0; u < n; ++u) {
        if (g.idom[static_cast<std::size_t>(u)] < 0) continue;
        for (int h : g.succ[static_cast<std::size_t>(u)]) {
            if (!dominates(g, h, u)) continue;
            std::set<int>& body = loops[h];
            body.insert(h);
            std::vector<int> work;
            if (body.insert(u).second) work.push_back(u);
            while (!work.empty()) {
                const int x = work.back();
                work.pop_back();
                for (int p : pred[static_cast<std::size_t>(x)])
                    if (body.insert(p).second) work.push_back(p);
            }
        }
    }
    return loops;
}

// The outermost loops: those whose header is in no other loop.
std::vector<int> outerLoops(const std::map<int, std::set<int>>& loops) {
    std::vector<int> out;
    for (const auto& kv : loops) {
        bool inner = false;
        for (const auto& other : loops)
            if (other.first != kv.first && other.second.count(kv.first)) inner = true;
        if (!inner) out.push_back(kv.first);
    }
    return out;
}

template <class F>
void forEachReg(Inst& in, F&& f) {
    if (in.dst >= 0) f(in.dst);
    auto op = [&](Operand& o) {
        if (o.kind == Operand::Kind::Reg) f(o.reg);
    };
    op(in.a);
    op(in.b);
    for (Operand& o : in.args) op(o);
    for (Operand& o : in.fpArgs) op(o);
    for (Operand& o : in.memArgs) op(o);
}

// The values each instruction reads and writes (a call's second result in `b` is written).
template <class U, class D>
void usesAndDefs(const Inst& in, U&& use, D&& def) {
    auto op = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) use(o.reg);
    };
    op(in.a);
    if (in.op == Inst::Op::Call) {
        if (in.b.kind == Operand::Kind::Reg) def(in.b.reg);
    } else {
        op(in.b);
    }
    for (const Operand& o : in.args) op(o);
    for (const Operand& o : in.fpArgs) op(o);
    for (const Operand& o : in.memArgs) op(o);
    if (in.dst >= 0) def(in.dst);
}

// The values live at the start of each block (backward dataflow over the graph's edges).
std::vector<std::set<int>> liveIn(const Function& f, const Graph& g) {
    const std::size_t n = f.blocks.size();
    std::vector<std::set<int>> use(n), def(n), in(n);
    for (std::size_t k = 0; k < n; ++k)
        for (const Inst& i : f.blocks[k].code)
            usesAndDefs(
                i, [&](int r) { if (!def[k].count(r)) use[k].insert(r); }, [&](int r) { def[k].insert(r); });
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t k = n; k-- > 0;) {
            std::set<int> live = use[k];
            for (int y : g.succ[k])
                for (int r : in[static_cast<std::size_t>(y)])
                    if (!def[k].count(r)) live.insert(r);
            if (live.size() != in[k].size()) {
                in[k] = live;
                changed = true;
            }
        }
    }
    return in;
}

Inst instOf(Inst::Op o) {
    Inst in;
    in.op = o;
    return in;
}

// One loop of `f` (header h, its blocks `body`) moved into a function named `name`; false (and `f` unchanged) when it
// cannot be.
bool outlineLoop(Function& f, const Graph& g, int h, const std::set<int>& body, const std::string& name, Function& out) {
    using Op = Inst::Op;
    // the call of a loop moved already, which runs again until it is done: not a loop to move
    const std::string& hn = f.blocks[static_cast<std::size_t>(h)].name;
    if (hn.size() > 5 && hn.compare(hn.size() - 5, 5, ".call") == 0) return false;
    std::map<int, int> defs;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if (in.dst >= 0) ++defs[in.dst];
    std::set<int> regs;
    std::vector<Inst> hoisted;  // the frame addresses the loop uses (the caller's frame), taken before it
    for (int k : body) {
        Block& b = f.blocks[static_cast<std::size_t>(k)];
        for (Inst& in : b.code) {
            if (in.op == Op::Vec || in.op == Op::Lea) return false;
            if ((in.op == Op::Local || in.op == Op::LeaFrame) && defs[in.dst] != 1) return false;
            if (in.op == Op::Call && in.func == "__okay_unwind_check") return false;
            forEachReg(in, [&](int& r) { regs.insert(r); });
        }
    }
    if (f.varIntNamed >= 0) return false;
    // what goes in (live at the header) and what comes back (live at the header, after a way out, or returned)
    const std::vector<std::set<int>> live = liveIn(f, g);
    std::set<int> inSet, outSet;
    for (int r : live[static_cast<std::size_t>(h)])
        if (regs.count(r)) inSet.insert(r);
    // the frame addresses the loop takes are taken once before it (the caller's frame) and given to it
    for (int k : body)
        for (const Inst& in : f.blocks[static_cast<std::size_t>(k)].code)
            if (in.op == Op::Local || in.op == Op::LeaFrame) inSet.insert(in.dst);
    outSet = inSet;
    for (int k : body)
        for (int y : g.succ[static_cast<std::size_t>(k)])
            if (!body.count(y))
                for (int r : live[static_cast<std::size_t>(y)])
                    if (regs.count(r)) outSet.insert(r);
    for (int k : body) {
        const Block& b = f.blocks[static_cast<std::size_t>(k)];
        if (!b.code.empty() && b.code.back().op == Op::Ret)
            usesAndDefs(b.code.back(), [&](int r) { outSet.insert(r); }, [](int) {});
    }
    // the frame area holds every value that goes in or comes back, each at its own place
    std::set<int> both = inSet;
    both.insert(outSet.begin(), outSet.end());
    const std::vector<int> vals(both.begin(), both.end());
    const int shift = 4;  // callee vregs: 0 the frame area's address, 1 the turn count, 2 scratch, 3 the way out
    const int area = static_cast<int>(vals.size()) * 8;
    int nextReg = 0;
    for (const Block& b : f.blocks)
        for (Inst in : b.code) forEachReg(in, [&](int& r) { nextReg = std::max(nextReg, r + 1); });
    nextReg = std::max(nextReg, f.params);
    for (int r : f.fpParams) nextReg = std::max(nextReg, r + 1);
    const int spill = nextReg, code = nextReg + 1, tmp = nextReg + 2;

    // the ways out: a block outside the loop (by name), or a return (its instruction)
    std::vector<std::string> exitTo;
    std::vector<Inst> exitRet;
    std::vector<char> exitIsRet;
    auto exitIndex = [&](const std::string& to) {
        for (std::size_t i = 0; i < exitTo.size(); ++i)
            if (!exitIsRet[i] && exitTo[i] == to) return static_cast<int>(i);
        exitTo.push_back(to);
        exitRet.push_back(Inst());
        exitIsRet.push_back(0);
        return static_cast<int>(exitTo.size() - 1);
    };

    Function c;
    c.name = name;
    c.params = 1;
    c.localSym = true;
    c.hiddenSym = f.hiddenSym;
    c.plainLoads = f.plainLoads;
    c.debugName = f.debugName;
    c.debugFile = f.debugFile;
    c.debugLine = f.debugLine;
    auto R = [&](int r) { return r + shift; };
    auto saveAll = [&](Block& b, int base, const std::set<int>& which) {  // values to the frame area (base: its address)
        for (std::size_t i = 0; i < vals.size(); ++i) {
            if (!which.count(vals[i])) continue;
            Inst add = instOf(Op::Add);
            add.dst = base == 0 ? 2 : tmp;
            add.a = Operand::vreg(base);
            add.b = Operand::number(static_cast<std::int64_t>(i) * 8);
            Inst st = instOf(Op::Store);
            st.a = Operand::vreg(add.dst);
            st.b = Operand::vreg(base == 0 ? R(vals[i]) : vals[i]);
            st.extra = 8;
            b.code.push_back(add);
            b.code.push_back(st);
        }
    };
    auto loadAll = [&](Block& b, int base, const std::set<int>& which) {
        for (std::size_t i = 0; i < vals.size(); ++i) {
            if (!which.count(vals[i])) continue;
            Inst add = instOf(Op::Add);
            add.dst = base == 0 ? 2 : tmp;
            add.a = Operand::vreg(base);
            add.b = Operand::number(static_cast<std::int64_t>(i) * 8);
            Inst ld = instOf(Op::Load);
            ld.dst = base == 0 ? R(vals[i]) : vals[i];
            ld.a = Operand::vreg(add.dst);
            ld.extra = 8;
            b.code.push_back(add);
            b.code.push_back(ld);
        }
    };
    const std::string hName = f.blocks[static_cast<std::size_t>(h)].name;
    Block entry;
    entry.name = "outline.entry";
    loadAll(entry, 0, inSet);
    {
        Inst z = instOf(Op::Mov);
        z.dst = 1;
        z.a = Operand::number(0);
        entry.code.push_back(z);
        Inst j = instOf(Op::Jmp);
        j.label = hName;
        entry.code.push_back(j);
    }
    c.blocks.push_back(entry);
    std::vector<Block> extra;
    int backs = 0;
    for (int k : g.rpo) {
        if (!body.count(k)) continue;
        Block b = f.blocks[static_cast<std::size_t>(k)];
        for (Inst& in : b.code) forEachReg(in, [&](int& r) { r = R(r); });
        b.code.erase(std::remove_if(b.code.begin(), b.code.end(),
                                    [](const Inst& in) { return in.op == Op::Local || in.op == Op::LeaFrame; }),
                     b.code.end());
        const bool ends = lastIsTerminator(b);
        if (!ends) {  // falls into the next block of the original order
            const int next = k + 1;
            if (next >= static_cast<int>(f.blocks.size())) return false;
            Inst j = instOf(Op::Jmp);
            j.label = f.blocks[static_cast<std::size_t>(next)].name;
            b.code.push_back(j);
        }
        Inst& term = b.code.back();
        if (term.op == Op::Ret) {
            const int idx = static_cast<int>(exitTo.size());
            Inst original = f.blocks[static_cast<std::size_t>(k)].code.back();
            exitTo.push_back("");
            exitRet.push_back(original);
            exitIsRet.push_back(1);
            term = Inst();
            term.op = Op::Jmp;
            term.label = "outline.exit." + std::to_string(idx);
        } else {
            forEachSuccessor(term, [&](std::string& l) {
                const int t = g.id.at(l);
                if (!body.count(t)) {
                    l = "outline.exit." + std::to_string(exitIndex(l));
                } else if (dominates(g, t, k)) {  // a back edge: one more turn
                    Block e;
                    e.name = "outline.back." + std::to_string(backs++);
                    Inst add = instOf(Op::Add);
                    add.dst = 1;
                    add.a = Operand::vreg(1);
                    add.b = Operand::number(1);
                    e.code.push_back(add);
                    if (t == h) {  // the outer loop: give control back after kLoopTurns turns
                        Inst lt = instOf(Op::Clt);
                        lt.dst = 2;
                        lt.a = Operand::vreg(1);
                        lt.b = Operand::number(loopTurns());
                        Inst br = instOf(Op::Br);
                        br.a = Operand::vreg(2);
                        br.label = l;
                        br.label2 = "outline.again";
                        e.code.push_back(lt);
                        e.code.push_back(br);
                    } else {
                        Inst j = instOf(Op::Jmp);
                        j.label = l;
                        e.code.push_back(j);
                    }
                    l = e.name;
                    extra.push_back(e);
                }
            });
        }
        c.blocks.push_back(b);
    }
    for (Block& e : extra) c.blocks.push_back(e);
    // each way out says its number and goes to the one saving of the values
    const int againIndex = static_cast<int>(exitTo.size());
    auto wayOut = [&](const std::string& blockName, int k) {
        Block e;
        e.name = blockName;
        Inst mv = instOf(Op::Mov);
        mv.dst = 3;
        mv.a = Operand::number(k);
        e.code.push_back(mv);
        Inst j = instOf(Op::Jmp);
        j.label = "outline.save";
        e.code.push_back(j);
        c.blocks.push_back(e);
    };
    for (std::size_t i = 0; i < exitTo.size(); ++i) wayOut("outline.exit." + std::to_string(i), static_cast<int>(i));
    wayOut("outline.again", againIndex);
    {
        Block e;
        e.name = "outline.save";
        saveAll(e, 0, outSet);
        Inst r = instOf(Op::Ret);
        r.a = Operand::vreg(3);
        r.extra = 8;
        e.code.push_back(r);
        c.blocks.push_back(e);
    }
    // the caller: the loop's blocks go; at the header's place the frame addresses, the values to the area, the call,
    // the values back, and the way out
    Block head;
    head.name = hName;
    for (int k : body)
        for (const Inst& in : f.blocks[static_cast<std::size_t>(k)].code)
            if (in.op == Op::Local || in.op == Op::LeaFrame) head.code.push_back(in);
    {
        Inst l = instOf(Op::Local);
        l.dst = spill;
        l.a = Operand::number(area > 0 ? area : 8);
        head.code.push_back(l);
    }
    saveAll(head, spill, inSet);
    {
        Inst j = instOf(Op::Jmp);
        j.label = hName + ".call";
        head.code.push_back(j);
    }
    Block call;
    call.name = hName + ".call";
    {
        Inst cl = instOf(Op::Call);
        cl.func = name;
        cl.dst = code;
        cl.extra = 8;
        cl.args.push_back(Operand::vreg(spill));
        cl.pos = f.blocks[static_cast<std::size_t>(h)].code.empty() ? SrcPos{} : f.blocks[static_cast<std::size_t>(h)].code[0].pos;
        call.code.push_back(cl);
    }
    loadAll(call, spill, outSet);
    {
        Inst sw = instOf(Op::Switch);
        sw.a = Operand::vreg(code);
        for (std::size_t i = 0; i < exitTo.size(); ++i)
            sw.labels.push_back(exitIsRet[i] ? hName + ".ret." + std::to_string(i) : exitTo[i]);
        sw.labels.push_back(call.name);
        sw.label = call.name;
        call.code.push_back(sw);
    }
    std::vector<Block> blocks;
    for (int k = 0; k < static_cast<int>(f.blocks.size()); ++k) {
        if (k == h) {
            blocks.push_back(head);
            blocks.push_back(call);
            for (std::size_t i = 0; i < exitTo.size(); ++i) {
                if (!exitIsRet[i]) continue;
                Block r;
                r.name = hName + ".ret." + std::to_string(i);
                r.code.push_back(exitRet[i]);
                blocks.push_back(r);
            }
            continue;
        }
        if (body.count(k)) continue;
        if (g.idom[static_cast<std::size_t>(k)] < 0) continue;  // never runs (it may jump into the moved loop)
        Block b = f.blocks[static_cast<std::size_t>(k)];
        // a block that fell into a moved one now jumps to it
        if (!lastIsTerminator(b) && k + 1 < static_cast<int>(f.blocks.size()) && body.count(k + 1)) {
            Inst j = instOf(Op::Jmp);
            j.label = f.blocks[static_cast<std::size_t>(k + 1)].name;
            b.code.push_back(j);
        }
        blocks.push_back(b);
    }
    // a block before the header that fell into it still does (the header's place is kept)
    f.blocks = blocks;
    out = c;
    return true;
}

// The functions whose loops move: the entry, and each function called only once, from one of these, outside its loops,
// whose address is never taken.
Module outlineOnceLoops(const Module& m, const std::string& entry) {
    if (entry.empty()) return m;
    Module r = m;
    std::map<std::string, int> calls;
    std::set<std::string> taken;
    for (const Function& f : r.funcs)
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code) {
                if (in.op == Inst::Op::Call && !in.func.empty()) ++calls[in.func];
                if (in.op == Inst::Op::LeaSym) taken.insert(in.func);
            }
    for (const Global& gl : r.globals) {
        if (!gl.reloc.empty()) taken.insert(gl.reloc);
        for (const auto& rl : gl.relocs) taken.insert(rl.second);
    }
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < r.funcs.size(); ++i) index[r.funcs[i].name] = i;
    std::vector<std::string> work{entry};
    std::set<std::string> done;
    std::vector<Function> added;
    while (!work.empty()) {
        const std::string name = work.back();
        work.pop_back();
        if (!done.insert(name).second || !index.count(name)) continue;
        Function& f = r.funcs[index[name]];
        Graph g;
        if (!buildGraph(f, g)) continue;
        const std::map<int, std::set<int>> loops = naturalLoops(g);
        std::set<int> inLoop;
        for (const auto& kv : loops) inLoop.insert(kv.second.begin(), kv.second.end());
        // the functions this one calls once, outside its loops
        for (int k = 0; k < static_cast<int>(f.blocks.size()); ++k) {
            if (inLoop.count(k) || g.idom[static_cast<std::size_t>(k)] < 0) continue;
            for (const Inst& in : f.blocks[static_cast<std::size_t>(k)].code)
                if (in.op == Inst::Op::Call && !in.func.empty() && calls[in.func] == 1 && !taken.count(in.func))
                    work.push_back(in.func);
        }
        // its outer loops, one at a time (each move changes the block list, so the graph is made again)
        int n = 0;
        for (int tries = 0; tries < 64; ++tries) {
            Graph gg;
            if (!buildGraph(f, gg)) break;
            const std::map<int, std::set<int>> ls = naturalLoops(gg);
            bool moved = false;
            for (int h : outerLoops(ls)) {
                Function c;
                const std::string cname = f.name + "$loop" + std::to_string(n);
                Function copy = f;
                if (outlineLoop(copy, gg, h, ls.at(h), cname, c)) {
                    f = copy;
                    added.push_back(c);
                    ++n;
                    moved = true;
                    break;
                }
            }
            if (!moved) break;
        }
    }
    for (Function& c : added) r.funcs.push_back(c);
    return r;
}
}  // namespace

std::vector<unsigned char> wasmModule(const Module& input, std::string& error, const WasmOptions& options) {
    const Module moved = outlineOnceLoops(input, options.entry);
    const Module& m = moved;
    ModuleState ms;
    ms.wantLines = options.lines != nullptr;
    // imports: the system call first, then JavaScript's functions
    const std::uint32_t syscallType = ms.type(Sig::i64s(7, 1));
    std::uint32_t nextFunc = 0;
    ms.syscallIndex = nextFunc++;
    for (const Function& f : m.funcs)
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::Call && in.func == "syscall" && blockingCall(in)) ms.waits = true;
    if (ms.waits) ms.syscallWaitIndex = nextFunc++;
    struct Import {
        std::string name;
        std::uint32_t type;
    };
    std::vector<Import> imports;
    imports.push_back({"syscall", syscallType});
    if (ms.waits) imports.push_back({"syscall_wait", syscallType});
    for (const Function& f : m.funcs)
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::Call && in.func == "__okay_thread_start" && options.threads) ms.threads = true;
    if (ms.threads) {
        ms.threadStartIndex = nextFunc++;
        imports.push_back({"thread_start", ms.type(Sig::i64s(5, 1))});
    }
    std::set<std::string> defined;
    for (const Function& f : m.funcs) defined.insert(f.name);
    // JavaScript's functions: the ones the code calls (and does not define itself), each imported with its own
    // JavaScript-facing type and reached through an adapter of the IR's form (made below, after the IR's functions)
    std::set<std::string> called;
    for (const Function& f : m.funcs)
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::Call) called.insert(in.func);
    std::vector<const WasmOptions::Boundary*> jsImports;
    std::vector<std::uint32_t> rawImport;
    std::vector<WasmOptions::Boundary> splitImports, splitExports;
    for (const WasmOptions::Boundary& b : options.imports) splitImports.push_back(splitStrings(b));
    for (const WasmOptions::Boundary& b : options.exports) splitExports.push_back(splitStrings(b));
    for (const WasmOptions::Boundary& b : splitImports) {
        if (defined.count(b.symbol) || !called.count(b.symbol)) continue;
        jsImports.push_back(&b);
        rawImport.push_back(nextFunc++);
        imports.push_back({b.name, ms.type(boundarySig(b))});
    }
    std::vector<std::uint32_t> funcTypes;
    for (const Function& f : m.funcs) {
        ms.funcIndex[f.name] = nextFunc++;
        ms.paramCounts[f.name] = {f.params, static_cast<int>(f.fpParams.size())};
        funcTypes.push_back(ms.type(Sig::i64s(f.params + static_cast<int>(f.fpParams.size()), 2)));
    }
    for (const WasmOptions::Boundary* b : jsImports) {
        int ints = 0, fps = 0;
        for (char k : b->params) (k == 'f' || k == 'd' ? fps : ints) += 1;
        ms.funcIndex[b->symbol] = nextFunc++;
        ms.paramCounts[b->symbol] = {ints, fps};
        funcTypes.push_back(ms.type(Sig::i64s(ints + fps, 2)));
    }
    auto suspendingImport = [](const std::string& n) {
        return n.size() > 5 && n.compare(n.size() - 5, 5, "_wait") == 0;
    };
    ms.suspends = ms.waits;
    for (const WasmOptions::Boundary* b : jsImports) ms.suspends = ms.suspends || suspendingImport(b->name);
    if (ms.waits) {
        ms.syscallGuardIndex = nextFunc++;
        funcTypes.push_back(syscallType);
    }
    // the table: functions whose address is taken (by code or by data), from index 1
    std::vector<std::string> tableFuncs;
    auto takeAddress = [&](const std::string& n) {
        if (!defined.count(n) || ms.tableIndex.count(n)) return;
        ms.tableIndex[n] = static_cast<std::uint32_t>(tableFuncs.size() + 1);
        tableFuncs.push_back(n);
    };
    for (const Function& f : m.funcs)
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::LeaSym) takeAddress(in.func);
    for (const Global& g : m.globals) {
        if (!g.reloc.empty()) takeAddress(g.reloc);
        for (const auto& r : g.relocs) takeAddress(r.second);
    }
    // the type of every call through a function value (ModuleState::maxInts)
    for (const Function& f : m.funcs) {
        if (ms.tableIndex.count(f.name)) {
            ms.maxInts = std::max(ms.maxInts, f.params);
            ms.maxFps = std::max(ms.maxFps, static_cast<int>(f.fpParams.size()));
        }
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::Call && in.func.empty()) {
                    ms.maxInts = std::max(ms.maxInts, static_cast<int>(in.args.size()));
                    ms.maxFps = std::max(ms.maxFps, static_cast<int>(in.fpArgs.size()));
                }
    }
    const std::uint32_t indirectType = ms.type(Sig::i64s(ms.maxInts + ms.maxFps, 2));
    // linear memory: [0, 1024) reserved, the stack, then the data
    const std::uint32_t stackBytes = (options.stackBytes + 15) / 16 * 16;
    const std::uint64_t stackTop = kLowReserved + stackBytes;
    std::uint64_t at = stackTop;
    for (const Global& g : m.globals) {
        if (g.name == kTraceGlobal) continue;  // no trace table on wasm32 (the front end asks for none)
        const std::uint64_t align = g.size >= 16 ? 16 : 8;
        at = (at + align - 1) / align * align;
        ms.dataAddr[g.name] = at;
        at += static_cast<std::uint64_t>(g.size > 0 ? g.size : 0);
    }
    const std::uint64_t dataEnd = (at + 15) / 16 * 16;
    if (dataEnd >= (1ull << 32)) {
        error = "the program's data does not fit 4 GiB of wasm32 memory";
        return {};
    }
    auto symbolValue = [&](const std::string& n, std::uint64_t& v) {
        auto d = ms.dataAddr.find(n);
        if (d != ms.dataAddr.end()) {
            v = d->second;
            return true;
        }
        auto t = ms.tableIndex.find(n);
        if (t != ms.tableIndex.end()) {
            v = t->second;
            return true;
        }
        return false;
    };
    // the data segments: each global with a byte that is not 0 (memory starts zeroed)
    std::vector<std::pair<std::uint64_t, Bytes>> segs;
    for (const Global& g : m.globals) {
        if (!ms.dataAddr.count(g.name)) continue;
        Bytes bytes = g.bytes;
        if (static_cast<int>(bytes.size()) < g.size) bytes.resize(static_cast<std::size_t>(g.size), 0);
        auto put = [&](int off, const std::string& sym) {
            std::uint64_t v = 0;
            if (!symbolValue(sym, v)) {
                error = "data " + g.name + " names " + sym + ", which this module does not have";
                return false;
            }
            if (off < 0 || static_cast<std::size_t>(off) + 8 > bytes.size()) bytes.resize(static_cast<std::size_t>(off) + 8, 0);
            for (int i = 0; i < 8; ++i) bytes[static_cast<std::size_t>(off + i)] = static_cast<unsigned char>(v >> (8 * i));
            return true;
        };
        if (!g.reloc.empty() && !put(0, g.reloc)) return {};
        for (const auto& r : g.relocs)
            if (!put(r.first, r.second)) return {};
        bool any = false;
        for (unsigned char c : bytes) any = any || c != 0;
        if (any) segs.push_back({ms.dataAddr[g.name], std::move(bytes)});
    }
    // the code
    Bytes code;
    // waiting without JSPI (WasmOptions::unwind): the functions that can reach a call that waits (a system call that
    // can wait, a JavaScript import named "..._wait", one of these functions, or a call through a function value that
    // can reach a function of the table that is one), each rewritten by unwindable
    std::map<std::string, Function> rewritten;
    if (options.unwind && ms.suspends) {
        std::set<std::string> waitImports;
        for (const WasmOptions::Boundary* b : jsImports)
            if (suspendingImport(b->name)) waitImports.insert(b->symbol);
        // a call through a function value reaches only functions of the table whose parameters it gives: no more integer
        // registers than it passes (a plain function made a value is called with the closure's environment last, which
        // it does not read) and float registers of the same widths, in order; it can wait when one of those can
        std::map<std::string, const Function*> byName;
        for (const Function& f : m.funcs) byName[f.name] = &f;
        auto fits = [](const Inst& call, const Function* to) {
            if (!to || to->varIntNamed >= 0 || !call.memArgs.empty()) return true;
            if (static_cast<int>(call.args.size()) < to->params || call.fpWidths.size() < to->fpParamWidths.size()) return false;
            return std::equal(to->fpParamWidths.begin(), to->fpParamWidths.end(), call.fpWidths.begin());
        };
        std::set<std::string> tableWaits;  // the functions of the table that can wait (filled with ms.unwinds below)
        const std::function<bool(const Inst&)> waits = [&](const Inst& in) {
            if (in.op != Op::Call) return false;
            if (in.func.empty()) {
                for (const std::string& n : tableWaits)
                    if (fits(in, byName.count(n) ? byName[n] : nullptr)) return true;
                return false;
            }
            if (in.func == "syscall") return blockingCall(in);
            return waitImports.count(in.func) > 0 || ms.unwinds.count(in.func) > 0;
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (const Function& f : m.funcs) {
                if (ms.unwinds.count(f.name)) continue;
                bool any = false;
                for (const Block& b : f.blocks)
                    for (const Inst& in : b.code) any = any || waits(in);
                if (any) {
                    ms.unwinds.insert(f.name);
                    changed = true;
                }
            }
            for (const std::string& n : tableFuncs)
                if (ms.unwinds.count(n) && tableWaits.insert(n).second) changed = true;
        }
        for (const Function& f : m.funcs)
            if (ms.unwinds.count(f.name)) rewritten[f.name] = unwindable(f, waits);
    }
    const bool unwinding = !ms.unwinds.empty();
    uleb(code, m.funcs.size() + jsImports.size() + options.exports.size() + tableFuncs.size() +
                   (options.entry.empty() ? 0 : 1) + (ms.threads ? 1 : 0) + (ms.waits ? 1 : 0));
    for (const Function& original : m.funcs) {
        auto re = rewritten.find(original.name);
        const Function& f = re == rewritten.end() ? original : re->second;
        FuncWriter w(ms, f);
        if (!w.write(code)) {
            error = ms.error;
            return {};
        }
    }
    // the adapters of JavaScript's functions: the IR's integer and float arguments (C order within each class, as the
    // front end placed them, System V AMD64 ABI 3.2.3) to the JavaScript-facing types, the result back
    for (std::size_t i = 0; i < jsImports.size(); ++i) {
        const WasmOptions::Boundary& b = *jsImports[i];
        const int ints = ms.paramCounts[b.symbol].first;
        Bytes c;
        uleb(c, 0);
        int ii = 0, fi = 0;
        for (char k : b.params) {
            c.push_back(kLocalGet);
            uleb(c, static_cast<std::uint64_t>(k == 'f' || k == 'd' ? ints + fi++ : ii++));
            irToBoundary(c, k);
        }
        c.push_back(kCall);
        uleb(c, rawImport[i]);
        if (b.result == 'v') {
            c.push_back(kI64Const);
            sleb(c, 0);
        } else {
            boundaryToIr(c, b.result);
        }
        if (suspendingImport(b.name)) {  // if (can wait) { the call } else { -38 } (ModuleState::suspends)
            Bytes g;
            uleb(g, 0);
            g.push_back(kGlobalGet);
            uleb(g, kCanWaitGlobal);
            g.push_back(kIf);
            g.push_back(kI64);
            g.insert(g.end(), c.begin() + 1, c.end());
            g.push_back(kElse);
            g.push_back(kI64Const);
            sleb(g, -38);
            g.push_back(kEnd);
            c = g;
        }
        c.push_back(kI64Const);
        sleb(c, 0);
        c.push_back(kEnd);
        uleb(code, c.size());
        code.insert(code.end(), c.begin(), c.end());
    }
    if (ms.waits) {  // the guard of the calls that can wait (ModuleState::suspends)
        Bytes c;
        uleb(c, 0);
        c.push_back(kGlobalGet);
        uleb(c, kCanWaitGlobal);
        c.push_back(kIf);
        c.push_back(kI64);
        for (int k = 0; k < 7; ++k) { c.push_back(kLocalGet); uleb(c, static_cast<std::uint64_t>(k)); }
        c.push_back(kCall);
        uleb(c, ms.syscallWaitIndex);
        c.push_back(kElse);
        for (int k = 0; k < 7; ++k) { c.push_back(kLocalGet); uleb(c, static_cast<std::uint64_t>(k)); }
        c.push_back(kCall);
        uleb(c, ms.syscallIndex);
        c.push_back(kEnd);
        c.push_back(kEnd);
        uleb(code, c.size());
        code.insert(code.end(), c.begin(), c.end());
    }
    // the exports for JavaScript: the JavaScript-facing types to the IR's form, the result back
    std::vector<std::pair<std::string, std::uint32_t>> jsExports;
    for (const WasmOptions::Boundary& b : splitExports) {
        if (!defined.count(b.symbol)) {
            error = "export " + b.name + ": no function " + b.symbol;
            return {};
        }
        Bytes c;
        if (b.result == 's') {  // one i64 local: the second result while the first is cut to 32 bits
            uleb(c, 1);
            uleb(c, 1);
            c.push_back(kI64);
        } else {
            uleb(c, 0);
        }
        int ints = 0;
        for (char k : b.params) ints += k == 'f' || k == 'd' ? 0 : 1;
        const std::pair<int, int> want = ms.paramCounts[b.symbol];
        // the integer-class parameters first, then the float ones (each in C order); a missing one is 0
        int at = 0;
        for (std::size_t k = 0; k < b.params.size(); ++k)
            if (b.params[k] != 'f' && b.params[k] != 'd') {
                if (at++ >= want.first) continue;
                c.push_back(kLocalGet);
                uleb(c, k);
                boundaryToIr(c, b.params[k]);
            }
        for (; at < want.first; ++at) { c.push_back(kI64Const); sleb(c, 0); }
        at = 0;
        for (std::size_t k = 0; k < b.params.size(); ++k)
            if (b.params[k] == 'f' || b.params[k] == 'd') {
                if (at++ >= want.second) continue;
                c.push_back(kLocalGet);
                uleb(c, k);
                boundaryToIr(c, b.params[k]);
            }
        for (; at < want.second; ++at) { c.push_back(kI64Const); sleb(c, 0); }
        (void)ints;
        c.push_back(kCall);
        uleb(c, ms.funcIndex[b.symbol]);
        if (unwinding && ms.unwinds.count(b.symbol)) {
            // the function stopped to wait (unwinding): return at once with zeros of the export's type; the loader
            // calls the export again, with the same arguments, to go on
            c.push_back(kGlobalGet);
            uleb(c, kAsyncStateGlobal);
            c.push_back(kI32Const);
            sleb(c, 1);
            c.push_back(kI32Eq);
            c.push_back(kIf);
            c.push_back(kBlockEmpty);
            auto zero = [&](char k) {
                if (k == 'I') { c.push_back(kI64Const); sleb(c, 0); }
                else if (k == 'f') { c.push_back(kF32Const); for (int z = 0; z < 4; ++z) c.push_back(0); }
                else if (k == 'd') { c.push_back(kF64Const); for (int z = 0; z < 8; ++z) c.push_back(0); }
                else { c.push_back(kI32Const); sleb(c, 0); }
            };
            if (b.result == 's') {
                zero('u');
                zero('u');
            } else if (b.result != 'v') {
                zero(b.result);
            }
            c.push_back(kReturn);
            c.push_back(kEnd);
        }
        if (b.result == 's') {  // the address and the length, both as i32
            const std::uint64_t spare = b.params.size();
            c.push_back(kLocalSet);
            uleb(c, spare);
            c.push_back(kI32WrapI64);
            c.push_back(kLocalGet);
            uleb(c, spare);
            c.push_back(kI32WrapI64);
        } else {
            c.push_back(kDrop);  // the second result
            if (b.result == 'v') c.push_back(kDrop);
            else irToBoundary(c, b.result);
        }
        c.push_back(kEnd);
        uleb(code, c.size());
        code.insert(code.end(), c.begin(), c.end());
        jsExports.push_back({b.name, nextFunc++});
        funcTypes.push_back(ms.type(boundarySig(b)));
    }
    // the forwarding functions the table holds: their first integer and float arguments to the function
    std::vector<std::uint32_t> tableEntries;
    for (const std::string& n : tableFuncs) {
        const std::pair<int, int> pc = ms.paramCounts[n];
        Bytes c;
        uleb(c, 0);
        for (int i = 0; i < pc.first; ++i) {
            c.push_back(kLocalGet);
            uleb(c, static_cast<std::uint64_t>(i));
        }
        for (int i = 0; i < pc.second; ++i) {
            c.push_back(kLocalGet);
            uleb(c, static_cast<std::uint64_t>(ms.maxInts + i));
        }
        c.push_back(kCall);
        uleb(c, ms.funcIndex[n]);
        c.push_back(kEnd);
        uleb(code, c.size());
        code.insert(code.end(), c.begin(), c.end());
        tableEntries.push_back(nextFunc++);
        funcTypes.push_back(indirectType);
    }
    // _start: the initializers, the entry, the finalizers, then exit_group(the entry's result)
    std::uint32_t startIndex = 0;
    if (!options.entry.empty()) {
        if (!defined.count(options.entry)) {
            error = "missing " + options.entry;
            return {};
        }
        std::vector<std::string> inits, finis;
        for (const std::string& n : defined) {
            if (n.compare(0, 12, "__okay_init_") == 0) inits.push_back(n);
            if (n.compare(0, 12, "__okay_fini_") == 0) finis.insert(finis.begin(), n);
        }
        // _start(argc, argv): the loader lays out argv and the environment as Linux does (System V ABI 3.4.1: the
        // argument pointers, 0, the environment pointers, 0), so okay.os's Args and Env read them as on Linux
        Bytes c;
        uleb(c, 1);
        uleb(c, 1);
        c.push_back(kI64);  // local 2: the entry's result
        if (unwinding && ms.unwinds.count(options.entry)) {  // not while rewinding (below: the initializers too)
            c.push_back(kGlobalGet);
            uleb(c, kAsyncStateGlobal);
            c.push_back(kI32Const);
            sleb(c, 2);
            c.push_back(kI32Ne);
            c.push_back(kIf);
            c.push_back(kBlockEmpty);
        }
        // a module with threads: its data written into the shared memory once, here (memory.init, then data.drop)
        for (std::size_t i = 0; ms.threads && i < segs.size(); ++i) {
            c.push_back(kI32Const);
            sleb(c, static_cast<std::int32_t>(segs[i].first));
            c.push_back(kI32Const);
            sleb(c, 0);
            c.push_back(kI32Const);
            sleb(c, static_cast<std::int32_t>(segs[i].second.size()));
            c.push_back(kPrefixFC);
            uleb(c, kMemoryInit);
            uleb(c, i);
            c.push_back(0x00);
            c.push_back(kPrefixFC);
            uleb(c, kDataDrop);
            uleb(c, i);
        }
        // waiting without JSPI: while rewinding, the initializers (and the data) are not done again; main goes on
        const bool mainUnwinds = unwinding && ms.unwinds.count(options.entry) > 0;
        (void)mainUnwinds;
        auto callAll = [&](const std::string& n, bool passArgs = false) {
            const std::pair<int, int> pc = ms.paramCounts[n];
            for (int i = 0; i < pc.first + pc.second; ++i) {
                if (passArgs && i < 2 && i < pc.first) {
                    c.push_back(kLocalGet);
                    uleb(c, static_cast<std::uint64_t>(i));
                    continue;
                }
                c.push_back(kI64Const);
                sleb(c, 0);
            }
            c.push_back(kCall);
            uleb(c, ms.funcIndex[n]);
        };
        for (const std::string& n : inits) {
            callAll(n);
            c.push_back(kDrop);
            c.push_back(kDrop);
        }
        if (mainUnwinds) c.push_back(kEnd);
        callAll(options.entry, true);  // main(argc, argv) as the Linux start code calls it
        c.push_back(kDrop);
        c.push_back(kLocalSet);
        uleb(c, 2);
        if (mainUnwinds) {  // main stopped to wait: _start returns, and the loader calls it again to go on
            c.push_back(kGlobalGet);
            uleb(c, kAsyncStateGlobal);
            c.push_back(kI32Const);
            sleb(c, 1);
            c.push_back(kI32Eq);
            c.push_back(kIf);
            c.push_back(kBlockEmpty);
            c.push_back(kReturn);
            c.push_back(kEnd);
        }
        for (const std::string& n : finis) {
            callAll(n);
            c.push_back(kDrop);
            c.push_back(kDrop);
        }
        c.push_back(kI64Const);
        sleb(c, 231);
        c.push_back(kLocalGet);
        uleb(c, 2);
        for (int i = 0; i < 5; ++i) {
            c.push_back(kI64Const);
            sleb(c, 0);
        }
        c.push_back(kCall);
        uleb(c, ms.syscallIndex);
        c.push_back(kDrop);
        c.push_back(kEnd);
        uleb(code, c.size());
        code.insert(code.end(), c.begin(), c.end());
        startIndex = nextFunc++;
        funcTypes.push_back(ms.type(Sig::i64s(2, 0)));
    }
    // __okay_thread_entry(stack top, entry, argument), what a thread worker calls: its stack pointer, then the entry
    // (a table index) with the argument where okay.thread's entries read it (the first and the fourth integer
    // argument: Lower.cpp SpawnEntry), then exit (this thread) should the entry come back
    std::uint32_t threadEntryIndex = 0;
    if (ms.threads) {
        Bytes c;
        uleb(c, 0);
        c.push_back(kLocalGet);
        uleb(c, 0);
        c.push_back(kGlobalSet);
        uleb(c, kSpGlobal);
        for (int i = 0; i < ms.maxInts + ms.maxFps; ++i) {
            if (i < ms.maxInts && (i == 0 || i == 3)) {
                c.push_back(kLocalGet);
                uleb(c, 2);
            } else {
                c.push_back(kI64Const);
                sleb(c, 0);
            }
        }
        c.push_back(kLocalGet);
        uleb(c, 1);
        c.push_back(kI32WrapI64);
        c.push_back(kCallIndirect);
        uleb(c, indirectType);
        uleb(c, 0);
        c.push_back(kDrop);
        c.push_back(kDrop);
        c.push_back(kI64Const);
        sleb(c, 60);
        for (int i = 0; i < 6; ++i) {
            c.push_back(kI64Const);
            sleb(c, 0);
        }
        c.push_back(kCall);
        uleb(c, ms.syscallIndex);
        c.push_back(kDrop);
        c.push_back(kEnd);
        uleb(code, c.size());
        code.insert(code.end(), c.begin(), c.end());
        threadEntryIndex = nextFunc++;
        funcTypes.push_back(ms.type(Sig::i64s(3, 0)));
    }
    // the sections, in the order 5.5.16 gives
    Bytes out(kMagic, kMagic + 8);
    {
        Bytes b;
        uleb(b, ms.typeList.size());
        for (const Sig& s : ms.typeList) {
            b.push_back(kFuncTypeLead);
            uleb(b, s.params.size());
            b.insert(b.end(), s.params.begin(), s.params.end());
            uleb(b, s.results.size());
            b.insert(b.end(), s.results.begin(), s.results.end());
        }
        section(out, kSecType, b);
    }
    {
        Bytes b;
        uleb(b, imports.size() + (ms.threads ? 1 : 0));
        for (const Import& im : imports) {
            name(b, "env");
            name(b, im.name);
            b.push_back(0x00);
            uleb(b, im.type);
        }
        if (ms.threads) {
            // env.memory: shared (limits flag 3: a maximum, shared), at most 1 GiB
            name(b, "env");
            name(b, "memory");
            b.push_back(0x02);
            b.push_back(0x03);
            uleb(b, (dataEnd + 65535) / 65536);
            uleb(b, kSharedMaxPages);
        }
        section(out, kSecImport, b);
    }
    {
        Bytes b;
        uleb(b, funcTypes.size());
        for (std::uint32_t t : funcTypes) uleb(b, t);
        section(out, kSecFunction, b);
    }
    {
        Bytes b;
        uleb(b, 1);
        b.push_back(kFuncRef);
        b.push_back(0x01);
        uleb(b, tableFuncs.size() + 1);
        uleb(b, tableFuncs.size() + 1);
        section(out, kSecTable, b);
    }
    const std::uint64_t pages = (dataEnd + 65535) / 65536;
    if (!ms.threads) {
        Bytes b;
        uleb(b, 1);
        b.push_back(0x00);
        uleb(b, pages);
        section(out, kSecMemory, b);
    }
    {
        Bytes b;
        uleb(b, (ms.suspends ? 3 : 2) + (unwinding ? 1 : 0));
        b.push_back(kI64);  // the stack pointer
        b.push_back(0x01);
        b.push_back(kI64Const);
        sleb(b, static_cast<std::int64_t>(stackTop));
        b.push_back(kEnd);
        b.push_back(kI64);  // the thread pointer
        b.push_back(0x01);
        b.push_back(kI64Const);
        sleb(b, 0);
        b.push_back(kEnd);
        if (ms.suspends) {  // can a call wait now (ModuleState::suspends): 0 until the loader says so
            b.push_back(kI32);
            b.push_back(0x01);
            b.push_back(kI32Const);
            sleb(b, 0);
            b.push_back(kEnd);
        }
        if (unwinding) {  // 0 running, 1 unwinding, 2 rewinding (ModuleState::unwinds)
            b.push_back(kI32);
            b.push_back(0x01);
            b.push_back(kI32Const);
            sleb(b, 0);
            b.push_back(kEnd);
        }
        section(out, kSecGlobal, b);
    }
    {
        Bytes b;
        std::vector<std::pair<std::string, std::uint32_t>> ex;
        ex.push_back({"memory", 0xFFFFFFFFu});
        if (!options.entry.empty()) ex.push_back({"_start", startIndex});
        if (ms.threads) ex.push_back({"__okay_thread_entry", threadEntryIndex});
        for (const auto& e : jsExports) ex.push_back(e);
        // the heap, for the loader to put a JavaScript string into memory for an export that takes a string_view
        bool strings = false;
        for (const WasmOptions::Boundary& bd : options.exports)
            strings = strings || bd.params.find_first_of("sbBhHwWlLFDS") != std::string::npos ||
                      bd.result == 'S';  // strings, slices, structs
        if (strings && defined.count("okay.mem.Alloc") && defined.count("okay.mem.Free")) {
            ex.push_back({"__okay_alloc", ms.funcIndex["okay.mem.Alloc"]});
            ex.push_back({"__okay_free", ms.funcIndex["okay.mem.Free"]});
        }
        uleb(b, ex.size() + 1 + (ms.suspends ? 1 : 0) + (unwinding ? 1 : 0));
        if (ms.suspends) {
            name(b, "__okay_can_wait");
            b.push_back(0x03);
            uleb(b, kCanWaitGlobal);
        }
        if (unwinding) {
            name(b, "__okay_async_state");
            b.push_back(0x03);
            uleb(b, kAsyncStateGlobal);
        }
        for (const auto& e : ex) {
            name(b, e.first);
            if (e.second == 0xFFFFFFFFu) {
                b.push_back(0x02);
                uleb(b, 0);
            } else {
                b.push_back(0x00);
                uleb(b, e.second);
            }
        }
        name(b, "__okay_table");  // JavaScript calls a function value through it
        b.push_back(0x01);
        uleb(b, 0);
        section(out, kSecExport, b);
    }
    if (!tableFuncs.empty()) {
        Bytes b;
        uleb(b, 1);
        uleb(b, 0);  // active, table 0, an offset expression and function indexes
        b.push_back(kI32Const);
        sleb(b, 1);
        b.push_back(kEnd);
        uleb(b, tableEntries.size());
        for (std::uint32_t i : tableEntries) uleb(b, i);
        section(out, kSecElement, b);
    }
    {
        Bytes b;
        uleb(b, segs.size());
        section(out, kSecDataCount, b);
    }
    if (options.lines) {  // the rows' offsets in the file: the code section's contents start after its id and size
        Bytes size;
        uleb(size, code.size());
        const std::uint32_t at = static_cast<std::uint32_t>(out.size() + 1 + size.size());
        for (Image::LineRow r : ms.rows) {
            r.addr += at;
            options.lines->push_back(r);
        }
    }
    section(out, kSecCode, code);
    {
        Bytes b;
        uleb(b, segs.size());
        for (const auto& s : segs) {
            if (ms.threads) {
                uleb(b, 1);  // passive: _start writes it (each thread's instantiation must not write it again)
            } else {
                uleb(b, 0);
                b.push_back(kI32Const);
                sleb(b, static_cast<std::int32_t>(s.first));
                b.push_back(kEnd);
            }
            uleb(b, s.second.size());
            b.insert(b.end(), s.second.begin(), s.second.end());
        }
        section(out, kSecData, b);
    }
    // "okay.js": the JavaScript boundary as the loader needs it, one line each: "export" or "import", the name, the
    // parameter kinds and the result kind (WasmOptions::Boundary; 's' a string_view the loader turns into a string),
    // then the name of each struct ('S') in order
    if (!options.exports.empty() || !options.imports.empty()) {
        std::string text;
        auto line = [&](const char* what, const WasmOptions::Boundary& bd) {
            text += std::string(what) + " " + bd.name + " " + (bd.params.empty() ? "-" : bd.params) + " " +
                    std::string(1, bd.result);
            for (const std::string& n : bd.structNames) text += " " + n;
            text += "\n";
        };
        for (const WasmOptions::Boundary& bd : options.exports) line("export", bd);
        for (const WasmOptions::Boundary& bd : options.imports) line("import", bd);
        Bytes b;
        name(b, "okay.js");
        b.insert(b.end(), text.begin(), text.end());
        section(out, kSecCustom, b);
    }
    // "okay.structs": the C layout of each struct that crosses (WasmOptions::structs)
    if (!options.structs.empty()) {
        Bytes b;
        name(b, "okay.structs");
        b.insert(b.end(), options.structs.begin(), options.structs.end());
        section(out, kSecCustom, b);
    }
    // "okay.threads": a module with threads imports its memory, so the loader makes it, this many pages to start (u32)
    if (ms.threads) {
        Bytes b;
        name(b, "okay.threads");
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<unsigned char>(pages >> (8 * i)));
        section(out, kSecCustom, b);
    }
    // the "name" custom section (Core Specification appendix 7.4): function names for the browser's stack traces
    {
        Bytes names;
        std::vector<std::pair<std::uint32_t, std::string>> fns;
        for (const auto& kv : ms.funcIndex) fns.push_back({kv.second, kv.first});
        fns.push_back({ms.syscallIndex, "syscall"});
        if (ms.waits) fns.push_back({ms.syscallWaitIndex, "syscall_wait"});
        if (!options.entry.empty()) fns.push_back({startIndex, "_start"});
        std::sort(fns.begin(), fns.end());
        Bytes sub;
        uleb(sub, fns.size());
        for (const auto& f : fns) {
            uleb(sub, f.first);
            name(sub, f.second);
        }
        name(names, "name");
        names.push_back(1);  // the function names subsection
        uleb(names, sub.size());
        names.insert(names.end(), sub.begin(), sub.end());
        section(out, kSecCustom, names);
    }
    return out;
}

}  // namespace wasm
}  // namespace okaycodegen
