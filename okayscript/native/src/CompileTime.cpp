// Running OkayScript functions while compiling (design note 57). An interpreter over the checked syntax tree: values
// are their bytes as laid out in memory (the same layout the lowering gives them), so the result goes into the
// program's data as it is. It runs the parts of the language a table needs: numbers, bools, chars, floats, arrays and
// structs, locals, `ref` parameters, if / while / do / for / foreach / switch, and calls of plain functions. Anything
// else (the heap, pointers, methods, module variables, the OS) is refused with a message that says so.
// Every integer operation is checked as in a debug build (overflow, division by zero, shifts past the width, array
// bounds): a mistake is a compile error at its place. Floats follow IEEE 754 in the width of their type, as the
// targets compute them. Our own code.
#include "CompileTime.hpp"

#include "Diag.hpp"

#include <cmath>
#include <cstring>
#include <string>

namespace okayscript {
namespace native {
namespace {

using Bytes = std::vector<unsigned char>;
using i128 = __int128;
using u128 = unsigned __int128;

constexpr long long kMaxSteps = 20000000;  // statements and loop rounds
constexpr int kMaxDepth = 1000;             // nested calls

struct Slot {
    Bytes own;
    unsigned char* alias = nullptr;  // a `ref` parameter: the caller's place
    unsigned char* At() { return alias ? alias : own.data(); }
};

enum class Flow { Next, Break, Continue, Return };

const Type* Eff(const Expr& e) { return e.convTo ? e.convTo : e.ty; }

bool IntLike(const Type* t) { return t->IsInt() || t->IsChar() || t->kind == Type::Kind::Bool; }

i128 ReadInt(const unsigned char* p, const Type* t) {
    u128 u = 0;
    for (int k = 0; k < t->size; ++k) u |= static_cast<u128>(p[k]) << (8 * k);
    if (t->isSigned && t->size < 16 && ((u >> (8 * t->size - 1)) & 1)) u |= ~static_cast<u128>(0) << (8 * t->size);
    return static_cast<i128>(u);
}
void WriteInt(unsigned char* p, int size, i128 v) {
    for (int k = 0; k < size; ++k) p[k] = static_cast<unsigned char>((static_cast<u128>(v) >> (8 * k)) & 0xff);
}
bool Fits(i128 v, const Type* t) {
    const int bits = 8 * t->size;
    if (t->isSigned) {
        const i128 lo = -(static_cast<i128>(1) << (bits - 1)), hi = (static_cast<i128>(1) << (bits - 1)) - 1;
        return v >= lo && v <= hi;
    }
    return v >= 0 && v <= static_cast<i128>((static_cast<u128>(1) << bits) - 1);
}
i128 Wrap(i128 v, const Type* t) {
    unsigned char b[16];
    WriteInt(b, t->size, v);
    return ReadInt(b, t);
}
double ReadFloat(const unsigned char* p, int size) {
    if (size == 4) {
        float f;
        std::memcpy(&f, p, 4);
        return f;
    }
    double d;
    std::memcpy(&d, p, 8);
    return d;
}
void WriteFloat(unsigned char* p, int size, double v) {
    if (size == 4) {
        float f = static_cast<float>(v);
        std::memcpy(p, &f, 4);
    } else {
        std::memcpy(p, &v, 8);
    }
}
std::string Dec(i128 v) {
    if (v == 0) return "0";
    bool neg = v < 0;
    u128 u = neg ? static_cast<u128>(-(v + 1)) + 1 : static_cast<u128>(v);
    std::string s;
    while (u) {
        s.insert(s.begin(), static_cast<char>('0' + static_cast<int>(u % 10)));
        u /= 10;
    }
    return neg ? "-" + s : s;
}

class Runner {
public:
    Runner(const Program& p, int file, const std::function<void(const Type*, std::vector<InitItem>&)>& defaults)
        : P(p), file_(file), defaults_(defaults) {}

    Bytes Run(const Expr& call) { return Eval(call); }

private:
    struct Frame {
        const FuncInfo* f = nullptr;
        std::vector<Slot> vars;
        Bytes result;
    };
    const Program& P;
    int file_;
    const std::function<void(const Type*, std::vector<InitItem>&)>& defaults_;
    std::vector<Frame*> frames_;
    long long steps_ = 0;

