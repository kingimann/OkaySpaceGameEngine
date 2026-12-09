// The optimizer (tools/okaycodegen/opt/): IR in, IR out checks for each pass, the cases that must NOT be folded, and a
// differential test: random programs run by a small interpreter before and after optimizing must give the same
// result (a trap before is a trap after).
#include "check.hpp"

#include "ir/build.hpp"
#include "ir/ir.hpp"
#include "opt/opt.hpp"
#include "switch_programs.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace okaycodegen;
using namespace okaycodegen::build;
using okaycodegen_test::check;
using Op = Inst::Op;

namespace {

// ---- helpers to look at a module ----
int countOp(const Function& f, Op op) {
    int n = 0;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if (in.op == op) ++n;
    return n;
}
int countInsts(const Function& f) {
    int n = 0;
    for (const Block& b : f.blocks) n += static_cast<int>(b.code.size());
    return n;
}
const Function* find(const Module& m, const std::string& name) {
    for (const Function& f : m.funcs)
        if (f.name == name) return &f;
    return nullptr;
}
Module one(Function f) {
    Module m;
    m.funcs.push_back(std::move(f));
    return m;
}
std::string text(const Module& m) { return printModule(m); }
Inst withExtra(Inst in, int extra, bool uns = false) {
    in.extra = extra;
    in.uns = uns;
    return in;
}
Inst unsOp(Inst in) {
    in.uns = true;
    return in;
}
Inst arith(Inst in) {
    in.arith = true;
    return in;
}
Inst leaSym(int dst, const std::string& sym) {
    Inst i = op(Op::LeaSym, dst, Operand::none());
    i.func = sym;
    return i;
}

// ---- a small interpreter, to compare programs before and after optimizing ----
struct Outcome {
    bool trap = false;
    bool timeout = false;
    std::int64_t value = 0;
    bool operator==(const Outcome& o) const {
        return trap == o.trap && timeout == o.timeout && (trap || timeout || value == o.value);
    }
};
std::int64_t fit(std::int64_t v, int width, bool uns) {  // dup-allow: the interpreter is an independent oracle, it must not share the optimizer helper
    if (width >= 8 || width <= 0) return v;
    std::uint64_t mask = width >= 4 ? 0xffffffffull : width == 2 ? 0xffffull : 0xffull;
    std::uint64_t bits = static_cast<std::uint64_t>(v) & mask;
    if (!uns && (bits & (1ull << (width * 8 - 1)))) bits |= ~mask;
    return static_cast<std::int64_t>(bits);
}

struct Machine {
    const Module& m;
    std::map<std::int64_t, unsigned char> mem;
    std::int64_t nextLocal = 0x10000;
    long steps = 0;
    bool trap = false;
    bool timeout = false;
    std::map<std::string, std::int64_t> symbols;  // a function or global's address (globals' bytes are in mem)
    explicit Machine(const Module& mod) : m(mod) {
        std::int64_t at = 0x700000;
        for (const Function& f : m.funcs) {
            symbols[f.name] = at;
            at += 16;
        }
        for (const Global& g : m.globals) {
            symbols[g.name] = at;
            at += (static_cast<std::int64_t>(g.bytes.size()) + 15) / 8 * 8;
        }
        for (const Global& g : m.globals) {
            const std::int64_t base = symbols[g.name];
            for (std::size_t k = 0; k < g.bytes.size(); ++k) mem[base + static_cast<std::int64_t>(k)] = g.bytes[k];
            for (const auto& r : g.relocs)
                for (int k = 0; k < 8; ++k)
                    mem[base + r.first + k] = static_cast<unsigned char>((symbols[r.second] >> (8 * k)) & 0xff);
        }
    }
    const Function* at(std::int64_t address) const {
        for (const auto& s : symbols)
            if (s.second == address) return find(m, s.first);
        return nullptr;
    }

    std::int64_t call(const Function& f, const std::vector<std::int64_t>& args, int depth) {
        std::vector<std::int64_t> r(static_cast<std::size_t>(registerCountOf(f)) + 2, 0);
        for (std::size_t i = 0; i < args.size() && i < r.size(); ++i) r[i] = args[i];
        std::map<std::string, int> id;
        for (std::size_t i = 0; i < f.blocks.size(); ++i) id[f.blocks[i].name] = static_cast<int>(i);
        int bi = 0;
        std::size_t ii = 0;
        auto val = [&](const Operand& o) -> std::int64_t {
            if (o.kind == Operand::Kind::Imm) return o.imm;
            if (o.kind == Operand::Kind::Reg) return r[static_cast<std::size_t>(o.reg)];
            return 0;
        };
        while (!trap && !timeout) {
            if (++steps > 400000 || depth > 60) {
                timeout = true;
                return 0;
            }
            const Block& b = f.blocks[static_cast<std::size_t>(bi)];
            if (ii >= b.code.size()) {
                ++bi;
                ii = 0;
                if (bi >= static_cast<int>(f.blocks.size())) return 0;
                continue;
            }
            const Inst& in = b.code[ii++];
            std::uint64_t x = static_cast<std::uint64_t>(val(in.a));
            std::uint64_t y = static_cast<std::uint64_t>(val(in.b));
            std::int64_t sx = static_cast<std::int64_t>(x), sy = static_cast<std::int64_t>(y);
            auto set = [&](std::int64_t v) { r[static_cast<std::size_t>(in.dst)] = v; };
            switch (in.op) {
            case Op::Mov: set(fit(sx, in.extra, in.uns)); break;
            case Op::Add: set(static_cast<std::int64_t>(x + y)); break;
            case Op::Sub: set(static_cast<std::int64_t>(x - y)); break;
            case Op::Mul: set(static_cast<std::int64_t>(x * y)); break;
            case Op::Div:
            case Op::Mod:
                if (y == 0 || (!in.uns && sx == INT64_MIN && sy == -1)) {
                    trap = true;
                    return 0;
                }
                if (in.uns) set(static_cast<std::int64_t>(in.op == Op::Div ? x / y : x % y));
                else set(in.op == Op::Div ? sx / sy : sx % sy);
                break;
            case Op::And: set(static_cast<std::int64_t>(x & y)); break;
            case Op::Or: set(static_cast<std::int64_t>(x | y)); break;
            case Op::Xor: set(static_cast<std::int64_t>(x ^ y)); break;
            case Op::Shl: set(static_cast<std::int64_t>(x << (y & 63))); break;
            case Op::Shr:
                if (in.arith) set(sx >> (y & 63));
                else set(static_cast<std::int64_t>(x >> (y & 63)));
                break;
            case Op::Neg: set(static_cast<std::int64_t>(0 - x)); break;
            case Op::Not: set(static_cast<std::int64_t>(~x)); break;
            case Op::Ceq: set(x == y); break;
            case Op::Cne: set(x != y); break;
            case Op::Clt: set(in.uns ? x < y : sx < sy); break;
            case Op::Cle: set(in.uns ? x <= y : sx <= sy); break;
            case Op::Cgt: set(in.uns ? x > y : sx > sy); break;
            case Op::Cge: set(in.uns ? x >= y : sx >= sy); break;
            case Op::Select: set(x != 0 ? sy : val(in.args.at(0))); break;
            case Op::Jmp: bi = id.at(in.label); ii = 0; break;
            case Op::Br: bi = id.at(x != 0 ? in.label : in.label2); ii = 0; break;
            case Op::Switch: {
                const auto u = static_cast<std::uint64_t>(x);
                bi = id.at(u < in.labels.size() ? in.labels[static_cast<std::size_t>(u)] : in.label);
                ii = 0;
                break;
            }
            case Op::Ret: return fit(sx, in.extra, in.uns);
            case Op::Call: {
                const Function* g = in.func.empty() ? at(sx) : find(m, in.func);
                std::vector<std::int64_t> a;
                for (const Operand& o : in.args) a.push_back(val(o));
                std::int64_t v = g ? call(*g, a, depth + 1) : 0;
                if (in.dst >= 0) set(v);
                break;
            }
            case Op::LeaSym: {
                auto it = symbols.find(in.func);
                set(it == symbols.end() ? 0 : it->second);
                break;
            }
            case Op::Local: {
                set(nextLocal);
                nextLocal += (in.a.imm + 15) / 8 * 8;
                break;
            }
            case Op::Store:
                for (int k = 0; k < in.extra; ++k) mem[sx + k] = static_cast<unsigned char>((sy >> (8 * k)) & 0xff);
                break;
            case Op::Load: {
                std::uint64_t v = 0;
                for (int k = 0; k < in.extra && k < 8; ++k) v |= static_cast<std::uint64_t>(mem[sx + k]) << (8 * k);
                set(fit(static_cast<std::int64_t>(v), in.extra, in.uns));
                break;
            }
            default:
                trap = true;
                return 0;
            }
        }
        return 0;
    }
    static int registerCountOf(const Function& f) {
        int n = f.params;
        auto see = [&](const Operand& o) {
            if (o.kind == Operand::Kind::Reg && o.reg + 1 > n) n = o.reg + 1;
        };
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code) {
                if (in.dst + 1 > n) n = in.dst + 1;
                see(in.a);
                see(in.b);
                for (const Operand& o : in.args) see(o);
            }
        return n;
    }
};

Outcome runFunction(const Module& m, const std::string& name, const std::vector<std::int64_t>& args) {
    Machine mc(m);
    Outcome o;
    const Function* f = find(m, name);
    if (!f) {
        o.trap = true;
        return o;
    }
    o.value = mc.call(*f, args, 0);
    o.trap = mc.trap;
    o.timeout = mc.timeout;
    return o;
}

// ---- random programs ----
struct Rng {
    std::uint64_t s;
    std::uint64_t next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;  // dup-allow: OkayCodegen is standalone (rule 24a), no engine code; a fixed generator keeps the tests repeatable
        return s >> 33;
    }
    int below(int n) { return static_cast<int>(next() % static_cast<std::uint64_t>(n)); }
};

struct Gen {
    Rng rng;
    std::vector<Block> blocks;
    int label = 0;
    int depth = 0;
    bool useCalls = true;
    explicit Gen(std::uint64_t seed) : rng{seed} {}

    Block& cur() { return blocks.back(); }
    std::string fresh() { return "L" + std::to_string(label++); }
    void start(const std::string& name) { blocks.push_back(block(name, {})); }
    void emit(Inst in) { cur().code.push_back(in); }

    Operand pick() {
        static const long long imms[] = {0, 1, 2, -1, 3, 7, 8, 255, 65535, 63, 64, 65, 100000, -5, INT64_MIN, INT64_MAX};
        if (rng.below(3) == 0) return n(imms[rng.below(16)]);
        return v(rng.below(6));
    }
    Operand pickReg() { return v(rng.below(6)); }

    void assign() {
        static const Op ops[] = {Op::Add, Op::Sub, Op::Mul, Op::And, Op::Or, Op::Xor, Op::Shl, Op::Shr, Op::Div, Op::Mod,
                                 Op::Ceq, Op::Cne, Op::Clt, Op::Cle, Op::Cgt, Op::Cge, Op::Neg, Op::Not, Op::Mov};
        Op o = ops[rng.below(19)];
        int dst = rng.below(6);
        Inst in = op(o, dst, rng.below(4) == 0 ? n(rng.below(10)) : pick(), pick());
        if (o == Op::Div || o == Op::Mod) {
            // mostly keep the divisor safe, sometimes not
            if (rng.below(4) != 0) in.b = n(1 + rng.below(9));
        }
        if (o == Op::Mov) {
            static const int widths[] = {8, 8, 1, 2, 4};
            in.extra = widths[rng.below(5)];
            in.uns = rng.below(2) == 0;
            in.b = Operand::none();
        }
        if (o == Op::Neg || o == Op::Not) in.b = Operand::none();
        if (o == Op::Shr && rng.below(2)) in.arith = true;
        if (o == Op::Clt || o == Op::Cle || o == Op::Cgt || o == Op::Cge || o == Op::Div || o == Op::Mod || o == Op::Shr)
            in.uns = rng.below(2) == 0 && !in.arith;
        if (in.op == Op::Mul && rng.below(3) == 0) in.b = n(1LL << rng.below(6));
        emit(in);
        if (rng.below(4) == 0) {  // the same computation again (opt/cse.cpp), into another register
            Inst again = in;
            again.dst = rng.below(6);
            emit(again);
        }
        if (rng.below(6) == 0) {  // a temporary set once, read by a copy of its computation and the next instruction
            int t = 30 + temp++;
            Inst first = op(o == Op::Mov ? Op::Add : o, t, pick(), pick());
            if (first.op == Op::Div || first.op == Op::Mod) first.b = n(1 + rng.below(9));
            if (first.op == Op::Neg || first.op == Op::Not) first.b = Operand::none();
            Inst second = first;
            second.dst = t + 100;
            emit(first);
            emit(second);
            emit(op(Op::Add, rng.below(6), v(t), v(t + 100)));
        }
    }
    int temp = 0;
    void memory() {
        // store a value to a local slot then load it back with a width
        int slot = 6;
        static const int widths[] = {1, 2, 4, 8};
        int w = widths[rng.below(4)];
        emit(op(Op::Local, slot, n(16)));
        emit(store(v(slot), pick(), w));
        Inst ld = op(Op::Load, rng.below(6), v(slot));
        ld.extra = w;
        ld.uns = rng.below(2) == 0;
        emit(ld);
    }
    // The slot at v23 (16 bytes) stays in memory (touch gets its address, with no promise): its loads and stores run
    // as written, so merging two loads with a store or call between them would be seen (opt/cse.cpp).
    void memorySlot() {
        static const int widths[] = {1, 2, 4, 8};
        for (int i = 0; i < 2 + rng.below(3); ++i) {
            int r = rng.below(5);
            const int at = 23 + rng.below(3);  // the slot, 4 and 8 bytes into it
            if (r == 0) {
                emit(store(v(at), pick(), widths[rng.below(4)]));
            } else if (r == 1 && useCalls) {
                emit(call("touch", -1, {v(at), pick()}));
            } else {
                Inst ld = op(Op::Load, rng.below(6), v(at));
                ld.extra = widths[rng.below(4)];
                ld.uns = rng.below(2) == 0;
                emit(ld);
            }
        }
    }
    void callHelper() {
        emit(call("helper", rng.below(6), {pick(), pick()}));
    }
    // The slot at v20 (24 bytes, made once at the entry; v21 and v22 point 8 and 16 bytes into it): its fields read
    // and written with their widths, now and then with another width (the slot then stays in memory), and handed to
    // touch(p, x), which changes a byte through the pointer (opt/promote.cpp stores the fields before and reads them
    // after the call).
    int slotWidth[3] = {8, 8, 8};
    void slotOp() {
        int k = rng.below(3);
        static const int widths[] = {1, 2, 4, 8};
        int w = rng.below(25) == 0 ? widths[rng.below(4)] : slotWidth[k];
        int r = rng.below(4);
        if (r == 0) {
            emit(store(v(20 + k), pick(), w));
        } else if (r == 1 || r == 2) {
            Inst ld = op(Op::Load, rng.below(6), v(20 + k));
            ld.extra = w;
            ld.uns = rng.below(2) == 0;
            emit(ld);
        } else {
            emit(call("touch", -1, {v(20 + k), pick()}));
        }
    }
    void statements(int count) {
        for (int i = 0; i < count; ++i) {
            int k = rng.below(10);
            if (k < 5 || depth >= 2) {
                assign();
            } else if (k == 5) {
                if (rng.below(2)) memory();
                else memorySlot();
            } else if (k == 6 && useCalls) {
                if (rng.below(2)) callHelper();
                else slotOp();
            } else if (k == 7 || k == 8) {
                ifElse();
            } else {
                loop();
            }
        }
    }
    void ifElse() {
        static const Op cmp[] = {Op::Ceq, Op::Cne, Op::Clt, Op::Cgt};
        emit(op(cmp[rng.below(4)], 11, pickReg(), pick()));
        std::string t = fresh(), e = fresh(), j = fresh();
        emit(br(v(11), t, e));
        ++depth;
        start(t);
        // a compare the branch decided (opt/cse.cpp), the same, swapped or opposite
        if (rng.below(2)) {
            const Block& before = blocks[blocks.size() - 2];
            const Inst test = before.code[before.code.size() - 2];
            Inst c = test;
            c.dst = rng.below(6);
            if (rng.below(2) && test.op == Op::Clt) {
                c.op = Op::Cgt;
                std::swap(c.a, c.b);
            } else if (rng.below(2)) {
                c.op = test.op == Op::Ceq ? Op::Cne : test.op == Op::Cne ? Op::Ceq : test.op == Op::Clt ? Op::Cge : Op::Cle;
            }
            emit(c);
        }
        statements(1 + rng.below(3));
        emit(jmp(j));
        start(e);
        if (rng.below(3)) statements(1 + rng.below(3));
        emit(jmp(j));
        --depth;
        start(j);
    }
    void loop() {
        int counter = 8 + depth;
        emit(op(Op::Mov, counter, n(1 + rng.below(5))));
        std::string h = fresh(), x = fresh();
        emit(jmp(h));
        ++depth;
        start(h);
        statements(1 + rng.below(4));
        emit(op(Op::Sub, counter, v(counter), n(1)));
        emit(op(Op::Cgt, 11 + depth, v(counter), n(0)));
        emit(br(v(11 + depth), h, x));
        --depth;
        start(x);
    }
};

