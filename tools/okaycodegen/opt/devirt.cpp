// Devirtualization and constant tables (round I1, docs/wiki/okayscript/Performance-and-Benchmarks.md). Three steps, over the whole module:
//
// 1. Constant tables. A Load (or GLoad) from a read-only global at a fixed offset reads bytes that never change: it
//    becomes the constant (the bytes, little-endian, extended as the load says), or, where the global holds the address
//    of a symbol there (a relocation), a LeaSym of that symbol. A dispatch table (an interface's vtable) is such a global,
//    so a call through one whose table is known at the call site now names its function.
// 2. Known targets. A call through a register whose only definition is the LeaSym of a function of this module becomes
//    a direct call of that function (which the inliner may then copy in).
// 3. Guarded speculation. A call through a function address loaded from a table that was itself loaded from memory
//    (the shape of a call through a vtable: fn = [[object] + k]) has as its possible targets the functions that the
//    read-only globals of this module hold at offset k. When there are at most kMaxGuarded such functions that fit the
//    call (the same argument registers and result class), the call becomes a chain of tests "fn == &F" each followed by
//    a direct call of F, with the original indirect call kept for any other value. The tests compare the actual address,
//    so the program does the same thing whichever value arrives: a value that is none of them (a table from another
//    file, a function value) takes the original call. With only one candidate this is the whole-program case of an
//    interface with one implementation; the test stays (two instructions, always predicted) because nothing in the IR
//    proves that no other table exists.
//
// Written from: Dean, Grove and Chambers, "Optimization of Object-Oriented Programs Using Static Class Hierarchy
// Analysis" (ECOOP 1995): the set of methods a call can reach, taken from every class in the program (here, every
// table in the module); and the guarded ("speculative") direct call with a fallback to the dynamic call, as in Hölzle
// and Ungar's work on receiver class prediction (1994). Our own code; nothing copied from another compiler.
#include "opt/opt.hpp"

#include <map>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

constexpr int kMaxGuarded = 2;  // targets tested at one call site: measured, 3 tests cost more than the call (+4% on arm64)
constexpr int kMaxGuardedCallee = 48;   // only callees small enough to be inlined afterwards: the test pays for itself
constexpr int kMaxGuardedSites = 64;    // per function, so the code cannot grow without bound

struct Defs {
    std::vector<int> count;
    std::vector<const Inst*> def;
};

Defs collectDefs(const Function& f) {
    Defs d;
    const int regs = registerCount(f);
    d.count.assign(static_cast<std::size_t>(regs), 0);
    d.def.assign(static_cast<std::size_t>(regs), nullptr);
    for (int p = 0; p < f.params; ++p) d.count[static_cast<std::size_t>(p)] += 2;  // a parameter: not a known value
    for (int p : f.fpParams) d.count[static_cast<std::size_t>(p)] += 2;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            forDefs(in, [&](int r) {
                d.count[static_cast<std::size_t>(r)] += 1;
                d.def[static_cast<std::size_t>(r)] = &in;
            });
    return d;
}

// The single instruction that sets register r, looking through plain 8-byte copies; nullptr when r is set more than
// once (or is a parameter).
const Inst* origin(const Defs& d, const std::vector<char>& taken, int r) {
    for (int hops = 0; hops < 16; ++hops) {
        if (r < 0 || r >= static_cast<int>(d.count.size()) || d.count[static_cast<std::size_t>(r)] != 1 ||
            taken[static_cast<std::size_t>(r)])
            return nullptr;
        const Inst* in = d.def[static_cast<std::size_t>(r)];
        if (in->op == Inst::Op::Mov && in->extra == 8 && !in->fp && in->a.kind == Operand::Kind::Reg) {
            r = in->a.reg;
            continue;
        }
        return in;
    }
    return nullptr;
}