    [[noreturn]] void Stop(int line, int col, const std::string& why) const {
        CompileError e("OS2020", line, col, "while running this at compile time: " + why);
        e.file = file_;
        throw e;
    }
    [[noreturn]] void Stop(const Expr& e, const std::string& why) const { Stop(e.line, e.col, why); }
    void Step(int line, int col) {
        if (++steps_ > kMaxSteps) Stop(line, col, "it takes more than 20,000,000 steps");
    }
    Frame& Top() { return *frames_.back(); }

    // A new value of type t: zeros, then the field starting values of the structs in it.
    Bytes Fresh(const Type* t) {
        Bytes b(static_cast<std::size_t>(t->size > 0 ? t->size : 0), 0);
        std::vector<InitItem> items;
        defaults_(t, items);
        for (const InitItem& it : items) {
            if (it.isStr || !it.code.empty()) Stop(0, 0, "a field starting value that is not a number");
            WriteInt(b.data() + it.offset, it.size < 16 ? it.size : 16, it.value);
        }
        return b;
    }

    // ---- places: a local, an element of an array place, a field of a struct place; nullptr when e is not one
    unsigned char* Place(const Expr& e) {
        switch (e.kind) {
        case ExprKind::Name:
            if (e.var >= 0 && !e.isConst) return Top().vars[static_cast<std::size_t>(e.var)].At();
            return nullptr;
        case ExprKind::Index: {
            const Type* bt = e.kids[0]->ty;
            if (bt->kind != Type::Kind::Array || e.kids[0]->convTo) return nullptr;
            unsigned char* base = Place(*e.kids[0]);
            if (!base) return nullptr;
            return base + Element(e, bt) * bt->elem->size;
        }
        case ExprKind::Field: {
            const Type* bt = e.kids[0]->ty;
            if (bt->kind != Type::Kind::Struct || bt->isClass || e.isLength) return nullptr;
            unsigned char* base = Place(*e.kids[0]);
            if (!base) return nullptr;
            return base + e.fieldOffset;
        }
        default:
            return nullptr;
        }
    }
    // The index of `e` (kids[1]) into an array of type bt, checked against its length.
    long long Element(const Expr& e, const Type* bt) {
        const Expr& ix = *e.kids[1];
        Bytes iv = Eval(ix);
        const Type* it = Eff(ix);
        if (!IntLike(it)) Stop(ix, "an index is a whole number");
        i128 i = ReadInt(iv.data(), it);
        if (i < 0 || i >= bt->count) Stop(e, "index out of bounds (index " + Dec(i) + ", length " + Dec(bt->count) + ")");
        return static_cast<long long>(i);
    }