Module randomModule(std::uint64_t seed) {
    Gen g(seed);
    g.start("entry");
    for (int r = 2; r < 6; ++r) g.emit(op(Op::Mov, r, n(static_cast<long long>(g.rng.below(50)) - 10)));
    {
        Inst slot = op(Op::Local, 20, n(24));
        slot.noEscape = g.rng.below(3) != 0;
        g.emit(slot);
        g.emit(op(Op::Add, 21, v(20), n(8)));
        g.emit(op(Op::Add, 22, v(20), n(16)));
        g.emit(op(Op::Local, 23, n(16)));
        g.emit(op(Op::Add, 24, v(23), n(4)));
        g.emit(op(Op::Add, 25, v(23), n(8)));
        g.emit(store(v(23), n(static_cast<long long>(g.rng.below(1000))), 8));
        g.emit(store(v(25), n(static_cast<long long>(g.rng.below(1000))), 8));
        static const int widths[] = {1, 2, 4, 8};
        for (int k = 0; k < 3; ++k) {
            g.slotWidth[k] = widths[g.rng.below(4)];
            g.emit(store(v(20 + k), n(static_cast<long long>(g.rng.below(1000))), g.slotWidth[k]));
        }
    }
    g.statements(4 + g.rng.below(8));
    Operand acc = v(0);
    for (int r = 1; r < 6; ++r) {
        g.emit(op(Op::Xor, 6, acc, v(r)));
        acc = v(6);
    }
    for (int k = 0; k < 3; ++k) {  // the slot's fields count in the result
        Inst ld = op(Op::Load, 7, v(20 + k));
        ld.extra = g.slotWidth[k];
        g.emit(ld);
        g.emit(op(Op::Xor, 6, acc, v(7)));
    }
    for (int at : {23, 25}) {
        Inst ld = op(Op::Load, 7, v(at));
        g.emit(ld);
        g.emit(op(Op::Xor, 6, acc, v(7)));
    }
    g.emit(ret(acc));
    Function f = func("test", 2, std::move(g.blocks));
    f.plainLoads = g.rng.below(2) == 0;  // the programs are plain memory: loads may be merged (opt/cse.cpp)
    Module m;
    // helper(a, b): a small leaf with a branch
    m.funcs.push_back(func("helper", 2,
                           {block("entry", {op(Op::Add, 2, v(0), v(1)), op(Op::Cgt, 3, v(2), n(10)),
                                            br(v(3), "big", "small")}),
                            block("big", {op(Op::Sub, 4, v(2), n(10)), ret(v(4))}),
                            block("small", {op(Op::Mul, 4, v(2), n(3)), ret(v(4))})}));
    // touch(p, x): the byte at p gets x added
    m.funcs.push_back(func("touch", 2,
                           {block("entry", {withExtra(op(Op::Load, 2, v(0)), 1, true), op(Op::Add, 3, v(2), v(1)),
                                            store(v(0), v(3), 1), ret(Operand::none())})}));
    m.funcs.push_back(std::move(f));
    return m;
}

// ---- checks ----
void foldingTests() {
    {  // 2 + 3 folds, and the dead moves go
        Module m = one(func("f", 0, {block("entry", {op(Op::Add, 0, n(2), n(3)), ret(v(0))})}));
        optimizeModule(m);
        check("fold add", text(m) == "func f\nentry:\n  ret 5\n", text(m));
    }
    {  // wrap-around at 64 bits
        Module m = one(func("f", 0, {block("entry", {op(Op::Add, 0, n(INT64_MAX), n(1)), ret(v(0))})}));
        optimizeModule(m);
        check("fold add wraps", text(m) == "func f\nentry:\n  ret " + std::to_string(INT64_MIN) + "\n", text(m));
    }
    {  // a division by a constant zero stays at run time
        Module m = one(func("f", 1, {block("entry", {op(Op::Div, 1, n(7), n(0)), ret(v(1))})}));
        optimizeModule(m);
        check("div by zero kept", countOp(m.funcs[0], Op::Div) == 1, text(m));
    }
    {  // so does a modulo by zero, in either signedness
        Module m = one(func("f", 1, {block("entry", {unsOp(op(Op::Mod, 1, v(0), n(0))), ret(v(1))})}));
        optimizeModule(m);
        check("mod by zero kept", countOp(m.funcs[0], Op::Mod) == 1, text(m));
    }
    {  // INT64_MIN / -1 faults on x86-64: not folded
        Module m = one(func("f", 0, {block("entry", {op(Op::Div, 0, n(INT64_MIN), n(-1)), ret(v(0))})}));
        optimizeModule(m);
        check("min / -1 kept", countOp(m.funcs[0], Op::Div) == 1, text(m));
    }
    {  // the same in unsigned is fine: 2^64-1 / 2
        Module m = one(func("f", 0, {block("entry", {unsOp(op(Op::Div, 0, n(-1), n(2))), ret(v(0))})}));
        optimizeModule(m);
        check("unsigned div folds", text(m) == "func f\nentry:\n  ret " + std::to_string(INT64_MAX) + "\n", text(m));
    }
    {  // signed modulo takes the sign of the dividend
        Module m = one(func("f", 0, {block("entry", {op(Op::Mod, 0, n(-7), n(2)), ret(v(0))})}));
        optimizeModule(m);
        check("signed mod folds", text(m) == "func f\nentry:\n  ret -1\n", text(m));
    }
    {  // a shift by 64 or more, or by a negative count, is not folded
        Module m = one(func("f", 0, {block("entry", {op(Op::Shl, 0, n(1), n(64)), op(Op::Shr, 1, n(1), n(-1)),
                                                     op(Op::Add, 2, v(0), v(1)), ret(v(2))})}));
        optimizeModule(m);
        check("big shifts kept", countOp(m.funcs[0], Op::Shl) == 1 && countOp(m.funcs[0], Op::Shr) == 1, text(m));
    }
    {  // a shift by 63 is exact
        Module m = one(func("f", 0, {block("entry", {op(Op::Shl, 0, n(1), n(63)), ret(v(0))})}));
        optimizeModule(m);
        check("shift 63 folds", text(m) == "func f\nentry:\n  ret " + std::to_string(INT64_MIN) + "\n", text(m));
    }
    {  // arithmetic and logical right shift of a negative value
        Module m = one(func("f", 0, {block("entry", {arith(op(Op::Shr, 0, n(-16), n(2))), op(Op::Shr, 1, n(-16), n(60)),
                                                     op(Op::Add, 2, v(0), v(1)), ret(v(2))})}));
        optimizeModule(m);
        check("sar and shr fold", text(m) == "func f\nentry:\n  ret 11\n", text(m));  // -4 + 15
    }
    {  // a narrowing move: signed byte 200 is -56, unsigned is 200, and 300 is 44
        Module m = one(func("f", 0, {block("entry", {withExtra(op(Op::Mov, 0, n(200)), 1, false),
                                                     withExtra(op(Op::Mov, 1, n(300)), 1, true),
                                                     withExtra(op(Op::Mov, 2, n(200)), 1, true),
                                                     op(Op::Add, 3, v(0), v(1)), op(Op::Add, 4, v(3), v(2)), ret(v(4))})}));
        optimizeModule(m);
        check("narrow moves fold", text(m) == "func f\nentry:\n  ret 188\n", text(m));  // -56 + 44 + 200
    }
    {  // signed and unsigned compares differ on a negative number
        Module m = one(func("f", 0, {block("entry", {op(Op::Clt, 0, n(-1), n(1)), unsOp(op(Op::Clt, 1, n(-1), n(1))),
                                                     op(Op::Add, 2, v(0), v(1)), ret(v(2))})}));
        optimizeModule(m);
        check("compares fold by signedness", text(m) == "func f\nentry:\n  ret 1\n", text(m));
    }
    {  // a value set in a loop is not a constant
        Module m = one(func("f", 1, {block("entry", {op(Op::Mov, 1, n(0)), jmp("loop")}),
                                     block("loop", {op(Op::Add, 1, v(1), n(1)), op(Op::Clt, 2, v(1), v(0)),
                                                    br(v(2), "loop", "done")}),
                                     block("done", {ret(v(1))})}));
        optimizeModule(m);
        check("loop counter not constant", countOp(m.funcs[0], Op::Add) == 1 && m.funcs[0].blocks.size() >= 2, text(m));
    }
}

void algebraTests() {
    {  // x + 0, x - 0, x * 1, x | 0, x ^ 0, x << 0 are x
        Module m = one(func("f", 1, {block("entry", {op(Op::Add, 1, v(0), n(0)), op(Op::Mul, 2, v(1), n(1)),
                                                     op(Op::Or, 3, v(2), n(0)), op(Op::Xor, 4, v(3), n(0)),
                                                     op(Op::Sub, 5, v(4), n(0)), op(Op::Shl, 6, v(5), n(0)), ret(v(6))})}));
        optimizeModule(m);
        check("identities vanish", text(m) == "func f\nentry:\n  ret v0\n", text(m));
    }
    {  // x * 0, x & 0 and x - x are 0; x ^ x too
        Module m = one(func("f", 1, {block("entry", {op(Op::Mul, 1, v(0), n(0)), op(Op::And, 2, v(0), n(0)),
                                                     op(Op::Sub, 3, v(0), v(0)), op(Op::Xor, 4, v(0), v(0)),
                                                     op(Op::Add, 5, v(1), v(2)), op(Op::Add, 6, v(5), v(3)),
                                                     op(Op::Add, 7, v(6), v(4)), ret(v(7))})}));
        optimizeModule(m);
        check("zeroing identities", text(m) == "func f\nentry:\n  ret 0\n", text(m));
    }
    {  // a multiply by a power of two becomes a shift
        Module m = one(func("f", 1, {block("entry", {op(Op::Mul, 1, v(0), n(8)), ret(v(1))})}));
        optimizeModule(m);
        check("mul by 8 is shl 3", countOp(m.funcs[0], Op::Mul) == 0 && countOp(m.funcs[0], Op::Shl) == 1, text(m));
    }
    {  // an unsigned divide and modulo by a power of two are a shift and a mask; the signed forms stay
        Module m = one(func("f", 1, {block("entry", {unsOp(op(Op::Div, 1, v(0), n(8))), unsOp(op(Op::Mod, 2, v(0), n(8))),
                                                     op(Op::Div, 3, v(0), n(8)), op(Op::Mod, 4, v(0), n(8)),
                                                     op(Op::Add, 5, v(1), v(2)), op(Op::Add, 6, v(3), v(4)),
                                                     op(Op::Xor, 7, v(5), v(6)), ret(v(7))})}));
        optimizeModule(m);
        check("unsigned div/mod by 8 are shr/and", countOp(m.funcs[0], Op::Shr) == 1 && countOp(m.funcs[0], Op::And) == 1, text(m));
        check("signed div/mod by 8 stay", countOp(m.funcs[0], Op::Div) == 1 && countOp(m.funcs[0], Op::Mod) == 1, text(m));
        Module before = one(func("f", 1, {block("entry", {unsOp(op(Op::Div, 1, v(0), n(8))), unsOp(op(Op::Mod, 2, v(0), n(8))),
                                                          op(Op::Div, 3, v(0), n(8)), op(Op::Mod, 4, v(0), n(8)),
                                                          op(Op::Add, 5, v(1), v(2)), op(Op::Add, 6, v(3), v(4)),
                                                          op(Op::Xor, 7, v(5), v(6)), ret(v(7))})}));
        bool same = true;
        for (long long x : {0LL, 7LL, 8LL, 9LL, -1LL, -9LL, static_cast<long long>(INT64_MIN), static_cast<long long>(INT64_MAX)})
            same = same && runFunction(before, "f", {x}) == runFunction(m, "f", {x});
        check("unsigned shift/mask give the same values", same, text(m));
    }
    {  // a multiply by 3 stays
        Module m = one(func("f", 1, {block("entry", {op(Op::Mul, 1, v(0), n(3)), ret(v(1))})}));
        optimizeModule(m);
        check("mul by 3 kept", countOp(m.funcs[0], Op::Mul) == 1, text(m));
    }
    {  // a narrowing move of a value loaded at that width or narrower, extended the same way, is a copy; of a signed
       // byte zero-extended (or an unsigned 4-byte value sign-extended), it stays
        auto build = [] {
            return one(func("f", 1, {block("entry", {op(Op::Local, 1, n(16)), store(v(1), v(0), 8),
                                                      withExtra(op(Op::Load, 2, v(1)), 1, true),
                                                      withExtra(op(Op::Mov, 3, v(2)), 4, false),   // u8 as s32: copy
                                                      withExtra(op(Op::Load, 4, v(1)), 1, false),
                                                      withExtra(op(Op::Mov, 5, v(4)), 4, false),   // s8 as s32: copy
                                                      withExtra(op(Op::Mov, 6, v(4)), 4, true),    // s8 as u32: stays
                                                      withExtra(op(Op::Load, 7, v(1)), 4, true),
                                                      withExtra(op(Op::Mov, 8, v(7)), 4, false),   // u32 as s32: stays
                                                      op(Op::Add, 9, v(3), v(5)), op(Op::Add, 10, v(9), v(6)),
                                                      op(Op::Add, 11, v(10), v(8)), ret(v(11))})}));
        };
        Module before = build(), m = build();
        opt::foldAndPropagate(m.funcs[0]);
        int narrow = 0;
        for (const Inst& in : m.funcs[0].blocks[0].code) narrow += in.op == Op::Mov && in.extra < 8;
        bool same = true;
        for (std::int64_t x : {std::int64_t(0x7F), std::int64_t(0x80), std::int64_t(0xFF), std::int64_t(0x12345680),
                               std::int64_t(0x80000001), std::int64_t(0xFFFFFFFF)})
            same = same && runFunction(before, "f", {x}) == runFunction(m, "f", {x});
        check("narrowing move of a narrow load: two copies, two kept", narrow == 2 && same, text(m));
    }
    {  // x == x is 1 for integers
        Module m = one(func("f", 1, {block("entry", {op(Op::Ceq, 1, v(0), v(0)), ret(v(1))})}));
        optimizeModule(m);
        check("x == x", text(m) == "func f\nentry:\n  ret 1\n", text(m));
    }
    {  // a narrowing move of a register is NOT a copy: it must stay
        Module m = one(func("f", 1, {block("entry", {withExtra(op(Op::Mov, 1, v(0)), 1, false), ret(v(1))})}));
        optimizeModule(m);
        check("narrowing move kept", countOp(m.funcs[0], Op::Mov) == 1, text(m));
    }
    {  // x / 1 is x only when nothing can fault: kept as x (unsigned) and for signed too
        Module m = one(func("f", 1, {block("entry", {op(Op::Div, 1, v(0), n(1)), ret(v(1))})}));
        optimizeModule(m);
        check("div by 1", text(m) == "func f\nentry:\n  ret v0\n", text(m));
    }
}

