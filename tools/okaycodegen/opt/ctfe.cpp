// Compile-time evaluation of calls (round I1, docs/wiki/okayscript/Performance-and-Benchmarks.md): a call of a function of this module whose arguments are all
// constants (integers, or float bits) is run here, by a small interpreter of the IR, and replaced by its result when the
// run shows it is pure on that path: it only computes, reads and writes its own stack slots (Local) and reads read-only
// globals (constant tables), and calls functions that do the same. Anything else on the path that actually runs (a
// store or load elsewhere, a writable global, a call of a function from another file or one that never returns (a
// panic), a float operation whose result the targets could write differently (opt/scalar.cpp's foldFloatConstant: a NaN, a
// conversion out of range), a division that would trap, reading stack bytes never written, deep recursion, too many
// steps) abandons the run and the call stays, so a program that would panic, overflow-check or touch memory at run
// time still does. Integer operations wrap as the IR's do (two's complement, ISO/IEC 9899's unsigned rules for the
// unsigned forms); a checked overflow (the debug build) is a branch to a panic call, which abandons the run.
// Float operations are computed by foldFloatConstant, one IEEE 754 operation at a time (round M1), so a folded result has the
// bits the target would compute. Written from the IR's own definition (ir/ir.hpp); the idea of evaluating pure functions while compiling is
// the textbook one (partial evaluation; Jones, Gomard and Sestoft, "Partial Evaluation and Automatic Program
// Generation", 1993). Our own code.
#include "opt/opt.hpp"

#include <algorithm>
#include <cstdint>
#include <map>

namespace okaycodegen {
namespace opt {
namespace {

constexpr long kStepsPerSite = 200000;    // instructions one folded call may run
constexpr long kStepsPerModule = 4000000;  // all of them together, so compiling stays fast
constexpr int kMaxDepth = 24;              // nested calls

struct Abandon {};

struct Interp {
    const std::map<std::string, const Function*>& funcs;
    const std::map<std::string, const Global*>& rodata;
    long steps = 0;
    long limit = 0;
    // memory: stack slots get addresses from kStack up, read-only globals from kGlobals up (each 2^24 bytes apart)
    static constexpr std::int64_t kGlobals = std::int64_t(1) << 44;
    static constexpr std::int64_t kStack = std::int64_t(1) << 45;
    std::map<std::int64_t, unsigned char> stack;  // bytes written to stack slots
    std::vector<std::pair<std::int64_t, std::int64_t>> slots;  // [start, end) of each slot made
    std::int64_t nextSlot = kStack;
    std::map<std::string, std::int64_t> globalAt;
    std::vector<const Global*> globalList;

    Interp(const std::map<std::string, const Function*>& f, const std::map<std::string, const Global*>& r) : funcs(f), rodata(r) {}

    static std::int64_t fit(std::int64_t v, int width, bool uns) {
        if (width >= 8 || width <= 0) return v;
        const std::uint64_t mask = (1ull << (8 * width)) - 1ull;
        std::uint64_t bits = static_cast<std::uint64_t>(v) & mask;
        if (!uns && ((bits >> (8 * width - 1)) & 1ull)) bits |= ~mask;
        return static_cast<std::int64_t>(bits);
    }
    bool inSlot(std::int64_t a, int width) const {
        for (const auto& s : slots)
            if (a >= s.first && a + width <= s.second) return true;
        return false;
    }
    std::int64_t load(std::int64_t a, int width, bool uns) {
        std::uint64_t v = 0;
        if (a >= kStack) {
            if (!inSlot(a, width)) throw Abandon{};
            for (int k = 0; k < width; ++k) {
                auto it = stack.find(a + k);
                if (it == stack.end()) throw Abandon{};  // never written: the stack's old bytes, not a constant
                v |= static_cast<std::uint64_t>(it->second) << (8 * k);
            }
        } else if (a >= kGlobals) {
            const std::int64_t index = (a - kGlobals) >> 24, off = (a - kGlobals) & ((1 << 24) - 1);
            if (index >= static_cast<std::int64_t>(globalList.size())) throw Abandon{};
            const Global& g = *globalList[static_cast<std::size_t>(index)];
            if (off + width > static_cast<std::int64_t>(g.bytes.size()) || !g.reloc.empty()) throw Abandon{};
            for (const auto& r : g.relocs)
                if (r.first < off + width && off < r.first + 8) throw Abandon{};  // an address: not a number here
            for (int k = 0; k < width; ++k) v |= static_cast<std::uint64_t>(g.bytes[static_cast<std::size_t>(off + k)]) << (8 * k);
        } else {
            throw Abandon{};
        }
        return fit(static_cast<std::int64_t>(v), width, uns);
    }
    void store(std::int64_t a, std::int64_t value, int width) {
        if (a < kStack || !inSlot(a, width)) throw Abandon{};
        for (int k = 0; k < width; ++k) stack[a + k] = static_cast<unsigned char>((static_cast<std::uint64_t>(value) >> (8 * k)) & 0xff);
    }
    std::int64_t symbol(const std::string& name) {
        auto at = globalAt.find(name);
        if (at != globalAt.end()) return at->second;
        auto it = rodata.find(name);
        if (it == rodata.end()) throw Abandon{};  // a function's or writable global's address
        const std::int64_t a = kGlobals + (static_cast<std::int64_t>(globalList.size()) << 24);
        globalList.push_back(it->second);
        globalAt[name] = a;
        return a;
    }

