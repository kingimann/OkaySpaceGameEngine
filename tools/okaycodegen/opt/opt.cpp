#include "opt/opt.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <set>

namespace okaycodegen {
namespace opt {

namespace {

bool knownOp(Inst::Op op) {
    switch (op) {
    case Inst::Op::Mov: case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::Div:
    case Inst::Op::Mod: case Inst::Op::And: case Inst::Op::Or: case Inst::Op::Xor: case Inst::Op::Shl:
    case Inst::Op::Shr: case Inst::Op::Neg: case Inst::Op::Not: case Inst::Op::Ceq: case Inst::Op::Cne:
    case Inst::Op::Clt: case Inst::Op::Cle: case Inst::Op::Cgt: case Inst::Op::Cge: case Inst::Op::Jmp:
    case Inst::Op::Br: case Inst::Op::Call: case Inst::Op::Ret: case Inst::Op::Local: case Inst::Op::Lea:
    case Inst::Op::LeaSym: case Inst::Op::LeaFrame: case Inst::Op::Load: case Inst::Op::Store:
    case Inst::Op::GLoad: case Inst::Op::GStore: case Inst::Op::Cvt: case Inst::Op::Sqrt: case Inst::Op::Switch:
    case Inst::Op::Vec: case Inst::Op::Select: case Inst::Op::Bit:
        return true;
    }
    return false;
}

// A hash of everything in a function that a pass can change: run() stops when a round leaves it as it was.
std::uint64_t mix(std::uint64_t h, std::uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
}
std::uint64_t hashString(std::uint64_t h, const std::string& s) {
    for (unsigned char c : s) h = mix(h, c);
    return mix(h, s.size());
}
std::uint64_t hashOperand(std::uint64_t h, const Operand& o) {
    h = mix(h, static_cast<std::uint64_t>(o.kind));
    h = mix(h, static_cast<std::uint64_t>(o.reg));
    return mix(h, static_cast<std::uint64_t>(o.imm));
}
std::uint64_t fingerprint(const Function& f) {
    std::uint64_t h = f.blocks.size();
    for (const Block& b : f.blocks) {
        h = hashString(h, b.name);
        h = mix(h, b.code.size());
        for (const Inst& in : b.code) {
            h = mix(h, static_cast<std::uint64_t>(in.op));
            h = mix(h, static_cast<std::uint64_t>(in.dst));
            h = mix(h, static_cast<std::uint64_t>(in.extra));
            h = mix(h, (in.uns ? 1u : 0u) | (in.fp ? 2u : 0u) | (in.arith ? 4u : 0u));
            if (in.op == Inst::Op::Vec) h = mix(mix(h, static_cast<std::uint64_t>(in.vop)), static_cast<std::uint64_t>(in.lane));
            h = hashOperand(h, in.a);
            h = hashOperand(h, in.b);
            h = hashString(h, in.label);
            h = hashString(h, in.label2);
            for (const std::string& l : in.labels) h = hashString(h, l);
            h = hashString(h, in.func);
            for (const Operand& o : in.args) h = hashOperand(h, o);
            for (const Operand& o : in.memArgs) h = hashOperand(h, o);
            for (const Operand& o : in.fpArgs) h = hashOperand(h, o);
        }
    }
    return h;
}

void scalarRounds(Function& f) {
    promoteLocals(f);
    std::uint64_t last = fingerprint(f);
    for (int round = 0; round < 8; ++round) {
        simplifyCfg(f);
        foldAndPropagate(f);
        eliminateRedundancy(f);
        simplifyCfg(f);
        eliminateDead(f);
        std::uint64_t now = fingerprint(f);
        if (now == last) break;
        last = now;
    }
}

}  // namespace

static void optimizeMore(Module& m);  // level 2: inlining and loop-invariant code motion

bool understood(const Function& f) {
    std::set<std::string> names;
    for (const Block& b : f.blocks) {
        if (!names.insert(b.name).second) return false;  // two blocks with one name: jumps are ambiguous
        for (const Inst& in : b.code) {
            if (!knownOp(in.op)) return false;
            // A function that can be entered twice from one call (setjmp) has values that live in registers across
            // the second entry: the optimizer leaves it alone.
            if (in.op == Inst::Op::Call && (in.func == "__okay_setjmp" || in.func == "setjmp" || in.func == "_setjmp" ||
                                            in.func == "sigsetjmp" || in.func == "__sigsetjmp"))
                return false;
        }
    }
    return !f.blocks.empty();
}

bool pureOp(const Inst& in) {
    // A vector operation (design note 61) only writes its register and cannot fault, except a load (it may) and a store.
    if (in.op == Inst::Op::Vec) return in.vop != Inst::VecOp::Load && in.vop != Inst::VecOp::Store;
    switch (in.op) {
    case Inst::Op::Mov: case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::And:
    case Inst::Op::Or: case Inst::Op::Xor: case Inst::Op::Shl: case Inst::Op::Shr: case Inst::Op::Neg:
    case Inst::Op::Not: case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt: case Inst::Op::Cle:
    case Inst::Op::Cgt: case Inst::Op::Cge: case Inst::Op::Lea: case Inst::Op::LeaSym: case Inst::Op::LeaFrame:
    case Inst::Op::Local: case Inst::Op::Cvt: case Inst::Op::Sqrt: case Inst::Op::Select: case Inst::Op::Bit:
        return true;
    case Inst::Op::Div: case Inst::Op::Mod:
        // round E6: by a constant that is neither 0 nor (signed) -1, an integer division cannot fault, so it may be
        // moved out of a loop (opt/licm.cpp) or merged like the others
        return !in.fp && in.b.kind == Operand::Kind::Imm && in.b.imm != 0 && (in.uns || in.b.imm != -1);
    default:
        return false;
    }
}

int registerCount(const Function& f) {
    int n = f.params;
    for (int s : f.fpParams) n = std::max(n, s + 1);
    auto see = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) n = std::max(n, o.reg + 1);
    };
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            n = std::max(n, in.dst + 1);
            see(in.a);
            see(in.b);
            for (const Operand& o : in.args) see(o);
            for (const Operand& o : in.memArgs) see(o);
            for (const Operand& o : in.fpArgs) see(o);
        }
    return n;
}