void flowTests() {
    {  // a branch on a constant: the dead side and its block go
        Module m = one(func("f", 1, {block("entry", {op(Op::Mov, 1, n(1)), br(v(1), "yes", "no")}),
                                     block("yes", {ret(n(10))}), block("no", {ret(n(20))})}));
        optimizeModule(m);
        check("constant branch", text(m) == "func f\nentry:\n  ret 10\n", text(m));
    }
    {  // a branch on a value known only through a join of equal constants
        Module m = one(func("f", 1, {block("entry", {br(v(0), "a", "b")}),
                                     block("a", {op(Op::Mov, 1, n(4)), jmp("j")}),
                                     block("b", {op(Op::Mov, 1, n(4)), jmp("j")}),
                                     block("j", {op(Op::Ceq, 2, v(1), n(4)), br(v(2), "t", "e")}),
                                     block("t", {ret(n(1))}), block("e", {ret(n(0))})}));
        optimizeModule(m);
        check("join of equal constants", countOp(m.funcs[0], Op::Br) <= 1 && find(m, "f") &&
                                             text(m).find("ret 0") == std::string::npos, text(m));
    }
    {  // a constant that holds only on the taken edge makes a later branch known
        Module m = one(func("f", 1, {block("entry", {op(Op::Mov, 1, n(0)), op(Op::Ceq, 2, v(1), n(0)), br(v(2), "a", "b")}),
                                     block("a", {op(Op::Mov, 3, n(5)), jmp("j")}),
                                     block("b", {op(Op::Mov, 3, v(0)), jmp("j")}),
                                     block("j", {op(Op::Ceq, 4, v(3), n(5)), br(v(4), "t", "e")}),
                                     block("t", {ret(n(1))}), block("e", {ret(n(2))})}));
        optimizeModule(m);
        check("only feasible branches count", text(m) == "func f\nentry:\n  ret 1\n", text(m));
    }
    {  // an unreachable block is removed
        Module m = one(func("f", 0, {block("entry", {ret(n(1))}), block("dead", {op(Op::Add, 0, n(1), n(2)), ret(v(0))})}));
        optimizeModule(m);
        check("unreachable block", m.funcs[0].blocks.size() == 1, text(m));
    }
    {  // instructions after a terminator are dropped
        Module m = one(func("f", 1, {block("entry", {ret(v(0)), op(Op::Add, 1, v(0), n(1))})}));
        optimizeModule(m);
        check("code after ret", countInsts(m.funcs[0]) == 1, text(m));
    }
    {  // both sides of a branch to the same block is a jump
        Module m = one(func("f", 1, {block("entry", {br(v(0), "x", "x")}), block("x", {ret(n(3))})}));
        optimizeModule(m);
        check("br same target", text(m) == "func f\nentry:\n  ret 3\n", text(m));
    }
    {  // both sides of a branch that lead to empty blocks end at one place: the branch goes
        Module m = one(func("f", 1, {block("entry", {br(v(0), "then", "else")}), block("then", {jmp("end")}),
                                     block("else", {}), block("end", {ret(n(7))})}));
        optimizeModule(m);
        check("empty branches vanish", text(m) == "func f\nentry:\n  ret 7\n", text(m));
    }
    {  // a chain of jumps becomes one block
        Module m = one(func("f", 1, {block("entry", {op(Op::Add, 1, v(0), n(1)), jmp("b")}),
                                     block("b", {op(Op::Add, 2, v(1), n(1)), jmp("c")}),
                                     block("c", {op(Op::Add, 3, v(2), n(1)), ret(v(3))})}));
        optimizeModule(m);
        check("blocks merged", m.funcs[0].blocks.size() == 1, text(m));
    }
    {  // a jump to an empty block that only jumps on is threaded
        Module m = one(func("f", 1, {block("entry", {br(v(0), "hop", "other")}), block("hop", {jmp("end")}),
                                     block("other", {op(Op::Add, 1, v(0), n(1)), jmp("end")}),
                                     block("end", {ret(v(0))})}));
        optimizeModule(m);
        bool hop = false;
        for (const Block& b : m.funcs[0].blocks) hop = hop || b.name == "hop";
        check("empty block threaded", !hop, text(m));
    }
    {  // the loop of a countdown stays a loop and keeps its meaning
        Module m = one(func("f", 1, {block("entry", {jmp("loop")}),
                                     block("loop", {op(Op::Sub, 0, v(0), n(1)), op(Op::Cgt, 1, v(0), n(0)),
                                                    br(v(1), "loop", "out")}),
                                     block("out", {ret(v(0))})}));
        optimizeModule(m);
        check("loop kept", countOp(m.funcs[0], Op::Br) == 1, text(m));
        check("loop runs", runFunction(m, "f", {5}).value == 0, text(m));
    }
}

void deadCodeTests() {
    {  // an unused pure result goes, an unused call stays, an unused store stays
        Module m = one(func("f", 2, {block("entry", {op(Op::Add, 2, v(0), v(1)), call("g", 3, {v(0)}),
                                                     store(v(0), v(1), 8), ret(n(0))})}));
        optimizeModule(m);
        check("dead add removed", countOp(m.funcs[0], Op::Add) == 0, text(m));
        check("call kept", countOp(m.funcs[0], Op::Call) == 1, text(m));
        check("store kept", countOp(m.funcs[0], Op::Store) == 1, text(m));
    }
    {  // an unused load stays (it can fault)
        Module m = one(func("f", 1, {block("entry", {op(Op::Load, 1, v(0)), ret(n(0))})}));
        optimizeModule(m);
        check("load kept", countOp(m.funcs[0], Op::Load) == 1, text(m));
    }
    {  // an unused division stays (it can fault)
        Module m = one(func("f", 2, {block("entry", {op(Op::Div, 2, v(0), v(1)), ret(n(0))})}));
        optimizeModule(m);
        check("div kept", countOp(m.funcs[0], Op::Div) == 1, text(m));
    }
    {  // a value overwritten before it is read is dead (not just unused)
        Module m = one(func("f", 1, {block("entry", {op(Op::Mul, 1, v(0), n(3)), op(Op::Add, 1, v(0), n(2)), ret(v(1))})}));
        optimizeModule(m);
        check("overwritten value dead", countOp(m.funcs[0], Op::Mul) == 0 && countOp(m.funcs[0], Op::Add) == 1, text(m));
    }
    {  // a copy chain collapses
        Module m = one(func("f", 1, {block("entry", {op(Op::Mov, 1, v(0)), op(Op::Mov, 2, v(1)), op(Op::Mov, 3, v(2)),
                                                     op(Op::Add, 4, v(3), n(5)), ret(v(4))})}));
        optimizeModule(m);
        check("copy chain", text(m) == "func f\nentry:\n  add v4, v0, 5\n  ret v4\n", text(m));
    }
    {  // a register whose address is taken is not propagated through
        Module m = one(func("f", 1, {block("entry", {op(Op::Mov, 1, n(5)), op(Op::Lea, 2, v(1)), store(v(2), n(9), 8),
                                                     op(Op::Add, 3, v(1), n(0)), ret(v(3))})}));
        optimizeModule(m);
        const Function& f = m.funcs[0];
        bool retConst = false;
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::Ret && in.a.kind == Operand::Kind::Imm) retConst = true;
        check("address-taken register is not a constant", !retConst && countOp(f, Op::Store) == 1, text(m));
    }
}

void inlineTests() {
    auto add1 = func("add1", 1, {block("entry", {op(Op::Add, 1, v(0), n(1)), ret(v(1))})});
    {  // a small function is inlined and the constant folds through it
        Module m;
        m.funcs.push_back(add1);
        m.funcs.push_back(func("main", 0, {block("entry", {call("add1", 0, {n(41)}), ret(v(0))})}));
        optimizeModule(m);
        check("inline folds", text(m).find("func main\nentry:\n  ret 42\n") != std::string::npos, text(m));
        check("callee kept", find(m, "add1") != nullptr && countInsts(*find(m, "add1")) == 2, text(m));
    }
    {  // two calls, two copies, no clash of registers or labels
        Module m;
        m.funcs.push_back(func("pick", 1, {block("entry", {op(Op::Cgt, 1, v(0), n(10)), br(v(1), "hi", "lo")}),
                                           block("hi", {ret(n(100))}), block("lo", {ret(v(0))})}));
        m.funcs.push_back(func("main", 1, {block("entry", {call("pick", 1, {v(0)}), call("pick", 2, {n(50)}),
                                                           op(Op::Add, 3, v(1), v(2)), ret(v(3))})}));
        optimizeModule(m);
        check("inline twice: no call left", countOp(*find(m, "main"), Op::Call) == 0, text(m));
        Module before;
        before.funcs.push_back(m.funcs[0]);
        before.funcs.push_back(func("main", 1, {block("entry", {call("pick", 1, {v(0)}), call("pick", 2, {n(50)}),
                                                                op(Op::Add, 3, v(1), v(2)), ret(v(3))})}));
        bool same = true;
        for (long long x : {0LL, 5LL, 10LL, 11LL, -3LL, 1000LL})
            same = same && runFunction(before, "main", {x}) == runFunction(m, "main", {x});
        check("inline twice: same results", same, text(m));
    }
    {  // a recursive function is not inlined into itself
        Module m;
        m.funcs.push_back(func("fact", 1, {block("entry", {op(Op::Cle, 1, v(0), n(1)), br(v(1), "base", "rec")}),
                                           block("base", {ret(n(1))}),
                                           block("rec", {op(Op::Sub, 2, v(0), n(1)), call("fact", 3, {v(2)}),
                                                         op(Op::Mul, 4, v(0), v(3)), ret(v(4))})}));
        optimizeModule(m);
        check("recursion kept", countOp(m.funcs[0], Op::Call) == 1, text(m));
        check("recursion runs", runFunction(m, "fact", {5}).value == 120, text(m));
    }
    {  // a callee with a stack local is inlined (its slot becomes the caller's, then a register)
        Module m;
        m.funcs.push_back(func("loc", 1, {block("entry", {op(Op::Local, 1, n(8)), store(v(1), v(0), 8),
                                                          op(Op::Load, 2, v(1)), ret(v(2))})}));
        m.funcs.push_back(func("main", 0, {block("entry", {call("loc", 0, {n(7)}), ret(v(0))})}));
        optimizeModule(m);
        check("a callee with a local is inlined", countOp(*find(m, "main"), Op::Call) == 0 && countOp(*find(m, "main"), Op::Local) == 0 && runFunction(m, "main", {}).value == 7,
              text(m));
    }
    {  // a variadic callee, a call with float arguments and a call through a pointer are left alone
        Function var = func("var", 1, {block("entry", {ret(v(0))})});
        var.varIntNamed = 1;
        Module m;
        m.funcs.push_back(var);
        Inst c = call("var", 0, {n(1)});
        c.variadic = true;
        m.funcs.push_back(func("main", 0, {block("entry", {c, ret(v(0))})}));
        optimizeModule(m);
        check("variadic not inlined", countOp(*find(m, "main"), Op::Call) == 1, text(m));
    }
    {  // an inline (weak) function that reaches file-local data is not inlined elsewhere: the linker keeps one copy of it,
       // and that copy must stay the only way to the data (a static local of an inline function)
        Module m;
        Global g;
        g.name = ".Ls0_n";
        g.size = 4;
        g.bytes.assign(4, 0);
        m.globals.push_back(g);
        Function counter = func("Counter", 0, {block("entry", {leaSym(0, ".Ls0_n"), ret(v(0))})});
        counter.weakSym = true;
        m.funcs.push_back(counter);
        m.funcs.push_back(func("other", 0, {block("entry", {call("Counter", 0, {}), ret(v(0))})}));
        optimizeModule(m);
        check("weak function with local data not inlined", countOp(*find(m, "other"), Op::Call) == 1, text(m));
        m.funcs[0].weakSym = false;  // the same function, not weak: inlined
        m.funcs[1] = func("other", 0, {block("entry", {call("Counter", 0, {}), ret(v(0))})});
        optimizeModule(m);
        check("strong function with local data inlined", countOp(*find(m, "other"), Op::Call) == 0, text(m));
    }
    {  // a big callee is not inlined
        std::vector<Inst> body;
        for (int i = 0; i < 80; ++i) body.push_back(op(Op::Add, i + 1, v(i), n(1)));
        body.push_back(ret(v(80)));
        Module m;
        m.funcs.push_back(func("big", 1, {block("entry", body)}));
        m.funcs.push_back(func("main", 1, {block("entry", {call("big", 1, {v(0)}), ret(v(1))})}));
        optimizeModule(m);
        check("big callee kept as a call", countOp(*find(m, "main"), Op::Call) == 1, text(m));
    }
    {  // a value made on two paths and returned at a join (OkayScript's `return if (c) a else b`) is a return on each
       // path, the same code as the function written that way, so the inliner sizes both the same (opt/cfg.cpp)
        auto joined = [](const std::string& name) {
            Inst fret = ret(v(2));
            fret.fp = true;  // a float result: the copies move its bits, the return reads them
            return func(name, 1, {block("entry", {op(Op::Cgt, 1, v(0), n(10)), br(v(1), "hi", "lo")}),
                                  block("hi", {op(Op::Add, 3, v(0), n(1)), op(Op::Mov, 2, v(3)), jmp("end")}),
                                  block("lo", {op(Op::Mov, 2, n(0x7FF0000000000000LL)), jmp("end")}),
                                  block("end", {fret})});
        };
        auto split = [](const std::string& name) {
            Inst r1 = ret(v(3)), r2 = ret(n(0x7FF0000000000000LL));
            r1.fp = r2.fp = true;
            return func(name, 1, {block("entry", {op(Op::Cgt, 1, v(0), n(10)), br(v(1), "hi", "lo")}),
                                  block("hi", {op(Op::Add, 3, v(0), n(1)), r1}), block("lo", {r2})});
        };
        Module m;
        m.funcs.push_back(joined("joined"));
        m.funcs.push_back(split("split"));
        Module before = m;
        optimizeModule(m);
        const Function& a = *find(m, "joined");
        const Function& b = *find(m, "split");
        check("returned join: no jump or copy left", countOp(a, Op::Jmp) == 0 && countOp(a, Op::Mov) == 0 &&
                                                     countOp(a, Op::Ret) == 2, text(m));
        check("returned join: as small as a return on each side", countInsts(a) == countInsts(b), text(m));
        bool same = true;
        for (long long x : {0LL, 10LL, 11LL, -5LL, 99LL})
            same = same && runFunction(before, "joined", {x}) == runFunction(m, "joined", {x}) &&
                   runFunction(m, "joined", {x}) == runFunction(m, "split", {x});
        check("returned join: same results", same, text(m));
    }
    {  // a total for inlining (design note 115): a chain of small functions, each calling the next, once grew every
       // function by up to the per-caller limit (here about 130,000 instructions added to a module of 2,000); the module's
       // budget caps the sum at kMinModuleGrowth (40,000) or three times the module, whichever is more, and the
       // results stay the same
        const int depth = 400;
        Module m;
        for (int i = 0; i < depth; ++i) {
            const std::string name = "c" + std::to_string(i);
            if (i + 1 == depth) m.funcs.push_back(func(name, 1, {block("entry", {op(Op::Add, 1, v(0), n(1)), ret(v(1))})}));
            else
                m.funcs.push_back(func(name, 1, {block("entry", {call("c" + std::to_string(i + 1), 1, {v(0)}),
                                                                 op(Op::Mul, 2, v(1), v(0)), op(Op::Xor, 3, v(2), v(0)),
                                                                 op(Op::Sub, 4, v(3), v(1)), op(Op::Add, 5, v(4), v(0)),
                                                                 ret(v(5))})}));
        }
        Module before = m;
        long long size0 = 0, size1 = 0;
        for (const Function& f : m.funcs) size0 += countInsts(f);
        optimizeModule(m);
        for (const Function& f : m.funcs) size1 += countInsts(f);
        std::printf("inline chain: %lld -> %lld instructions\n", size0, size1);
        check("inline chain: total growth capped", size1 <= size0 + 40000, std::to_string(size0) + " -> " + std::to_string(size1));
        check("inline chain: still inlined", countOp(*find(m, "c0"), Op::Call) < 1 || size1 > size0, text(m).substr(0, 400));
        bool same = true;
        for (long long x : {0LL, 3LL, -7LL})
            for (const char* f : {"c360", "c390", "c398"})  // the interpreter's depth limit is 60 calls
                same = same && runFunction(before, f, {x}) == runFunction(m, f, {x});
        check("inline chain: same results", same, "");
    }
    {  // a narrow return value keeps its narrowing through the inlined copy
        Module m;
        m.funcs.push_back(func("narrow", 1, {block("entry", {withExtra(ret(v(0)), 1, false)})}));
        m.funcs.push_back(func("main", 1, {block("entry", {call("narrow", 1, {v(0)}), ret(v(1))})}));
        Module before = m;
        optimizeModule(m);
        bool same = true;
        for (long long x : {0LL, 127LL, 128LL, 255LL, 256LL, -1LL, 100000LL})
            same = same && runFunction(before, "main", {x}) == runFunction(m, "main", {x});
        check("narrow return kept", same, text(m));
    }
}

