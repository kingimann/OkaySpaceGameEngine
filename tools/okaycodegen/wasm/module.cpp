// OkayCodegen's wasm32 target (wasm/module.hpp): the IR to a WebAssembly module. Our own code, written from the
// WebAssembly Core Specification 2.0 and Ramsey's "Beyond Relooper" (ICFP 2022) for the structured control flow; the
// dominators from Cooper, Harvey and Kennedy, "A Simple, Fast Dominance Algorithm" (2001).
#include "wasm/module.hpp"

#include "obj/image.hpp"
#include "wasm/binary.hpp"

#include <algorithm>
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
const int kTpGlobal = 1;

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
    if (b.result != 'v') s.results.push_back(boundaryType(b.result));
    return s;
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
    std::map<Sig, std::uint32_t> types;
    std::vector<Sig> typeList;
    std::map<std::string, std::uint32_t> funcIndex;  // IR name (or import name) to wasm function index
    std::map<std::string, std::pair<int, int>> paramCounts;  // defined functions: integer and float parameters
    std::map<std::string, std::uint32_t> tableIndex;  // functions whose address is taken
    std::map<std::string, std::uint64_t> dataAddr;    // globals
    std::uint32_t syscallIndex = 0;
    // calls through a function value: every one has the same type, MAXI integer and MAXF float arguments (missing ones
    // 0), and reaches the function through a forwarding function of that type (so a function value called with fewer
    // or more arguments than its function takes, as a closure's unused env, still works)
    int maxInts = 0, maxFps = 0;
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

// ---- One function's code

class FuncWriter {
public:
    FuncWriter(ModuleState& ms, const Function& f) : ms_(ms), f_(f) {}

    bool write(Bytes& body);

private:
    ModuleState& ms_;
    const Function& f_;
    Bytes code_;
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
    enum Cls : unsigned char { kInt = 0, kF64Cls = 1, kF32Cls = 2 };
    std::vector<unsigned char> cls_;
    std::uint32_t nInt_ = 0, nF64_ = 0, nF32_ = 0;  // how many locals the other values share, per class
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
    std::uint32_t t(int i) const { return scratchBase_ + 2 + static_cast<std::uint32_t>(i); }
    std::uint32_t pc() const { return scratchBase_ + 5; }
    std::uint32_t dtmp() const { return scratchBase_ + 6; }
    std::uint32_t stmp() const { return scratchBase_ + 7; }

