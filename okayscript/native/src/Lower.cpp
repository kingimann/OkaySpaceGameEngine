// Lowering of checked module files to OkayCodegen's IR (Lower.hpp). Written for this project; the IR's meaning is
// OkayCodegen's (ir/ir.hpp, x64/select.cpp): values are 64-bit, Load/Store/Mov carry a byte width and a zero-extend
// flag, Div/Mod/compares an unsigned flag, Shr an arithmetic flag, Local makes stack space, Call puts integer
// arguments in order (the target places them) and `syscall` is the Linux system call. Our own code.
#include "Lower.hpp"

#include <map>
#include <utility>

namespace okayscript {
namespace native {
namespace {

using okaycodegen::Block;
using okaycodegen::Function;
using okaycodegen::Global;
using okaycodegen::Inst;
using okaycodegen::Module;
using okaycodegen::Operand;
using okaycodegen::SrcPos;
using Op = Inst::Op;

Operand R(int r) { return Operand::vreg(r); }
Operand I(std::int64_t v) { return Operand::number(v); }

// A constant as the 64-bit register holds it: cut to the type's width, then sign- or zero-extended.
std::int64_t Norm(__int128 v, const Type* t) {
    std::uint64_t u = static_cast<std::uint64_t>(static_cast<unsigned __int128>(v));
    int bits = t->size * 8;
    if (t->IsInt() && bits < 64) {
        std::uint64_t mask = (std::uint64_t{1} << bits) - 1;
        u &= mask;
        if (t->isSigned && (u >> (bits - 1)) & 1) u |= ~mask;
    }
    return static_cast<std::int64_t>(u);
}

int Width(const Type* t) { return t->kind == Type::Kind::Int ? t->size : t->kind == Type::Kind::Bool ? 1 : 8; }
bool Unsigned(const Type* t) { return !(t->kind == Type::Kind::Int && t->isSigned); }

// The text of str literals, one read-only global per distinct text.
struct StrPool {
    std::map<std::string, std::string> names;
    struct Entry {
        std::string symbol, text, module;  // module: the first that used the text
    };
    std::vector<Entry> order;
    std::string Get(const std::string& text, const std::string& module) {
        auto it = names.find(text);
        if (it != names.end()) return it->second;
        std::string n = ".str." + std::to_string(order.size());
        names[text] = n;
        order.push_back(Entry{n, text, module});
        return n;
    }
};

class FnLower {
public:
    FnLower(const Program& p, const FuncInfo& fi, StrPool& strs) : P(p), F(fi), strs_(strs) {}

    Function Run() {
        f_.name = F.symbol;
        f_.localSym = false;
        bool hidden = F.result->IsAggregate();
        f_.params = static_cast<int>(F.params.size()) + (hidden ? 1 : 0);
        next_ = f_.params;
        StartBlock("entry");
        pos_ = SrcPos{F.file, F.decl->line, F.decl->col};
        if (hidden) hidden_ = 0;
        varReg_.assign(F.vars.size(), -1);
        varMem_.assign(F.vars.size(), 0);
        for (std::size_t i = 0; i < F.params.size(); ++i) {
            int r = static_cast<int>(i) + (hidden ? 1 : 0);
            const Type* t = F.params[i];
            if (t->IsAggregate()) {
                varReg_[i] = r;
                varMem_[i] = 1;
            } else if (F.vars[i].addrTaken) {
                int m = Local(8);
                Store(R(m), R(r), Width(t));
                varReg_[i] = m;
                varMem_[i] = 1;
            } else {
                varReg_[i] = r;
            }
        }
        Stmts(*F.decl->body);
        if (!Terminated()) {
            if (F.symbol == "main" && F.result->kind == Type::Kind::Void) Ret(I(0), 8, false);
            else if (F.result->IsAggregate() || F.result->kind == Type::Kind::Void) Ret(Operand::none(), 8, false);
            else Ret(I(0), 8, false);  // not reached: the checker refused a function that can end without `return`
        }
        return std::move(f_);
    }

private:
    const Program& P;
    const FuncInfo& F;
    StrPool& strs_;
    Function f_;
    int next_ = 0;
    int labels_ = 0;
    int hidden_ = -1;
    SrcPos pos_;
    std::vector<int> varReg_;
    std::vector<char> varMem_;