std::vector<char> addressTaken(const Function& f) {
    std::vector<char> taken(static_cast<std::size_t>(registerCount(f)), 0);
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if (in.op == Inst::Op::Lea && in.a.kind == Operand::Kind::Reg && in.a.reg >= 0)
                taken[static_cast<std::size_t>(in.a.reg)] = 1;
    return taken;
}

void run(Module& m, int level) {
    if (level <= 0) return;
    {
        PhaseClock t("opt scalar");
        for (Function& f : m.funcs)
            if (understood(f)) scalarRounds(f);
    }
    if (level >= 2) optimizeMore(m);
    PhaseClock t("opt loops and layout");
    for (Function& f : m.funcs) {
        rotateLoops(f);
        if (level >= 2) copyInvariantsIntoLoops(f);
        placeColdBlocks(f);
    }
}

static void optimizeMore(Module& m) {
    InlineBudget budget;
    for (int round = 0; round < 2; ++round) {
        {
            PhaseClock t("opt inline");
            inlineCalls(m, budget);
        }
        PhaseClock t("opt scalar after inlining");
        for (Function& f : m.funcs)
            if (understood(f)) scalarRounds(f);
    }
    if (phaseTimesOn())
        std::fprintf(stderr, "inline: module %lld instructions, budget %lld, used %lld\n", budget.base, budget.total,
                     budget.total - budget.left);
    PhaseClock t("opt select, code motion, versioning");
    for (Function& f : m.funcs) {
        if (!understood(f)) continue;
        // if-conversion first: a loop whose body was an if is then one block, which the passes below see whole
        if (convertToSelects(f)) scalarRounds(f);
        std::uint64_t before = fingerprint(f);
        rotateLoops(f);  // first: a loop test's loads, copied to the bottom, can then leave the loop
        hoistInvariants(f);
        if (fingerprint(f) != before) scalarRounds(f);
        if (versionLoops(f)) scalarRounds(f);  // after code motion: the loop's bounds and lengths are then in front of it
    }
}

}  // namespace opt
}  // namespace okaycodegen
