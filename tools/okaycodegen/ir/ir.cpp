#include "ir.hpp"

#include "opt/opt.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/resource.h>
#endif

namespace okaycodegen {
namespace {

const char* opName(Inst::Op op) {
    switch (op) {
    case Inst::Op::Mov: return "mov";
    case Inst::Op::Add: return "add";
    case Inst::Op::Sub: return "sub";
    case Inst::Op::Mul: return "mul";
    case Inst::Op::Div: return "div";
    case Inst::Op::Mod: return "mod";
    case Inst::Op::And: return "and";
    case Inst::Op::Or: return "or";
    case Inst::Op::Xor: return "xor";
    case Inst::Op::Shl: return "shl";
    case Inst::Op::Shr: return "shr";
    case Inst::Op::Neg: return "neg";
    case Inst::Op::Not: return "not";
    case Inst::Op::Ceq: return "ceq";
    case Inst::Op::Cne: return "cne";
    case Inst::Op::Clt: return "clt";
    case Inst::Op::Cle: return "cle";
    case Inst::Op::Cgt: return "cgt";
    case Inst::Op::Cge: return "cge";
    case Inst::Op::Jmp: return "jmp";
    case Inst::Op::Br: return "br";
    case Inst::Op::Call: return "call";
    case Inst::Op::Ret: return "ret";
    case Inst::Op::Local: return "local";
    case Inst::Op::Lea: return "lea";
    case Inst::Op::LeaSym: return "leasym";
    case Inst::Op::LeaFrame: return "leaframe";
    case Inst::Op::Load: return "load";
    case Inst::Op::Store: return "store";
    case Inst::Op::GLoad: return "gload";
    case Inst::Op::GStore: return "gstore";
    case Inst::Op::Cvt: return "cvt";
    case Inst::Op::Sqrt: return "sqrt";
    case Inst::Op::Switch: return "switch";
    case Inst::Op::Vec: return "vec";
    case Inst::Op::Select: return "select";
    case Inst::Op::Bit: return "bit";
    }
    return "?";
}

const char* vecOpName(Inst::VecOp op) {
    switch (op) {
    case Inst::VecOp::Load: return "load";
    case Inst::VecOp::Store: return "store";
    case Inst::VecOp::Mov: return "mov";
    case Inst::VecOp::Zero: return "zero";
    case Inst::VecOp::Splat: return "splat";
    case Inst::VecOp::Lanes: return "lanes";
    case Inst::VecOp::Extract: return "extract";
    case Inst::VecOp::Insert: return "insert";
    case Inst::VecOp::Add: return "add";
    case Inst::VecOp::Sub: return "sub";
    case Inst::VecOp::Mul: return "mul";
    case Inst::VecOp::Div: return "div";
    case Inst::VecOp::Min: return "min";
    case Inst::VecOp::Max: return "max";
    case Inst::VecOp::And: return "and";
    case Inst::VecOp::Or: return "or";
    case Inst::VecOp::Xor: return "xor";
    case Inst::VecOp::AndNot: return "andnot";
    case Inst::VecOp::Not: return "not";
    case Inst::VecOp::Neg: return "neg";
    case Inst::VecOp::Abs: return "abs";
    case Inst::VecOp::Sqrt: return "sqrt";
    case Inst::VecOp::Eq: return "eq";
    case Inst::VecOp::Ne: return "ne";
    case Inst::VecOp::Lt: return "lt";
    case Inst::VecOp::Le: return "le";
    case Inst::VecOp::Gt: return "gt";
    case Inst::VecOp::Ge: return "ge";
    case Inst::VecOp::Shl: return "shl";
    case Inst::VecOp::Shr: return "shr";
    case Inst::VecOp::Shuffle: return "shuffle";
    case Inst::VecOp::Sum: return "sum";
    case Inst::VecOp::Any: return "any";
    case Inst::VecOp::All: return "all";
    case Inst::VecOp::ToFloat: return "tofloat";
    case Inst::VecOp::ToInt: return "toint";
    }
    return "?";
}

// "f32x4", "u8x16": the lane shape of a vector instruction.
std::string vecShape(const Inst& in) {
    const int w = in.extra == 1 || in.extra == 2 || in.extra == 4 || in.extra == 8 ? in.extra : 8;
    return std::string(in.fp ? "f" : in.uns ? "u" : "i") + std::to_string(8 * w) + "x" + std::to_string(16 / w);
}

std::string opnd(const Operand& o) {
    if (o.kind == Operand::Kind::Imm) return std::to_string(o.imm);
    if (o.kind == Operand::Kind::Reg) return "v" + std::to_string(o.reg);
    return "_";
}

}  // namespace

std::string printModule(const Module& m, bool positions) {
    std::string s;
    for (const Function& f : m.funcs) {
        s += "func ";
        s += f.name;
        s += "\n";
        for (const Block& b : f.blocks) {
            s += b.name;
            s += ":\n";
            for (const Inst& in : b.code) {
                s += "  ";
                if (in.op == Inst::Op::Vec) {
                    s += "vec.";
                    s += vecOpName(in.vop);
                    s += ".";
                    s += vecShape(in);
                    s += " ";
                    s += in.dst >= 0 ? "v" + std::to_string(in.dst) : "_";
                    s += ", ";
                    s += opnd(in.a);
                    s += ", ";
                    s += opnd(in.b);
                    if (in.vop == Inst::VecOp::Extract || in.vop == Inst::VecOp::Insert) s += ", lane " + std::to_string(in.lane);
                    if (!in.pick.empty()) {
                        s += ", [";
                        for (std::size_t i = 0; i < in.pick.size(); ++i) s += (i ? ", " : "") + std::to_string(in.pick[i]);
                        s += "]";
                    }
                    if (!in.args.empty()) {
                        s += ", (";
                        for (std::size_t i = 0; i < in.args.size(); ++i) s += (i ? ", " : "") + opnd(in.args[i]);
                        s += ")";
                    }
                } else if (in.op == Inst::Op::Bit) {
                    s += "bit.";
                    s += bitOpName(bitOp(in));
                    if (bitWidth(in) != 8) s += "." + std::to_string(bitWidth(in));
                    if (in.uns) s += ".u";
                    s += " v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += opnd(in.a);
                    if (!bitUnary(bitOp(in))) {
                        s += ", ";
                        s += opnd(in.b);
                    }
                } else if (in.op == Inst::Op::Select) {
                    s += "select v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += opnd(in.a);
                    s += ", ";
                    s += opnd(in.b);
                    s += ", ";
                    s += in.args.empty() ? std::string("_") : opnd(in.args[0]);
                } else if (in.op == Inst::Op::Jmp) {
                    s += "jmp ";
                    s += in.label;
                } else if (in.op == Inst::Op::Br) {
                    s += "br ";
                    s += opnd(in.a);
                    s += ", ";
                    s += in.label;
                    s += ", ";
                    s += in.label2;
                } else if (in.op == Inst::Op::Switch) {
                    s += "switch ";
                    s += opnd(in.a);
                    s += ", ";
                    s += in.label;
                    s += ", [";
                    for (std::size_t i = 0; i < in.labels.size(); ++i) {
                        if (i) s += ", ";
                        s += in.labels[i];
                    }
                    s += "]";
                } else if (in.op == Inst::Op::Call) {
                    s += "call ";
                    s += in.dst >= 0 ? "v" + std::to_string(in.dst) : "_";
                    s += ", ";
                    s += in.func.empty() ? ("*" + opnd(in.a)) : in.func;
                    s += "(";
                    for (std::size_t i = 0; i < in.args.size(); ++i) {
                        if (i) s += ", ";
                        s += opnd(in.args[i]);
                    }
                    s += ")";
                } else if (in.op == Inst::Op::Local) {
                    s += "local v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += opnd(in.a);
                } else if (in.op == Inst::Op::Lea) {
                    s += "lea v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += opnd(in.a);
                } else if (in.op == Inst::Op::LeaSym) {
                    s += "leasym v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += in.func;
                } else if (in.op == Inst::Op::Load) {
                    s += "load v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += opnd(in.a);
                    s += ", ";
                    s += std::to_string(in.extra);
                } else if (in.op == Inst::Op::Store) {
                    s += "store ";
                    s += opnd(in.a);
                    s += ", ";
                    s += opnd(in.b);
                    s += ", ";
                    s += std::to_string(in.extra);
                } else if (in.op == Inst::Op::GLoad) {
                    s += "gload v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += in.func;
                    s += ", ";
                    s += std::to_string(in.extra);
                } else if (in.op == Inst::Op::GStore) {
                    s += "gstore ";
                    s += in.func;
                    s += ", ";
                    s += opnd(in.a);
                    s += ", ";
                    s += std::to_string(in.extra);
                } else if (in.op == Inst::Op::Ret) {
                    s += "ret";
                    if (in.a.kind != Operand::Kind::None) {
                        s += " ";
                        s += opnd(in.a);
                    }
                } else if (in.op == Inst::Op::Neg || in.op == Inst::Op::Not || in.op == Inst::Op::Sqrt) {
                    s += opName(in.op);
                    s += " v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += opnd(in.a);
                } else if (in.op == Inst::Op::Mov) {
                    s += "mov v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += opnd(in.a);
                } else {
                    s += opName(in.op);
                    s += " v";
                    s += std::to_string(in.dst);
                    s += ", ";
                    s += opnd(in.a);
                    s += ", ";
                    s += opnd(in.b);
                }
                if (positions && in.pos.line > 0) {
                    s += "  @";
                    if (in.pos.file >= 0 && static_cast<std::size_t>(in.pos.file) < m.files.size())
                        s += m.files[static_cast<std::size_t>(in.pos.file)];
                    s += ":" + std::to_string(in.pos.line) + ":" + std::to_string(in.pos.col);
                }
                s += "\n";
            }
        }
    }
    return s;
}

void optimizeModule(Module& m) { opt::run(m, opt::kLevelDefault); }

void optimizeModule(Module& m, int level) { opt::run(m, level); }

bool phaseTimesOn() {
    static const bool on = std::getenv("OKAYCODEGEN_TIME") != nullptr;
    return on;
}

namespace {
long long nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

PhaseClock::PhaseClock(const char* name) : name_(name) {
    if (phaseTimesOn()) start_ = nowNs();
}

PhaseClock::~PhaseClock() {
    if (!phaseTimesOn()) return;
    long peakMb = -1;  // the process's peak memory so far, where the system says it
#ifndef _WIN32
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) peakMb = ru.ru_maxrss / 1024;
#endif
    std::fprintf(stderr, "time: %s %.3f s (peak %ld MB)\n", name_, static_cast<double>(nowNs() - start_) / 1e9, peakMb);
}

namespace {

constexpr int kCalleeRegs = 5;
constexpr int kCallerRegs = 6;
constexpr int kPhysRegs = kCalleeRegs + kCallerRegs;

bool gAllocate = true;

void sizeHomes(RegHomes& h, const Function& f, int nregs) {
    h.home.assign(static_cast<std::size_t>(nregs), -1);
    h.spill.assign(f.blocks.size(), {});
    h.reload.assign(f.blocks.size(), {});
    for (std::size_t b = 0; b < f.blocks.size(); ++b) {
        std::size_t n = f.blocks[b].code.size();
        h.spill[b].assign(n, {});
        h.reload[b].assign(n, {});
    }
}

// Calls fn(r) for each vreg that `in` uses as a float value: the operands and result of a float operation, a float
// conversion's float side, the float arguments of a call and a float result in xmm0/xmm1 (d0/d1).
template <class Fn>
void floatUses(const Inst& in, Fn fn) {
    auto reg = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) fn(o.reg);
    };
    for (const Operand& x : in.fpArgs) reg(x);
    if (in.fpB) reg(in.b);
    if (in.op == Inst::Op::Vec) {  // design note 61: vectors live in float registers, as do float lane values
        forVecOperands(in, reg);
        if (vecResult(in) && in.dst >= 0) fn(in.dst);
        if (in.fp) {
            if (in.vop == Inst::VecOp::Splat) reg(in.a);
            if (in.vop == Inst::VecOp::Insert) reg(in.b);
            if (in.vop == Inst::VecOp::Lanes)
                for (const Operand& x : in.args) reg(x);
            if ((in.vop == Inst::VecOp::Extract || in.vop == Inst::VecOp::Sum) && in.dst >= 0) fn(in.dst);
        }
        return;
    }
    if (!in.fp) return;
    switch (in.op) {
    case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::Div: case Inst::Op::Xor:
        reg(in.a);
        reg(in.b);
        if (in.dst >= 0) fn(in.dst);
        break;
    case Inst::Op::Sqrt:
        reg(in.a);
        if (in.dst >= 0) fn(in.dst);
        break;
    case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt: case Inst::Op::Cle: case Inst::Op::Cgt:
    case Inst::Op::Cge:
        reg(in.a);
        reg(in.b);
        break;
    case Inst::Op::Cvt:
        if (in.extra != 0) reg(in.a);
        if (in.dst >= 0 && in.b.kind == Operand::Kind::Imm && in.b.imm > 0) fn(in.dst);
        break;
    case Inst::Op::Call:
        if (in.dst >= 0) fn(in.dst);
        break;
    case Inst::Op::Ret:
        reg(in.a);
        break;
    default:
        break;
    }
}

}  // namespace

