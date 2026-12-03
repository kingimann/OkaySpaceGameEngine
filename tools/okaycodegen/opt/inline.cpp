// Inlining of small functions (Aho, Lam, Sethi, Ullman, "Compilers", procedure calls; the usual size-limited
// substitution). A call is replaced by a copy of the callee's blocks with fresh registers and block names: the
// arguments are copied into the copy's parameter registers, and each return becomes a copy of the result into the
// call's register and a jump to the code after the call.
//
// Only calls that are safe to replace are: a direct call of a function in this module, integer arguments in
// registers only, and a callee that
//   - is small and does not call itself,
//   - has no stack local, no address of a register or of the frame (Local, Lea, LeaFrame) so no address can escape
//     or be compared across the call, and no float code,
//   - is not variadic, and does not call setjmp or longjmp, alloca or the frame builtins.
// The callee itself is never removed: other files may still call it.
#include "opt/opt.hpp"

#include <algorithm>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

constexpr int kMaxCalleeInsts = 40;
// The cost of a callee is its instruction count, with each call inside it counted as kCallCost (a call is several
// instructions once its arguments are placed, and a copy of one in every caller is what makes code grow).
constexpr int kCallCost = 8;
constexpr int kAlwaysInline = 14;     // a callee this cheap costs about what the call does
constexpr int kInlineConstArg = 26;   // a dearer one only where an argument is a constant, so the copy shrinks
constexpr int kMaxCalleeBlocks = 14;
constexpr int kMaxRegsPassed = 4;       // the Windows x64 limit; System V has six
constexpr int kMaxGrowthPerCaller = 400;  // instructions added to one caller in one pass

bool refusedName(const std::string& n) {
    static const char* const names[] = {"setjmp", "_setjmp", "sigsetjmp", "__okay_setjmp", "__okay_longjmp", "longjmp",
                                        "_longjmp", "siglongjmp", "alloca", "__builtin_alloca", "__okay_sigreturn",
                                        "__builtin_frame_address", "__builtin_return_address", "__builtin_va_start"};
    for (const char* s : names)
        if (n == s) return true;
    return n.find("frame_address") != std::string::npos || n.find("return_address") != std::string::npos;
}

// A function that every file may define (weakSym: an inline function, a template) is kept once by the linker, so its
// copy here may be the one that runs for the whole program. Its static locals and other file-local writable data are
// then one object only because they are reached through that one copy; inlining it elsewhere would make a second.
bool reachesLocalData(const Function& f, const std::set<std::string>& localData) {
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if ((in.op == Inst::Op::LeaSym || in.op == Inst::Op::GLoad || in.op == Inst::Op::GStore) &&
                localData.count(in.func))
                return true;
    return false;
}

bool candidate(const Function& f, const std::set<std::string>& localData) {
    if (f.weakSym && reachesLocalData(f, localData)) return false;
    if (!understood(f) || f.varIntNamed >= 0 || !f.fpParams.empty() || f.params > kMaxRegsPassed) return false;
    if (f.blocks.size() > static_cast<std::size_t>(kMaxCalleeBlocks)) return false;
    int size = 0;
    std::set<std::string> blockNames;
    for (const Block& b : f.blocks) blockNames.insert(b.name);
    for (const Block& b : f.blocks) {
        for (const Inst& in : b.code) {
            ++size;
            if (in.fp) return false;
            if (in.op == Inst::Op::Jmp && !blockNames.count(in.label)) return false;
            if (in.op == Inst::Op::Br && (!blockNames.count(in.label) || !blockNames.count(in.label2))) return false;
            switch (in.op) {
            case Inst::Op::Local:
            case Inst::Op::Lea:
            case Inst::Op::LeaFrame:
            case Inst::Op::Cvt:
            case Inst::Op::Sqrt:
                return false;
            case Inst::Op::Call:
                if (in.func == f.name || refusedName(in.func) || in.variadic || !in.fpArgs.empty() || in.b.kind != Operand::Kind::None)
                    return false;
                break;
            case Inst::Op::Ret:
                if (in.b.kind != Operand::Kind::None) return false;
                break;
            default:
                break;
            }
        }
    }
    return size <= kMaxCalleeInsts;
}

bool callable(const Inst& c, const Function& callee, const Function& caller) {
    return c.op == Inst::Op::Call && !c.func.empty() && c.func == callee.name && callee.name != caller.name && !c.fp &&
           !c.variadic && c.memArgs.empty() && c.fpArgs.empty() && c.b.kind == Operand::Kind::None &&
           static_cast<int>(c.args.size()) == callee.params;
}

void shiftOperand(Operand& o, int base) {
    if (o.kind == Operand::Kind::Reg) o.reg += base;
}