void licmTests() {
    {  // an invariant multiply moves out of the loop
        Module m = one(func("f", 2, {block("entry", {op(Op::Mov, 2, n(0)), op(Op::Mov, 3, n(0)), jmp("loop")}),
                                     block("loop", {op(Op::Mul, 4, v(1), n(7)), op(Op::Add, 3, v(3), v(4)),
                                                    op(Op::Add, 2, v(2), n(1)), op(Op::Clt, 5, v(2), v(0)),
                                                    br(v(5), "loop", "out")}),
                                     block("out", {ret(v(3))})}));
        optimizeModule(m);
        const Function& f = m.funcs[0];
        int loopMuls = 0;
        for (const Block& b : f.blocks)
            if (b.name == "loop")
                for (const Inst& in : b.code)
                    if (in.op == Op::Mul) ++loopMuls;
        check("invariant moved out", loopMuls == 0 && countOp(f, Op::Mul) + countOp(f, Op::Shl) >= 1, text(m));
        check("invariant: same result", runFunction(m, "f", {6, 5}).value == 6 * 35, text(m));
    }
    {  // a value that depends on the loop counter stays
        Module m = one(func("f", 2, {block("entry", {op(Op::Mov, 2, n(0)), op(Op::Mov, 3, n(0)), jmp("loop")}),
                                     block("loop", {op(Op::Mul, 4, v(2), n(7)), op(Op::Add, 3, v(3), v(4)),
                                                    op(Op::Add, 2, v(2), n(1)), op(Op::Clt, 5, v(2), v(0)),
                                                    br(v(5), "loop", "out")}),
                                     block("out", {ret(v(3))})}));
        optimizeModule(m);
        int loopMuls = 0;
        for (const Block& b : m.funcs[0].blocks)
            if (b.name == "loop")
                for (const Inst& in : b.code)
                    if (in.op == Op::Mul || in.op == Op::Shl) ++loopMuls;
        check("dependent value stays", loopMuls == 1, text(m));
    }
    {  // a division is not hoisted (it could fault when the loop runs zero times)
        Module m = one(func("f", 3, {block("entry", {op(Op::Mov, 3, n(0)), jmp("test")}),
                                     block("test", {op(Op::Clt, 4, v(3), v(0)), br(v(4), "body", "out")}),
                                     block("body", {op(Op::Div, 5, v(1), v(2)), op(Op::Add, 3, v(3), n(1)), jmp("test")}),
                                     block("out", {ret(v(3))})}));
        optimizeModule(m);
        bool inEntry = false;
        for (const Inst& in : m.funcs[0].blocks[0].code) inEntry = inEntry || in.op == Op::Div;
        check("div not hoisted", !inEntry && countOp(m.funcs[0], Op::Div) == 1, text(m));
        check("div by zero in loop still faults", runFunction(m, "f", {3, 9, 0}).trap, text(m));
        check("div loop zero trips fine", !runFunction(m, "f", {0, 9, 0}).trap, text(m));
    }
    {  // a load is not hoisted: a store in the loop may change it
        Module m = one(func("f", 2, {block("entry", {op(Op::Mov, 2, n(0)), op(Op::Mov, 3, n(0)), jmp("loop")}),
                                     block("loop", {op(Op::Load, 4, v(1)), op(Op::Add, 4, v(4), n(1)), store(v(1), v(4), 8),
                                                    op(Op::Add, 3, v(3), v(4)), op(Op::Add, 2, v(2), n(1)),
                                                    op(Op::Clt, 5, v(2), v(0)), br(v(5), "loop", "out")}),
                                     block("out", {ret(v(3))})}));
        optimizeModule(m);
        int loopLoads = 0;
        for (const Block& b : m.funcs[0].blocks)
            if (b.name == "loop")
                for (const Inst& in : b.code)
                    if (in.op == Op::Load) ++loopLoads;
        check("load stays in loop", loopLoads == 1, text(m));
    }
    {  // a symbol address moves out of a loop, and out of two nested loops to before the outer one
        Module m = one(func("f", 2, {block("entry", {op(Op::Mov, 2, n(0)), op(Op::Mov, 3, n(0)), jmp("outer")}),
                                     block("outer", {op(Op::Mov, 4, n(0)), jmp("inner")}),
                                     block("inner", {leaSym(5, "table"), op(Op::Add, 6, v(5), v(1)),
                                                     op(Op::Add, 3, v(3), v(6)), op(Op::Add, 4, v(4), n(1)),
                                                     op(Op::Clt, 7, v(4), v(0)), br(v(7), "inner", "next")}),
                                     block("next", {op(Op::Add, 2, v(2), n(1)), op(Op::Clt, 8, v(2), v(0)),
                                                    br(v(8), "outer", "out")}),
                                     block("out", {ret(v(3))})}));
        optimizeModule(m);
        int inLoops = 0;
        for (const Block& b : m.funcs[0].blocks)
            if (b.name == "outer" || b.name == "inner" || b.name == "next")
                for (const Inst& in : b.code)
                    if (in.op == Op::LeaSym) ++inLoops;
        check("leasym out of nested loops", inLoops == 0 && countOp(m.funcs[0], Op::LeaSym) == 1, text(m));
    }
    {  // a value that is read before it is set in the loop is not hoisted (the first pass reads the old value)
        Module m = one(func("f", 2, {block("entry", {op(Op::Mov, 2, n(0)), op(Op::Mov, 3, n(0)), op(Op::Mov, 4, n(100)),
                                                     jmp("loop")}),
                                     block("loop", {op(Op::Add, 3, v(3), v(4)), op(Op::Mul, 4, v(1), n(7)),
                                                    op(Op::Add, 2, v(2), n(1)), op(Op::Clt, 5, v(2), v(0)),
                                                    br(v(5), "loop", "out")}),
                                     block("out", {ret(v(3))})}));
        Module before = m;
        optimizeModule(m);
        bool same = true;
        for (long long n0 : {1LL, 2LL, 4LL}) same = same && runFunction(before, "f", {n0, 3}) == runFunction(m, "f", {n0, 3});
        check("read-before-set not hoisted", same, text(m));
    }
    {  // a conditional definition that is live after the loop is not hoisted
        Module m = one(func("f", 3, {block("entry", {op(Op::Mov, 3, n(5)), op(Op::Mov, 4, n(0)), jmp("test")}),
                                     block("test", {op(Op::Clt, 5, v(4), v(0)), br(v(5), "body", "out")}),
                                     block("body", {op(Op::Add, 4, v(4), n(1)), br(v(2), "set", "test")}),
                                     block("set", {op(Op::Mul, 3, v(1), n(9)), jmp("test")}),
                                     block("out", {ret(v(3))})}));
        Module before = m;
        optimizeModule(m);
        bool same = true;
        for (long long c : {0LL, 1LL})
            for (long long n0 : {0LL, 1LL, 3LL}) same = same && runFunction(before, "f", {n0, 4, c}) == runFunction(m, "f", {n0, 4, c});
        check("conditional def not hoisted", same, text(m));
    }
}