std::vector<char> vectorRegs(const Function& f) {
    std::vector<char> v;
    auto mark = [&](int r) {
        if (r < 0) return;
        if (r >= static_cast<int>(v.size())) v.resize(static_cast<std::size_t>(r + 1), 0);
        v[static_cast<std::size_t>(r)] = 1;
    };
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            if (in.op != Inst::Op::Vec) continue;
            if (vecResult(in)) mark(in.dst);
            forVecOperands(in, [&](const Operand& o) {
                if (o.kind == Operand::Kind::Reg) mark(o.reg);
            });
        }
    return v;
}

void setAllocateRegisters(bool on) { gAllocate = on; }

RegHomes assignRegs(const Function& f, FloatPool pool) {
    std::vector<char> mem;
    std::vector<char> isFloat;  // used as a float somewhere (floatUses)
    bool setjmp = false;
    auto markMem = [&](int r) {
        if (r < 0) return;
        if (r >= static_cast<int>(mem.size())) mem.resize(static_cast<std::size_t>(r + 1), 0);
        mem[static_cast<std::size_t>(r)] = 1;
    };
    int nregs = f.params;
    std::vector<int> calls;
    struct Site {
        int block;
        int inst;
        int index;
    };
    std::vector<Site> sites;
    auto note = [&](int r) {
        if (r >= nregs) nregs = r + 1;
    };
    int at = 0;
    for (int bi = 0; bi < static_cast<int>(f.blocks.size()); ++bi) {
        const Block& b = f.blocks[static_cast<std::size_t>(bi)];
        for (int ii = 0; ii < static_cast<int>(b.code.size()); ++ii, ++at) {
            const Inst& in = b.code[static_cast<std::size_t>(ii)];
            sites.push_back(Site{bi, ii, at});
            if (in.op == Inst::Op::Call) calls.push_back(at);
            note(in.dst);
            if (in.a.kind == Operand::Kind::Reg) note(in.a.reg);
            if (in.b.kind == Operand::Kind::Reg) note(in.b.reg);
            for (const Operand& arg : in.args)
                if (arg.kind == Operand::Kind::Reg) note(arg.reg);
            for (const Operand& word : in.memArgs)
                if (word.kind == Operand::Kind::Reg) note(word.reg);
            for (const Operand& x : in.fpArgs)
                if (x.kind == Operand::Kind::Reg) note(x.reg);
            if (in.op == Inst::Op::Lea && in.a.kind == Operand::Kind::Reg) markMem(in.a.reg);
            if (in.op == Inst::Op::Call && in.func == "__okay_setjmp") setjmp = true;
            floatUses(in, [&](int r) {
                note(r);
                if (r >= static_cast<int>(isFloat.size())) isFloat.resize(static_cast<std::size_t>(r + 1), 0);
                isFloat[static_cast<std::size_t>(r)] = 1;
            });
        }
    }
    for (int r : f.fpParams) {
        note(r);
        if (r >= static_cast<int>(isFloat.size())) isFloat.resize(static_cast<std::size_t>(r + 1), 0);
        isFloat[static_cast<std::size_t>(r)] = 1;
    }
    isFloat.resize(static_cast<std::size_t>(nregs), 0);
    std::vector<char> isVec = vectorRegs(f);  // design note 61: 16-byte values in float registers
    isVec.resize(static_cast<std::size_t>(nregs), 0);
    if (setjmp) pool = FloatPool();
    const int nb = static_cast<int>(f.blocks.size());
    std::map<std::string, int> id;
    std::vector<int> blockAt(static_cast<std::size_t>(nb), 0);
    std::vector<std::vector<int>> succs(static_cast<std::size_t>(nb));
    int cursor = 0;
    for (int bi = 0; bi < nb; ++bi) {
        blockAt[static_cast<std::size_t>(bi)] = cursor;
        const Block& b = f.blocks[static_cast<std::size_t>(bi)];
        id[b.name] = bi;
        cursor += static_cast<int>(b.code.size());
    }
    for (int bi = 0; bi < nb; ++bi) {
        const Block& b = f.blocks[static_cast<std::size_t>(bi)];
        bool term = false;
        auto edge = [&](const std::string& name) {
            auto it = id.find(name);
            if (it != id.end()) succs[static_cast<std::size_t>(bi)].push_back(it->second);
        };
        for (const Inst& in : b.code) {
            if (terminatesBlock(in.op)) {
                forEachSuccessor(in, edge);
                term = true;
                break;
            }
        }
        if (!term && bi + 1 < nb) succs[static_cast<std::size_t>(bi)].push_back(bi + 1);
    }
    std::vector<std::vector<char>> liveIn(static_cast<std::size_t>(nb), std::vector<char>(static_cast<std::size_t>(nregs), 0));
    std::vector<std::vector<char>> liveOut(static_cast<std::size_t>(nb), std::vector<char>(static_cast<std::size_t>(nregs), 0));
    auto useOp = [&](std::vector<char>& cur, const Operand& o) {
        if (o.kind == Operand::Kind::Reg && o.reg >= 0 && o.reg < nregs) cur[static_cast<std::size_t>(o.reg)] = 1;
    };
    auto applyUses = [&](std::vector<char>& cur, const Inst& in) {
        if (in.op != Inst::Op::Lea) useOp(cur, in.a);
        useOp(cur, in.b);
        for (const Operand& arg : in.args) useOp(cur, arg);
        for (const Operand& word : in.memArgs) useOp(cur, word);
        for (const Operand& x : in.fpArgs) useOp(cur, x);
    };
    int guard = nb * nb + 4;
    bool flow = true;
    while (flow && guard-- > 0) {
        flow = false;
        for (int bi = nb - 1; bi >= 0; --bi) {
            std::vector<char> out(static_cast<std::size_t>(nregs), 0);
            for (int s : succs[static_cast<std::size_t>(bi)]) {
                for (int v = 0; v < nregs; ++v)
                    if (liveIn[static_cast<std::size_t>(s)][static_cast<std::size_t>(v)])
                        out[static_cast<std::size_t>(v)] = 1;
            }
            const Block& b = f.blocks[static_cast<std::size_t>(bi)];
            int last = static_cast<int>(b.code.size()) - 1;
            for (int ii = 0; ii <= last; ++ii) {
                const Inst& in = b.code[static_cast<std::size_t>(ii)];
                if (terminatesBlock(in.op)) {
                    last = ii;
                    break;
                }
            }
            std::vector<char> cur = out;
            for (int ii = last; ii >= 0; --ii) {
                const Inst& in = b.code[static_cast<std::size_t>(ii)];
                if (in.dst >= 0 && in.dst < nregs) cur[static_cast<std::size_t>(in.dst)] = 0;
                applyUses(cur, in);
            }
            if (cur != liveIn[static_cast<std::size_t>(bi)] || out != liveOut[static_cast<std::size_t>(bi)]) {
                liveIn[static_cast<std::size_t>(bi)] = cur;
                liveOut[static_cast<std::size_t>(bi)] = out;
                flow = true;
            }
        }
    }
    std::vector<int> begin(static_cast<std::size_t>(nregs), -2);
    std::vector<int> end(static_cast<std::size_t>(nregs), -2);
    auto extend = [&](int r, int where) {
        if (r < 0 || r >= nregs) return;
        if (begin[static_cast<std::size_t>(r)] == -2 || where < begin[static_cast<std::size_t>(r)])
            begin[static_cast<std::size_t>(r)] = where;
        if (end[static_cast<std::size_t>(r)] == -2 || where > end[static_cast<std::size_t>(r)])
            end[static_cast<std::size_t>(r)] = where;
    };
    // Each block's instructions up to its first jump, branch or return, last first, with the set of registers live
    // after the one visited (from the block's live-out set); the visitor updates it.
    auto walkBackward = [&](auto visit) {
        for (int bi = 0; bi < nb; ++bi) {
            const Block& b = f.blocks[static_cast<std::size_t>(bi)];
            int last = static_cast<int>(b.code.size()) - 1;
            for (int ii = 0; ii <= last; ++ii) {
                const Inst& in = b.code[static_cast<std::size_t>(ii)];
                if (terminatesBlock(in.op)) {
                    last = ii;
                    break;
                }
            }
            std::vector<char> cur = liveOut[static_cast<std::size_t>(bi)];
            for (int ii = last; ii >= 0; --ii) visit(bi, b.code[static_cast<std::size_t>(ii)], ii, cur);
        }
    };
    walkBackward([&](int bi, const Inst& in, int ii, std::vector<char>& cur) {
        int where = blockAt[static_cast<std::size_t>(bi)] + ii;
        for (int v = 0; v < nregs; ++v)
            if (cur[static_cast<std::size_t>(v)]) extend(v, where);
        if (in.dst >= 0) extend(in.dst, where);
        if (in.dst >= 0 && in.dst < nregs) cur[static_cast<std::size_t>(in.dst)] = 0;
        applyUses(cur, in);
        for (int v = 0; v < nregs; ++v)
            if (cur[static_cast<std::size_t>(v)]) extend(v, where);
    });
    // A debug build (Function::debugKeepVars): each named variable's value lives from its definition to the last
    // instruction, as if the function's end read it; a longer interval only asks more of the allocator.
    if (f.debugKeepVars && at > 0)
        for (const DebugVar& dv : f.debugVars)
            if (dv.reg >= 0 && dv.reg < nregs && begin[static_cast<std::size_t>(dv.reg)] != -2) extend(dv.reg, at - 1);
    // Spill weights: each read and write of a value counts 8 to the power of the loop depth of its block (at most 4),
    // so a value used in an inner loop keeps its register before one used a few times outside (the usual spill-cost
    // estimate; Chaitin 1982, Poletto and Sarkar 1999 section 5). A loop here is a jump back in the layout: every
    // block from its target to its source is one level deeper.
    std::vector<long long> weight(static_cast<std::size_t>(nregs), 0);
    {
        std::vector<int> depth(static_cast<std::size_t>(nb), 0);
        for (int bi = 0; bi < nb; ++bi)
            for (int s : succs[static_cast<std::size_t>(bi)])
                if (s <= bi)
                    for (int k = s; k <= bi; ++k) depth[static_cast<std::size_t>(k)] += 1;
        for (int bi = 0; bi < nb; ++bi) {
            long long w = 1;
            for (int d = 0; d < depth[static_cast<std::size_t>(bi)] && d < 4; ++d) w *= 8;
            auto add = [&](int r) {
                if (r >= 0 && r < nregs) weight[static_cast<std::size_t>(r)] += w;
            };
            for (const Inst& in : f.blocks[static_cast<std::size_t>(bi)].code) {
                add(in.dst);
                if (in.a.kind == Operand::Kind::Reg) add(in.a.reg);
                if (in.b.kind == Operand::Kind::Reg) add(in.b.reg);
                for (const Operand& o : in.args)
                    if (o.kind == Operand::Kind::Reg) add(o.reg);
                for (const Operand& o : in.fpArgs)
                    if (o.kind == Operand::Kind::Reg) add(o.reg);
                for (const Operand& o : in.memArgs)
                    if (o.kind == Operand::Kind::Reg) add(o.reg);
            }
        }
    }
    RegHomes h;
    sizeHomes(h, f, nregs);
    h.fhome.assign(static_cast<std::size_t>(nregs), -1);
    h.vec = isVec;
    h.pool = pool;
    h.liveBegin = begin;
    h.liveEnd = end;
    if (!gAllocate) return h;

    std::vector<const Inst*> instAt(static_cast<std::size_t>(at), nullptr);
    for (const Site& site : sites)
        instAt[static_cast<std::size_t>(site.index)] =
            &f.blocks[static_cast<std::size_t>(site.block)].code[static_cast<std::size_t>(site.inst)];
    // the instructions whose result may share a dying operand's register (see the scan)
    auto hintable = [](const Inst& in, bool floats) {
        if (in.dst < 0) return false;
        if (floats)
            return (in.fp && (in.op == Inst::Op::Add || in.op == Inst::Op::Sub || in.op == Inst::Op::Mul ||
                              in.op == Inst::Op::Div)) ||
                   (in.op == Inst::Op::Mov && in.extra == 8) || vecResult(in);
        if (in.fp) return false;
        switch (in.op) {
        case Inst::Op::Mov: case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::And: case Inst::Op::Or:
        case Inst::Op::Xor: case Inst::Op::Mul: case Inst::Op::Shl: case Inst::Op::Shr: case Inst::Op::Neg:
        case Inst::Op::Not:
            return true;
        default:
            return false;
        }
    };
    // One linear scan per register class (Poletto and Sarkar 1999): the integer values over the integer homes, then
    // the float values over the float homes. Each interval is a value's first to last instruction (begin, end above).
    struct Iv {
        int v;
        int b;
        int e;
    };
    auto crosses = [&](const Iv& iv) {
        for (int c : calls)
            if (iv.b <= c && c < iv.e) return true;
        return false;
    };
    // homes: where the result goes; callee and caller: the free indexes of each kind.
    auto scan = [&](bool floats, std::vector<int>& homes, std::vector<int> freeCallee, std::vector<int> freeCaller,
                    int calleeCount) {
        std::vector<Iv> ivs;
        for (int v = 0; v < nregs; ++v) {
            if (v < static_cast<int>(mem.size()) && mem[static_cast<std::size_t>(v)]) continue;
            if ((isFloat[static_cast<std::size_t>(v)] != 0) != floats) continue;
            if (begin[static_cast<std::size_t>(v)] < -1) continue;
            ivs.push_back(Iv{v, begin[static_cast<std::size_t>(v)], end[static_cast<std::size_t>(v)]});
        }
        std::sort(ivs.begin(), ivs.end(), [](const Iv& a, const Iv& b) {
            if (a.b != b.b) return a.b < b.b;
            return a.v < b.v;
        });
        struct Act {
            int v;
            int e;
            int reg;
        };
        std::vector<Act> active;
        auto take = [](std::vector<int>& bag) {
            if (bag.empty()) return -1;
            int best = 0;
            for (int i = 1; i < static_cast<int>(bag.size()); ++i)
                if (bag[static_cast<std::size_t>(i)] < bag[static_cast<std::size_t>(best)]) best = i;
            int r = bag[static_cast<std::size_t>(best)];
            bag.erase(bag.begin() + best);
            return r;
        };
        auto release = [&](int reg) {
            if (reg < calleeCount) freeCallee.push_back(reg);
            else freeCaller.push_back(reg);
        };
        for (const Iv& iv : ivs) {
            std::vector<Act> keep;
            for (const Act& a : active) {
                if (a.e < iv.b) release(a.reg);
                else keep.push_back(a);
            }
            active.swap(keep);
            int reg = -1;
            bool call = crosses(iv);
            // a vector across a call where the callee-saved float registers keep only 8 bytes (AAPCS64): a
            // caller-saved home, spilled whole around the call, or none
            const bool noCallee = floats && call && isVec[static_cast<std::size_t>(iv.v)] && !pool.calleeKeepsVectors;
            // A value made by a copy or an operation whose operand is read for the last time there takes that
            // operand's register (a register hint, Poletto and Sarkar's linear scan with the coalescing of a move's
            // ends): the copy then disappears and "x = a + b" is "a += b". x64/select.cpp computes these forms in the
            // result's register after reading the operands, and swaps a commutative operation's operands when the
            // result shares b's register.
            if (iv.b >= 0 && iv.b < static_cast<int>(instAt.size()) && instAt[static_cast<std::size_t>(iv.b)] != nullptr) {
                const Inst& in = *instAt[static_cast<std::size_t>(iv.b)];
                if (in.dst == iv.v && hintable(in, floats)) {
                    // (float operations are not swapped: with two NaNs the first operand's payload is the result)
                    const bool commutes = !in.fp && (in.op == Inst::Op::Add || in.op == Inst::Op::Mul ||
                                                     in.op == Inst::Op::And || in.op == Inst::Op::Or ||
                                                     in.op == Inst::Op::Xor);
                    for (const Operand* o : {&in.a, &in.b}) {
                        if (o == &in.b && !commutes) break;
                        if (o->kind != Operand::Kind::Reg) continue;
                        for (std::size_t i = 0; i < active.size(); ++i) {
                            const Act& a = active[i];
                            if (a.v != o->reg || a.e != iv.b) continue;
                            if (call && a.reg >= calleeCount) continue;  // a value across a call wants a kept register
                            if (noCallee && a.reg < calleeCount) continue;
                            reg = a.reg;
                            active.erase(active.begin() + static_cast<std::ptrdiff_t>(i));
                            break;
                        }
                        if (reg >= 0) break;
                    }
                }
            }
            if (noCallee) {
                if (reg < 0) reg = take(freeCaller);
                if (reg < 0) continue;  // its stack slot
            }
            if (reg < 0 && call) reg = take(freeCallee);
            if (reg < 0 && !call) reg = take(freeCaller);
            if (reg < 0) reg = take(freeCallee);
            if (reg < 0) reg = take(freeCaller);
            if (reg < 0 && !active.empty()) {
                // No register free: the value with the smallest spill weight for its length stays in (or goes to) its
                // stack slot; of two alike, the one that lives longer.
                // spill weight per instruction the value lives over (weight density): a short value used in a loop
                // is dearest, a long one used now and then cheapest
                auto cheaper = [&](int v1, int e1, int v2, int e2) {
                    const long long l1 = e1 - begin[static_cast<std::size_t>(v1)] + 1;
                    const long long l2 = e2 - begin[static_cast<std::size_t>(v2)] + 1;
                    const long long w1 = weight[static_cast<std::size_t>(v1)] * l2;
                    const long long w2 = weight[static_cast<std::size_t>(v2)] * l1;
                    return w1 != w2 ? w1 < w2 : e1 > e2;
                };
                int worst = 0;
                for (int i = 1; i < static_cast<int>(active.size()); ++i)
                    if (cheaper(active[static_cast<std::size_t>(i)].v, active[static_cast<std::size_t>(i)].e,
                                active[static_cast<std::size_t>(worst)].v, active[static_cast<std::size_t>(worst)].e))
                        worst = i;
                const Act& w = active[static_cast<std::size_t>(worst)];
                if (cheaper(w.v, w.e, iv.v, iv.e)) {
                    reg = active[static_cast<std::size_t>(worst)].reg;
                    homes[static_cast<std::size_t>(active[static_cast<std::size_t>(worst)].v)] = -1;
                    active.erase(active.begin() + worst);
                }
            }
            if (reg < 0) continue;
            homes[static_cast<std::size_t>(iv.v)] = reg;
            active.push_back(Act{iv.v, iv.e, reg});
        }
    };
    auto range = [](int from, int to) {
        std::vector<int> r;
        for (int i = from; i < to; ++i) r.push_back(i);
        return r;
    };
    scan(false, h.home, range(0, kCalleeRegs), range(kCalleeRegs, kPhysRegs), kCalleeRegs);
    if (pool.callee + pool.caller > 0)
        scan(true, h.fhome, range(0, pool.callee), range(pool.callee, pool.callee + pool.caller), pool.callee);

    std::vector<char> usedPhys(static_cast<std::size_t>(kPhysRegs), 0);
    for (int home : h.home) {
        if (home >= 0 && home < kCalleeRegs) usedPhys[static_cast<std::size_t>(home)] = 1;
    }
    for (int i = 0; i < kCalleeRegs; ++i)
        if (usedPhys[static_cast<std::size_t>(i)]) h.saved.push_back(i);
    std::vector<char> usedFloat(static_cast<std::size_t>(pool.callee > 0 ? pool.callee : 0), 0);
    for (int home : h.fhome)
        if (h.calleeSavedFloat(home)) usedFloat[static_cast<std::size_t>(home)] = 1;
    for (int i = 0; i < pool.callee; ++i)
        if (usedFloat[static_cast<std::size_t>(i)]) h.fsaved.push_back(i);

    // What is live just after each call (from the blocks' live-out sets, backwards): a caller-saved value that is dead
    // after the call and that the call does not read needs no copy in its slot, even when its interval (one range from
    // its first to its last mention in the layout) covers the call, as on the other side of a branch.
    std::map<int, std::vector<char>> liveAfterCall;
    walkBackward([&](int bi, const Inst& in, int ii, std::vector<char>& cur) {
        if (in.op == Inst::Op::Call) liveAfterCall[blockAt[static_cast<std::size_t>(bi)] + ii] = cur;
        if (in.dst >= 0 && in.dst < nregs) cur[static_cast<std::size_t>(in.dst)] = 0;
        if (in.op == Inst::Op::Call && in.b.kind == Operand::Kind::Reg && in.b.reg >= 0 && in.b.reg < nregs)
            cur[static_cast<std::size_t>(in.b.reg)] = 0;
        applyUses(cur, in);
    });
    for (const Site& site : sites) {
        if (std::find(calls.begin(), calls.end(), site.index) == calls.end()) continue;
        const Inst& in = f.blocks[static_cast<std::size_t>(site.block)].code[static_cast<std::size_t>(site.inst)];
        const auto la = liveAfterCall.find(site.index);
        std::vector<char> read(static_cast<std::size_t>(nregs), 0);
        applyUses(read, in);
        for (int v = 0; v < nregs; ++v) {
            int home = h.home[static_cast<std::size_t>(v)];
            int fhome = h.fhome[static_cast<std::size_t>(v)];
            bool callerSaved = home >= kCalleeRegs || (fhome >= 0 && !h.calleeSavedFloat(fhome));
            if (!callerSaved) continue;
            int b0 = begin[static_cast<std::size_t>(v)];
            int e0 = end[static_cast<std::size_t>(v)];
            bool redefined = v == in.dst || (in.b.kind == Operand::Kind::Reg && v == in.b.reg);
            if (!(b0 <= site.index && site.index <= e0)) continue;
            if (redefined && b0 == site.index) continue;
            if (la != liveAfterCall.end() && !la->second[static_cast<std::size_t>(v)] && !read[static_cast<std::size_t>(v)])
                continue;  // dead after the call and not an argument of it
            h.spill[static_cast<std::size_t>(site.block)][static_cast<std::size_t>(site.inst)].push_back(v);
            const bool liveAfter = la == liveAfterCall.end() || la->second[static_cast<std::size_t>(v)];
            if (!redefined && e0 > site.index && liveAfter)
                h.reload[static_cast<std::size_t>(site.block)][static_cast<std::size_t>(site.inst)].push_back(v);
        }
    }
    return h;
}

}  // namespace okaycodegen