    // ---- values
    Bytes Eval(const Expr& e) {
        Bytes v = EvalOf(e);
        if (e.convTo && !e.isConst) {  // f32 used as f64
            Bytes w(static_cast<std::size_t>(e.convTo->size), 0);
            WriteFloat(w.data(), e.convTo->size, ReadFloat(v.data(), e.ty->size));
            return w;
        }
        return v;
    }
    Bytes EvalOf(const Expr& e) {
        if (e.boxTo || e.toSlice || e.retain) Stop(e, "interface values and slices are not run while compiling yet");
        if (e.isConst) {
            const Type* t = Eff(e);
            Bytes b(static_cast<std::size_t>(t->size), 0);
            WriteInt(b.data(), t->size, e.value);
            return b;
        }
        switch (e.kind) {
        case ExprKind::Name: {
            if (e.global >= 0) Stop(e, "it reads the module variable `" + e.text + "` (only constants are known then)");
            if (e.var < 0) Stop(e, "`" + e.text + "` is not a value known while compiling");
            const Type* t = Top().f->vars[static_cast<std::size_t>(e.var)].type;
            const unsigned char* p = Top().vars[static_cast<std::size_t>(e.var)].At();
            return Bytes(p, p + t->size);
        }
        case ExprKind::Index: {
            const Type* bt = e.kids[0]->ty;
            if (bt->kind != Type::Kind::Array) Stop(e, "only arrays are indexed while compiling (not slices or pointers)");
            if (unsigned char* p = Place(e)) return Bytes(p, p + bt->elem->size);
            Bytes base = Eval(*e.kids[0]);
            long long i = Element(e, bt);
            auto at = base.begin() + static_cast<std::ptrdiff_t>(i * bt->elem->size);
            return Bytes(at, at + bt->elem->size);
        }
        case ExprKind::Field: {
            const Type* bt = e.kids[0]->ty;
            if (e.isLength && bt->kind == Type::Kind::Array) {
                Bytes b(8, 0);
                WriteInt(b.data(), 8, bt->count);
                return b;
            }
            if (bt->kind != Type::Kind::Struct || bt->isClass) Stop(e, "only fields of structs are read while compiling");
            Bytes base = Eval(*e.kids[0]);
            auto at = base.begin() + e.fieldOffset;
            return Bytes(at, at + e.ty->size);
        }
        case ExprKind::Unary:
            return UnaryOp(e);
        case ExprKind::Binary:
            return BinaryOp(e);
        case ExprKind::Cast:
            return CastOp(e);
        case ExprKind::Call:
            return CallOp(e);
        case ExprKind::StructLit: {
            if (e.ty->kind != Type::Kind::Struct || e.ty->isClass) Stop(e, "only struct values are made while compiling");
            Bytes b = Fresh(e.ty);
            const StructInfo& si = P.structs[static_cast<std::size_t>(e.ty->structId)];
            for (std::size_t i = 0; i < e.kids.size(); ++i)
                for (const FieldInfo& f : si.fields)
                    if (f.name == e.fieldNames[i]) {
                        Bytes v = Eval(*e.kids[i]);
                        std::memcpy(b.data() + f.offset, v.data(), static_cast<std::size_t>(f.type->size));
                    }
            return b;
        }
        case ExprKind::ArrayLit: {
            Bytes b;
            for (const auto& k : e.kids) {
                Bytes v = Eval(*k);
                b.insert(b.end(), v.begin(), v.end());
            }
            return b;
        }
        default:
            Stop(e, "this kind of expression is not run while compiling yet");
        }
    }

    Bytes Bool(bool v) { return Bytes{static_cast<unsigned char>(v ? 1 : 0)}; }

    Bytes UnaryOp(const Expr& e) {
        const Expr& k = *e.kids[0];
        const Type* t = Eff(k);
        Bytes v = Eval(k);
        if (e.op == "!" && t->kind == Type::Kind::Bool) return Bool(v[0] == 0);
        if (e.op == "-" && t->IsFloat()) {
            WriteFloat(v.data(), t->size, -ReadFloat(v.data(), t->size));
            return v;
        }
        if (e.op == "-" && t->IsInt()) {
            i128 r = -ReadInt(v.data(), t);
            if (!Fits(r, t)) Stop(e, "integer overflow in " + t->name + " negation");
            WriteInt(v.data(), t->size, r);
            return v;
        }
        Stop(e, "the operator `" + e.op + "` is not run while compiling");
    }