    // ---- emitting
    int NewReg() { return next_++; }
    std::string NewLabel() { return "@" + std::to_string(++labels_); }
    void StartBlock(const std::string& name) {
        Block b;
        b.name = name;
        f_.blocks.push_back(std::move(b));
    }
    Inst& Emit(Inst in) {
        in.pos = pos_;
        f_.blocks.back().code.push_back(std::move(in));
        return f_.blocks.back().code.back();
    }
    bool Terminated() const {
        const auto& code = f_.blocks.back().code;
        if (code.empty()) return false;
        Op op = code.back().op;
        return op == Op::Jmp || op == Op::Br || op == Op::Ret;
    }
    void Jump(const std::string& label) {
        if (Terminated()) return;
        Inst in;
        in.op = Op::Jmp;
        in.label = label;
        Emit(in);
    }
    void Branch(Operand c, const std::string& yes, const std::string& no) {
        Inst in;
        in.op = Op::Br;
        in.a = c;
        in.label = yes;
        in.label2 = no;
        Emit(in);
    }
    void Ret(Operand a, int width, bool uns) {
        Inst in;
        in.op = Op::Ret;
        in.a = a;
        in.extra = width;
        in.uns = uns;
        Emit(in);
    }
    void MovTo(int dst, Operand a, int width = 8, bool uns = false) {
        Inst in;
        in.op = Op::Mov;
        in.dst = dst;
        in.a = a;
        in.extra = width;
        in.uns = uns;
        Emit(in);
    }
    int Mov(Operand a, int width, bool uns) {
        int d = NewReg();
        MovTo(d, a, width, uns);
        return d;
    }
    int Bin(Op op, Operand a, Operand b, bool uns = false, bool arith = false) {
        Inst in;
        in.op = op;
        in.dst = NewReg();
        in.a = a;
        in.b = b;
        in.uns = uns;
        in.arith = arith;
        return Emit(in).dst;
    }
    int Load(Operand addr, int width, bool uns) {
        Inst in;
        in.op = Op::Load;
        in.dst = NewReg();
        in.a = addr;
        in.extra = width;
        in.uns = uns;
        return Emit(in).dst;
    }
    void Store(Operand addr, Operand value, int width) {
        Inst in;
        in.op = Op::Store;
        in.a = addr;
        in.b = value;
        in.extra = width;
        Emit(in);
    }
    int Local(int size) {
        Inst in;
        in.op = Op::Local;
        in.dst = NewReg();
        in.a = I(size < 8 ? 8 : size);
        return Emit(in).dst;
    }
    Operand Plus(Operand base, int off) { return off == 0 ? base : R(Bin(Op::Add, base, I(off))); }
    // Cut a result back to its type's width (two's complement wrapping).
    Operand Fit(int r, const Type* t) {
        if (t->kind == Type::Kind::Int && t->size < 8) return R(Mov(R(r), t->size, !t->isSigned));
        return R(r);
    }
    Operand LoadOrAddress(Operand addr, const Type* t) {
        if (t->IsAggregate()) return addr;
        return R(Load(addr, Width(t), Unsigned(t)));
    }
    void Copy(Operand dst, Operand src, int size) {
        for (int off = 0; off < size;) {
            int chunk = size - off >= 8 ? 8 : size - off >= 4 ? 4 : size - off >= 2 ? 2 : 1;
            int r = Load(Plus(src, off), chunk, true);
            Store(Plus(dst, off), R(r), chunk);
            off += chunk;
        }
    }
    void StoreValue(Operand addr, Operand v, const Type* t) {
        if (t->IsAggregate()) Copy(addr, v, t->size);
        else Store(addr, v, Width(t));
    }

    // ---- statements
    void Stmts(const Stmt& block) {
        for (const auto& s : block.body) Statement(*s);
    }