// Round I1 (docs/wiki/okayscript/Performance-and-Benchmarks.md): devirtualization, constant tables, the inliner's call-site context, wider scalar
// replacement.
Global table(const std::string& name, std::vector<std::pair<int, std::string>> relocs, int size, bool rodata = true) {
    Global g;
    g.name = name;
    g.size = size;
    g.rodata = rodata;
    g.localSym = true;
    g.bytes.assign(static_cast<std::size_t>(size), 0);
    g.relocs = std::move(relocs);
    return g;
}
Inst indirect(int dst, int target, std::vector<Operand> args) {
    Inst i = call("", dst, std::move(args));
    i.a = v(target);
    return i;
}
int countIndirect(const Function& f) {
    int n = 0;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if (in.op == Op::Call && in.func.empty()) ++n;
    return n;
}
// The interprocedural steps that run inside inlineCalls (compile-time calls, devirtualization, blocks to the stack),
// without the scalar passes around them.
void inlineCallsForTest(Module& m) { opt::inlineCalls(m); }
void ipoTests() {
    auto twice = func("twice", 1, {block("entry", {op(Op::Add, 1, v(0), v(0)), ret(v(1))})});
    auto neg = func("negate", 1, {block("entry", {op(Op::Neg, 1, v(0)), ret(v(1))})});
    {  // a constant table: a load at a fixed offset of a read-only global is its bytes
        Module m;
        Global g = table("tbl", {}, 16);
        g.bytes[8] = 0x2a;
        g.bytes[9] = 0x01;
        m.globals.push_back(g);
        m.funcs.push_back(func("f", 0, {block("entry", {leaSym(0, "tbl"), op(Op::Add, 1, v(0), n(8)),
                                                        withExtra(op(Op::Load, 2, v(1)), 2, true), ret(v(2))})}));
        optimizeModule(m);
        check("constant table: load folded", text(m) == "func f\nentry:\n  ret 298\n", text(m));
    }
    {  // a writable global is not a constant table
        Module m;
        m.globals.push_back(table("data", {}, 16, false));
        m.funcs.push_back(func("f", 0, {block("entry", {leaSym(0, "data"), op(Op::Load, 1, v(0)), ret(v(1))})}));
        optimizeModule(m);
        check("constant table: writable global still loaded", countOp(m.funcs[0], Op::Load) == 1, text(m));
    }
    {  // the type known at the site: a call through a known table becomes a direct call, then inlined
        Module m;
        m.globals.push_back(table("vt.A", {{8, "twice"}}, 16));
        m.funcs.push_back(twice);
        m.funcs.push_back(func("f", 1, {block("entry", {leaSym(1, "vt.A"), op(Op::Add, 2, v(1), n(8)), op(Op::Load, 3, v(2)),
                                                        indirect(4, 3, {v(0)}), ret(v(4))})}));
        optimizeModule(m);
        check("known table: no call left", countOp(*find(m, "f"), Op::Call) == 0, text(m));
        check("known table: runs", runFunction(m, "f", {21}).value == 42, text(m));
    }
    // f(obj, x) = (*[[obj] + 8])(x): a call through an object's table
    auto viaTable = [&]() {
        return func("f", 2, {block("entry", {op(Op::Load, 2, v(0)), op(Op::Add, 3, v(2), n(8)), op(Op::Load, 4, v(3)),
                                             indirect(5, 4, {v(1)}), ret(v(5))})});
    };
    {  // one implementation in the module: a guarded direct call (inlined); a table from elsewhere still works
        Module m;
        m.globals.push_back(table("vt.A", {{8, "twice"}}, 16));
        m.globals.push_back(table("other", {{8, "negate"}}, 16, false));  // writable: not a candidate
        m.globals.push_back(table("objA", {{0, "vt.A"}}, 8, false));
        m.globals.push_back(table("objB", {{0, "other"}}, 8, false));
        m.funcs.push_back(twice);
        m.funcs.push_back(neg);
        m.funcs.push_back(viaTable());
        m.funcs.push_back(func("useA", 1, {block("entry", {leaSym(1, "objA"), call("f", 2, {v(1), v(0)}), ret(v(2))})}));
        m.funcs.push_back(func("useB", 1, {block("entry", {leaSym(1, "objB"), call("f", 2, {v(1), v(0)}), ret(v(2))})}));
        Module before = m;
        optimizeModule(m);
        const Function& f = *find(m, "f");
        check("guarded call: one test and the fallback", countOp(f, Op::Ceq) == 1 && countIndirect(f) == 1, text(m));
        check("guarded call: hit runs", runFunction(m, "useA", {5}).value == 10, text(m));
        check("guard miss: the table from elsewhere still calls its function", runFunction(m, "useB", {5}).value == -5 &&
                                                                         runFunction(before, "useB", {5}).value == -5, text(m));
        Module again = m;
        optimizeModule(again);
        check("guarded call: not guarded twice", countOp(*find(again, "f"), Op::Ceq) == 1, text(again));
    }
    {  // too many possible targets: the call stays as it is
        Module m;
        m.globals.push_back(table("vt.A", {{8, "twice"}}, 16));
        m.globals.push_back(table("vt.B", {{8, "negate"}}, 16));
        m.globals.push_back(table("vt.C", {{8, "add9"}}, 16));
        m.funcs.push_back(twice);
        m.funcs.push_back(neg);
        m.funcs.push_back(func("add9", 1, {block("entry", {op(Op::Add, 1, v(0), n(9)), ret(v(1))})}));
        m.funcs.push_back(viaTable());
        optimizeModule(m);
        check("three targets: no guards", countOp(*find(m, "f"), Op::Ceq) == 0 && countIndirect(*find(m, "f")) == 1, text(m));
    }
    {  // a target whose arguments do not fit the call is not a candidate
        Module m;
        m.globals.push_back(table("vt.A", {{8, "two"}}, 16));
        m.funcs.push_back(func("two", 2, {block("entry", {op(Op::Add, 2, v(0), v(1)), ret(v(2))})}));
        m.funcs.push_back(viaTable());
        optimizeModule(m);
        check("mismatched target: no guard", countOp(*find(m, "f"), Op::Ceq) == 0, text(m));
    }
    {  // inlining through a function value: apply(fn, x) given &twice is inlined, and then twice too
        Module m;
        m.funcs.push_back(twice);
        m.funcs.push_back(func("apply", 2, {block("entry", {indirect(2, 0, {v(1)}), op(Op::Add, 3, v(2), n(1)), ret(v(3))})}));
        m.funcs.push_back(func("main", 1, {block("entry", {leaSym(1, "twice"), call("apply", 2, {v(1), v(0)}), ret(v(2))})}));
        optimizeModule(m);
        check("function value: no call left", countOp(*find(m, "main"), Op::Call) == 0, text(m));
        check("function value: runs", runFunction(m, "main", {4}).value == 9, text(m));
    }
    {  // recursion limits: mutual recursion is copied a bounded number of times and still computes the same
        Module m;
        m.funcs.push_back(func("even", 1, {block("entry", {op(Op::Ceq, 1, v(0), n(0)), br(v(1), "yes", "no")}),
                                           block("yes", {ret(n(1))}),
                                           block("no", {op(Op::Sub, 2, v(0), n(1)), call("odd", 3, {v(2)}), ret(v(3))})}));
        m.funcs.push_back(func("odd", 1, {block("entry", {op(Op::Ceq, 1, v(0), n(0)), br(v(1), "yes", "no")}),
                                          block("yes", {ret(n(0))}),
                                          block("no", {op(Op::Sub, 2, v(0), n(1)), call("even", 3, {v(2)}), ret(v(3))})}));
        optimizeModule(m);
        check("mutual recursion: calls remain", countOp(*find(m, "even"), Op::Call) >= 1, text(m));
        check("mutual recursion: bounded size", countInsts(*find(m, "even")) < 200, text(m));
        check("mutual recursion: runs", runFunction(m, "even", {7}).value == 0 && runFunction(m, "even", {10}).value == 1, text(m));
    }
    {  // a callee with a call-free path, called in a loop, is inlined; one that always calls is not
        auto grow = func("grow", 1, {block("entry", {op(Op::Add, 1, v(0), n(1)), ret(v(1))})});
        std::vector<Inst> pad;
        for (int i = 0; i < 14; ++i) pad.push_back(op(Op::Xor, 3, v(3), n(i + 1)));
        std::vector<Inst> fast = {op(Op::Cgt, 2, v(0), n(100)), br(v(2), "slow", "fast")};
        auto push = func("push", 1, {block("entry", fast), block("slow", {call("grow", 3, {v(0)}), ret(v(3))}),
                                     block("fast", pad)});
        push.blocks.back().code.push_back(op(Op::Mov, 3, v(0)));
        for (int i = 0; i < 4; ++i) push.blocks.back().code.push_back(op(Op::Add, 3, v(3), n(i)));
        push.blocks.back().code.push_back(ret(v(3)));
        auto loop = [](const std::string& callee) {
            return func("main", 1, {block("entry", {op(Op::Mov, 1, n(0)), op(Op::Mov, 2, n(0))}),
                                    block("head", {op(Op::Clt, 3, v(1), v(0)), br(v(3), "body", "done")}),
                                    block("body", {call(callee, 4, {v(1)}), op(Op::Add, 2, v(2), v(4)),
                                                   op(Op::Add, 1, v(1), n(1)), jmp("head")}),
                                    block("done", {ret(v(2))})});
        };
        Module m;
        m.funcs.push_back(func("grow2", 1, {block("entry", {call("ext", 1, {v(0)}), ret(v(1))})}));
        m.funcs.push_back(push);
        m.funcs.push_back(loop("push"));
        Module before = m;
        optimizeModule(m);
        check("loop call with a fast path: inlined", countOp(*find(m, "main"), Op::Call) <= 1 &&
                                                     [&] {
                                                         for (const Block& b : find(m, "main")->blocks)
                                                             for (const Inst& in : b.code)
                                                                 if (in.op == Op::Call && in.func == "push") return false;
                                                         return true;
                                                     }(), text(m));
        check("loop call with a fast path: same result", runFunction(m, "main", {130}) == runFunction(before, "main", {130}), text(m));
    }
    {  // scalar replacement: a 4-byte tag inside an 8-byte word (an optional copied as whole words)
        Module m;
        Inst slot = op(Op::Local, 1, n(16));
        m.funcs.push_back(func("f", 1, {block("entry", {slot, store(v(1), n(0), 8), store(v(1), n(1), 4),
                                                        op(Op::Add, 2, v(1), n(4)), store(v(2), v(0), 4),
                                                        withExtra(op(Op::Load, 3, v(1)), 4, true), op(Op::Load, 4, v(1)),
                                                        op(Op::Add, 5, v(3), v(4)), ret(v(5))})}));
        Module before = m;
        optimizeModule(m);
        check("mixed widths: slot in registers", countOp(m.funcs[0], Op::Local) == 0 && countOp(m.funcs[0], Op::Load) == 0, text(m));
        bool same = true;
        for (long long x : {0LL, 7LL, -1LL, 0x7fffffffLL})
            same = same && runFunction(m, "f", {x}) == runFunction(before, "f", {x});
        check("mixed widths: same results", same, text(m));
    }
    // sum(n) = 1 + 2 + ... + n by a loop, made too big to inline (padding that cancels out)
    auto sumFn = [] {
        std::vector<Inst> body = {op(Op::Add, 2, v(2), v(1)), op(Op::Add, 1, v(1), n(1))};
        for (int i = 0; i < 60; ++i) body.push_back(op(Op::Xor, 2, v(2), n(1000 + i)));
        for (int i = 0; i < 60; ++i) body.push_back(op(Op::Xor, 2, v(2), n(1000 + i)));
        body.push_back(jmp("head"));
        return func("sum", 1, {block("entry", {op(Op::Mov, 1, n(1)), op(Op::Mov, 2, n(0))}),
                               block("head", {op(Op::Cle, 3, v(1), v(0)), br(v(3), "body", "done")}), block("body", body),
                               block("done", {ret(v(2))})});
    };
    {  // compile-time evaluation: a pure function of constants is replaced by its value
        Module m;
        m.funcs.push_back(sumFn());
        m.funcs.push_back(func("main", 0, {block("entry", {call("sum", 0, {n(10)}), ret(v(0))})}));
        optimizeModule(m);
        check("compile time: pure call folded", text(m).find("func main\nentry:\n  ret 55\n") != std::string::npos, text(m));
    }
    {  // not folded: a store to memory that is not the callee's own (impure)
        Module m;
        m.funcs.push_back(func("poke", 1, {block("entry", {store(v(0), n(1), 8), ret(n(3))})}));
        m.funcs.push_back(func("main", 0, {block("entry", {call("poke", 0, {n(4096)}), ret(v(0))})}));
        optimizeModule(m, 1);
        inlineCallsForTest(m);
        check("compile time: impure call kept", countOp(*find(m, "main"), Op::Call) == 1 || countOp(*find(m, "main"), Op::Store) == 1, text(m));
    }
    {  // not folded: a path that panics (an overflow check, a bounds check) or divides by zero
        Module m;
        Inst panic = call("panic", -1, {});
        panic.noReturn = true;
        m.funcs.push_back(func("checked", 1, {block("entry", {op(Op::Cgt, 1, v(0), n(100)), br(v(1), "bad", "ok")}),
                                              block("bad", {panic, ret(n(0))}), block("ok", {op(Op::Mul, 2, v(0), n(2)), ret(v(2))})}));
        m.funcs.push_back(func("divide", 1, {block("entry", {op(Op::Div, 1, n(100), v(0)), ret(v(1))})}));
        m.funcs.push_back(func("main", 0, {block("entry", {call("checked", 0, {n(500)}), call("checked", 1, {n(5)}),
                                                           call("divide", 2, {n(0)}), op(Op::Add, 3, v(0), v(1)),
                                                           op(Op::Add, 4, v(3), v(2)), ret(v(4))})}));
        inlineCallsForTest(m);
        const Function& mainF = *find(m, "main");
        int panics = 0, divides = 0, folded = 0;
        for (const Block& b : mainF.blocks)
            for (const Inst& in : b.code) {
                panics += in.op == Op::Call && (in.func == "checked" || in.func == "panic");
                divides += (in.op == Op::Call && in.func == "divide") || in.op == Op::Div;
                folded += in.op == Op::Mov && in.dst == 1 && in.a.kind == Operand::Kind::Imm && in.a.imm == 10;
            }
        check("compile time: a panicking path is not folded", panics >= 1, text(m));
        check("compile time: a division by zero is not folded", divides == 1, text(m));
        check("compile time: the call that does not panic is folded", folded == 1, text(m));
    }
    auto alloc = [](int dst, long long size) { return call("okay.mem.Alloc", dst, {n(size)}); };
    auto release = [](int p, long long size) { return call("okay.mem.Free", -1, {v(p), n(size)}); };
    {  // escape analysis: a block used only inside the function and freed goes on the stack
        Module m;
        m.funcs.push_back(func("f", 1, {block("entry", {alloc(1, 16), store(v(1), v(0), 8), op(Op::Add, 2, v(1), n(8)),
                                                        store(v(2), n(7), 8), op(Op::Load, 3, v(1)), op(Op::Load, 4, v(2)),
                                                        release(1, 16), op(Op::Add, 5, v(3), v(4)), ret(v(5))})}));
        inlineCallsForTest(m);
        check("escape: block to the stack", countOp(m.funcs[0], Op::Call) == 0 && countOp(m.funcs[0], Op::Local) == 1, text(m));
        optimizeModule(m);
        check("escape: then into registers", countOp(m.funcs[0], Op::Local) == 0 && runFunction(m, "f", {5}).value == 12, text(m));
    }
    {  // an escaping block stays on the heap: its address stored, returned, or given to another call
        auto stays = [&](std::vector<Inst> use) {
            std::vector<Inst> code = {alloc(1, 16)};
            for (Inst& in : use) code.push_back(in);
            code.push_back(release(1, 16));
            code.push_back(ret(n(0)));
            Module m;
            m.funcs.push_back(func("f", 1, {block("entry", code)}));
            inlineCallsForTest(m);
            int allocs = 0;
            for (const Block& b : m.funcs[0].blocks)
                for (const Inst& in : b.code) allocs += in.op == Op::Call && in.func == "okay.mem.Alloc";
            return countOp(m.funcs[0], Op::Local) == 0 && allocs == 1;
        };
        check("escape: address stored stays on the heap", stays({store(v(0), v(1), 8)}));
        check("escape: address given to a call stays on the heap", stays({call("keep", -1, {v(1)})}));
        check("escape: read past the end stays on the heap", stays({op(Op::Add, 2, v(1), n(16)), op(Op::Load, 3, v(2))}));
        Module m;
        m.funcs.push_back(func("f", 1, {block("entry", {alloc(1, 16), store(v(1), n(1), 8), br(v(0), "keep", "drop")}),
                                        block("keep", {ret(v(1))}), block("drop", {release(1, 16), ret(n(0))})}));
        inlineCallsForTest(m);
        check("escape: returned on one path stays on the heap", countOp(m.funcs[0], Op::Local) == 0, text(m));
        Module leak;
        leak.funcs.push_back(func("f", 1, {block("entry", {alloc(1, 16), store(v(1), n(1), 8), br(v(0), "a", "b")}),
                                           block("a", {ret(n(1))}), block("b", {release(1, 16), ret(n(0))})}));
        inlineCallsForTest(leak);
        check("escape: not freed on every path stays on the heap", countOp(leak.funcs[0], Op::Local) == 0, text(leak));
    }
    {  // a narrow write into a field not yet written keeps the slot in memory (the other bytes are unknown)
        Module m;
        m.funcs.push_back(func("f", 1, {block("entry", {op(Op::Local, 1, n(8)), store(v(1), v(0), 4), op(Op::Load, 2, v(1)),
                                                        ret(v(2))})}));
        optimizeModule(m);
        check("partial write first: slot kept", countOp(m.funcs[0], Op::Local) == 1, text(m));
    }
}

void levelTests() {
    Module m = one(func("f", 0, {block("entry", {op(Op::Add, 0, n(2), n(3)), ret(v(0))})}));
    Module off = m;
    optimizeModule(off, 0);
    check("level 0 changes nothing", text(off) == text(m), text(off));
    Module scalar = m;
    optimizeModule(scalar, 1);
    check("level 1 folds", text(scalar) == "func f\nentry:\n  ret 5\n", text(scalar));
    // level 1 does not inline
    Module n1;
    n1.funcs.push_back(func("add1", 1, {block("entry", {op(Op::Add, 1, v(0), n(1)), ret(v(1))})}));
    n1.funcs.push_back(func("main", 1, {block("entry", {call("add1", 1, {v(0)}), ret(v(1))})}));
    optimizeModule(n1, 1);
    check("level 1 keeps calls", countOp(*find(n1, "main"), Op::Call) == 1, text(n1));
    optimizeModule(n1, 2);
    check("level 2 inlines", countOp(*find(n1, "main"), Op::Call) == 0, text(n1));
}