    Bytes BinaryOp(const Expr& e) {
        const std::string& op = e.op;
        if (op == "&&" || op == "||") {
            bool a = Eval(*e.kids[0])[0] != 0;
            if (op == "&&" ? !a : a) return Bool(a);
            return Bool(Eval(*e.kids[1])[0] != 0);
        }
        const Type* t = Eff(*e.kids[0]);
        Bytes a = Eval(*e.kids[0]), b = Eval(*e.kids[1]);
        return Arith(op, a, b, t, e.line, e.col, Eff(*e.kids[1]));
    }
    // a op b on values of type t; comparisons give a bool. A shift's count has its own type `tb` (an `int` count of
    // an `unsigned long` value is 4 bytes, not 8), so it is read with that type.
    Bytes Arith(const std::string& op, const Bytes& a, const Bytes& b, const Type* t, int line, int col,
                const Type* tb = nullptr) {
        const bool cmp = op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
        if (t->IsFloat()) {
            double x = ReadFloat(a.data(), t->size), y = ReadFloat(b.data(), t->size);
            if (cmp)
                return Bool(op == "==" ? x == y : op == "!=" ? x != y : op == "<" ? x < y : op == "<=" ? x <= y
                                                    : op == ">" ? x > y : x >= y);
            Bytes r(static_cast<std::size_t>(t->size), 0);
            if (t->size == 4) {  // in f32 itself, as the targets compute it
                float fx = static_cast<float>(x), fy = static_cast<float>(y), fr;
                if (op == "+") fr = fx + fy;
                else if (op == "-") fr = fx - fy;
                else if (op == "*") fr = fx * fy;
                else if (op == "/") fr = fx / fy;
                else Stop(line, col, "the operator `" + op + "` on floats is not run while compiling");
                std::memcpy(r.data(), &fr, 4);
                return r;
            }
            double dr;
            if (op == "+") dr = x + y;
            else if (op == "-") dr = x - y;
            else if (op == "*") dr = x * y;
            else if (op == "/") dr = x / y;
            else Stop(line, col, "the operator `" + op + "` on floats is not run while compiling");
            std::memcpy(r.data(), &dr, 8);
            return r;
        }
        if (!IntLike(t)) {
            if (cmp && (op == "==" || op == "!=") && a.size() == b.size() && t->kind != Type::Kind::Struct)
                return Bool((a == b) == (op == "=="));
            Stop(line, col, "the operator `" + op + "` on " + t->name + " is not run while compiling");
        }
        const bool shift = op == "<<" || op == ">>";
        i128 x = ReadInt(a.data(), t), y = ReadInt(b.data(), shift && tb && IntLike(tb) ? tb : t);
        if (cmp)
            return Bool(op == "==" ? x == y : op == "!=" ? x != y : op == "<" ? x < y : op == "<=" ? x <= y
                                                : op == ">" ? x > y : x >= y);
        i128 r = 0;
        const std::string word = op == "+" ? "addition" : op == "-" ? "subtraction" : "multiplication";
        if (op == "+" || op == "-" || op == "*") {
            r = op == "+" ? x + y : op == "-" ? x - y : x * y;
            if (!Fits(r, t)) Stop(line, col, "integer overflow in " + t->name + " " + word);
        } else if (op == "/" || op == "%") {
            if (y == 0) Stop(line, col, "division by zero");
            r = op == "/" ? x / y : x % y;  // both truncate toward zero, as the targets' division does
            if (!Fits(r, t)) Stop(line, col, "integer overflow in " + t->name + " division");
        } else if (op == "&") {
            r = x & y;
        } else if (op == "|") {
            r = x | y;
        } else if (op == "^") {
            r = x ^ y;
        } else if (op == "<<" || op == ">>") {
            if (y < 0 || y >= 8 * t->size) Stop(line, col, "shift past the width of " + t->name + " (count " + Dec(y) + ")");
            const int n = static_cast<int>(y);
            if (op == "<<") r = Wrap(static_cast<i128>(static_cast<u128>(x) << n), t);
            else r = x >> n;  // ReadInt gave a signed value its sign: arithmetic for signed, logical for unsigned
        } else {
            Stop(line, col, "the operator `" + op + "` is not run while compiling");
        }
        Bytes out(static_cast<std::size_t>(t->size), 0);
        WriteInt(out.data(), t->size, r);
        return out;
    }