// An address as "symbol + offset" (a LeaSym plus constants added), or "the value loaded at [base] + offset".
struct Addr {
    const Inst* root = nullptr;
    long long off = 0;
};
Addr addressOf(const Defs& d, const std::vector<char>& taken, const Operand& o) {
    Addr a;
    if (o.kind != Operand::Kind::Reg) return a;
    int r = o.reg;
    for (int hops = 0; hops < 16; ++hops) {
        const Inst* in = origin(d, taken, r);
        if (!in) return Addr{};
        if (!in->fp && (in->op == Inst::Op::Add || in->op == Inst::Op::Sub) && in->a.kind == Operand::Kind::Reg &&
            in->b.kind == Operand::Kind::Imm) {
            a.off += in->op == Inst::Op::Add ? in->b.imm : -in->b.imm;
            r = in->a.reg;
            continue;
        }
        if (!in->fp && in->op == Inst::Op::Add && in->b.kind == Operand::Kind::Reg && in->a.kind == Operand::Kind::Imm) {
            a.off += in->a.imm;
            r = in->b.reg;
            continue;
        }
        a.root = in;
        return a;
    }
    return Addr{};
}

struct Tables {
    std::map<std::string, const Global*> rodata;
    std::map<std::string, const Function*> funcs;
};

// The 8 bytes (or fewer) of a read-only global at off, when they are plain bytes (no relocation overlaps them).
bool constantBytes(const Global& g, long long off, int width, std::int64_t& out) {
    if (off < 0 || width <= 0 || width > 8 || off + width > static_cast<long long>(g.bytes.size()) || !g.reloc.empty())
        return false;
    for (const auto& r : g.relocs)
        if (r.first < off + width && off < r.first + 8) return false;
    std::uint64_t v = 0;
    for (int k = 0; k < width; ++k) v |= static_cast<std::uint64_t>(g.bytes[static_cast<std::size_t>(off + k)]) << (8 * k);
    out = static_cast<std::int64_t>(v);
    return true;
}
// The symbol a read-only global holds at off (a relocation there), or "".
std::string symbolAt(const Global& g, long long off) {
    if (!g.reloc.empty()) return off == 0 ? g.reloc : std::string();
    for (const auto& r : g.relocs)
        if (r.first == off) return r.second;
    return std::string();
}
std::int64_t extend(std::int64_t v, int width, bool uns) {
    if (width >= 8) return v;
    const std::uint64_t mask = (1ull << (8 * width)) - 1ull;
    std::uint64_t bits = static_cast<std::uint64_t>(v) & mask;
    if (!uns && (bits >> (8 * width - 1)) & 1ull) bits |= ~mask;
    return static_cast<std::int64_t>(bits);
}

// Step 1: loads from read-only globals at fixed offsets.
bool foldTables(Function& f, const Tables& t) {
    const Defs d = collectDefs(f);
    const std::vector<char> taken = addressTaken(f);
    bool changed = false;
    for (Block& b : f.blocks)
        for (Inst& in : b.code) {
            const Global* g = nullptr;
            long long off = 0;
            if (in.op == Inst::Op::GLoad) {
                auto it = t.rodata.find(in.func);
                if (it == t.rodata.end()) continue;
                g = it->second;
            } else if (in.op == Inst::Op::Load) {
                const Addr a = addressOf(d, taken, in.a);
                if (!a.root || a.root->op != Inst::Op::LeaSym) continue;
                auto it = t.rodata.find(a.root->func);
                if (it == t.rodata.end()) continue;
                g = it->second;
                off = a.off;
            } else {
                continue;
            }
            const int width = in.extra == 0 ? 8 : in.extra;
            if (in.dst < 0 || (in.fp && width != 8)) continue;  // a 4-byte float stays a load (no float constant of that width here)
            std::int64_t bits = 0;
            if (constantBytes(*g, off, width, bits)) {
                Inst mv;
                mv.op = Inst::Op::Mov;
                mv.dst = in.dst;
                mv.a = Operand::number(in.fp ? bits : extend(bits, width, in.uns));
                mv.fp = in.fp;
                mv.pos = in.pos;
                in = mv;
                changed = true;
                continue;
            }
            if (width != 8 || in.fp) continue;
            const std::string sym = symbolAt(*g, off);
            if (sym.empty()) continue;
            Inst ls;
            ls.op = Inst::Op::LeaSym;
            ls.dst = in.dst;
            ls.func = sym;
            ls.pos = in.pos;
            in = ls;
            changed = true;
        }
    return changed;
}