    void Statement(const Stmt& s) {
        pos_ = SrcPos{F.file, s.line, s.col};
        switch (s.kind) {
        case StmtKind::Block:
        case StmtKind::Unsafe: Stmts(s); return;
        case StmtKind::VarDecl: {
            std::size_t v = static_cast<std::size_t>(s.var);
            const Type* t = F.vars[v].type;
            if (t->IsAggregate()) {
                varMem_[v] = 1;
                ExprKind k = s.expr ? s.expr->kind : ExprKind::Name;
                if (k == ExprKind::StructLit || k == ExprKind::Call || k == ExprKind::Str) {
                    varReg_[v] = Value(*s.expr).reg;  // a fresh value: it becomes the variable
                } else {
                    varReg_[v] = Local(t->size);
                    if (s.expr) Copy(R(varReg_[v]), Value(*s.expr), t->size);
                }
            } else if (F.vars[v].addrTaken) {
                varMem_[v] = 1;
                varReg_[v] = Local(8);
                if (s.expr) Store(R(varReg_[v]), Value(*s.expr), Width(t));
            } else {
                varReg_[v] = NewReg();
                if (s.expr) MovTo(varReg_[v], Value(*s.expr));
            }
            return;
        }
        case StmtKind::Assign:
        case StmtKind::IncDec: {
            const Expr& target = *s.target;
            const Type* t = target.ty;
            std::string op = s.kind == StmtKind::IncDec ? s.op.substr(0, 1) : s.op == "=" ? "" : s.op.substr(0, 1);
            bool inReg = target.kind == ExprKind::Name && !varMem_[static_cast<std::size_t>(target.var)];
            if (inReg) {
                int reg = varReg_[static_cast<std::size_t>(target.var)];
                if (op.empty()) {
                    MovTo(reg, Value(*s.expr));
                } else {
                    Operand rhs = s.kind == StmtKind::IncDec ? I(1) : Value(*s.expr);
                    MovTo(reg, Arith(op, R(reg), rhs, t));
                }
                return;
            }
            Operand addr = Address(target);
            if (op.empty()) {
                StoreValue(addr, Value(*s.expr), t);
                return;
            }
            Operand old = R(Load(addr, Width(t), Unsigned(t)));
            Operand rhs = s.kind == StmtKind::IncDec ? I(1) : Value(*s.expr);
            Store(addr, Arith(op, old, rhs, t), Width(t));
            return;
        }
        case StmtKind::ExprStmt: Value(*s.expr); return;
        case StmtKind::If: {
            Operand c = Value(*s.expr);
            std::string yes = NewLabel(), no = NewLabel(), end = s.elseS ? NewLabel() : no;
            Branch(c, yes, no);
            StartBlock(yes);
            Statement(*s.thenS);
            Jump(end);
            if (s.elseS) {
                StartBlock(no);
                Statement(*s.elseS);
                Jump(end);
            }
            StartBlock(end);
            return;
        }
        case StmtKind::While: {
            std::string cond = NewLabel(), body = NewLabel(), end = NewLabel();
            Jump(cond);
            StartBlock(cond);
            pos_ = SrcPos{F.file, s.line, s.col};
            Branch(Value(*s.expr), body, end);
            StartBlock(body);
            Statement(*s.loop);
            Jump(cond);
            StartBlock(end);
            return;
        }
        case StmtKind::Return: {
            const Type* t = F.result;
            if (!s.expr) {
                Ret(F.symbol == "main" ? I(0) : Operand::none(), 8, false);
            } else if (t->IsAggregate()) {
                Copy(R(hidden_), Value(*s.expr), t->size);
                Ret(Operand::none(), 8, false);
            } else {
                Ret(Value(*s.expr), Width(t), Unsigned(t));
            }
            StartBlock(NewLabel());  // anything after the return is never run
            return;
        }
        }
    }

    // a op b for integers (cut to t's width), or a pointer moved by b elements.
    Operand Arith(const std::string& op, Operand a, Operand b, const Type* t) {
        if (t->kind == Type::Kind::Ptr) {
            int size = t->elem->size;
            Operand scaled = size == 1 ? b
                           : b.kind == Operand::Kind::Imm ? I(b.imm * size)
                                                           : R(Bin(Op::Mul, b, I(size)));
            return R(Bin(op == "+" ? Op::Add : Op::Sub, a, scaled));
        }
        bool uns = !t->isSigned;
        if (op == "+") return Fit(Bin(Op::Add, a, b), t);
        if (op == "-") return Fit(Bin(Op::Sub, a, b), t);
        if (op == "*") return Fit(Bin(Op::Mul, a, b), t);
        if (op == "/") return Fit(Bin(Op::Div, a, b, uns), t);
        if (op == "%") return R(Bin(Op::Mod, a, b, uns));
        if (op == "&") return R(Bin(Op::And, a, b));
        if (op == "|") return R(Bin(Op::Or, a, b));
        if (op == "^") return R(Bin(Op::Xor, a, b));
        if (op == "<<") return Fit(Bin(Op::Shl, a, b), t);
        return R(Bin(Op::Shr, a, b, false, !uns));  // >>: arithmetic for signed values, logical for unsigned
    }