    Bytes CastOp(const Expr& e) {
        const Expr& k = *e.kids[0];
        const Type* from = Eff(k);
        const Type* to = e.ty;
        Bytes v = Eval(k);
        Bytes out(static_cast<std::size_t>(to->size), 0);
        if (IntLike(from) && IntLike(to)) {
            WriteInt(out.data(), to->size, ReadInt(v.data(), from));  // cut to the width, as `as` does
            return out;
        }
        if (IntLike(from) && to->IsFloat()) {
            i128 x = ReadInt(v.data(), from);
            if (to->size == 4) {
                float f = from->isSigned ? static_cast<float>(static_cast<long long>(x))
                                         : static_cast<float>(static_cast<unsigned long long>(x));
                std::memcpy(out.data(), &f, 4);
            } else {
                double d = from->isSigned ? static_cast<double>(static_cast<long long>(x))
                                          : static_cast<double>(static_cast<unsigned long long>(x));
                std::memcpy(out.data(), &d, 8);
            }
            return out;
        }
        if (from->IsFloat() && to->IsFloat()) {
            WriteFloat(out.data(), to->size, ReadFloat(v.data(), from->size));
            return out;
        }
        if (from->IsFloat() && to->IsInt()) {
            double d = ReadFloat(v.data(), from->size);
            double t = std::trunc(d);
            const int bits = 8 * to->size;
            const long double lo = to->isSigned ? -std::ldexp(1.0L, bits - 1) : 0.0L;
            const long double hi = to->isSigned ? std::ldexp(1.0L, bits - 1) : std::ldexp(1.0L, bits);
            if (std::isnan(d) || static_cast<long double>(t) < lo || static_cast<long double>(t) >= hi)
                Stop(e, "the value does not fit in " + to->name);
            WriteInt(out.data(), to->size, to->isSigned ? static_cast<i128>(static_cast<long long>(t))
                                                        : static_cast<i128>(static_cast<unsigned long long>(t)));
            return out;
        }
        Stop(e, "a conversion from " + from->name + " to " + to->name + " is not run while compiling");
    }

    Bytes CallOp(const Expr& e) {
        if (e.builtin != 0 || e.callee < 0) Stop(e, "only calls of the program's own functions are run while compiling");
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        if (g.methodOf >= 0 || e.thisMode >= 0) Stop(e, "methods are not run while compiling yet");
        if (!g.decl || !g.decl->body || g.isExtern || g.cAbi) Stop(e, "`" + g.name + "` has no body to run");
        if (g.isUnsafe) Stop(e, "`" + g.name + "` is unsafe");
        if (g.error) Stop(e, "`" + g.name + "` throws (errors are not run while compiling yet)");
        if (g.refResult) Stop(e, "`" + g.name + "` returns a `ref` place");
        if (static_cast<int>(frames_.size()) >= kMaxDepth) Stop(e, "calls nested more than 1,000 deep");
        Frame fr;
        fr.f = &g;
        fr.vars.resize(g.vars.size());
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            const std::size_t pi = i - 1;
            Slot& s = fr.vars[pi];
            if (g.modes[pi] == ParamMode::Ref) {
                s.alias = Place(*e.kids[i]);
                if (!s.alias) Stop(*e.kids[i], "a `ref` argument is a place");
            } else {
                s.own = Eval(*e.kids[i]);
            }
        }
        const int savedFile = file_;
        file_ = g.file;
        frames_.push_back(&fr);
        Exec(*g.decl->body);
        frames_.pop_back();
        file_ = savedFile;
        return fr.result;
    }