// Replaces the call at caller.blocks[bi].code[k] by a copy of callee. The block bi keeps the code before the call and
// goes on into the copy; the code after the call moves to a new block that follows the copy.
void splice(Function& caller, std::size_t bi, std::size_t k, const Function& callee, int& nextReg, int& serial,
            std::set<std::string>& names) {
    const Inst call = caller.blocks[bi].code[k];
    const int base = nextReg;
    nextReg += registerCount(callee);

    auto unique = [&](const std::string& want) {
        std::string name = want;
        while (!names.insert(name).second) name += "'";
        return name;
    };
    const std::string tag = "inl" + std::to_string(serial++) + ".";
    std::map<std::string, std::string> rename;
    for (const Block& cb : callee.blocks) rename[cb.name] = unique(tag + cb.name);
    const std::string cont = unique(tag + "after");

    std::vector<Inst> tail(caller.blocks[bi].code.begin() + static_cast<std::ptrdiff_t>(k) + 1, caller.blocks[bi].code.end());
    caller.blocks[bi].code.resize(k);
    for (int i = 0; i < callee.params; ++i) {
        Inst mv;
        mv.op = Inst::Op::Mov;
        mv.dst = base + i;
        mv.a = call.args[static_cast<std::size_t>(i)];
        mv.pos = call.pos;
        caller.blocks[bi].code.push_back(mv);
    }

    std::vector<Block> copies;
    for (const Block& cb : callee.blocks) {
        Block nb;
        nb.name = rename[cb.name];
        for (const Inst& src : cb.code) {
            Inst in = src;
            if (in.dst >= 0) in.dst += base;
            shiftOperand(in.a, base);
            shiftOperand(in.b, base);
            for (Operand& o : in.args) shiftOperand(o, base);
            for (Operand& o : in.memArgs) shiftOperand(o, base);
            if (in.op == Inst::Op::Jmp) in.label = rename.at(in.label);
            if (in.op == Inst::Op::Br) {
                in.label = rename.at(in.label);
                in.label2 = rename.at(in.label2);
            }
            if (in.op == Inst::Op::Ret) {
                if (call.dst >= 0 && in.a.kind != Operand::Kind::None) {
                    Inst mv;
                    mv.op = Inst::Op::Mov;
                    mv.dst = call.dst;
                    mv.a = in.a;
                    mv.extra = in.extra;  // a narrow return value is narrowed, as the return did
                    mv.uns = in.uns;
                    mv.pos = in.pos;
                    nb.code.push_back(mv);
                }
                Inst j;
                j.op = Inst::Op::Jmp;
                j.label = cont;
                j.pos = in.pos;
                nb.code.push_back(j);
                break;
            }
            nb.code.push_back(std::move(in));
        }
        copies.push_back(std::move(nb));
    }
    Block after;
    after.name = cont;
    after.code = std::move(tail);
    caller.blocks.insert(caller.blocks.begin() + static_cast<std::ptrdiff_t>(bi) + 1, std::make_move_iterator(copies.begin()),
                         std::make_move_iterator(copies.end()));
    caller.blocks.insert(caller.blocks.begin() + static_cast<std::ptrdiff_t>(bi + 1 + callee.blocks.size()), std::move(after));
}

}  // namespace

void inlineCalls(Module& m) {
    std::set<std::string> localData;  // writable data with a name only this file sees (the object-file writer's rule)
    for (const Global& g : m.globals)
        if (!g.rodata && (g.localSym || (!g.name.empty() && g.name[0] == '.'))) localData.insert(g.name);
    std::map<std::string, Function> body;  // the callees as they are when the pass starts
    for (const Function& f : m.funcs)
        if (candidate(f, localData)) body.emplace(f.name, f);
    if (body.empty()) return;
    for (Function& caller : m.funcs) {
        if (!understood(caller)) continue;
        int nextReg = registerCount(caller);
        int serial = 0;
        int growth = 0;
        std::set<std::string> names;
        for (const Block& b : caller.blocks) names.insert(b.name);
        for (std::size_t bi = 0; bi < caller.blocks.size(); ++bi) {
            for (std::size_t k = 0; k < caller.blocks[bi].code.size(); ++k) {
                const Inst& in = caller.blocks[bi].code[k];
                if (in.op != Inst::Op::Call || in.func.empty()) continue;
                auto it = body.find(in.func);
                if (it == body.end() || !callable(in, it->second, caller)) continue;
                int size = 0;
                for (const Block& cb : it->second.blocks)
                    for (const Inst& ci : cb.code) size += ci.op == Inst::Op::Call ? kCallCost : 1;
                bool constArg = false;
                for (const Operand& o : in.args) constArg = constArg || o.kind == Operand::Kind::Imm;
                if (size > kAlwaysInline && !(constArg && size <= kInlineConstArg)) continue;
                if (growth + size > kMaxGrowthPerCaller) continue;
                growth += size;
                splice(caller, bi, k, it->second, nextReg, serial, names);
                break;  // the rest of this block is now in a new block, which the loop reaches later
            }
        }
    }
}

}  // namespace opt
}  // namespace okaycodegen