void unknownTests() {
    {  // a function that calls setjmp is not touched at all
        Module m = one(func("f", 0, {block("entry", {call("__okay_setjmp", 0, {n(0)}), op(Op::Add, 1, n(2), n(3)),
                                                     op(Op::Add, 2, v(1), n(0)), ret(v(2))})}));
        std::string before = text(m);
        optimizeModule(m);
        check("setjmp function left alone", text(m) == before, text(m));
    }
    // The floating-point flag: an fp add is never folded as an integer add. Its operands here are a NaN (all exponent
    // bits, fraction 1) and 2, which as integers would give 0x7FF0000000000003; a NaN is not folded at all.
    Inst fadd = op(Op::Add, 0, n(0x7FF0000000000001LL), n(2));
    fadd.fp = true;
    fadd.extra = 8;
    Module m = one(func("f", 0, {block("entry", {fadd, ret(v(0))})}));
    optimizeModule(m);
    bool kept = false;
    for (const Inst& in : m.funcs[0].blocks[0].code) kept = kept || (in.op == Op::Add && in.fp);
    check("fp add not folded as integer", kept, text(m));
}

// Float constant folding (opt/scalar.cpp foldFloatConstant, and opt/ctfe.cpp through it): the result is the bits the host's
// IEEE 754 arithmetic gives, worked out here the same way with volatile operands (one rounding per operation); NaN
// results and out-of-range conversions stay for run time.
std::int64_t dbits(double d) {
    std::int64_t b = 0;
    std::memcpy(&b, &d, 8);
    return b;
}
std::int64_t fbits32(float f) {
    std::uint32_t b = 0;
    std::memcpy(&b, &f, 4);
    return static_cast<std::int64_t>(b);
}
Inst fop(Op o, int dst, Operand a, Operand b, int width) {
    Inst in = op(o, dst, a, b);
    in.fp = true;
    in.extra = width;
    return in;
}
Inst fcvt(int dst, Operand a, int src, int code) {
    Inst in = op(Op::Cvt, dst, a, n(code));
    in.fp = true;
    in.extra = src;
    return in;
}
// Optimizes "code; ret v<last>" and gives the returned constant, or says it was not one (fpLeft: float ops left).
bool foldsTo(std::vector<Inst> code, int last, std::int64_t& value, int* fpLeft = nullptr) {
    Inst r = ret(v(last));
    code.push_back(r);
    Module m = one(func("f", 0, {block("entry", code)}));
    optimizeModule(m);
    int left = 0;
    bool constant = false;
    for (const Block& b : m.funcs[0].blocks)
        for (const Inst& in : b.code) {
            if (in.fp && in.op != Op::Ret) ++left;
            if (in.op == Op::Ret && in.a.kind == Operand::Kind::Imm) {
                constant = true;
                value = in.a.imm;
            }
        }
    if (fpLeft) *fpLeft = left;
    return constant && left == 0;
}

void floatFoldTests() {
    volatile double a = 0.1, b = 0.2, three = 3.0, zero = 0.0, two = 2.0;
    volatile float fa = 0.1f, fb = 0.2f;
    std::int64_t got = 0;
    int left = 0;
    {
        const double sum = a + b;
        const double want = sum * three;
        check("float: 0.1 + 0.2, then * 3, folds bit for bit",
              foldsTo({fop(Op::Add, 0, n(dbits(0.1)), n(dbits(0.2)), 8), fop(Op::Mul, 1, v(0), n(dbits(3.0)), 8)}, 1, got) &&
                  got == dbits(want),
              std::to_string(got));
    }
    {
        const float want = fa + fb;
        check("float: f32 0.1 + 0.2 folds to its own bits",
              foldsTo({fop(Op::Add, 0, n(fbits32(0.1f)), n(fbits32(0.2f)), 4)}, 0, got) && got == fbits32(want),
              std::to_string(got));
    }
    check("float: 1 / 0 is +inf", foldsTo({fop(Op::Div, 0, n(dbits(1.0)), n(dbits(0.0)), 8)}, 0, got) &&
                                       got == 0x7FF0000000000000LL, std::to_string(got));
    check("float: 0 / 0 (a NaN) is left for run time",
          !foldsTo({fop(Op::Div, 0, n(dbits(0.0)), n(dbits(zero)), 8)}, 0, got, &left) && left == 1, std::to_string(left));
    check("float: sqrt(-1) (a NaN) is left", !foldsTo({fop(Op::Sqrt, 0, n(dbits(-1.0)), Operand::none(), 8)}, 0, got));
    check("float: sqrt(2) is the correctly rounded root",
          foldsTo({fop(Op::Sqrt, 0, n(dbits(2.0)), Operand::none(), 8)}, 0, got) && got == dbits(std::sqrt(static_cast<double>(two))));
    check("float: -0 + 0 is +0 and -0 + -0 is -0",
          foldsTo({fop(Op::Add, 0, n(dbits(-0.0)), n(dbits(0.0)), 8)}, 0, got) && got == 0 &&
              foldsTo({fop(Op::Add, 0, n(dbits(-0.0)), n(dbits(-0.0)), 8)}, 0, got) && got == INT64_MIN);
    check("float: a subnormal result is kept (no flush to zero)",
          foldsTo({fop(Op::Mul, 0, n(dbits(2.2250738585072014e-308)), n(dbits(0.5)), 8)}, 0, got) &&
              got == dbits(1.1125369292536007e-308));
    check("float: sign flip is the bits", foldsTo({fop(Op::Xor, 0, n(dbits(1.5)), n(INT64_MIN), 8)}, 0, got) &&
                                               got == dbits(-1.5));
    check("float: 3.9 and -3.9 to long are 3 and -3",
          foldsTo({fcvt(0, n(dbits(3.9)), 8, -8)}, 0, got) && got == 3 && foldsTo({fcvt(0, n(dbits(-3.9)), 8, -8)}, 0, got) &&
              got == -3);
    check("float: 1e19 to long (out of range) is left", !foldsTo({fcvt(0, n(dbits(1e19)), 8, -8)}, 0, got));
    check("float: 3e9 to int (out of range) is left, -2^31 folds",
          !foldsTo({fcvt(0, n(dbits(3e9)), 8, -4)}, 0, got) && foldsTo({fcvt(0, n(dbits(-2147483648.0)), 8, -4)}, 0, got) &&
              got == -2147483648LL);
    check("float: 2^53 + 1 to double rounds to even (2^53)",
          foldsTo({fcvt(0, n(9007199254740993LL), 0, 8)}, 0, got) && got == dbits(9007199254740992.0));
    check("float: 2^24 + 1 to float rounds once (2^24)",
          foldsTo({fcvt(0, n(16777217), 0, 4)}, 0, got) && got == fbits32(16777216.0f));
    check("float: double 1 + 2^-24 to float is a tie, to even (1)",
          foldsTo({fcvt(0, n(dbits(1.0 + 1.0 / 16777216.0)), 8, 4)}, 0, got) && got == fbits32(1.0f));
    check("float: float 0.1 to double is exact",
          foldsTo({fcvt(0, n(fbits32(0.1f)), 4, 8)}, 0, got) && got == dbits(static_cast<double>(0.1f)));
    check("float: compares fold (1.5 < 2.5, -0 == 0)",
          foldsTo({fop(Op::Clt, 0, n(dbits(1.5)), n(dbits(2.5)), 8)}, 0, got) && got == 1 &&
              foldsTo({fop(Op::Ceq, 0, n(dbits(-0.0)), n(dbits(0.0)), 8)}, 0, got) && got == 1 &&
              foldsTo({fop(Op::Cgt, 0, n(fbits32(1.0f)), n(fbits32(2.0f)), 4)}, 0, got) && got == 0);
    check("float: a compare with a NaN is left", !foldsTo({fop(Op::Clt, 0, n(0x7FF8000000000000LL), n(dbits(1.0)), 8)}, 0, got));
    {  // compile-time calls with float arguments: sq(x) = x * x + 1 with x = 3 is 10; with x a NaN the call or its
       // inlined code stays
        auto sq = [] {
            Inst r = ret(v(2));
            r.fp = true;
            r.extra = 8;
            Function f = func("sq", 0, {block("entry", {fop(Op::Mul, 1, v(0), v(0), 8), fop(Op::Add, 2, v(1), n(dbits(1.0)), 8), r})});
            f.fpParams = {0};
            f.fpParamWidths = {8};
            return f;
        };
        auto main = [](std::int64_t x) {
            Inst c = call("sq", 0, {});
            c.fp = true;
            c.fpArgs = {n(x)};
            c.fpWidths = {8};
            Inst r = ret(v(0));
            r.fp = true;
            r.extra = 8;
            return func("main", 0, {block("entry", {c, r})});
        };
        Module m;
        m.funcs.push_back(sq());
        m.funcs.push_back(main(dbits(3.0)));
        optimizeModule(m);
        const Function& mf = *find(m, "main");
        bool ten = countOp(mf, Op::Call) == 0;
        for (const Block& bl : mf.blocks)
            for (const Inst& in : bl.code)
                if (in.op == Op::Ret) ten = ten && in.a.kind == Operand::Kind::Imm && in.a.imm == dbits(10.0);
        check("float: sq(3.0) folds to 10.0", ten, text(m));
        // the interpreter itself (foldConstantCalls), before any inlining
        Module m2;
        m2.funcs.push_back(sq());
        m2.funcs.push_back(main(dbits(3.0)));
        check("float: foldConstantCalls runs a float function", opt::foldConstantCalls(m2) && countOp(*find(m2, "main"), Op::Call) == 0,
              text(m2));
        Module m3;
        m3.funcs.push_back(sq());
        m3.funcs.push_back(main(0x7FF8000000000000LL));
        check("float: foldConstantCalls leaves a NaN argument's call", !opt::foldConstantCalls(m3), text(m3));
    }
}

void differentialTests() {
    int bad = 0;
    int programs = 0;
    int changed = 0;
    std::string first;
    const std::uint64_t seeds = std::getenv("OPT_FUZZ") ? static_cast<std::uint64_t>(std::atoi(std::getenv("OPT_FUZZ"))) : 600;
    for (std::uint64_t seed = 1; seed <= seeds; ++seed) {
        Module base = randomModule(seed * 7919u);
        for (int level : {1, 2}) {
            Module m = base;
            optimizeModule(m, level);
            ++programs;
            if (text(m) != text(base)) ++changed;
            for (long long a : {0LL, 1LL, -1LL, 7LL, 1000LL}) {
                Outcome want = runFunction(base, "test", {a, a * 3 - 2});
                Outcome got = runFunction(m, "test", {a, a * 3 - 2});
                if (!(want == got)) {
                    if (first.empty()) first = "seed " + std::to_string(seed * 7919u) + " level " + std::to_string(level);
                    ++bad;
                    break;
                }
            }
        }
    }
    check("random programs agree before and after (" + std::to_string(programs) + " runs)", bad == 0, first);
    check("the random programs really were changed", changed * 10 > programs * 9, std::to_string(changed));
}

}  // namespace

// Scalar replacement of stack slots (opt/promote.cpp) and the placement of panic blocks (opt/cfg.cpp).
void promoteTests() {
    Inst slot8 = op(Op::Local, 1, n(16));
    {  // fields read and written at their widths become registers: no slot, no load, no store
        Module m = one(func("f", 1, {block("entry", {slot8, op(Op::Add, 2, v(1), n(8)), store(v(1), v(0), 8),
                                                     store(v(2), n(300), 1), withExtra(op(Op::Load, 3, v(1)), 8),
                                                     withExtra(op(Op::Load, 4, v(2)), 1, true),
                                                     op(Op::Add, 5, v(3), v(4)), ret(v(5))})}));
        optimizeModule(m, 1);
        check("promote: slot gone", countOp(m.funcs[0], Op::Local) == 0 && countOp(m.funcs[0], Op::Load) == 0 &&
                                        countOp(m.funcs[0], Op::Store) == 0, text(m));
        check("promote: the byte is narrowed", runFunction(m, "f", {5}).value == 5 + 44, text(m));
    }
    {  // a field read with a narrower width than it is written (round I1: the low bytes of the word, narrowed)
        Module m = one(func("f", 1, {block("entry", {slot8, store(v(1), v(0), 8), withExtra(op(Op::Load, 3, v(1)), 4),
                                                     ret(v(3))})}));
        optimizeModule(m, 1);
        check("promote: a narrower read of a word is promoted", countOp(m.funcs[0], Op::Local) == 0, text(m));
        check("promote: the narrower read sign-extends the low bytes",
              runFunction(m, "f", {0x1fffffffeLL}).value == -2 && runFunction(m, "f", {0x100000005LL}).value == 5, text(m));
    }
    {  // accesses that overlap without one holding the other: stays in memory
        Module m = one(func("f", 1, {block("entry", {op(Op::Local, 1, n(16)), store(v(1), v(0), 8), op(Op::Add, 2, v(1), n(4)),
                                                     op(Op::Load, 3, v(2)), ret(v(3))})}));
        optimizeModule(m, 1);
        check("promote: overlapping widths stay", countOp(m.funcs[0], Op::Local) == 1, text(m));
    }
    {  // a field read before it is written: the slot stays (the bytes the stack had are what the program reads)
        Module m = one(func("f", 1, {block("entry", {slot8, withExtra(op(Op::Load, 3, v(1)), 8), store(v(1), v(0), 8),
                                                     withExtra(op(Op::Load, 4, v(1)), 8), op(Op::Add, 5, v(3), v(4)),
                                                     ret(v(5))})}));
        optimizeModule(m, 1);
        check("promote: read before written stays", countOp(m.funcs[0], Op::Local) == 1, text(m));
    }
    {  // the address stored as a value: stays
        Module m = one(func("f", 1, {block("entry", {slot8, op(Op::Local, 2, n(8)), store(v(2), v(1), 8),
                                                     store(v(1), v(0), 8), withExtra(op(Op::Load, 3, v(1)), 8),
                                                     ret(v(3))})}));
        optimizeModule(m, 1);
        check("promote: an escaped address stays", countOp(m.funcs[0], Op::Load) >= 1, text(m));
    }
    // given to a call: only with noEscape, and then stored before and read back after the call
    auto callModule = [&](bool noEscape) {
        Module m;
        m.funcs.push_back(func("bump", 1, {block("entry", {withExtra(op(Op::Load, 1, v(0)), 8), op(Op::Add, 2, v(1), n(10)),
                                                           store(v(0), v(2), 8), ret(Operand::none())})}));
        Inst s = slot8;
        s.noEscape = noEscape;
        Inst c = call("bump", -1, {v(1)});
        m.funcs.push_back(func("f", 1, {block("entry", {s, store(v(1), v(0), 8), c, withExtra(op(Op::Load, 3, v(1)), 8),
                                                        op(Op::Add, 4, v(3), n(1)), store(v(1), v(4), 8), c,
                                                        withExtra(op(Op::Load, 5, v(1)), 8), ret(v(5))})}));
        return m;
    };
    {
        Module m = callModule(false);
        optimizeModule(m, 1);
        check("promote: no promise, no change", countOp(*find(m, "f"), Op::Load) == 2, text(m));
        check("promote: no promise runs", runFunction(m, "f", {1}).value == 22, text(m));
        Module p = callModule(true);
        optimizeModule(p, 1);
        check("promote: with the promise runs", runFunction(p, "f", {1}).value == 22, text(p));
        // the store of the second v0 + 11 is the store before the second call; nothing is read from memory between
        check("promote: fields around calls", countOp(*find(p, "f"), Op::Store) == 2, text(p));
    }
    {  // a call that returns a number and takes the address: its result could point into the slot, so it stays
        Module m;
        m.funcs.push_back(func("id", 1, {block("entry", {ret(v(0))})}));
        Inst s = slot8;
        s.noEscape = true;
        m.funcs.push_back(func("f", 1, {block("entry", {s, store(v(1), v(0), 8), call("id", 2, {v(1)}),
                                                        store(v(2), n(9), 8), withExtra(op(Op::Load, 3, v(1)), 8),
                                                        ret(v(3))})}));
        optimizeModule(m, 1);
        check("promote: an address result keeps the slot", runFunction(m, "f", {4}).value == 9, text(m));
    }
    {  // a panic block (a call that does not return) goes after the hot code, and does not count against inlining;
       // what follows such a call in its block never runs
        Inst panic = call("die", -1, {n(1)});
        panic.noReturn = true;
        Module m;
        m.funcs.push_back(func("get", 2, {block("entry", {unsOp(op(Op::Cge, 2, v(1), n(10))), br(v(2), "bad", "ok")}),
                                          block("bad", {panic, panic, panic, panic, ret(n(0))}),
                                          block("ok", {op(Op::Shl, 3, v(1), n(3)), op(Op::Add, 4, v(0), v(3)),
                                                       withExtra(op(Op::Load, 5, v(4)), 8), ret(v(5))})}));
        m.funcs.push_back(func("main", 1, {block("entry", {op(Op::Local, 1, n(80)), store(v(1), n(5), 8),
                                                           call("get", 2, {v(1), v(0)}), ret(v(2))})}));
        Module lone;
        lone.funcs.push_back(m.funcs[0]);
        optimizeModule(lone, 1);
        check("cold block last", lone.funcs[0].blocks.back().name == "bad", text(lone));
        optimizeModule(m, 2);
        check("cold blocks do not stop inlining", countOp(*find(m, "main"), Op::Call) == 1, text(m));
        check("cold block inlined runs", runFunction(m, "main", {0}).value == 5, text(m));
    }
}