    // ---- statements
    Flow Exec(const Stmt& s) {
        Step(s.line, s.col);
        switch (s.kind) {
        case StmtKind::Block:
            for (const auto& k : s.body) {
                Flow f = Exec(*k);
                if (f != Flow::Next) return f;
            }
            return Flow::Next;
        case StmtKind::Const:
            return Flow::Next;  // a local constant: its uses were folded
        case StmtKind::VarDecl: {
            const Type* t = Top().f->vars[static_cast<std::size_t>(s.var)].type;
            Slot& slot = Top().vars[static_cast<std::size_t>(s.var)];
            slot.alias = nullptr;
            slot.own = s.expr ? Eval(*s.expr) : Fresh(t);
            return Flow::Next;
        }
        case StmtKind::Assign: {
            unsigned char* p = Place(*s.target);
            if (!p) Stop(*s.target, "only locals, their fields and their elements are changed while compiling");
            const Type* t = s.target->ty;
            Bytes v = Eval(*s.expr);
            if (s.op != "=") {
                Bytes cur(p, p + t->size);
                v = Arith(s.op.substr(0, s.op.size() - 1), cur, v, t, s.opLine, s.opCol);
            }
            std::memcpy(p, v.data(), static_cast<std::size_t>(t->size));
            return Flow::Next;
        }
        case StmtKind::IncDec: {
            unsigned char* p = Place(*s.target);
            if (!p) Stop(*s.target, "only locals, their fields and their elements are changed while compiling");
            const Type* t = s.target->ty;
            Bytes cur(p, p + t->size), one(static_cast<std::size_t>(t->size), 0);
            if (t->IsFloat()) WriteFloat(one.data(), t->size, 1.0);
            else one[0] = 1;
            Bytes v = Arith(s.op == "++" ? "+" : "-", cur, one, t, s.opLine, s.opCol);
            std::memcpy(p, v.data(), static_cast<std::size_t>(t->size));
            return Flow::Next;
        }
        case StmtKind::ExprStmt:
            Eval(*s.expr);
            return Flow::Next;
        case StmtKind::If:
            if (Eval(*s.expr)[0]) return Exec(*s.thenS);
            if (s.elseS) return Exec(*s.elseS);
            return Flow::Next;
        case StmtKind::While:
            while (Eval(*s.expr)[0]) {
                Step(s.line, s.col);
                Flow f = Exec(*s.loop);
                if (f == Flow::Break) break;
                if (f == Flow::Return) return f;
            }
            return Flow::Next;
        case StmtKind::DoWhile:
            do {
                Step(s.line, s.col);
                Flow f = Exec(*s.loop);
                if (f == Flow::Break) break;
                if (f == Flow::Return) return f;
            } while (Eval(*s.expr)[0]);
            return Flow::Next;
        case StmtKind::For: {
            if (s.init) Exec(*s.init);
            while (!s.expr || Eval(*s.expr)[0]) {
                Step(s.line, s.col);
                Flow f = Exec(*s.loop);
                if (f == Flow::Break) break;
                if (f == Flow::Return) return f;
                if (s.step) Exec(*s.step);
            }
            return Flow::Next;
        }
        case StmtKind::ForEach: {
            const Type* at = s.expr->ty;
            if (at->kind != Type::Kind::Array) Stop(*s.expr, "only arrays are walked with foreach while compiling");
            Bytes arr = Eval(*s.expr);
            const int es = at->elem->size;
            for (long long i = 0; i < at->count; ++i) {
                Step(s.line, s.col);
                Slot& item = Top().vars[static_cast<std::size_t>(s.var)];
                item.alias = nullptr;
                item.own.assign(arr.begin() + static_cast<std::ptrdiff_t>(i * es),
                                arr.begin() + static_cast<std::ptrdiff_t>((i + 1) * es));
                if (s.idxVar >= 0) {
                    Slot& ix = Top().vars[static_cast<std::size_t>(s.idxVar)];
                    ix.alias = nullptr;
                    ix.own.assign(8, 0);
                    WriteInt(ix.own.data(), 8, i);
                }
                Flow f = Exec(*s.loop);
                if (f == Flow::Break) break;
                if (f == Flow::Return) return f;
            }
            return Flow::Next;
        }
        case StmtKind::Switch: {
            Bytes v = Eval(*s.expr);
            const Type* t = Eff(*s.expr);
            if (!IntLike(t)) Stop(*s.expr, "only a switch on a whole number is run while compiling");
            const i128 x = ReadInt(v.data(), t);
            int chosen = -1;
            for (std::size_t c = 0; c < s.caseValues.size() && chosen < 0; ++c) {
                if (s.caseValues[c].empty()) continue;
                for (const auto& cv : s.caseValues[c])
                    if (ReadInt(Eval(*cv).data(), t) == x) chosen = static_cast<int>(c);
            }
            for (std::size_t c = 0; c < s.caseValues.size() && chosen < 0; ++c)
                if (s.caseValues[c].empty()) chosen = static_cast<int>(c);
            if (chosen < 0) return Flow::Next;
            Flow f = Exec(*s.body[static_cast<std::size_t>(chosen)]);
            return f == Flow::Break ? Flow::Next : f;
        }
        case StmtKind::Return:
            if (s.expr) Top().result = Eval(*s.expr);
            return Flow::Return;
        case StmtKind::Break:
            return Flow::Break;
        case StmtKind::Continue:
            return Flow::Continue;
        default:
            Stop(s.line, s.col, "this kind of statement is not run while compiling yet");
        }
    }
};

}  // namespace

std::vector<unsigned char> RunAtCompileTime(const Program& p, const Expr& call, int file,
                                            const std::function<void(const Type*, std::vector<InitItem>&)>& defaults) {
    Runner r(p, file, defaults);
    return r.Run(call);
}

}  // namespace native
}  // namespace okayscript