    // ---- expressions
    Operand Value(const Expr& e) {
        pos_ = SrcPos{F.file, e.line, e.col};
        if (e.isConst) return I(Norm(e.value, e.ty));
        switch (e.kind) {
        case ExprKind::Str: {
            int tmp = Local(16);
            int bytes = NewReg();
            Inst in;
            in.op = Op::LeaSym;
            in.dst = bytes;
            in.func = strs_.Get(e.text, F.module);
            Emit(in);
            Store(R(tmp), R(bytes), 8);
            Store(Plus(R(tmp), 8), I(static_cast<std::int64_t>(e.text.size())), 8);
            return R(tmp);
        }
        case ExprKind::Name: {
            std::size_t v = static_cast<std::size_t>(e.var);
            const Type* t = F.vars[v].type;
            if (t->IsAggregate() || !varMem_[v]) return R(varReg_[v]);
            return R(Load(R(varReg_[v]), Width(t), Unsigned(t)));
        }
        case ExprKind::Unary: {
            const Expr& k = *e.kids[0];
            if (e.op == "-") return Fit(Bin(Op::Sub, I(0), Value(k)), e.ty);
            if (e.op == "!") return R(Bin(Op::Xor, Value(k), I(1)));
            if (e.op == "*") return LoadOrAddress(Value(k), e.ty);
            return Address(k);
        }
        case ExprKind::Binary: return Binary(e);
        case ExprKind::Call: return Call(e);
        case ExprKind::Field:
        case ExprKind::Index: return LoadOrAddress(Address(e), e.ty);
        case ExprKind::Cast: {
            Operand v = Value(*e.kids[0]);
            const Type* to = e.ty;
            if (to->kind == Type::Kind::Int && to->size < 8) return R(Mov(v, to->size, !to->isSigned));
            return v;  // 64-bit integers and pointers: the same bits
        }
        case ExprKind::StructLit: {
            const StructInfo& si = P.structs[static_cast<std::size_t>(e.ty->structId)];
            int tmp = Local(e.ty->size);
            for (std::size_t i = 0; i < e.kids.size(); ++i) {
                for (const FieldInfo& fi : si.fields) {
                    if (fi.name != e.fieldNames[i]) continue;
                    Operand v = Value(*e.kids[i]);
                    StoreValue(Plus(R(tmp), fi.offset), v, fi.type);
                }
            }
            return R(tmp);
        }
        default: return I(0);
        }
    }

    // Where an lvalue (or an aggregate value) is in memory.
    Operand Address(const Expr& e) {
        pos_ = SrcPos{F.file, e.line, e.col};
        switch (e.kind) {
        case ExprKind::Name: return R(varReg_[static_cast<std::size_t>(e.var)]);
        case ExprKind::Field: {
            const Expr& base = *e.kids[0];
            Operand b = base.kind == ExprKind::Name || base.kind == ExprKind::Field || base.kind == ExprKind::Index ||
                                (base.kind == ExprKind::Unary && base.op == "*")
                            ? Address(base)
                            : Value(base);
            return Plus(b, e.fieldOffset);
        }
        case ExprKind::Index: {
            Operand p = Value(*e.kids[0]);
            Operand i = Value(*e.kids[1]);
            int size = e.ty->size;
            Operand off = size == 1 ? i : i.kind == Operand::Kind::Imm ? I(i.imm * size) : R(Bin(Op::Mul, i, I(size)));
            return R(Bin(Op::Add, p, off));
        }
        case ExprKind::Unary:
            if (e.op == "*") return Value(*e.kids[0]);
            return Value(e);
        default: return Value(e);  // an aggregate value: its temporary
        }
    }

