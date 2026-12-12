// Our own WebAssembly validator (wasm/validate.hpp), written from the WebAssembly Core Specification 2.0: the binary
// format of chapter 5, the validation rules of chapter 3 and the operand-stack algorithm of appendix 7.3 ("Validation
// Algorithm"), in our own code and structure.
#include "wasm/validate.hpp"

#include "wasm/binary.hpp"

#include <set>

namespace okaycodegen {
namespace wasm {

namespace {

const unsigned char kUnknown = 0;  // a value type the stack does not know (after unreachable code)

struct FuncType {
    std::vector<unsigned char> params, results;
};
struct GlobalType {
    unsigned char type;
    bool mut;
};

class Reader {
public:
    Reader(const std::vector<unsigned char>& b, std::size_t at, std::size_t end) : b_(b), at_(at), end_(end) {}
    bool ok() const { return why_.empty(); }
    const std::string& why() const { return why_; }
    std::size_t at() const { return at_; }
    std::size_t end() const { return end_; }
    bool done() const { return at_ >= end_; }
    void fail(const std::string& w) {
        if (why_.empty()) why_ = "at byte " + std::to_string(at_) + ": " + w;
        at_ = end_;
    }
    unsigned char byte() {
        if (at_ >= end_) {
            fail("unexpected end");
            return 0;
        }
        return b_[at_++];
    }
    std::uint64_t u(int bits = 32) {
        std::uint64_t v = 0;
        int shift = 0;
        for (int n = 0;; ++n) {
            const unsigned char c = byte();
            if (!ok()) return 0;
            if (n >= (bits + 6) / 7) {
                fail("a LEB128 number too long");
                return 0;
            }
            v |= static_cast<std::uint64_t>(c & 0x7F) << shift;
            shift += 7;
            if (!(c & 0x80)) break;
        }
        if (bits < 64 && (v >> bits) != 0) fail("a LEB128 number too large");
        return v;
    }
    std::int64_t s(int bits) {
        std::int64_t v = 0;
        int shift = 0;
        unsigned char c = 0;
        for (int n = 0;; ++n) {
            c = byte();
            if (!ok()) return 0;
            if (n >= (bits + 6) / 7) {
                fail("a signed LEB128 number too long");
                return 0;
            }
            v |= static_cast<std::int64_t>(static_cast<std::uint64_t>(c & 0x7F) << shift);
            shift += 7;
            if (!(c & 0x80)) break;
        }
        if (shift < 64 && (c & 0x40)) v |= static_cast<std::int64_t>(~0ull << shift);
        return v;
    }
    std::string name() {
        const std::uint64_t n = u();
        if (n > end_ - at_) {
            fail("a name past the end");
            return "";
        }
        std::string r(b_.begin() + static_cast<std::ptrdiff_t>(at_), b_.begin() + static_cast<std::ptrdiff_t>(at_ + n));
        at_ += n;
        return r;
    }
    void skip(std::size_t n) {
        if (n > end_ - at_) fail("past the end");
        else at_ += n;
    }

private:
    const std::vector<unsigned char>& b_;
    std::size_t at_, end_;
    std::string why_;
};

bool isValType(unsigned char t) { return t == kI32 || t == kI64 || t == kF32 || t == kF64 || t == kV128; }

struct ModuleInfo {
    std::vector<FuncType> types;
    std::vector<std::uint32_t> funcs;  // type of each function (imports first)
    std::vector<GlobalType> globals;
    std::size_t importedGlobals = 0;
    std::size_t importedFuncs = 0;
    std::size_t tables = 0;
    std::size_t memories = 0;
    bool haveDataCount = false;
    std::uint64_t dataCount = 0;
};

// Appendix 7.3: the operand stack and the control stack of one function body.
class BodyChecker {
public:
    BodyChecker(const ModuleInfo& m, Reader& r, std::vector<unsigned char> locals, const FuncType& ft)
        : m_(m), r_(r), locals_(std::move(locals)), ft_(ft) {}

    bool run();

private:
    struct Frame {
        unsigned char opcode;
        std::vector<unsigned char> start, end;
        std::size_t height;
        bool unreachable;
    };
    const ModuleInfo& m_;
    Reader& r_;
    std::vector<unsigned char> locals_;
    const FuncType& ft_;
    std::vector<unsigned char> vals_;
    std::vector<Frame> ctrls_;