    void op(unsigned char b) { code_.push_back(b); }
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
        if (dst < 0) {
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
        u(ms_.syscallIndex);
        set(in.dst);
        if (in.b.kind == Operand::Kind::Reg) { i64c(0); set(in.b.reg); }
        return true;
    }
    std::string kind;
    int width = 0;
    if (isAtomic(fn, kind, width)) {
        // One thread: an atomic operation is the plain one (wasm threads are a later step).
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

bool FuncWriter::emitInst(const Inst& in) {
    if (in.op == Op::Vec) return refuse("a SIMD vector instruction (wasm SIMD is a later step)");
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
    for (const Inst& in : f_.blocks[static_cast<std::size_t>(x)].code) {
        if (terminatesBlock(in.op)) {
            term = &in;
            return true;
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
        get(term->a);
        i64c(0);
        op(kI64Ne);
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
            get(term->a);
            i64c(0);
            op(kI64Ne);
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
    for (const Block& b : f_.blocks)
        for (const Inst& in : b.code) {
            const bool cmp = in.op == Op::Ceq || in.op == Op::Cne || in.op == Op::Clt || in.op == Op::Cle ||
                             in.op == Op::Cgt || in.op == Op::Cge;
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
    std::uint32_t next[3] = {1, 0, 0};
    std::vector<std::pair<int, std::uint32_t>> active[3];  // (end, colour)
    std::vector<std::uint32_t> freeLocals[3];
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
    // the i64 locals, then the f64 ones, then the f32 ones
    const std::uint32_t start[3] = {base, base + nInt_, base + nInt_ + nF64_};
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
    frameSize_ = (cursor + 15) / 16 * 16;
    classify();
    shareLocals();
    scratchBase_ = static_cast<std::uint32_t>(f_.params + nfp_) + nInt_ + nF64_ + nF32_;
    if (!analyze()) return false;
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
    if (!order_.empty()) {
        if (dispatch_) {
            if (!emitDispatch()) return false;
        } else if (!doTree(order_[0])) {
            return false;
        }
    }
    op(kUnreachable);  // every path returned; the function's two results are never made here
    op(kEnd);
    // the local declarations: the values that are not parameters, then the scratch locals
    Bytes locals;
    uleb(locals, 7);
    uleb(locals, nInt_);  // the values' shared locals per class
    locals.push_back(kI64);
    uleb(locals, nF64_);
    locals.push_back(kF64);
    uleb(locals, nF32_);
    locals.push_back(kF32);
    uleb(locals, 5);  // fb, saved sp, t0, t1, t2
    locals.push_back(kI64);
    uleb(locals, 1);
    locals.push_back(kI32);  // pc
    uleb(locals, 1);
    locals.push_back(kF64);
    uleb(locals, 1);
    locals.push_back(kF32);
    // with the values first, the scratch locals start at params + nfp + the shared ones (scratchBase_)
    Bytes fn;
    fn.insert(fn.end(), locals.begin(), locals.end());
    fn.insert(fn.end(), code_.begin(), code_.end());
    uleb(body, fn.size());
    body.insert(body.end(), fn.begin(), fn.end());
    return true;
}

}  // namespace

std::vector<unsigned char> wasmModule(const Module& m, std::string& error, const WasmOptions& options) {
    ModuleState ms;
    // imports: the system call first, then JavaScript's functions
    const std::uint32_t syscallType = ms.type(Sig::i64s(7, 1));
    std::uint32_t nextFunc = 0;
    ms.syscallIndex = nextFunc++;
    struct Import {
        std::string name;
        std::uint32_t type;
    };
    std::vector<Import> imports;
    imports.push_back({"syscall", syscallType});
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
    for (const WasmOptions::Boundary& b : options.imports) {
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
    // the code
    Bytes code;
    uleb(code, m.funcs.size() + jsImports.size() + options.exports.size() + tableFuncs.size() +
                   (options.entry.empty() ? 0 : 1));
    for (const Function& f : m.funcs) {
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
        c.push_back(kI64Const);
        sleb(c, 0);
        c.push_back(kEnd);
        uleb(code, c.size());
        code.insert(code.end(), c.begin(), c.end());
    }
    // the exports for JavaScript: the JavaScript-facing types to the IR's form, the result back
    std::vector<std::pair<std::string, std::uint32_t>> jsExports;
    for (const WasmOptions::Boundary& b : options.exports) {
        if (!defined.count(b.symbol)) {
            error = "export " + b.name + ": no function " + b.symbol;
            return {};
        }
        Bytes c;
        uleb(c, 0);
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
        c.push_back(kDrop);  // the second result
        if (b.result == 'v') c.push_back(kDrop);
        else irToBoundary(c, b.result);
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
        callAll(options.entry, true);  // main(argc, argv) as the Linux start code calls it
        c.push_back(kDrop);
        c.push_back(kLocalSet);
        uleb(c, 2);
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
        uleb(b, imports.size());
        for (const Import& im : imports) {
            name(b, "env");
            name(b, im.name);
            b.push_back(0x00);
            uleb(b, im.type);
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
    {
        Bytes b;
        uleb(b, 1);
        b.push_back(0x00);
        uleb(b, pages);
        section(out, kSecMemory, b);
    }
    {
        Bytes b;
        uleb(b, 2);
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
        section(out, kSecGlobal, b);
    }
    {
        Bytes b;
        std::vector<std::pair<std::string, std::uint32_t>> ex;
        ex.push_back({"memory", 0xFFFFFFFFu});
        if (!options.entry.empty()) ex.push_back({"_start", startIndex});
        for (const auto& e : jsExports) ex.push_back(e);
        uleb(b, ex.size() + 1);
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
    {
        Bytes b;
        uleb(b, segs.size());
        section(out, kSecDataCount, b);
    }
    section(out, kSecCode, code);
    {
        Bytes b;
        uleb(b, segs.size());
        for (const auto& s : segs) {
            uleb(b, 0);
            b.push_back(kI32Const);
            sleb(b, static_cast<std::int32_t>(s.first));
            b.push_back(kEnd);
            uleb(b, s.second.size());
            b.insert(b.end(), s.second.begin(), s.second.end());
        }
        section(out, kSecData, b);
    }
    // the "name" custom section (Core Specification appendix 7.4): function names for the browser's stack traces
    {
        Bytes names;
        std::vector<std::pair<std::uint32_t, std::string>> fns;
        for (const auto& kv : ms.funcIndex) fns.push_back({kv.second, kv.first});
        fns.push_back({ms.syscallIndex, "syscall"});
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