    Operand Binary(const Expr& e) {
        const Expr& l = *e.kids[0];
        const Expr& r = *e.kids[1];
        const std::string& op = e.op;
        if (op == "&&" || op == "||") {
            int res = NewReg();
            Operand a = Value(l);
            std::string right = NewLabel(), shortcut = NewLabel(), end = NewLabel();
            if (op == "&&") Branch(a, right, shortcut);
            else Branch(a, shortcut, right);
            StartBlock(right);
            MovTo(res, Value(r));
            Jump(end);
            StartBlock(shortcut);
            MovTo(res, I(op == "&&" ? 0 : 1));
            Jump(end);
            StartBlock(end);
            return R(res);
        }
        static const std::map<std::string, Op> cmp = {{"==", Op::Ceq}, {"!=", Op::Cne}, {"<", Op::Clt},
                                                     {"<=", Op::Cle}, {">", Op::Cgt},  {">=", Op::Cge}};
        auto c = cmp.find(op);
        if (c != cmp.end()) {
            Operand a = Value(l);
            Operand b = Value(r);
            return R(Bin(c->second, a, b, Unsigned(l.ty)));
        }
        Operand a = Value(l);
        Operand b = Value(r);
        return Arith(op, a, b, e.ty);
    }

    static bool RefersToStorage(const Expr& e) {
        return e.kind == ExprKind::Name || e.kind == ExprKind::Field || e.kind == ExprKind::Index ||
               (e.kind == ExprKind::Unary && e.op == "*");
    }

    Operand Call(const Expr& e) {
        if (e.builtin >= kSyscall0) {
            Inst in;
            in.op = Op::Call;
            in.func = "syscall";
            for (std::size_t i = 1; i < e.kids.size(); ++i) in.args.push_back(Value(*e.kids[i]));
            in.dst = NewReg();
            pos_ = SrcPos{F.file, e.line, e.col};
            return R(Emit(in).dst);
        }
        if (e.builtin == kStrLength || e.builtin == kStrData) {
            Operand s = Value(*e.kids[0]->kids[0]);
            return R(Load(Plus(s, e.builtin == kStrLength ? 8 : 0), 8, true));
        }
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        Inst in;
        in.op = Op::Call;
        in.func = g.symbol;
        int result = -1;
        if (g.result->IsAggregate()) {
            result = Local(g.result->size);
            in.args.push_back(R(result));
        }
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            const Expr& arg = *e.kids[i];
            const Type* pt = g.params[i - 1];
            Operand v = Value(arg);
            if (pt->IsAggregate() && RefersToStorage(arg)) {
                // By value: the callee gets its own copy (it is only read, but `unsafe` code could change the
                // original while the call runs).
                int copy = Local(pt->size);
                Copy(R(copy), v, pt->size);
                v = R(copy);
            }
            in.args.push_back(v);
        }
        bool scalar = !g.result->IsAggregate() && g.result->kind != Type::Kind::Void;
        if (scalar) in.dst = NewReg();
        pos_ = SrcPos{F.file, e.line, e.col};
        int dst = Emit(in).dst;
        if (g.result->IsAggregate()) return R(result);
        if (!scalar) return I(0);
        return R(dst);
    }
};

}  // namespace

Module LowerProgram(const Program& p, std::vector<MapEntry>& map) {
    Module m;
    for (const auto& file : p.files) m.files.push_back(file->path);
    StrPool strs;
    for (const FuncInfo& fi : p.funcs) {
        FnLower fl(p, fi, strs);
        m.funcs.push_back(fl.Run());
        map.push_back(MapEntry{"func", fi.symbol, fi.module});
    }
    for (const auto& s : strs.order) {
        Global g;
        g.name = s.symbol;
        g.rodata = true;
        g.localSym = true;
        g.bytes.assign(s.text.begin(), s.text.end());
        if (g.bytes.empty()) g.bytes.push_back(0);
        g.size = static_cast<int>(g.bytes.size());
        m.globals.push_back(std::move(g));
        map.push_back(MapEntry{"data", s.symbol, s.module});
    }
    return m;
}

}  // namespace native
}  // namespace okayscript