// opt/cse.cpp and the loads opt/licm.cpp moves. The slot at v1 stays in memory: keep() gets its address without the
// no-escape promise.
void redundancyTests() {
    // keep(p) writes p's second word 200 times: too big to inline, so p stays an address in memory
    auto keepFn = [] {
        std::vector<Inst> code{op(Op::Add, 1, v(0), n(8))};
        for (int i = 0; i < 200; ++i) code.push_back(store(v(1), n(i), 8));
        code.push_back(ret(Operand::none()));
        return func("keep", 1, {block("entry", code)});
    };
    auto checked = [&](bool plain) {
        Module m;
        m.funcs.push_back(keepFn());
        Function f = func("f", 1, {block("entry", {op(Op::Local, 1, n(16)), store(v(1), n(5), 8), call("keep", -1, {v(1)}),
                                                   withExtra(op(Op::Load, 3, v(1)), 8), op(Op::Clt, 4, v(0), v(3)),
                                                   br(v(4), "in", "out")}),
                                   block("in", {withExtra(op(Op::Load, 6, v(1)), 8), op(Op::Cge, 7, v(0), v(6)),
                                                br(v(7), "bad", "good")}),
                                   block("bad", {ret(n(99))}), block("good", {ret(n(1))}), block("out", {ret(n(2))})});
        f.plainLoads = plain;
        m.funcs.push_back(f);
        optimizeModule(m, 1);
        return m;
    };
    {  // the load is read again and the bounds check after the loop test is decided by it
        Module m = checked(true);
        const Function& f = *find(m, "f");
        check("cse: one load, the second compare gone", countOp(f, Op::Load) == 1 && countOp(f, Op::Cge) == 0 &&
                                                          countOp(f, Op::Clt) + countOp(f, Op::Cgt) == 1, text(m));
        check("cse: runs", runFunction(m, "f", {3}).value == 1 && runFunction(m, "f", {7}).value == 2, text(m));
    }
    {  // without the plain-memory promise the loads stay
        Module m = checked(false);
        check("cse: loads stay without the promise", countOp(*find(m, "f"), Op::Load) == 2, text(m));
        check("cse: runs without the promise", runFunction(m, "f", {3}).value == 1, text(m));
    }
    {  // a store between two loads of one address: the second load reads the stored value (forwarded)
        Module m;
        m.funcs.push_back(keepFn());
        Function f = func("f", 1, {block("entry", {op(Op::Local, 1, n(16)), store(v(1), n(5), 8), call("keep", -1, {v(1)}),
                                                   withExtra(op(Op::Load, 2, v(1)), 8), store(v(1), v(0), 8),
                                                   withExtra(op(Op::Load, 3, v(1)), 8), op(Op::Add, 4, v(2), v(3)),
                                                   ret(v(4))})});
        f.plainLoads = true;
        m.funcs.push_back(f);
        optimizeModule(m, 1);
        check("cse: the stored value is forwarded", countOp(*find(m, "f"), Op::Load) == 1, text(m));
        check("cse: store between runs", runFunction(m, "f", {10}).value == 15, text(m));
    }
    {  // the same computation twice from registers set once: one stays
        Module m = one(func("f", 2, {block("entry", {op(Op::Mul, 2, v(0), v(1)), op(Op::Mul, 3, v(1), v(0)),
                                                     op(Op::Sub, 4, v(2), v(3)), op(Op::Add, 5, v(4), v(2)), ret(v(5))})}));
        optimizeModule(m, 1);
        check("cse: a common subexpression", countOp(m.funcs[0], Op::Mul) == 1 && countOp(m.funcs[0], Op::Sub) == 0,
              text(m));
        check("cse: common subexpression runs", runFunction(m, "f", {6, 7}).value == 42, text(m));
    }
    {  // a loop that writes no memory: the invariant load of the loop test leaves the loop (level 2)
        Module m;
        m.funcs.push_back(keepFn());
        Function f = func("f", 1, {block("entry", {op(Op::Local, 1, n(16)), store(v(1), v(0), 8), call("keep", -1, {v(1)}),
                                                   op(Op::Mov, 2, n(0)), op(Op::Mov, 3, n(0)), jmp("test")}),
                                   block("test", {withExtra(op(Op::Load, 4, v(1)), 8), op(Op::Clt, 5, v(2), v(4)),
                                                  br(v(5), "body", "out")}),
                                   block("body", {op(Op::Add, 3, v(3), v(2)), op(Op::Add, 2, v(2), n(1)), jmp("test")}),
                                   block("out", {ret(v(3))})});
        f.plainLoads = true;
        m.funcs.push_back(f);
        optimizeModule(m, 2);
        const Function& g = *find(m, "f");
        int loopLoads = 0;
        for (const Block& b : g.blocks) {
            bool inLoop = false;
            for (const Inst& in : b.code)
                if (in.op == Op::Br && (in.label == b.name || in.label2 == b.name)) inLoop = true;
            if (inLoop)
                for (const Inst& in : b.code) loopLoads += in.op == Op::Load ? 1 : 0;
        }
        check("licm: the loop test's load leaves the loop", loopLoads == 0 && countOp(g, Op::Load) >= 1, text(m));
        check("licm: hoisted load runs", runFunction(m, "f", {5}).value == 10 && runFunction(m, "f", {0}).value == 0,
              text(m));
    }
}

// Ranges in opt/cse.cpp: a compare that the known bounds decide becomes a constant; one they do not decide stays.
void rangeTests() {
    {  // k & 63 is in [0, 63]: the check "k & 63 < 64" (unsigned) is always true
        Inst lt = op(Op::Clt, 2, v(1), n(64));
        lt.uns = true;
        Module m = one(func("f", 1, {block("entry", {op(Op::And, 1, v(0), n(63)), lt, br(v(2), "ok", "bad")}),
                                     block("ok", {ret(v(1))}), block("bad", {ret(n(-1))})}));
        optimizeModule(m, 1);
        check("range: k & 63 < 64 decided", countOp(m.funcs[0], Op::Clt) + countOp(m.funcs[0], Op::Cgt) == 0, text(m));
        check("range: k & 63 runs", runFunction(m, "f", {1000}).value == (1000 & 63), text(m));
    }
    {  // k & 127 may be 64 or more: the check stays
        Inst lt = op(Op::Clt, 2, v(1), n(64));
        lt.uns = true;
        Module m = one(func("f", 1, {block("entry", {op(Op::And, 1, v(0), n(127)), lt, br(v(2), "ok", "bad")}),
                                     block("ok", {ret(v(1))}), block("bad", {ret(n(-1))})}));
        optimizeModule(m, 1);
        check("range: k & 127 < 64 kept", countOp(m.funcs[0], Op::Clt) + countOp(m.funcs[0], Op::Cgt) == 1, text(m));
        check("range: k & 127 runs", runFunction(m, "f", {100}).value == -1 && runFunction(m, "f", {7}).value == 7,
              text(m));
    }
    {  // floats: below "x < 10" x is not a NaN and "x < 20" is true; on the other side x may be a NaN, so "x < 5" is
       // false (false for a NaN too) but "x >= 5" is not known
        auto fbits = [](double d) {
            std::int64_t b = 0;
            std::memcpy(&b, &d, sizeof b);
            return n(b);
        };
        auto fcmp = [&](Op o, int dst, int reg, double k) {
            Inst c = op(o, dst, v(reg), fbits(k));
            c.fp = true;
            c.extra = 8;
            return c;
        };
        Inst cvt = op(Op::Cvt, 1, v(0), n(8));
        cvt.fp = true;
        cvt.extra = 0;  // from an integer
        Module m = one(func("f", 1, {block("entry", {cvt, fcmp(Op::Clt, 2, 1, 10.0), br(v(2), "in", "out")}),
                                     block("in", {fcmp(Op::Clt, 3, 1, 20.0), ret(v(3))}),
                                     block("out", {fcmp(Op::Clt, 4, 1, 5.0), fcmp(Op::Cge, 5, 1, 5.0),
                                                   op(Op::Add, 6, v(4), v(5)), ret(v(6))})}));
        optimizeModule(m, 1);
        int fpCompares = 0;
        for (const Block& b : m.funcs[0].blocks)
            for (const Inst& in : b.code)
                if (in.fp && (in.op == Op::Clt || in.op == Op::Cle || in.op == Op::Cgt || in.op == Op::Cge ||
                              in.op == Op::Ceq || in.op == Op::Cne))
                    fpCompares += 1;
        check("range: float compares decided where the bounds and NaN allow", fpCompares == 2, text(m));
    }
}

// opt/scalar.cpp coalesceCopies: "t = i + 1; i = t; test t" is "i = i + 1; test i".
void coalesceTests() {
    Module m = one(func("f", 1, {block("entry", {op(Op::Mov, 1, n(0)), op(Op::Mov, 2, n(0)), jmp("loop")}),
                                 block("loop", {op(Op::Add, 2, v(2), v(1)), op(Op::Add, 3, v(1), n(1)), op(Op::Mov, 1, v(3)),
                                                op(Op::Clt, 4, v(3), v(0)), br(v(4), "loop", "out")}),
                                 block("out", {ret(v(2))})}));
    optimizeModule(m, 1);
    check("coalesce: the counter's copy is gone", countOp(m.funcs[0], Op::Mov) <= 2, text(m));
    check("coalesce: runs", runFunction(m, "f", {5}).value == 10, text(m));
}

// A switch (a jump through a table): decided when its index is known, a jump when every entry is the default, its
// entries threaded past empty blocks, inlined with its labels renamed, and the same results as before in every case.
void switchTests() {
    namespace sp = switch_programs;
    int count = 0;
    const long long* xs = sp::pickArgs(count);
    {
        Module before = one(sp::pickFunction("f"));
        Module m = before;
        optimizeModule(m);
        bool same = true;
        for (int i = 0; i < count; ++i)
            same = same && runFunction(m, "f", {xs[i]}).value == sp::pickExpected(xs[i]) &&
                   runFunction(before, "f", {xs[i]}).value == sp::pickExpected(xs[i]);
        check("switch: the same results before and after the optimizer", same, text(m));
        check("switch: kept when the index is not known", countOp(m.funcs[0], Op::Switch) == 1, text(m));
    }
    {
        Module m = one(func("main", 0, {block("entry", {call("pick", 0, {n(5)}), ret(v(0))})}));
        m.funcs.push_back(sp::pickFunction("pick"));
        optimizeModule(m);
        check("switch: decided once pick(5) is inlined", text(m).find("func main\nentry:\n  ret 101\n") == 0, text(m));
    }
    {
        Module m = one(func("g", 1, {block("entry", {call("pick", 1, {v(0)}), op(Op::Add, 2, v(1), n(1)), ret(v(2))})}));
        m.funcs.push_back(sp::pickFunction("pick"));
        optimizeModule(m);
        bool same = true;
        for (int i = 0; i < count; ++i)
            same = same && runFunction(m, "g", {xs[i]}).value == static_cast<long long>(static_cast<std::uint64_t>(sp::pickExpected(xs[i])) + 1);
        check("switch: inlined into a caller, its labels renamed", countOp(*find(m, "g"), Op::Call) == 0 &&
                                                                    countOp(*find(m, "g"), Op::Switch) == 1 && same,
              text(m));
    }
    {
        Module m = one(func("f", 1, {block("entry", {sw(v(0), "d", {"e1", "d", "e2"})}), block("e1", {jmp("a")}),
                                     block("e2", {}), block("a", {ret(n(1))}), block("d", {ret(n(2))})}));
        optimizeModule(m);
        bool threaded = false;
        for (const Block& b : m.funcs[0].blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::Switch) threaded = in.labels == std::vector<std::string>{"a", "d", "a"};
        check("switch: entries go straight past blocks that only jump", threaded, text(m));
        bool same = true;
        for (long long x : {-1LL, 0LL, 1LL, 2LL, 3LL}) same = same && runFunction(m, "f", {x}).value == (x == 0 || x == 2 ? 1 : 2);
        check("switch: threaded entries run", same, text(m));
    }
    {
        Module m = one(func("f", 1, {block("entry", {sw(v(0), "d", {"d", "d"})}), block("d", {ret(n(9))})}));
        optimizeModule(m);
        check("switch: every entry the default is a jump", countOp(m.funcs[0], Op::Switch) == 0 &&
                                                            text(m) == "func f\nentry:\n  ret 9\n", text(m));
    }
    {
        Module m = one(func("f", 0, {block("entry", {sw(n(-1), "d", {"a"})}), block("a", {ret(n(1))}), block("d", {ret(n(2))})}));
        optimizeModule(m);
        check("switch: a negative constant index takes the default", text(m) == "func f\nentry:\n  ret 2\n", text(m));
    }
}