    void fail(const std::string& w) { r_.fail(w); }
    void push(unsigned char t) { vals_.push_back(t); }
    unsigned char pop() {
        if (ctrls_.empty()) {
            fail("no frame");
            return kUnknown;
        }
        if (vals_.size() == ctrls_.back().height) {
            if (ctrls_.back().unreachable) return kUnknown;
            fail("the operand stack is empty");
            return kUnknown;
        }
        const unsigned char t = vals_.back();
        vals_.pop_back();
        return t;
    }
    unsigned char pop(unsigned char expect) {
        const unsigned char t = pop();
        if (t != expect && t != kUnknown && expect != kUnknown) fail("a value of the wrong type");
        return t == kUnknown ? expect : t;
    }
    void pushAll(const std::vector<unsigned char>& ts) {
        for (unsigned char t : ts) push(t);
    }
    void popAll(const std::vector<unsigned char>& ts) {
        for (std::size_t i = ts.size(); i-- > 0;) pop(ts[i]);
    }
    void pushCtrl(unsigned char opcode, std::vector<unsigned char> in, std::vector<unsigned char> out) {
        ctrls_.push_back(Frame{opcode, in, std::move(out), vals_.size(), false});
        pushAll(in);
    }
    Frame popCtrl() {
        if (ctrls_.empty()) {
            fail("end with no open block");
            return Frame{0, {}, {}, 0, false};
        }
        Frame f = ctrls_.back();
        popAll(f.end);
        if (vals_.size() != f.height) fail("values left on the stack at the end of a block");
        ctrls_.pop_back();
        return f;
    }
    const std::vector<unsigned char>& labelTypes(const Frame& f) { return f.opcode == kLoop ? f.start : f.end; }
    void unreachable() {
        vals_.resize(ctrls_.back().height);
        ctrls_.back().unreachable = true;
    }
    bool blockType(std::vector<unsigned char>& in, std::vector<unsigned char>& out) {
        // 5.4.1: 0x40, a value type, or a type index as a positive signed 33-bit number
        const std::size_t save = r_.at();
        const unsigned char c = r_.byte();
        if (c == kBlockEmpty) return true;
        if (isValType(c)) {
            out.push_back(c);
            return true;
        }
        (void)save;
        if (!(c & 0x80) && (c & 0x40)) {
            fail("a block type that is neither empty, a value type nor a type index");
            return false;
        }
        // a type index: a positive signed 33-bit number from this byte
        std::int64_t idx = c & 0x7F;
        int shift = 7;
        unsigned char b = c;
        while (b & 0x80) {
            b = r_.byte();
            idx |= static_cast<std::int64_t>(b & 0x7F) << shift;
            shift += 7;
            if (shift > 35) {
                fail("a block type too long");
                return false;
            }
        }
        if (idx < 0 || static_cast<std::size_t>(idx) >= m_.types.size()) {
            fail("a block type index out of range");
            return false;
        }
        in = m_.types[static_cast<std::size_t>(idx)].params;
        out = m_.types[static_cast<std::size_t>(idx)].results;
        return true;
    }
    std::uint32_t label() {
        const std::uint64_t l = r_.u();
        if (l >= ctrls_.size()) fail("a branch label out of range");
        return static_cast<std::uint32_t>(l);
    }
    void memarg(int natural) {
        const std::uint64_t align = r_.u();
        r_.u();  // offset
        if (m_.memories == 0) fail("a memory instruction with no memory");
        if ((1ull << (align > 63 ? 63 : align)) > static_cast<std::uint64_t>(natural)) fail("alignment over the natural one");
    }
    unsigned char localType(std::uint64_t i) {
        if (i >= locals_.size()) {
            fail("a local index out of range");
            return kUnknown;
        }
        return locals_[static_cast<std::size_t>(i)];
    }
    void unop(unsigned char in, unsigned char out) {
        pop(in);
        push(out);
    }
    void binop(unsigned char in, unsigned char out) {
        pop(in);
        pop(in);
        push(out);
    }
    bool numeric(unsigned char op);
    bool vector(std::uint64_t sub);
};

bool BodyChecker::numeric(unsigned char op) {
    if (op == kI32Eqz) unop(kI32, kI32);
    else if (op >= kI32Eq && op <= kI32GeU) binop(kI32, kI32);
    else if (op == kI64Eqz) unop(kI64, kI32);
    else if (op >= kI64Eq && op <= kI64GeU) binop(kI64, kI32);
    else if (op >= kF32Eq && op <= kF32Ge) binop(kF32, kI32);
    else if (op >= kF64Eq && op <= kF64Ge) binop(kF64, kI32);
    else if (op >= kI32Clz && op <= kI32Popcnt) unop(kI32, kI32);
    else if (op >= kI32Add && op <= kI32Rotr) binop(kI32, kI32);
    else if (op >= kI64Clz && op <= kI64Popcnt) unop(kI64, kI64);
    else if (op >= kI64Add && op <= kI64Rotr) binop(kI64, kI64);
    else if (op >= 0x8B && op <= 0x91) unop(kF32, kF32);
    else if (op >= 0x92 && op <= 0x98) binop(kF32, kF32);
    else if (op >= 0x99 && op <= 0x9F) unop(kF64, kF64);
    else if (op >= 0xA0 && op <= 0xA6) binop(kF64, kF64);
    else if (op >= 0xA7 && op <= 0xBF) {
        // 5.4.5's conversions, in opcode order: (operand, result)
        static const unsigned char conv[25][2] = {
            {kI64, kI32}, {kF32, kI32}, {kF32, kI32}, {kF64, kI32}, {kF64, kI32}, {kI32, kI64}, {kI32, kI64},
            {kF32, kI64}, {kF32, kI64}, {kF64, kI64}, {kF64, kI64}, {kI32, kF32}, {kI32, kF32}, {kI64, kF32},
            {kI64, kF32}, {kF64, kF32}, {kI32, kF64}, {kI32, kF64}, {kI64, kF64}, {kI64, kF64}, {kF32, kF64},
            {kF32, kI32}, {kF64, kI64}, {kI32, kF32}, {kI64, kF64}};
        unop(conv[op - 0xA7][0], conv[op - 0xA7][1]);
    } else if (op == kI32Extend8S || op == kI32Extend16S) unop(kI32, kI32);
    else if (op >= kI64Extend8S && op <= kI64Extend32S) unop(kI64, kI64);
    else return false;
    return true;
}

// 5.4.8 and 3.3.3: the vector instructions OkayCodegen writes (binary.hpp's OpcodeFD), each with its immediates.
bool BodyChecker::vector(std::uint64_t sub) {
    auto laneIdx = [&](int lanes) {
        if (r_.byte() >= lanes) fail("a lane index out of range");
    };
    auto un = [&]() { unop(kV128, kV128); };
    auto bin = [&]() { binop(kV128, kV128); };
    switch (sub) {
    case kV128Load: memarg(16); unop(kI32, kV128); return true;
    case kV128Store: memarg(16); pop(kV128); pop(kI32); return true;
    case kV128Const: r_.skip(16); push(kV128); return true;
    case kI8x16Shuffle:
        for (int i = 0; i < 16; ++i)
            if (r_.byte() >= 32) fail("a shuffle lane index out of range");
        bin();
        return true;
    case kI8x16Splat: case kI16x8Splat: case kI32x4Splat: unop(kI32, kV128); return true;
    case kI64x2Splat: unop(kI64, kV128); return true;
    case kF32x4Splat: unop(kF32, kV128); return true;
    case kF64x2Splat: unop(kF64, kV128); return true;
    case kI8x16ExtractLaneS: case kI8x16ExtractLaneU: laneIdx(16); unop(kV128, kI32); return true;
    case kI16x8ExtractLaneS: case kI16x8ExtractLaneU: laneIdx(8); unop(kV128, kI32); return true;
    case kI32x4ExtractLane: laneIdx(4); unop(kV128, kI32); return true;
    case kI64x2ExtractLane: laneIdx(2); unop(kV128, kI64); return true;
    case kF32x4ExtractLane: laneIdx(4); unop(kV128, kF32); return true;
    case kF64x2ExtractLane: laneIdx(2); unop(kV128, kF64); return true;
    case kI8x16ReplaceLane: laneIdx(16); pop(kI32); unop(kV128, kV128); return true;
    case kI16x8ReplaceLane: laneIdx(8); pop(kI32); unop(kV128, kV128); return true;
    case kI32x4ReplaceLane: laneIdx(4); pop(kI32); unop(kV128, kV128); return true;
    case kI64x2ReplaceLane: laneIdx(2); pop(kI64); unop(kV128, kV128); return true;
    case kF32x4ReplaceLane: laneIdx(4); pop(kF32); unop(kV128, kV128); return true;
    case kF64x2ReplaceLane: laneIdx(2); pop(kF64); unop(kV128, kV128); return true;
    case kV128Not: un(); return true;
    case kV128And: case kV128AndNot: case kV128Or: case kV128Xor: bin(); return true;
    case kV128Bitselect: pop(kV128); bin(); return true;
    case kV128AnyTrue: case kI8x16AllTrue: case kI16x8AllTrue: case kI32x4AllTrue: case kI64x2AllTrue:
        unop(kV128, kI32);
        return true;
    case kI8x16Shl: case kI8x16ShrS: case kI8x16ShrU: case kI16x8Shl: case kI16x8ShrS: case kI16x8ShrU:
    case kI32x4Shl: case kI32x4ShrS: case kI32x4ShrU: case kI64x2Shl: case kI64x2ShrS: case kI64x2ShrU:
        pop(kI32);
        un();
        return true;
    case kI8x16Abs: case kI8x16Neg: case kI16x8Abs: case kI16x8Neg: case kI32x4Abs: case kI32x4Neg: case kI64x2Abs:
    case kI64x2Neg: case kF32x4Abs: case kF32x4Neg: case kF32x4Sqrt: case kF64x2Abs: case kF64x2Neg: case kF64x2Sqrt:
    case kI32x4TruncSatF32x4S: case kF32x4ConvertI32x4S: case kF32x4ConvertI32x4U:
        un();
        return true;
    case kI8x16Add: case kI8x16Sub: case kI8x16MinS: case kI8x16MinU: case kI8x16MaxS: case kI8x16MaxU:
    case kI16x8Add: case kI16x8Sub: case kI16x8Mul: case kI16x8MinS: case kI16x8MinU: case kI16x8MaxS: case kI16x8MaxU:
    case kI32x4Add: case kI32x4Sub: case kI32x4Mul: case kI32x4MinS: case kI32x4MinU: case kI32x4MaxS: case kI32x4MaxU:
    case kI64x2Add: case kI64x2Sub: case kI64x2Mul: case kI64x2Eq: case kI64x2Ne: case kI64x2LtS: case kI64x2GtS:
    case kI64x2LeS: case kI64x2GeS: case kF32x4Add: case kF32x4Sub: case kF32x4Mul: case kF32x4Div: case kF32x4Pmin:
    case kF32x4Pmax: case kF64x2Add: case kF64x2Sub: case kF64x2Mul: case kF64x2Div: case kF64x2Pmin: case kF64x2Pmax:
        bin();
        return true;
    default:
        if (sub >= kI8x16Eq && sub <= kF64x2Eq + 5) {  // every lane compare: 0x23..0x4C
            bin();
            return true;
        }
        return false;
    }
}

bool BodyChecker::run() {
    pushCtrl(kBlock, {}, ft_.results);
    while (r_.ok() && !ctrls_.empty()) {
        const unsigned char op = r_.byte();
        if (!r_.ok()) break;
        switch (op) {
        case kUnreachable: unreachable(); break;
        case kNop: break;
        case kBlock:
        case kLoop:
        case kIf: {
            std::vector<unsigned char> in, out;
            if (!blockType(in, out)) break;
            if (op == kIf) pop(kI32);
            popAll(in);
            pushCtrl(op, in, out);
            break;
        }
        case kElse: {
            if (ctrls_.empty() || ctrls_.back().opcode != kIf) {
                fail("else without if");
                break;
            }
            Frame f = popCtrl();
            pushCtrl(kElse, f.start, f.end);
            break;
        }
        case kEnd: {
            Frame f = popCtrl();
            // an `if` with no else must give back what it took (its two types are the same)
            if (f.opcode == kIf && f.start != f.end) fail("an if without else whose types differ");
            pushAll(f.end);
            break;
        }
        case kBr: {
            const std::uint32_t l = label();
            if (!r_.ok()) break;
            popAll(labelTypes(ctrls_[ctrls_.size() - 1 - l]));
            unreachable();
            break;
        }
        case kBrIf: {
            const std::uint32_t l = label();
            if (!r_.ok()) break;
            pop(kI32);
            const auto ts = labelTypes(ctrls_[ctrls_.size() - 1 - l]);
            popAll(ts);
            pushAll(ts);
            break;
        }
        case kBrTable: {
            const std::uint64_t n = r_.u();
            if (n > r_.end() - r_.at()) {
                fail("a br_table past the end");
                break;
            }
            std::vector<std::uint32_t> ls;
            for (std::uint64_t i = 0; i < n && r_.ok(); ++i) ls.push_back(label());
            const std::uint32_t def = label();
            if (!r_.ok()) break;
            pop(kI32);
            const auto arity = labelTypes(ctrls_[ctrls_.size() - 1 - def]).size();
            for (std::uint32_t l : ls) {
                const auto ts = labelTypes(ctrls_[ctrls_.size() - 1 - l]);
                if (ts.size() != arity) fail("br_table labels of different arity");
                // checked against a copy of the stack: each label's types must be there
                std::vector<unsigned char> save = vals_;
                popAll(ts);
                vals_ = save;
            }
            popAll(labelTypes(ctrls_[ctrls_.size() - 1 - def]));
            unreachable();
            break;
        }
        case kReturn:
            popAll(ft_.results);
            unreachable();
            break;
        case kCall: {
            const std::uint64_t fi = r_.u();
            if (fi >= m_.funcs.size()) {
                fail("a call of a function that does not exist");
                break;
            }
            const FuncType& t = m_.types[m_.funcs[static_cast<std::size_t>(fi)]];
            popAll(t.params);
            pushAll(t.results);
            break;
        }
        case kCallIndirect: {
            const std::uint64_t ti = r_.u();
            const std::uint64_t table = r_.u();
            if (ti >= m_.types.size()) {
                fail("call_indirect of a type that does not exist");
                break;
            }
            if (table >= m_.tables) {
                fail("call_indirect through a table that does not exist");
                break;
            }
            pop(kI32);
            popAll(m_.types[static_cast<std::size_t>(ti)].params);
            pushAll(m_.types[static_cast<std::size_t>(ti)].results);
            break;
        }
        case kDrop: pop(); break;
        case kSelect: {
            pop(kI32);
            const unsigned char t1 = pop();
            const unsigned char t2 = pop();
            if (t1 != kUnknown && t2 != kUnknown && t1 != t2) fail("select of two types");
            push(t1 == kUnknown ? t2 : t1);
            break;
        }
        case kLocalGet: push(localType(r_.u())); break;
        case kLocalSet: pop(localType(r_.u())); break;
        case kLocalTee: {
            const unsigned char t = localType(r_.u());
            pop(t);
            push(t);
            break;
        }
        case kGlobalGet:
        case kGlobalSet: {
            const std::uint64_t g = r_.u();
            if (g >= m_.globals.size()) {
                fail("a global that does not exist");
                break;
            }
            const GlobalType& gt = m_.globals[static_cast<std::size_t>(g)];
            if (op == kGlobalGet) push(gt.type);
            else {
                if (!gt.mut) fail("global.set of a constant global");
                pop(gt.type);
            }
            break;
        }
        case kMemorySize:
        case kMemoryGrow:
            if (r_.byte() != 0) fail("memory index not 0");
            if (m_.memories == 0) fail("no memory");
            if (op == kMemoryGrow) pop(kI32);
            push(kI32);
            break;
        case kI32Const: r_.s(32); push(kI32); break;
        case kI64Const: r_.s(64); push(kI64); break;
        case kF32Const: r_.skip(4); push(kF32); break;
        case kF64Const: r_.skip(8); push(kF64); break;
        case kPrefixFE: {
            // the threads proposal's atomics OkayCodegen writes (binary.hpp's OpcodeFE): the alignment must be exact
            const std::uint64_t sub = r_.u();
            auto mem = [&](int width) {
                const std::uint64_t align = r_.u();
                r_.u();
                if (m_.memories == 0) fail("an atomic access with no memory");
                if ((1ull << (align > 63 ? 63 : align)) != static_cast<std::uint64_t>(width)) fail("an atomic access not aligned to its width");
            };
            auto width = [&](unsigned w1, unsigned w2, unsigned w4, unsigned w8) {
                return sub == w1 ? 1 : sub == w2 ? 2 : sub == w4 ? 4 : sub == w8 ? 8 : 0;
            };
            int w;
            if (sub == kAtomicFence) {
                if (r_.byte() != 0) fail("atomic.fence without its 0 byte");
            } else if ((w = width(kI64AtomicLoad8U, kI64AtomicLoad16U, kI64AtomicLoad32U, kI64AtomicLoad)) != 0) {
                mem(w);
                unop(kI32, kI64);
            } else if ((w = width(kI64AtomicStore8, kI64AtomicStore16, kI64AtomicStore32, kI64AtomicStore)) != 0) {
                mem(w);
                pop(kI64);
                pop(kI32);
            } else if ((w = width(kI64AtomicRmw8AddU, kI64AtomicRmw16AddU, kI64AtomicRmw32AddU, kI64AtomicRmwAdd)) != 0 ||
                       (w = width(kI64AtomicRmw8XchgU, kI64AtomicRmw16XchgU, kI64AtomicRmw32XchgU, kI64AtomicRmwXchg)) != 0) {
                mem(w);
                pop(kI64);
                unop(kI32, kI64);
            } else if ((w = width(kI64AtomicRmw8CmpxchgU, kI64AtomicRmw16CmpxchgU, kI64AtomicRmw32CmpxchgU,
                                  kI64AtomicRmwCmpxchg)) != 0) {
                mem(w);
                pop(kI64);
                pop(kI64);
                unop(kI32, kI64);
            } else {
                fail("the atomic instruction " + std::to_string(sub) + " is not one this validator knows");
            }
            break;
        }
        case kPrefixFD: {
            const std::uint64_t sub = r_.u();
            if (!vector(sub)) fail("the vector instruction " + std::to_string(sub) + " is not one this validator knows");
            break;
        }
        case kPrefixFC: {
            const std::uint64_t sub = r_.u();
            if (sub <= 7) {
                static const unsigned char conv[8][2] = {{kF32, kI32}, {kF32, kI32}, {kF64, kI32}, {kF64, kI32},
                                                         {kF32, kI64}, {kF32, kI64}, {kF64, kI64}, {kF64, kI64}};
                unop(conv[sub][0], conv[sub][1]);
            } else if (sub == kMemoryInit || sub == kDataDrop) {
                const std::uint64_t seg = r_.u();
                if (!m_.haveDataCount || seg >= m_.dataCount) fail("a data segment that does not exist (or no datacount)");
                if (sub == kMemoryInit) {
                    if (r_.byte() != 0) fail("memory index not 0");
                    if (m_.memories == 0) fail("no memory");
                    pop(kI32);
                    pop(kI32);
                    pop(kI32);
                }
            } else if (sub == kMemoryCopy || sub == kMemoryFill) {
                if (r_.byte() != 0) fail("memory index not 0");
                if (sub == kMemoryCopy && r_.byte() != 0) fail("memory index not 0");
                if (m_.memories == 0) fail("no memory");
                pop(kI32);
                pop(kI32);
                pop(kI32);
            } else {
                fail("the 0xFC instruction " + std::to_string(sub) + " is not one this validator knows");
            }
            break;
        }
        default:
            if (op >= kI32Load && op <= kI64Load32U) {
                static const unsigned char type[14] = {kI32, kI64, kF32, kF64, kI32, kI32, kI32, kI32,
                                                       kI64, kI64, kI64, kI64, kI64, kI64};
                static const int natural[14] = {4, 8, 4, 8, 1, 1, 2, 2, 1, 1, 2, 2, 4, 4};
                memarg(natural[op - kI32Load]);
                unop(kI32, type[op - kI32Load]);
            } else if (op >= kI32Store && op <= kI64Store32) {
                static const unsigned char type[9] = {kI32, kI64, kF32, kF64, kI32, kI32, kI64, kI64, kI64};
                static const int natural[9] = {4, 8, 4, 8, 1, 2, 1, 2, 4};
                memarg(natural[op - kI32Store]);
                pop(type[op - kI32Store]);
                pop(kI32);
            } else if (!numeric(op)) {
                fail("the opcode " + std::to_string(op) + " is not one this validator knows");
            }
            break;
        }
    }
    if (!r_.ok()) return false;
    if (!ctrls_.empty()) {
        fail("the body ends inside a block");
        return false;
    }
    if (!r_.done()) {
        fail("bytes after the body's end");
        return false;
    }
    return true;
}

// 3.3.10: a constant expression of type `t` (t.const, or global.get of an imported constant global), then end.
bool constExpr(Reader& r, const ModuleInfo& m, unsigned char t) {
    const unsigned char op = r.byte();
    unsigned char got = 0;
    if (op == kI32Const) { r.s(32); got = kI32; }
    else if (op == kI64Const) { r.s(64); got = kI64; }
    else if (op == kF32Const) { r.skip(4); got = kF32; }
    else if (op == kF64Const) { r.skip(8); got = kF64; }
    else if (op == kGlobalGet) {
        const std::uint64_t g = r.u();
        if (g >= m.importedGlobals || m.globals[static_cast<std::size_t>(g)].mut) {
            r.fail("a constant expression reads a global that is not an imported constant");
            return false;
        }
        got = m.globals[static_cast<std::size_t>(g)].type;
    } else {
        r.fail("not a constant expression");
        return false;
    }
    if (r.byte() != kEnd) r.fail("a constant expression without end");
    if (got != t) r.fail("a constant expression of the wrong type");
    return r.ok();
}

// `shareable`: a memory, which the threads proposal lets be shared (flag 3: a maximum and shared; a shared memory
// must have a maximum).
bool limits(Reader& r, std::uint64_t maxAllowed, std::uint64_t* minOut = nullptr, bool shareable = false) {
    const unsigned char flag = r.byte();
    const std::uint64_t mn = r.u();
    std::uint64_t mx = maxAllowed;
    if (flag == 1 || (flag == 3 && shareable)) mx = r.u();
    else if (flag != 0) r.fail(shareable ? "limits flag not 0, 1 or 3" : "limits flag not 0 or 1");
    if (mn > mx || mx > maxAllowed) r.fail("limits out of range");
    if (minOut) *minOut = mn;
    return r.ok();
}

}  // namespace

bool validateModule(const std::vector<unsigned char>& bytes, std::string& error, WasmSummary* summary) {
    WasmSummary sum;
    if (bytes.size() < 8 || !std::equal(kMagic, kMagic + 8, bytes.begin())) {
        error = "not a WebAssembly 1.0 binary (magic or version)";
        return false;
    }
    ModuleInfo m;
    std::size_t at = 8;
    int lastId = 0;
    std::uint64_t declaredFuncs = 0;
    std::vector<std::uint32_t> declaredTypes;
    std::set<std::string> exportNames;
    bool haveCode = false;
    // 5.5.16: the order of the non-custom sections (datacount between element and code)
    auto rank = [](int id) {
        static const int order[13] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 10};
        return order[id];
    };
    while (at < bytes.size()) {
        Reader head(bytes, at, bytes.size());
        const unsigned char id = head.byte();
        const std::uint64_t size = head.u();
        if (!head.ok() || size > bytes.size() - head.at()) {
            error = "a section past the end of the file";
            return false;
        }
        const std::size_t start = head.at();
        const std::size_t end = start + static_cast<std::size_t>(size);
        Reader r(bytes, start, end);
        if (id > kSecDataCount) {
            error = "an unknown section id " + std::to_string(id);
            return false;
        }
        if (id != kSecCustom) {
            if (rank(id) <= lastId) {
                error = "section " + std::to_string(id) + " out of order or repeated";
                return false;
            }
            lastId = rank(id);
        }
        switch (id) {
        case kSecCustom:
            r.name();
            r.skip(end - r.at());
            break;
        case kSecType: {
            const std::uint64_t n = r.u();
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                if (r.byte() != kFuncTypeLead) r.fail("a type that is not a function type");
                FuncType ft;
                const std::uint64_t np = r.u();
                for (std::uint64_t k = 0; k < np && r.ok(); ++k) {
                    const unsigned char t = r.byte();
                    if (!isValType(t)) r.fail("a parameter type that is not a value type");
                    ft.params.push_back(t);
                }
                const std::uint64_t nr = r.u();
                for (std::uint64_t k = 0; k < nr && r.ok(); ++k) {
                    const unsigned char t = r.byte();
                    if (!isValType(t)) r.fail("a result type that is not a value type");
                    ft.results.push_back(t);
                }
                m.types.push_back(ft);
            }
            sum.types = m.types.size();
            break;
        }
        case kSecImport: {
            const std::uint64_t n = r.u();
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                const std::string mod = r.name();
                const std::string nm = r.name();
                sum.importNames.push_back(mod + "." + nm);
                const unsigned char kind = r.byte();
                if (kind == 0) {
                    const std::uint64_t t = r.u();
                    if (t >= m.types.size()) r.fail("an import of a type that does not exist");
                    m.funcs.push_back(static_cast<std::uint32_t>(t));
                    ++m.importedFuncs;
                } else if (kind == 1) {
                    if (r.byte() != kFuncRef) r.fail("a table that is not funcref");
                    limits(r, 0xFFFFFFFFull);
                    ++m.tables;
                } else if (kind == 2) {
                    limits(r, 65536, nullptr, true);
                    ++m.memories;
                } else if (kind == 3) {
                    const unsigned char t = r.byte();
                    const unsigned char mut = r.byte();
                    if (!isValType(t) || mut > 1) r.fail("a bad global import");
                    m.globals.push_back(GlobalType{t, mut == 1});
                    ++m.importedGlobals;
                } else {
                    r.fail("an import of an unknown kind");
                }
            }
            sum.imports = static_cast<std::size_t>(n);
            break;
        }
        case kSecFunction: {
            declaredFuncs = r.u();
            for (std::uint64_t i = 0; i < declaredFuncs && r.ok(); ++i) {
                const std::uint64_t t = r.u();
                if (t >= m.types.size()) r.fail("a function of a type that does not exist");
                declaredTypes.push_back(static_cast<std::uint32_t>(t));
                m.funcs.push_back(static_cast<std::uint32_t>(t));
            }
            sum.functions = static_cast<std::size_t>(declaredFuncs);
            break;
        }
        case kSecTable: {
            const std::uint64_t n = r.u();
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                if (r.byte() != kFuncRef) r.fail("a table that is not funcref");
                limits(r, 0xFFFFFFFFull);
                ++m.tables;
            }
            break;
        }
        case kSecMemory: {
            const std::uint64_t n = r.u();
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                limits(r, 65536, &sum.memoryPages);
                ++m.memories;
            }
            if (m.memories > 1) r.fail("more than one memory");
            break;
        }
        case kSecGlobal: {
            const std::uint64_t n = r.u();
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                const unsigned char t = r.byte();
                const unsigned char mut = r.byte();
                if (!isValType(t) || mut > 1) r.fail("a bad global type");
                constExpr(r, m, t);
                m.globals.push_back(GlobalType{t, mut == 1});
            }
            break;
        }
        case kSecExport: {
            const std::uint64_t n = r.u();
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                const std::string nm = r.name();
                if (!exportNames.insert(nm).second) r.fail("the export name " + nm + " twice");
                sum.exportNames.push_back(nm);
                const unsigned char kind = r.byte();
                const std::uint64_t idx = r.u();
                const std::uint64_t limit = kind == 0 ? m.funcs.size() : kind == 1 ? m.tables : kind == 2 ? m.memories
                                          : kind == 3 ? m.globals.size() : 0;
                if (idx >= limit) r.fail("the export " + nm + " names something that does not exist");
            }
            sum.exports = static_cast<std::size_t>(n);
            break;
        }
        case kSecStart: {
            const std::uint64_t f = r.u();
            if (f >= m.funcs.size()) r.fail("a start function that does not exist");
            else {
                const FuncType& t = m.types[m.funcs[static_cast<std::size_t>(f)]];
                if (!t.params.empty() || !t.results.empty()) r.fail("a start function that takes or gives values");
            }
            break;
        }
        case kSecElement: {
            const std::uint64_t n = r.u();
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                const std::uint64_t flags = r.u();
                if (flags != 0) {
                    r.fail("an element segment form other than 0 (active, table 0, function indexes)");
                    break;
                }
                if (m.tables == 0) r.fail("an element segment with no table");
                constExpr(r, m, kI32);
                const std::uint64_t k = r.u();
                for (std::uint64_t j = 0; j < k && r.ok(); ++j)
                    if (r.u() >= m.funcs.size()) r.fail("an element that is not a function");
            }
            break;
        }
        case kSecDataCount:
            m.haveDataCount = true;
            m.dataCount = r.u();
            break;
        case kSecCode: {
            haveCode = true;
            const std::uint64_t n = r.u();
            if (n != declaredFuncs) r.fail("the code section's count differs from the function section's");
            sum.codeBytes = static_cast<std::size_t>(size);
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                const std::uint64_t len = r.u();
                if (len > end - r.at()) {
                    r.fail("a function body past the section's end");
                    break;
                }
                Reader b(bytes, r.at(), r.at() + static_cast<std::size_t>(len));
                const FuncType& ft = m.types[declaredTypes[static_cast<std::size_t>(i)]];
                std::vector<unsigned char> locals = ft.params;
                const std::uint64_t groups = b.u();
                for (std::uint64_t g = 0; g < groups && b.ok(); ++g) {
                    const std::uint64_t count = b.u();
                    const unsigned char t = b.byte();
                    if (!isValType(t)) b.fail("a local that is not a value type");
                    if (count + locals.size() > 50000) b.fail("more than 50000 locals (the limit browsers keep)");
                    for (std::uint64_t k = 0; k < count && b.ok(); ++k) locals.push_back(t);
                }
                if (b.ok()) {
                    BodyChecker check(m, b, std::move(locals), ft);
                    check.run();
                }
                if (!b.ok()) {
                    error = "function " + std::to_string(m.importedFuncs + static_cast<std::size_t>(i)) + " " + b.why();
                    return false;
                }
                r.skip(static_cast<std::size_t>(len));
            }
            break;
        }
        case kSecData: {
            const std::uint64_t n = r.u();
            if (m.haveDataCount && n != m.dataCount) r.fail("the data section's count differs from datacount's");
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                const std::uint64_t flags = r.u();
                if (flags == 0) {
                    if (m.memories == 0) r.fail("an active data segment with no memory");
                    constExpr(r, m, kI32);
                } else if (flags != 1) {
                    r.fail("a data segment form other than 0 or 1");
                    break;
                }
                const std::uint64_t len = r.u();
                sum.dataBytes += static_cast<std::size_t>(len);
                r.skip(static_cast<std::size_t>(len));
            }
            sum.dataSegments = static_cast<std::size_t>(n);
            break;
        }
        default:
            break;
        }
        if (r.ok() && !r.done()) r.fail("bytes left at the section's end");
        if (!r.ok()) {
            error = "section " + std::to_string(id) + " " + r.why();
            return false;
        }
        at = end;
    }
    if (declaredFuncs > 0 && !haveCode) {
        error = "functions declared but no code section";
        return false;
    }
    if (summary) *summary = sum;
    return true;
}

}  // namespace wasm
}  // namespace okaycodegen