bool returnsFloat(const Function& f, bool& any) {
    any = false;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if (in.op == Inst::Op::Ret && in.a.kind != Operand::Kind::None) {
                any = true;
                return in.fp;
            }
    return false;
}

// Whether a direct call of g can replace the call `c` (the same registers carry the same arguments and the result).
bool fits(const Inst& c, const Function& g) {
    if (g.varIntNamed >= 0 || c.variadic) return false;
    if (static_cast<int>(c.args.size()) != g.params || c.fpArgs.size() != g.fpParams.size()) return false;
    for (std::size_t i = 0; i < g.fpParamWidths.size() && i < c.fpWidths.size(); ++i)
        if (g.fpParamWidths[i] != c.fpWidths[i]) return false;
    if (!c.memArgs.empty() || c.b.kind != Operand::Kind::None || c.fpB) return false;
    if (c.dst >= 0) {
        bool any = false;
        const bool fl = returnsFloat(g, any);
        if (any && fl != c.fp) return false;
    }
    return true;
}

int size(const Function& g) {
    int n = 0;
    for (const Block& b : g.blocks) n += static_cast<int>(b.code.size());
    return n;
}

// Steps 2 and 3 for one function.
bool directCalls(Function& f, const Tables& t, const std::map<long long, std::set<std::string>>& atOffset) {
    bool changed = false;
    {
        const Defs d = collectDefs(f);
        const std::vector<char> taken = addressTaken(f);
        for (Block& b : f.blocks)
            for (Inst& in : b.code) {
                if (in.op != Inst::Op::Call || !in.func.empty() || in.a.kind != Operand::Kind::Reg) continue;
                const Inst* o = origin(d, taken, in.a.reg);
                if (!o || o->op != Inst::Op::LeaSym) continue;
                auto it = t.funcs.find(o->func);
                if (it == t.funcs.end() || !fits(in, *it->second)) continue;
                in.func = o->func;
                in.a = Operand::none();
                changed = true;
            }
    }
    int sites = 0;
    int serial = 0;
    std::set<std::string> names;
    for (const Block& b : f.blocks) names.insert(b.name);
    auto unique = [&](const std::string& want) {
        std::string name = want;
        while (!names.insert(name).second) name += "'";
        return name;
    };
    Defs d;
    std::vector<char> taken;
    std::vector<char> guarded;
    bool stale = true;  // the tables point into the blocks: made again after a split moves them
    for (std::size_t bi = 0; bi < f.blocks.size() && sites < kMaxGuardedSites; ++bi) {
        if (stale) {
            d = collectDefs(f);
            taken = addressTaken(f);
            // a register already compared with a function's address: its call was guarded before (this run or an
            // earlier one); the call left in the last test's "no" branch is not guarded again
            guarded.assign(d.count.size(), 0);
            for (const Block& b : f.blocks)
                for (const Inst& in : b.code) {
                    if (in.op != Inst::Op::Ceq || in.a.kind != Operand::Kind::Reg || in.b.kind != Operand::Kind::Reg) continue;
                    const Inst* o = origin(d, taken, in.b.reg);
                    if (o && o->op == Inst::Op::LeaSym && t.funcs.count(o->func))
                        guarded[static_cast<std::size_t>(in.a.reg)] = 1;
                }
            stale = false;
        }
        for (std::size_t k = 0; k < f.blocks[bi].code.size(); ++k) {
            const Inst& in = f.blocks[bi].code[k];
            if (in.op != Inst::Op::Call || !in.func.empty() || in.a.kind != Operand::Kind::Reg) continue;
            if (guarded[static_cast<std::size_t>(in.a.reg)]) continue;
            const Inst* o = origin(d, taken, in.a.reg);
            if (!o || o->op != Inst::Op::Load || o->fp || (o->extra != 8 && o->extra != 0)) continue;
            const Addr table = addressOf(d, taken, o->a);
            // the table itself came out of memory (an object's table pointer), not from a known symbol
            if (!table.root || table.root->op != Inst::Op::Load || table.root->fp) continue;
            auto at = atOffset.find(table.off);
            if (at == atOffset.end()) continue;
            std::vector<std::string> cands;
            bool tooMany = false;
            for (const std::string& s : at->second) {
                auto it = t.funcs.find(s);
                if (it == t.funcs.end() || !fits(in, *it->second)) continue;
                if (static_cast<int>(cands.size()) == kMaxGuarded || size(*it->second) > kMaxGuardedCallee || !understood(*it->second)) {
                    tooMany = true;
                    break;
                }
                cands.push_back(s);
            }
            if (tooMany || cands.empty()) continue;
            // split: [code before] tests... [the calls] [code after]
            const Inst call = in;
            const std::string tag = f.blocks[bi].name + ".dv" + std::to_string(serial++);
            const std::string after = unique(tag + ".after");
            std::vector<Inst> tail(f.blocks[bi].code.begin() + static_cast<std::ptrdiff_t>(k) + 1, f.blocks[bi].code.end());
            f.blocks[bi].code.resize(k);
            int next = registerCount(f);
            std::vector<Block> made;
            std::vector<Inst>* code = &f.blocks[bi].code;
            for (std::size_t c = 0; c < cands.size(); ++c) {
                Inst ls;
                ls.op = Inst::Op::LeaSym;
                ls.dst = next++;
                ls.func = cands[c];
                ls.pos = call.pos;
                Inst eq;
                eq.op = Inst::Op::Ceq;
                eq.dst = next++;
                eq.a = call.a;
                eq.b = Operand::vreg(ls.dst);
                eq.pos = call.pos;
                const std::string hit = unique(tag + ".to" + std::to_string(c));
                const std::string miss = unique(tag + ".no" + std::to_string(c));
                Inst br;
                br.op = Inst::Op::Br;
                br.a = Operand::vreg(eq.dst);
                br.label = hit;
                br.label2 = miss;
                br.pos = call.pos;
                code->push_back(ls);
                code->push_back(eq);
                code->push_back(br);
                Block h;
                h.name = hit;
                Inst direct = call;
                direct.func = cands[c];
                direct.a = Operand::none();
                h.code.push_back(direct);
                Inst j;
                j.op = Inst::Op::Jmp;
                j.label = after;
                j.pos = call.pos;
                h.code.push_back(j);
                made.push_back(std::move(h));
                Block m;
                m.name = miss;
                made.push_back(std::move(m));
                code = &made.back().code;
            }
            code->push_back(call);  // none of them: the call as it was
            Inst j;
            j.op = Inst::Op::Jmp;
            j.label = after;
            j.pos = call.pos;
            code->push_back(j);
            Block rest;
            rest.name = after;
            rest.code = std::move(tail);
            made.push_back(std::move(rest));
            f.blocks.insert(f.blocks.begin() + static_cast<std::ptrdiff_t>(bi) + 1, std::make_move_iterator(made.begin()),
                            std::make_move_iterator(made.end()));
            ++sites;
            changed = true;
            stale = true;
            bi += made.size() - 1;  // on to the code after the call (the tests just made are not looked at again)
            break;  // the rest of this block moved to "after", which the loop reaches later
        }
    }
    return changed;
}

}  // namespace

bool devirtualize(Module& m) {
    Tables t;
    for (const Global& g : m.globals)
        if (g.rodata && !g.weakSym) t.rodata.emplace(g.name, &g);
    for (const Function& f : m.funcs) t.funcs.emplace(f.name, &f);
    // offset -> the functions some read-only table holds there
    std::map<long long, std::set<std::string>> atOffset;
    for (const auto& r : t.rodata) {
        if (!r.second->reloc.empty()) continue;
        for (const auto& rel : r.second->relocs)
            if (t.funcs.count(rel.second)) atOffset[rel.first].insert(rel.second);
    }
    bool changed = false;
    for (Function& f : m.funcs) {
        if (!understood(f)) continue;
        if (foldTables(f, t)) changed = true;
        if (directCalls(f, t, atOffset)) changed = true;
    }
    return changed;
}

}  // namespace opt
}  // namespace okaycodegen