// If-conversion (opt/select.cpp): the shapes it converts, the ones it must not, and the results on many inputs.
void selectTests() {
    auto same = [](const Module& before, const Module& after, std::vector<std::vector<std::int64_t>> inputs) {
        for (const auto& in : inputs)
            if (!(runFunction(before, "f", in) == runFunction(after, "f", in))) return false;
        return true;
    };
    const std::vector<std::vector<std::int64_t>> pairs = {{0, 0}, {1, 2}, {2, 1}, {-5, 3}, {3, -5}, {100, 7},
                                                          {INT64_MIN, 1}, {INT64_MAX, -1}, {7, 7}};
    {  // a triangle: if (a > b) a = a - b
        Module m = one(func("f", 2, {block("entry", {op(Op::Cgt, 2, v(0), v(1)), br(v(2), "t", "j")}),
                                     block("t", {op(Op::Sub, 0, v(0), v(1)), jmp("j")}), block("j", {ret(v(0))})}));
        Module before = m;
        optimizeModule(m);
        const Function& f = m.funcs[0];
        check("select: a triangle becomes one select", countOp(f, Op::Select) == 1 && countOp(f, Op::Br) == 0, text(m));
        check("select: the triangle gives the same results", same(before, m, pairs), text(m));
    }
    {  // the mirror image (only the else side), which falls into the join
        Module m = one(func("f", 2, {block("entry", {op(Op::Clt, 2, v(0), v(1)), br(v(2), "j", "e")}),
                                     block("e", {op(Op::Add, 0, v(0), n(5))}), block("j", {ret(v(0))})}));
        Module before = m;
        optimizeModule(m);
        check("select: an else-only triangle becomes a select", countOp(m.funcs[0], Op::Br) == 0, text(m));
        check("select: the else-only triangle gives the same results", same(before, m, pairs), text(m));
    }
    {  // an accumulator in a loop: s += i when i & 3 == 0, n += 1 when i > a. The select chooses the amount (or 0), so s
       // is never a select's result (the chain from one turn to the next stays one add long); n adds the compare itself.
        Module m = one(func("f", 2, {block("entry", {op(Op::Mov, 2, n(0)), op(Op::Mov, 3, n(0)), op(Op::Mov, 4, n(0)), jmp("loop")}),
                                     block("loop", {op(Op::And, 5, v(4), n(3)), op(Op::Ceq, 6, v(5), n(0)), br(v(6), "add", "j")}),
                                     block("add", {op(Op::Add, 2, v(2), v(4)), jmp("j")}),
                                     block("j", {op(Op::Cgt, 7, v(4), v(0)), br(v(7), "cnt", "k")}),
                                     block("cnt", {op(Op::Add, 3, v(3), n(1)), jmp("k")}),
                                     block("k", {op(Op::Add, 4, v(4), n(1)), op(Op::Clt, 8, v(4), v(1)), br(v(8), "loop", "done")}),
                                     block("done", {op(Op::Mul, 9, v(3), n(1000003)), op(Op::Add, 9, v(9), v(2)), ret(v(9))})}));
        Module before = m;
        optimizeModule(m);
        bool zeroNo = countOp(m.funcs[0], Op::Select) == 1 && countOp(m.funcs[0], Op::Br) == 1;
        for (const Block& b : m.funcs[0].blocks)
            for (const Inst& in : b.code)
                if (in.op == Op::Select)
                    zeroNo = zeroNo && in.args[0].kind == Operand::Kind::Imm && in.args[0].imm == 0 && in.dst != 2 && in.dst != 3;
        check("select: an accumulator's select chooses the amount or 0, a count adds the compare", zeroNo, text(m));
        check("select: the accumulators give the same results",
              same(before, m, {{0, 0}, {5, 10}, {-1, 100}, {50, 30}, {200, 300}, {0, 1}}), text(m));
    }
    {  // a condition made by a remainder stays a branch (a predicted branch does not wait for it)
        Module m = one(func("f", 2, {block("entry", {op(Op::Mod, 3, v(0), n(7)), op(Op::Ceq, 4, v(3), n(0)), br(v(4), "t", "j")}),
                                     block("t", {op(Op::Add, 1, v(1), v(0)), jmp("j")}), block("j", {ret(v(1))})}));
        optimizeModule(m);
        check("select: a remainder-fed condition stays a branch", countOp(m.funcs[0], Op::Select) == 0, text(m));
    }
    {  // a count on the else side: n += 1 when not (a < b) becomes n += (a < b) ^ 1
        Module m = one(func("f", 3, {block("entry", {op(Op::Mov, 4, n(0)), jmp("loop")}),
                                     block("loop", {op(Op::Clt, 3, v(4), v(0)), br(v(3), "k", "e")}),
                                     block("e", {op(Op::Add, 2, v(2), n(1))}),
                                     block("k", {op(Op::Add, 4, v(4), n(1)), op(Op::Clt, 5, v(4), v(1)), br(v(5), "loop", "done")}),
                                     block("done", {ret(v(2))})}));
        Module before = m;
        optimizeModule(m);
        check("select: an else-side count has no branch and no select",
              countOp(m.funcs[0], Op::Br) == 1 && countOp(m.funcs[0], Op::Select) == 0, text(m));
        check("select: the else-side count gives the same results",
              same(before, m, {{0, 0, 5}, {1, 2, 5}, {2, 1, 5}, {-5, 3, -1}, {3, 50, INT64_MAX}, {7, 7, INT64_MIN}, {40, 9, 0}}), text(m));
    }
    {  // a diamond: r = a < 0 ? -a : a + 1; both sides set two registers
        Module m = one(func("f", 2, {block("entry", {op(Op::Clt, 2, v(0), n(0)), br(v(2), "t", "e")}),
                                     block("t", {op(Op::Neg, 3, v(0)), op(Op::Mov, 4, n(1)), jmp("j")}),
                                     block("e", {op(Op::Add, 3, v(0), n(1)), op(Op::Mov, 4, v(1)), jmp("j")}),
                                     block("j", {op(Op::Mul, 5, v(3), v(4)), ret(v(5))})}));
        Module before = m;
        optimizeModule(m);
        check("select: a diamond becomes selects", countOp(m.funcs[0], Op::Br) == 0 && countOp(m.funcs[0], Op::Select) >= 1,
              text(m));
        check("select: the diamond gives the same results", same(before, m, pairs), text(m));
    }
    {  // a side that sets the condition's register: the other selects read the condition as it was
        Module m = one(func("f", 2, {block("entry", {op(Op::Cgt, 2, v(0), v(1)), br(v(2), "t", "j")}),
                                     block("t", {op(Op::Add, 2, v(0), n(10)), op(Op::Sub, 3, v(1), v(0)), jmp("j")}),
                                     block("j", {op(Op::Mul, 4, v(2), n(1000)), op(Op::Add, 4, v(4), v(3)), ret(v(4))})}));
        Module before = m;
        // v3 is read at the join before any set on the else path: give it a value first
        m.funcs[0].blocks[0].code.insert(m.funcs[0].blocks[0].code.begin(), op(Op::Mov, 3, n(-7)));
        before = m;
        optimizeModule(m);
        check("select: a side that sets the condition register is converted", countOp(m.funcs[0], Op::Br) == 0, text(m));
        check("select: the condition register's own select comes last", same(before, m, pairs), text(m));
    }
    {  // not converted: a side that loads (it may fault when the branch would have skipped it), or divides by a register
        Module m = one(func("f", 2, {block("entry", {op(Op::Ceq, 2, v(0), n(0)), br(v(2), "j", "t")}),
                                     block("t", {op(Op::Load, 1, v(0)), jmp("j")}), block("j", {ret(v(1))})}));
        optimizeModule(m);
        check("select: a side with a load keeps its branch", countOp(m.funcs[0], Op::Br) == 1, text(m));
        Module d = one(func("f", 2, {block("entry", {op(Op::Ceq, 2, v(1), n(0)), br(v(2), "j", "t")}),
                                     block("t", {op(Op::Div, 0, v(0), v(1)), jmp("j")}), block("j", {ret(v(0))})}));
        Module before = d;
        optimizeModule(d);
        check("select: a side that divides by a register keeps its branch", countOp(d.funcs[0], Op::Br) == 1, text(d));
        check("select: the guarded division still gives the same results", same(before, d, pairs), text(d));
    }
    {  // not converted: a side too long to be worth computing every time
        std::vector<Inst> longSide;
        for (int k = 0; k < 6; ++k) longSide.push_back(op(Op::Add, 0, v(0), n(k + 1)));
        longSide.push_back(op(Op::Xor, 0, v(0), v(1)));
        longSide.push_back(jmp("j"));
        Module m = one(func("f", 2, {block("entry", {op(Op::Cgt, 2, v(0), v(1)), br(v(2), "t", "j")}),
                                     block("t", longSide), block("j", {ret(v(0))})}));
        optimizeModule(m, 2);
        check("select: a long side keeps its branch", countOp(m.funcs[0], Op::Br) == 1, text(m));
    }
    {  // level 1 (debug builds) does not convert
        Module m = one(func("f", 2, {block("entry", {op(Op::Cgt, 2, v(0), v(1)), br(v(2), "t", "j")}),
                                     block("t", {op(Op::Sub, 0, v(0), v(1)), jmp("j")}), block("j", {ret(v(0))})}));
        optimizeModule(m, 1);
        check("select: level 1 keeps the branch", countOp(m.funcs[0], Op::Select) == 0, text(m));
    }
    {  // the optimizer folds a select whose condition it knows, and one with the same value on both sides
        Module m = one(func("f", 2, {block("entry", {select(2, n(1), v(0), v(1)), select(3, v(1), v(0), v(0)),
                                                     op(Op::Add, 4, v(2), v(3)), ret(v(4))})}));
        optimizeModule(m);
        check("select: known condition and equal sides fold to copies", countOp(m.funcs[0], Op::Select) == 0, text(m));
    }
}

// Loop versioning (opt/version.cpp): f(n, base, len, start) sums 3 * (base + i) for i = start .. n - 1, each index
// checked against len; a failed check calls panic (it does not return) and the function returns what it had summed
// plus a marker, so a check that fails at another turn (or not at all) gives another result.
Module versionModule(bool unsignedLoop, bool indexIsI) {
    Inst test = op(Op::Clt, 9, v(5), v(0));
    test.uns = unsignedLoop;
    Inst bad = op(Op::Cge, 7, v(6), v(2));
    bad.uns = true;
    Inst panic = call("panic", -1, {v(6)});
    panic.noReturn = true;
    Module m = one(func("f", 4, {block("entry", {op(Op::Mov, 4, n(0)), op(Op::Mov, 5, v(3)), jmp("loop")}),
                                 block("loop", {indexIsI ? op(Op::Mov, 6, v(5)) : op(Op::Add, 6, v(1), v(5)), bad,
                                                br(v(7), "fail", "ok")}),
                                 block("ok", {op(Op::Mul, 8, v(6), n(3)), op(Op::Add, 4, v(4), v(8)),
                                              op(Op::Add, 5, v(5), n(1)), test, br(v(9), "loop", "done")}),
                                 block("done", {ret(v(4))}),
                                 block("fail", {op(Op::Add, 10, v(4), n(1000000007)), panic, ret(v(10))})}));
    return m;  // panic is defined elsewhere (the interpreter returns 0 from it): it cannot be inlined
}

void versionTests() {
    const std::vector<std::vector<std::int64_t>> inputs = {
        {10, 0, 10, 0},  {10, 0, 9, 0},   {10, 5, 20, 0},  {10, 5, 14, 0},   {10, -3, 100, 0}, {5, 0, 10, -2},
        {0, 0, 10, 0},   {1, 0, 1, 0},    {3, 7, 10, 2},   {3, 7, 9, 2},     {-5, 0, 10, 0},   {20, 0, 30, 25},
        {INT64_MAX, 0, 50, INT64_MAX - 3}, {4, INT64_MAX - 1, -1, 0}, {6, 2, 8, 0}, {6, 2, 7, 0}};
    for (int variant = 0; variant < 4; ++variant) {
        const bool uns = variant & 1, plain = (variant & 2) != 0;
        Module m = versionModule(uns, plain);
        Module before = m;
        optimizeModule(m);
        const std::string what = std::string("version") + (uns ? ", unsigned loop" : "") + (plain ? ", index i" : "");
        check(what + ": the loop gets a copy without the check", text(m).find(".fast") != std::string::npos, text(m));
        bool all = true;
        for (const auto& in : inputs)
            if (!(runFunction(before, "f", in) == runFunction(m, "f", in))) {
                all = false;
                std::fprintf(stderr, "  %s: f(%lld, %lld, %lld, %lld) differs\n", what.c_str(), (long long)in[0],
                             (long long)in[1], (long long)in[2], (long long)in[3]);
            }
        check(what + ": the same results, the check failing at the same turn", all, text(m));
    }
    {  // an index with a known range (1 + (x >> 60): 1 to 16), whatever the counter: the test is 16 < len
        Inst bad = op(Op::Cge, 9, v(8), v(1));
        bad.uns = true;
        Inst sh = op(Op::Shr, 7, v(6), n(60));
        Inst panic = call("panic", -1, {v(8)});
        panic.noReturn = true;
        Module m = one(func("f", 3, {block("entry", {op(Op::Mov, 4, n(0)), op(Op::Mov, 5, n(0)), op(Op::Mov, 6, v(2)), jmp("loop")}),
                                     block("loop", {op(Op::Mul, 6, v(6), n(0x123456789ABCDEFLL)),
                                                    op(Op::Add, 6, v(6), n(0x0FEDCBA987654321LL)), sh,
                                                    op(Op::Add, 8, v(7), n(1)), bad, br(v(9), "fail", "ok")}),
                                     block("ok", {op(Op::Add, 4, v(4), v(8)), op(Op::Add, 5, v(5), n(1)),
                                                  op(Op::Clt, 10, v(5), v(0)), br(v(10), "loop", "done")}),
                                     block("done", {ret(v(4))}),
                                     block("fail", {op(Op::Add, 11, v(4), n(1000000007)), panic, ret(v(11))})}));
        Module before = m;
        optimizeModule(m);
        check("version: an index with a known range gets a copy without its check", text(m).find(".fast") != std::string::npos,
              text(m));
        bool all = true;
        for (const auto& in : std::vector<std::vector<std::int64_t>>{
                 {50, 17, 1}, {50, 16, 7}, {50, 5, 3}, {0, 17, 9}, {50, 0, 2}, {50, -1, 4}, {200, 12, 11}})
            all = all && runFunction(before, "f", in) == runFunction(m, "f", in);
        check("version: the known-range copy gives the same results", all, text(m));
    }
    {  // not versioned: the length changes in the loop
        Module m = versionModule(false, false);
        m.funcs[0].blocks[2].code.insert(m.funcs[0].blocks[2].code.begin(), op(Op::Add, 2, v(2), n(1)));
        optimizeModule(m);
        check("version: a length changed in the loop keeps its check", text(m).find(".fast") == std::string::npos, text(m));
    }
}

int main() {
    versionTests();
    selectTests();
    switchTests();
    rangeTests();
    coalesceTests();
    redundancyTests();
    promoteTests();
    foldingTests();
    algebraTests();
    flowTests();
    deadCodeTests();
    inlineTests();
    ipoTests();
    licmTests();
    levelTests();
    unknownTests();
    floatFoldTests();
    differentialTests();
    return okaycodegen_test::finish("opt");
}