    // A float of `width` bytes as the interpreter keeps it: a float's 32 bits zero-extended, a double's 64.
    static std::int64_t floatBits(std::int64_t v, int width) {
        return width == 4 ? static_cast<std::int64_t>(static_cast<std::uint64_t>(v) & 0xffffffffull) : v;
    }

    std::int64_t run(const Function& f, const std::vector<std::int64_t>& args, const std::vector<std::int64_t>& fpArgs,
                     int depth) {
        if (depth > kMaxDepth || !understood(f) || f.varIntNamed >= 0 || fpArgs.size() != f.fpParams.size() ||
            f.fpParamWidths.size() != f.fpParams.size())
            throw Abandon{};
        std::vector<std::int64_t> r(static_cast<std::size_t>(registerCount(f)), 0);
        std::vector<char> set(r.size(), 0);
        for (std::size_t i = 0; i < args.size() && i < r.size(); ++i) {
            r[i] = args[i];
            set[i] = 1;
        }
        for (std::size_t i = 0; i < fpArgs.size(); ++i) {
            const int reg = f.fpParams[i];
            if (reg < 0 || reg >= static_cast<int>(r.size())) throw Abandon{};
            r[static_cast<std::size_t>(reg)] = floatBits(fpArgs[i], f.fpParamWidths[i]);
            set[static_cast<std::size_t>(reg)] = 1;
        }
        std::map<std::string, std::size_t> id;
        for (std::size_t i = 0; i < f.blocks.size(); ++i) id[f.blocks[i].name] = i;
        std::size_t bi = 0, ii = 0;
        auto val = [&](const Operand& o) -> std::int64_t {
            if (o.kind == Operand::Kind::Imm) return o.imm;
            if (o.kind == Operand::Kind::Reg) {
                if (o.reg < 0 || !set[static_cast<std::size_t>(o.reg)]) throw Abandon{};  // a register never set
                return r[static_cast<std::size_t>(o.reg)];
            }
            return 0;
        };
        auto go = [&](const std::string& label) {
            auto it = id.find(label);
            if (it == id.end()) throw Abandon{};
            bi = it->second;
            ii = 0;
        };
        while (true) {
            if (++steps > limit) throw Abandon{};
            const Block& b = f.blocks[bi];
            if (ii >= b.code.size()) {
                if (++bi >= f.blocks.size()) throw Abandon{};  // fell off the end
                ii = 0;
                continue;
            }
            const Inst& in = b.code[ii++];
            if (in.op == Inst::Op::Vec) throw Abandon{};
            auto put = [&](std::int64_t v) {
                if (in.dst < 0) return;
                r[static_cast<std::size_t>(in.dst)] = v;
                set[static_cast<std::size_t>(in.dst)] = 1;
            };
            const int width = in.extra == 0 ? 8 : in.extra;
            if (in.fp && in.op != Inst::Op::Call) {
                switch (in.op) {
                case Inst::Op::Mov:
                    if (width != 4 && width != 8) throw Abandon{};
                    put(floatBits(val(in.a), width));
                    break;
                case Inst::Op::Load: put(load(val(in.a), width, true)); break;
                case Inst::Op::GLoad: put(load(symbol(in.func), width, true)); break;
                case Inst::Op::Store: store(val(in.a), val(in.b), width); break;
                case Inst::Op::Ret:
                    if (in.b.kind != Operand::Kind::None || in.a.kind == Operand::Kind::None) throw Abandon{};
                    return floatBits(val(in.a), width);
                default: {
                    // one IEEE 754 operation on the operands' bits, when every target gives the same (foldFloatConstant)
                    Inst probe = in;
                    if (probe.a.kind != Operand::Kind::None) probe.a = Operand::number(val(in.a));
                    if (probe.b.kind == Operand::Kind::Reg) probe.b = Operand::number(val(in.b));
                    std::int64_t v = 0;
                    if (!foldFloatConstant(probe, v)) throw Abandon{};
                    put(v);
                    break;
                }
                }
                continue;
            }
            switch (in.op) {
            case Inst::Op::Mov: put(fit(val(in.a), in.extra, in.uns)); break;
            case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::And: case Inst::Op::Or:
            case Inst::Op::Xor: case Inst::Op::Shl: case Inst::Op::Shr: case Inst::Op::Div: case Inst::Op::Mod:
            case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt: case Inst::Op::Cle: case Inst::Op::Cgt:
            case Inst::Op::Cge: {
                const std::uint64_t x = static_cast<std::uint64_t>(val(in.a)), y = static_cast<std::uint64_t>(val(in.b));
                const std::int64_t sx = static_cast<std::int64_t>(x), sy = static_cast<std::int64_t>(y);
                std::uint64_t v = 0;
                switch (in.op) {
                case Inst::Op::Add: v = x + y; break;
                case Inst::Op::Sub: v = x - y; break;
                case Inst::Op::Mul: v = x * y; break;
                case Inst::Op::And: v = x & y; break;
                case Inst::Op::Or: v = x | y; break;
                case Inst::Op::Xor: v = x ^ y; break;
                case Inst::Op::Shl: v = x << (y & 63); break;
                case Inst::Op::Shr: v = in.arith ? static_cast<std::uint64_t>(sx >> (y & 63)) : x >> (y & 63); break;
                case Inst::Op::Div: case Inst::Op::Mod:
                    if (y == 0 || (!in.uns && sx == INT64_MIN && sy == -1)) throw Abandon{};  // the trap stays at run time
                    if (in.uns) v = in.op == Inst::Op::Div ? x / y : x % y;
                    else v = static_cast<std::uint64_t>(in.op == Inst::Op::Div ? sx / sy : sx % sy);
                    break;
                case Inst::Op::Ceq: v = x == y; break;
                case Inst::Op::Cne: v = x != y; break;
                case Inst::Op::Clt: v = in.uns ? x < y : sx < sy; break;
                case Inst::Op::Cle: v = in.uns ? x <= y : sx <= sy; break;
                case Inst::Op::Cgt: v = in.uns ? x > y : sx > sy; break;
                case Inst::Op::Cge: v = in.uns ? x >= y : sx >= sy; break;
                default: break;
                }
                if (in.low32 && in.op != Inst::Op::Shl && in.op != Inst::Op::Shr) v &= 0xffffffffull;
                put(static_cast<std::int64_t>(v));
                break;
            }
            case Inst::Op::Bit:
                put(static_cast<std::int64_t>(foldBit(in, static_cast<std::uint64_t>(val(in.a)),
                                                      bitUnary(bitOp(in)) ? 0 : static_cast<std::uint64_t>(val(in.b)))));
                break;
            case Inst::Op::Neg: put(static_cast<std::int64_t>(0 - static_cast<std::uint64_t>(val(in.a)))); break;
            case Inst::Op::Not: put(static_cast<std::int64_t>(~static_cast<std::uint64_t>(val(in.a)))); break;
            case Inst::Op::Jmp: go(in.label); break;
            case Inst::Op::Br: go(val(in.a) != 0 ? in.label : in.label2); break;
            case Inst::Op::Switch: {
                const std::uint64_t u = static_cast<std::uint64_t>(val(in.a));
                go(u < in.labels.size() ? in.labels[static_cast<std::size_t>(u)] : in.label);
                break;
            }
            case Inst::Op::Ret:
                if (in.b.kind != Operand::Kind::None) throw Abandon{};
                return in.a.kind == Operand::Kind::None ? 0 : fit(val(in.a), in.extra, in.uns);
            case Inst::Op::Local: {
                if (in.a.kind != Operand::Kind::Imm || in.a.imm < 0 || in.a.imm > (1 << 20)) throw Abandon{};
                const std::int64_t at = nextSlot;
                slots.push_back({at, at + in.a.imm});
                nextSlot += (in.a.imm + 15) / 16 * 16 + 16;
                put(at);
                break;
            }
            case Inst::Op::LeaSym: put(symbol(in.func)); break;
            case Inst::Op::Load: put(load(val(in.a), width, in.uns)); break;
            case Inst::Op::Store: store(val(in.a), val(in.b), width); break;
            case Inst::Op::GLoad: put(load(symbol(in.func), width, in.uns)); break;
            case Inst::Op::Call: {
                if (in.func.empty() || in.noReturn || in.variadic || !in.memArgs.empty() || in.b.kind != Operand::Kind::None)
                    throw Abandon{};
                auto it = funcs.find(in.func);
                if (it == funcs.end() || static_cast<int>(in.args.size()) != it->second->params ||
                    (in.dst >= 0 && in.fp != returnsFloat(*it->second)))
                    throw Abandon{};
                std::vector<std::int64_t> a, fa;
                for (const Operand& o : in.args) a.push_back(val(o));
                for (const Operand& o : in.fpArgs) fa.push_back(val(o));
                const std::int64_t v = run(*it->second, a, fa, depth + 1);
                put(v);
                break;
            }
            default:  // Lea, LeaFrame, GStore, Cvt, Sqrt and anything new: not folded
                throw Abandon{};
            }
        }
    }
};

}  // namespace

bool foldConstantCalls(Module& m) {
    std::map<std::string, const Function*> funcs;
    std::map<std::string, const Global*> rodata;
    for (const Function& f : m.funcs) funcs.emplace(f.name, &f);
    for (const Global& g : m.globals)
        if (g.rodata && !g.weakSym) rodata.emplace(g.name, &g);
    long budget = kStepsPerModule;
    bool changed = false;
    for (Function& f : m.funcs) {
        if (!understood(f)) continue;
        for (Block& b : f.blocks)
            for (Inst& in : b.code) {
                if (budget <= 0) return changed;
                if (in.op != Inst::Op::Call || in.func.empty() || in.dst < 0 || in.noReturn || in.variadic ||
                    !in.memArgs.empty() || in.b.kind != Operand::Kind::None || in.func == f.name)
                    continue;
                auto it = funcs.find(in.func);
                if (it == funcs.end() || static_cast<int>(in.args.size()) != it->second->params ||
                    in.fp != returnsFloat(*it->second))
                    continue;
                std::vector<std::int64_t> args, fpArgs;
                bool constant = true;
                for (const Operand& o : in.args) {
                    constant = constant && o.kind == Operand::Kind::Imm;
                    args.push_back(o.imm);
                }
                for (const Operand& o : in.fpArgs) {
                    constant = constant && o.kind == Operand::Kind::Imm;
                    fpArgs.push_back(o.imm);
                }
                if (!constant) continue;
                Interp ip(funcs, rodata);
                ip.limit = std::min(kStepsPerSite, budget);
                std::int64_t result = 0;
                try {
                    result = ip.run(*it->second, args, fpArgs, 0);
                } catch (const Abandon&) {
                    budget -= ip.steps;
                    continue;
                }
                budget -= ip.steps;
                Inst mv;
                mv.op = Inst::Op::Mov;
                mv.dst = in.dst;
                mv.a = Operand::number(result);
                mv.pos = in.pos;
                in = mv;  // a float result is its bits, as the front end writes a float constant
                changed = true;
            }
    }
    return changed;
}

}  // namespace opt
}  // namespace okaycodegen
