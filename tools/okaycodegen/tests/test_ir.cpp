// The IR: source positions travel with instructions through the optimizer and print on request; the
// printer without positions prints what okay-cc's --ir always printed.
#include "check.hpp"

#include "ir/ir.hpp"

using namespace okaycodegen;
using okaycodegen_test::check;

static Inst at(Inst in, int line, int col) {
    in.pos.file = 0;
    in.pos.line = line;
    in.pos.col = col;
    return in;
}

int main() {
    Module m;
    m.files.push_back("a.okay");
    Function f;
    f.name = "main";
    Block b;
    b.name = "entry";
    Inst add;
    add.op = Inst::Op::Add;
    add.dst = 0;
    add.a = Operand::number(40);
    add.b = Operand::number(2);
    b.code.push_back(at(add, 3, 9));
    Inst ret;
    ret.op = Inst::Op::Ret;
    ret.a = Operand::vreg(0);
    b.code.push_back(at(ret, 4, 5));
    f.blocks.push_back(b);
    m.funcs.push_back(f);

    std::string plain = printModule(m);
    check("plain text", plain == "func main\nentry:\n  add v0, 40, 2\n  ret v0\n", plain);
    std::string withPos = printModule(m, true);
    check("with positions", withPos == "func main\nentry:\n  add v0, 40, 2  @a.okay:3:9\n  ret v0  @a.okay:4:5\n", withPos);

    optimizeModule(m);
    std::string folded = printModule(m, true);
    check("folded, the position kept", folded == "func main\nentry:\n  ret 42  @a.okay:4:5\n", folded);

    Inst none;
    none.op = Inst::Op::Ret;
    check("no position by default", none.pos.file == -1 && none.pos.line == 0 && none.pos.col == 0);
    return okaycodegen_test::finish("ir");
}
