#pragma once

// Small helpers to write IR by hand (a runtime function in IR, a test program): an operand, an instruction, a
// block, a function. They only fill the structs of ir/ir.hpp.
#include "ir/ir.hpp"

#include <string>
#include <utility>
#include <vector>

namespace okaycodegen {
namespace build {

inline Operand v(int r) { return Operand::vreg(r); }
inline Operand n(long long x) { return Operand::number(x); }

inline Inst op(Inst::Op o, int dst, Operand a, Operand b = Operand::none()) {
    Inst i;
    i.op = o;
    i.dst = dst;
    i.a = a;
    i.b = b;
    return i;
}
inline Inst ret(Operand a) { return op(Inst::Op::Ret, -1, a); }
inline Inst jmp(const std::string& to) {
    Inst i = op(Inst::Op::Jmp, -1, Operand::none());
    i.label = to;
    return i;
}
inline Inst br(Operand c, const std::string& yes, const std::string& no) {
    Inst i = op(Inst::Op::Br, -1, c);
    i.label = yes;
    i.label2 = no;
    return i;
}
// A jump through a table: to labels[index] when index (unsigned) is below labels.size(), else to `other`.
inline Inst sw(Operand index, const std::string& other, std::vector<std::string> labels) {
    Inst i = op(Inst::Op::Switch, -1, index);
    i.label = other;
    i.labels = std::move(labels);
    return i;
}
// dst = a bit operation or overflow test of a (and b) (Inst::Op::Bit); width 4 only for the rotates.
inline Inst bit(Inst::BitOp k, int dst, Operand a, Operand b = Operand::none(), bool uns = false, int width = 8) {
    Inst i = op(Inst::Op::Bit, dst, a, b);
    i.extra = makeBitExtra(k, width);
    i.uns = uns;
    return i;
}
// dst = c != 0 ? yes : no (Inst::Op::Select).
inline Inst select(int dst, Operand c, Operand yes, Operand no) {
    Inst i = op(Inst::Op::Select, dst, c, yes);
    i.args.push_back(no);
    return i;
}
// A call of the function `fn` with integer arguments (the result goes to vreg dst, or nowhere when dst is -1).
inline Inst call(const std::string& fn, int dst, std::vector<Operand> args) {
    Inst i = op(Inst::Op::Call, dst, Operand::none());
    i.func = fn;
    i.args = std::move(args);
    return i;
}
// A store of `width` bytes: *address = value.
inline Inst store(Operand address, Operand value, int width) {
    Inst i = op(Inst::Op::Store, -1, address, value);
    i.extra = width;
    return i;
}
inline Block block(const std::string& name, std::vector<Inst> code) {
    Block b;
    b.name = name;
    b.code = std::move(code);
    return b;
}
inline Function func(const std::string& name, int params, std::vector<Block> blocks) {
    Function f;
    f.name = name;
    f.params = params;
    f.blocks = std::move(blocks);
    return f;
}

}  // namespace build
}  // namespace okaycodegen
