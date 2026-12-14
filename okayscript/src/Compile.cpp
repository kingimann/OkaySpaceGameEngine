// The OkayScript compiler: a body's syntax tree to bytecode (Bytecode.hpp). Written for this project from general
// code-generation ideas: each node emits its operands' code then its own instruction, jumps are patched once their
// target is known, and the operand stack depth is tracked to size the frame. Constants are folded with the
// runtime's own number rules (32-bit floats, x / 0 and x % 0 give 0). A function's locals get frame slots, worked
// out from its declarations before its code is made.
#include "okayscript/Bytecode.hpp"
#include "okayscript/detail/TypedNumbers.hpp"   // TypedNumbersOn: the typed number model compiles literals with types
#include <cstdint>
#include <cmath>
#include <cstring>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace okayscript {

namespace {

struct LoopTargets {
    std::vector<std::size_t> breaks;      ///< jumps to patch to the loop's end
    std::vector<std::size_t> continues;   ///< jumps to patch to the loop's continue point
    bool isSwitch = false;                ///< a switch: break ends it, continue belongs to the loop around it
    std::string label;                    ///< `rows: for ..`: the loop's name (design note 137)
    int tryDepth = 0;                     ///< try bodies open where it starts (a jump out leaves the ones inside)
};

class Compiler {
public:
    Chunk c;
    /// The typed number model (Limits::nativeNumbers): literals keep their exact values and types (PushInt with a
    /// type, PushReal), nothing is folded in 32-bit floats, and declarations keep their exact number types. Off: the
    /// engine's code, unchanged.
    const bool typed = detail::TypedNumbersOn();

    void Body(const StmtList& list) {
        List(list);
        Emit(Op::End);
    }
    /// A function or lambda: parameters take the first slots, then each name the body declares.
    /// A local a lambda inside uses gets no slot: it lives in the frame's box (Chunk::boxNames), by name.
    void Function(const std::vector<std::string>& params, const StmtList& body, const FunctionDecl* decl = nullptr) {
        if (typed) {   // design note 134: a parameter can be read, not changed, as natively (OS2006)
            for (std::size_t i = 0; i < params.size(); ++i)   // a `ref` parameter may change (design note 139)
                if (params[i] != "this" && !(decl && decl->params.size() == params.size() && decl->IsRefParam(i)))
                    readOnly[params[i]] = decl && decl->params.size() == params.size() && decl->IsSliceParam(i) ? 3 : 0;
            if (decl && !decl->selfFields.empty()) self = decl;
        }
        std::unordered_set<std::string> captured;
        CollectCapturedNames(params, body, captured);
        for (const std::string& p : params) {
            if (captured.count(p)) { c.paramSlot.push_back(-1); continue; }
            c.paramSlot.push_back(SlotOf(p, true));
        }
        std::vector<std::string> names(params.begin(), params.end());
        std::unordered_set<std::string> statics;
        CollectBodyLocals(body, names, statics);
        for (const std::string& n : names) {
            if (statics.count(n)) continue;
            if (captured.count(n)) { c.boxNames.push_back(n); continue; }
            SlotOf(n, true);
        }
        Body(body);
    }
    void OneExpression(const Expr& e) {
        Kept(e);
        Emit(Op::Return);
        Drop();
        Emit(Op::End);
    }

private:
    // ---- Places that can only be read (design note 134; typed number model only) ----
    /// Names this body may read and not change: 0 a parameter, 1 a `foreach` name (while its loop is compiled).
    std::unordered_map<std::string, unsigned char> readOnly;
    /// A struct method written without `ref this`: its fields and `ref this` methods (null otherwise).
    const FunctionDecl* self = nullptr;
    /// The nodes of an assignment's target chain (Member and Index) after which a PlaceGuard step is emitted.
    std::unordered_set<const Expr*> guardSteps;
    bool IsLocal(const std::string& n) const {
        if (slots.count(n)) return true;
        for (const std::string& b : c.boxNames) if (b == n) return true;
        return false;
    }
    static bool Listed(const std::vector<std::string>& v, const std::string& n) {
        for (const std::string& x : v) if (x == n) return true;
        return false;
    }
    /// What the dotted name `n` (its first part) can only read: 0 a parameter, 1 a `foreach` name, 2 the `this` of a
    /// struct method without `ref this` (`this`, or a field written alone), -1 none.
    int ReadOnlyKind(const std::string& n) const {
        if (!typed) return -1;
        const std::string root = n.substr(0, n.find('.'));
        auto it = readOnly.find(root);
        if (it != readOnly.end()) return it->second;
        if (self && (root == "this" || (Listed(self->selfFields, root) && !IsLocal(root)))) return 2;
        return -1;
    }
    std::string ReadOnlyMessage(const std::string& n, int kind) const {
        const std::string root = n.substr(0, n.find('.'));
        if (kind == 2) return "error OS2006: this method borrows `this` to read: write `ref this` to change it";
        if (kind == 1)
            return "error OS2006: `" + root + "` is a `foreach` name: it can be read, not changed (change the item "
                   "through the list, `xs[i] = ..`)";
        return "error OS2006: `" + root + "` is a parameter: it can be read, not changed (`ref` lends it to be changed)";
    }
    /// An assignment to the name `n` (`n = v`, `n += v`, `n ??= v`, `n++`; dotted: `p.x = v`).
    void GuardName(const std::string& n) {
        const int kind = ReadOnlyKind(n);
        if (kind < 0) return;
        const auto dot = n.rfind('.');
        if (dot == std::string::npos) throw ScriptError(ReadOnlyMessage(n, kind), lineNow, colNow);
        // `p.x = v`: the object p (`p.a.x`: p.a) is checked while running: a struct is refused, a class object is not
        Instr& g = c.code[Emit(Op::PlaceGuard, 1 | 4, Str(n.substr(0, dot)))];
        g.b = kind;
        g.d = lineNow;
    }
    /// The root name of an assignment target's object chain (`ps[i].x`, `p.items[0]`), or null.
    static const VarExpr* ChainRoot(const Expr* e) {
        for (;;) {
            if (e->kind == ExprKind::Member) e = static_cast<const MemberExpr*>(e)->obj.get();
            else if (e->kind == ExprKind::Index) e = static_cast<const IndexExpr*>(e)->arr.get();
            else if (e->kind == ExprKind::Var) return static_cast<const VarExpr*>(e);
            else return nullptr;
        }
    }
    /// Compile the object of `obj.f = v`, `obj[i] = v` or `obj.M()` (method `method`, or "" for a write), checking
    /// while running that it is not a struct that a parameter, a `foreach` name or a read `this` holds.
    void GuardedObject(const Expr& obj, const std::string& method = "") {
        const VarExpr* root = ChainRoot(&obj);
        int kind = root ? ReadOnlyKind(root->n) : -1;
        if (kind == 3 && method.empty()) kind = -1;   // the items of a plain slice parameter may change (design note 212)
        if (kind < 0) { Expression(obj); return; }
        Instr& g = c.code[Emit(Op::PlaceGuard, 1, Str(root->n))];
        g.b = kind;
        g.d = lineNow;
        for (const Expr* e = &obj; e != root;
             e = e->kind == ExprKind::Member ? static_cast<const MemberExpr*>(e)->obj.get()
                                             : static_cast<const IndexExpr*>(e)->arr.get())
            guardSteps.insert(e);
        Expression(obj);
        guardSteps.clear();
        Instr& end = c.code[Emit(Op::PlaceGuard, method.empty() ? 4 : 8, Str(root->n))];
        end.b = kind;
        end.d = lineNow;
        if (!method.empty()) end.c = Str(method);
    }
    // `d["a"]["b"] = v`: the `[ ]` reads on the way to the place are the places' own (a dynamic adds a missing key as
    // null there and makes a null a map, as natively AtKey does; design note 236). Index op a = 1 marks them.
    std::unordered_set<const Expr*> placeIndexes;
    void PlaceIndexes(const Expr* e) {
        while (e && e->kind == ExprKind::Index) {
            placeIndexes.insert(e);
            e = static_cast<const IndexExpr*>(e)->arr.get();
        }
    }
    void GuardStep(const Expr& ex) {
        if (guardSteps.empty() || !guardSteps.count(&ex)) return;
        c.code[Emit(Op::PlaceGuard, 2)].d = lineNow;
    }
    int colNow = 0;   ///< the column of the statement being compiled (EmitLine)

    int depth = 0;
    int tryDepth = 0;
    std::vector<LoopTargets> loops;
    std::unordered_map<std::string, int> slots;
    /// The `finally` bodies around the code being compiled: a return, break or continue that leaves them runs each
    /// one first (innermost first), with the try handlers outside it.
    struct FinallyScope { int tryDepth; const StmtList* body; };
    std::vector<FinallyScope> finallies;

    /// Leave the finally bodies opened at try depth >= `downTo` (a jump or return out of them): drop the handlers
    /// above each one and run its code. Returns the try depth that is left.
    int LeaveFinallies(int downTo) {
        int cur = tryDepth;
        for (int i = (int)finallies.size() - 1; i >= 0 && finallies[(std::size_t)i].tryDepth >= downTo; --i) {
            const FinallyScope f = finallies[(std::size_t)i];
            if (cur > f.tryDepth) Emit(Op::TryPop, cur - f.tryDepth);
            cur = f.tryDepth;
            RunFinally(f, (std::size_t)i);
        }
        return cur;
    }
    /// The code of a finally body, compiled as if only the finallies outside it (below index `at`) were open.
    void RunFinally(const FinallyScope& f, std::size_t at) {
        std::vector<FinallyScope> saved(finallies.begin() + (std::ptrdiff_t)at, finallies.end());
        finallies.resize(at);
        const int savedDepth = tryDepth;
        tryDepth = f.tryDepth;
        List(*f.body);
        tryDepth = savedDepth;
        finallies.insert(finallies.end(), saved.begin(), saved.end());
    }
    /// Declare (or, for `[a, b] = ...`, assign) the name `n` from the value on top of the stack, popping it.
    void DeclareFromTop(const std::string& n, bool declare) {
        const int slot = SlotOf(n);
        if (declare) {
            if (slot >= 0) Emit(Op::DefineSlot, slot, Str(n));
            else Emit(Op::Define, 0, Str(n));
        } else {
            c.code[Emit(slot >= 0 ? Op::StoreSlotPop : Op::StorePop, slot, Str(n))].b = NewCache();
        }
        Drop();
    }

    /// The slot of a local name (made when `make`), or -1 for a name that is not a local of this body.
    int SlotOf(const std::string& n, bool make = false) {
        auto it = slots.find(n);
        if (it != slots.end()) return it->second;
        if (!make) return -1;
        const int i = (int)c.slotNames.size();
        c.slotNames.push_back(n);
        slots.emplace(n, i);
        return i;
    }

    /// `line` at the start of a statement: its line (a) and column (b).
    void EmitLine(const Stmt& st) { c.code[Emit(Op::Line, st.line)].b = st.column; lineNow = st.line; colNow = st.column; }
    int lineNow = 0;   ///< the line of the statement being compiled (EmitLine)
    std::size_t Emit(Op op, int a = 0, int k = -1, Tok tok = Tok::End) {
        Instr in;
        in.op = op; in.a = a; in.k = k; in.tok = tok;
        c.code.push_back(in);
        return c.code.size() - 1;
    }
    void Push(int n = 1) { depth += n; if (depth > c.maxStack) c.maxStack = depth; }
    void Drop(int n = 1) { depth -= n; }
    int lastLabel = -1;   ///< the latest position a jump goes to: no instruction there may be fused away
    int Here() { lastLabel = (int)c.code.size(); return lastLabel; }
    static bool IsCompare(Tok t) {
        return t == Tok::Lt || t == Tok::Gt || t == Tok::Le || t == Tok::Ge || t == Tok::Eq || t == Tok::Ne;
    }
    /// Pop the test value and jump when it is false. A comparison just before it becomes one compare-and-jump.
    std::size_t JumpIfFalse() {
        Drop();
        if (!c.code.empty() && lastLabel != (int)c.code.size() && IsCompare(c.code.back().tok)) {
            Instr& last = c.code.back();
            if (last.op == Op::Binary) { last.op = Op::CompareJump; return c.code.size() - 1; }
            if (last.op == Op::BinaryK) { last.op = Op::CompareJumpK; return c.code.size() - 1; }
        }
        return Emit(Op::JumpIfFalse);
    }
    int NewCall() { c.calls.emplace_back(); return (int)c.calls.size() - 1; }

    // ---- The chunk's pools: each text, number, list and lambda once ----
    std::unordered_map<std::string, int> strIndex;
    int Str(const std::string& t) {
        auto it = strIndex.find(t);
        if (it != strIndex.end()) return it->second;
        const int i = (int)c.strings.size();
        c.strings.push_back(t);
        strIndex.emplace(t, i);
        return i;
    }
    int Int(std::int64_t v) {
        for (std::size_t i = 0; i < c.ints.size(); ++i) if (c.ints[i] == v) return (int)i;
        c.ints.push_back(v);
        return (int)c.ints.size() - 1;
    }
    int KeyList(const std::vector<std::string>& names) {
        for (std::size_t i = 0; i < c.lists.size(); ++i) if (c.lists[i] == names) return (int)i;
        c.lists.push_back(names);
        return (int)c.lists.size() - 1;
    }
    /// A lambda this code makes: compiled now (its body as a function body, its defaults as expressions).
    int Lambda(const LambdaExpr& e) {
        auto proto = std::make_shared<LambdaProto>();
        proto->id = e.id;
        proto->params = e.params;
        proto->paramKinds = e.paramKinds;
        proto->paramItems = e.paramItems;
        proto->defaults.resize(e.defaults.size());
        for (std::size_t i = 0; i < e.defaults.size(); ++i)
            if (e.defaults[i]) proto->defaults[i] = CompileExpr(*e.defaults[i]);
        proto->body = CompileFunction(e.params, e.body);
        c.lambdas.push_back(std::move(proto));
        return (int)c.lambdas.size() - 1;
    }
    void PatchTo(std::size_t at, int target) { c.code[at].a = target; }
    int NewCache() { c.caches.emplace_back(); return (int)c.caches.size() - 1; }

    // ---- Constant folding: numbers only, with the runtime's rules (detail::Arith on two numbers) ----
    enum class K { None, Num, Bool };
    struct Const { K k = K::None; float n = 0; bool b = false; };
    static Const Fold(const Expr& ex) {
        Const r;
        switch (ex.kind) {
            case ExprKind::Number:
                if (static_cast<const NumberExpr&>(ex).isInt) return r;   // 123L: a whole number, pushed as one
                r.k = K::Num; r.n = (float)static_cast<const NumberExpr&>(ex).v; return r;
            case ExprKind::Bool: r.k = K::Bool; r.b = static_cast<const BoolExpr&>(ex).v; return r;
            case ExprKind::Unary: {
                auto& e = static_cast<const UnaryExpr&>(ex);
                const Const x = Fold(*e.e);
                if (x.k == K::Num && e.op == Tok::Minus) { r.k = K::Num; r.n = -x.n; }
                return r;
            }
            case ExprKind::Binary: {
                auto& e = static_cast<const BinaryExpr&>(ex);
                const Const a = Fold(*e.l), b = Fold(*e.r);
                if (a.k != K::Num || b.k != K::Num) return r;
                const float x = a.n, y = b.n;
                r.k = K::Num;
                switch (e.op) {
                    case Tok::Plus: r.n = x + y; return r;
                    case Tok::Minus: r.n = x - y; return r;
                    case Tok::Star: r.n = x * y; return r;
                    case Tok::Slash: r.n = y != 0 ? x / y : 0.0f; return r;
                    case Tok::Percent: r.n = y != 0 ? std::fmod(x, y) : 0.0f; return r;
                    default: break;
                }
                r.k = K::Bool;
                switch (e.op) {
                    case Tok::Lt: r.b = x < y; return r;
                    case Tok::Gt: r.b = x > y; return r;
                    case Tok::Le: r.b = x <= y; return r;
                    case Tok::Ge: r.b = x >= y; return r;
                    case Tok::Eq: r.b = x == y; return r;
                    case Tok::Ne: r.b = x != y; return r;
                    default: break;
                }
                r.k = K::None;
                return r;
            }
            default: return r;
        }
    }

    static bool SimpleIndex(const Expr& e) {
        if (e.kind == ExprKind::Number || e.kind == ExprKind::String) return true;
        if (e.kind != ExprKind::Var) return false;
        auto& v = static_cast<const VarExpr&>(e);
        return !v.dotted && !v.thisPrefix;
    }

    // ---- Expressions: leave exactly one value on the stack ----
    /// A declaration's kind as the code keeps it: exact (typed model), or the engine's (CoarseKind) as before.
    unsigned char KindFor(unsigned char kind) const { return typed ? kind : CoarseKindWithFlags(kind); }
    /// A literal of the typed number model: a whole number with no type yet (a char, or past 2^63 an unsigned long),
    /// or a float literal. `negate`: the literal under a unary minus (`-9223372036854775808` is a long).
    void TypedLiteral(const Expr& ex, bool negate) {
        if (ex.kind == ExprKind::String) {   // a character literal: a char (a code point)
            Emit(Op::PushInt, (int)IntKind::Char, Int((std::int64_t)static_cast<const StringExpr&>(ex).codePoint));
            Push();
            return;
        }
        auto& n = static_cast<const NumberExpr&>(ex);
        if (n.isInt) {   // 123L: a long
            Emit(Op::PushInt, (int)IntKind::I64, Int(negate ? (std::int64_t)(0 - (std::uint64_t)n.iv) : n.iv));
            Push();
            return;
        }
        if (n.isWhole) {
            const std::uint64_t w = n.whole;
            if (!n.wholeFits || (negate && w > (std::uint64_t)1 << 63))
                throw ScriptError(std::string(negate ? "-" : "") + "the number does not fit in " +
                                  (negate ? "long" : "unsigned long"), n.line);
            IntKind kind = IntKind::Lit;
            std::int64_t v = (std::int64_t)w;
            if (negate) v = (std::int64_t)(0 - w);
            else if (w > (std::uint64_t)INT64_MAX) kind = IntKind::U64;   // only an unsigned long holds it
            Emit(Op::PushInt, (int)kind, Int(v));
            Push();
            return;
        }
        double d = negate ? -n.v : n.v;
        std::int64_t bits = 0;
        std::memcpy(&bits, &d, sizeof bits);
        Emit(Op::PushReal, (int)RealKind::Lit, Int(bits));
        Push();
    }
    static bool IsCharLiteral(const Expr& e) {
        return e.kind == ExprKind::String && static_cast<const StringExpr&>(e).isChar;
    }

    /// A value that is kept: assigned, declared, passed, returned, or put in a list, a map or a field. With the typed
    /// number model, a value read from a place (a name, a field, an item, a method's result) may be a `struct` object
    /// that something else still holds, so it is copied there (Op::CopyValue, design note 129), as natively a struct
    /// is a value; a `class` object stays shared. A new object (`P(..)`, `P { .. }`) or a function's result (copied
    /// by its `return`) needs no copy. Off: the engine's code, unchanged.
    void Kept(const Expr& ex) {
        if (typed && ex.kind == ExprKind::Call && static_cast<const CallExpr&>(ex).name == "__lend" &&
            static_cast<const CallExpr&>(ex).args.size() == 1) {   // lent to a slice parameter, not copied (note 212)
            Expression(*static_cast<const CallExpr&>(ex).args[0]);
            return;
        }
        Expression(ex);
        if (!typed) return;
        switch (ex.kind) {
            case ExprKind::Var: case ExprKind::Member: case ExprKind::Index: case ExprKind::MethodCall:
            case ExprKind::Ternary: case ExprKind::Coalesce: case ExprKind::Cast: case ExprKind::Catch:
                Emit(Op::CopyValue);
                return;
            default: return;
        }
    }
    void Expression(const Expr& ex) {
        if (typed) {   // literals with their exact values; no folding in 32-bit floats
            if (ex.kind == ExprKind::Number || IsCharLiteral(ex)) { TypedLiteral(ex, false); return; }
            if (ex.kind == ExprKind::Unary && static_cast<const UnaryExpr&>(ex).op == Tok::Minus &&
                static_cast<const UnaryExpr&>(ex).e->kind == ExprKind::Number) {
                TypedLiteral(*static_cast<const UnaryExpr&>(ex).e, true);
                return;
            }
        }
        const Const k = typed ? (ex.kind == ExprKind::Bool ? Fold(ex) : Const{}) : Fold(ex);
        if (k.k == K::Num) { c.code[Emit(Op::PushNum)].f = k.n; Push(); return; }
        if (k.k == K::Bool) { Emit(Op::PushBool, k.b ? 1 : 0); Push(); return; }
        switch (ex.kind) {
            case ExprKind::String: Emit(Op::PushStr, 0, Str(static_cast<const StringExpr&>(ex).v)); Push(); return;
            case ExprKind::Var: {
                auto& e = static_cast<const VarExpr&>(ex);
                if (e.dotted || e.thisPrefix) { Emit(Op::LoadQualified, 0, Str(e.n)); Push(); return; }
                const int slot = SlotOf(e.n);
                Instr& load = c.code[Emit(slot >= 0 ? Op::LoadSlot : Op::Load, slot, Str(e.n))];
                load.b = NewCache();
                if (e.line == lineNow) load.d = e.column;   // where the name is, for the error when nothing declared it
                if (e.emitTarget) load.c = 1;               // emit's event: a function's name gets emit's error
                Push();
                return;
            }
            case ExprKind::Assign: {
                auto& e = static_cast<const AssignExpr&>(ex);
                GuardName(e.n);
                Kept(*e.value);
                if (!e.plain) { Emit(Op::AssignQualified, 0, Str(e.n)); return; }
                const int slot = SlotOf(e.n);
                c.code[Emit(slot >= 0 ? Op::StoreSlot : Op::Store, slot, Str(e.n))].b = NewCache();
                return;
            }
            case ExprKind::Unary: {
                auto& e = static_cast<const UnaryExpr&>(ex);
                Expression(*e.e);
                Emit(Op::Unary, 0, -1, e.op);
                return;
            }
            case ExprKind::Binary: {
                auto& e = static_cast<const BinaryExpr&>(ex);
                Expression(*e.l);
                const Const k = typed ? Const{} : Fold(*e.r);
                if (k.k == K::Num) {   // x op number: no push for the constant
                    c.code[Emit(Op::BinaryK, 0, -1, e.op)].f = k.n;
                    return;
                }
                Expression(*e.r);
                Emit(Op::Binary, 0, -1, e.op);
                Drop();
                return;
            }
            case ExprKind::Logical: {
                // a && b: false when a is false (b not worked out), else b as true/false. a || b likewise.
                auto& e = static_cast<const LogicalExpr&>(ex);
                Expression(*e.l);
                Emit(Op::ToBool);
                const std::size_t j = Emit(e.op == Tok::And ? Op::JumpIfFalseKeep : Op::JumpIfTrueKeep);
                Drop();
                Expression(*e.r);
                Emit(Op::ToBool);
                PatchTo(j, Here());
                return;
            }
            case ExprKind::Ternary: {
                auto& e = static_cast<const TernaryExpr&>(ex);
                Expression(*e.cond);
                const std::size_t jf = JumpIfFalse();
                Expression(*e.a);
                const std::size_t je = Emit(Op::Jump);
                Drop();
                PatchTo(jf, Here());
                Expression(*e.b);
                PatchTo(je, Here());
                return;
            }
            case ExprKind::Index: {
                // The index is worked out only when the value can be indexed (a list or a map), as before.
                auto& e = static_cast<const IndexExpr&>(ex);
                Expression(*e.arr);
                std::size_t skipNull = 0;
                if (e.safe) skipNull = Emit(Op::JumpIfNullishNull);
                std::size_t skip = 0;
                const bool simple = SimpleIndex(*e.index);
                if (!simple) { skip = Emit(Op::SkipUnlessIndexable); c.code[skip].b = 1; c.code[skip].c = 0; }
                Expression(*e.index);
                Emit(Op::Index, placeIndexes.count(&ex) ? 1 : 0);   // 1: the object of an assignment (design note 236)
                Drop();
                const int end = Here();
                if (!simple) PatchTo(skip, end);
                if (e.safe) PatchTo(skipNull, end);
                GuardStep(ex);
                return;
            }
            case ExprKind::IndexAssign: {
                auto& e = static_cast<const IndexAssignExpr&>(ex);
                PlaceIndexes(e.arr.get());
                GuardedObject(*e.arr);
                Kept(*e.value);
                const bool simple = SimpleIndex(*e.index);
                std::size_t skip = 0;
                if (!simple) { skip = Emit(Op::SkipUnlessIndexable); c.code[skip].b = 2; c.code[skip].c = 1; }
                Expression(*e.index);   // the index is worked out last
                Emit(Op::IndexStore);
                Drop(2);
                if (!simple) PatchTo(skip, Here());
                return;
            }
            case ExprKind::IndexCompoundAssign: {
                auto& e = static_cast<const IndexCompoundAssignExpr&>(ex);
                PlaceIndexes(e.arr.get());
                GuardedObject(*e.arr);
                Expression(*e.value);
                const std::size_t skip = Emit(Op::SkipUnlessIndexable);
                c.code[skip].b = 2;
                c.code[skip].c = 0;
                Expression(*e.index);
                Emit(Op::IndexCompound, 0, -1, e.op);
                Drop(2);
                PatchTo(skip, Here());
                return;
            }
            case ExprKind::MethodCall: {
                auto& e = static_cast<const MethodCallExpr&>(ex);
                GuardedObject(*e.obj, e.name);
                std::size_t skip = 0;
                if (e.safe) skip = Emit(Op::JumpIfNullishNull);   // `v?.M(x)` skips its arguments when v is null
                for (auto& a : e.args) Kept(*a);
                c.code[Emit(Op::MethodCall, (int)e.args.size(), Str(e.name))].d = e.line;
                Drop((int)e.args.size());
                if (e.safe) PatchTo(skip, Here());
                return;
            }
            case ExprKind::Call: {
                auto& e = static_cast<const CallExpr&>(ex);
                if (e.name == "__await" && e.args.size() == 1) {   // `await task` (design note 73)
                    Expression(*e.args[0]);
                    Emit(Op::Await, e.line);
                    return;
                }
                if (e.name == "__emit" && !e.args.empty()) {   // `emit Died(args)` (design note 73)
                    for (auto& a : e.args) Expression(*a);
                    const std::size_t at = Emit(Op::Emit, (int)e.args.size() - 1);
                    c.code[at].b = e.line;
                    Drop((int)e.args.size());
                    Push();
                    return;
                }
                if (typed && self && Listed(self->selfRefMethods, e.name) && !IsLocal(e.name))
                    throw ScriptError(ReadOnlyMessage("this", 2), lineNow, colNow);   // design note 134
                if (const auto dot = e.name.rfind('.'); dot != std::string::npos) {   // `p.Bump()`: a `ref this` method
                    const int kind = ReadOnlyKind(e.name);
                    if (kind >= 0) {
                        Instr& g = c.code[Emit(Op::PlaceGuard, 1 | 8, Str(e.name.substr(0, dot)))];
                        g.b = kind;
                        g.c = Str(e.name.substr(dot + 1));
                        g.d = lineNow;
                    }
                }
                bool named = false;
                for (auto& n : e.argNames) if (!n.empty()) named = true;
                for (auto& a : e.args) Kept(*a);
                const std::size_t at = Emit(named ? Op::CallNamed : Op::Call, (int)e.args.size(), Str(e.name));
                c.code[at].d = e.line;
                c.code[at].b = named ? KeyList(e.argNames) : NewCall();
                Drop((int)e.args.size());
                Push();
                return;
            }
            case ExprKind::InterpString: {
                auto& e = static_cast<const InterpStringExpr&>(ex);
                Emit(Op::PushStr, 0, Str(std::string()));
                Push();
                for (auto& g : e.segs) {
                    if (!g.isExpr) { Emit(Op::AppendLit, 0, Str(g.lit)); continue; }
                    Expression(*g.expr);
                    Emit(Op::AppendText);
                    Drop();
                }
                return;
            }
            case ExprKind::Coalesce: {
                auto& e = static_cast<const CoalesceExpr&>(ex);
                Expression(*e.l);
                const std::size_t j = Emit(Op::JumpUnlessNullishKeep);
                Drop();
                Expression(*e.r);
                PatchTo(j, Here());
                return;
            }
            case ExprKind::NullishAssign: {
                auto& e = static_cast<const NullishAssignExpr&>(ex);
                GuardName(e.n);
                Emit(Op::GetName, 0, Str(e.n));
                Push();
                const std::size_t j = Emit(Op::JumpUnlessNullishKeep);
                Drop();
                Kept(*e.value);
                Emit(Op::AssignName, 0, Str(e.n));
                PatchTo(j, Here());
                return;
            }
            case ExprKind::Member: {
                auto& e = static_cast<const MemberExpr&>(ex);
                Expression(*e.obj);
                std::size_t skip = 0;
                if (e.safe) skip = Emit(Op::JumpIfNullishNull);
                c.code[Emit(Op::Member, 0, Str(e.name))].d = e.line;
                if (e.safe) PatchTo(skip, Here());
                GuardStep(ex);
                return;
            }
            case ExprKind::MemberAssign: {
                auto& e = static_cast<const MemberAssignExpr&>(ex);
                GuardedObject(*e.obj);
                Kept(*e.value);
                c.code[Emit(Op::MemberSet, 0, Str(e.name))].d = e.line;
                Drop();
                return;
            }
            case ExprKind::Cast: {
                auto& e = static_cast<const CastExpr&>(ex);
                Expression(*e.e);
                Emit(Op::Cast, 0, Str(e.type));
                return;
            }
            case ExprKind::Array: {
                auto& e = static_cast<const ArrayExpr&>(ex);
                for (auto& el : e.elems) Kept(*el);
                Emit(Op::MakeList, (int)e.elems.size());
                Drop((int)e.elems.size());
                Push();
                return;
            }
            case ExprKind::Catch: {
                // `F(x) catch v` (design note 182): an error the call throws is dropped and v is the value instead;
                // a panic is never caught (the machine's handlers pass it on)
                auto& e = static_cast<const CatchExpr&>(ex);
                if (!e.fromEnum.empty()) {   // `try F(x)` passing E on as `Case(from E e)` (design note 234)
                    const std::size_t begin = Emit(Op::TryBegin);
                    c.code[begin].b = 2;   // the error: an enum case, or the VM's {message, line, value}
                    ++tryDepth;
                    Expression(*e.e);
                    --tryDepth;
                    Emit(Op::TryEnd);
                    const std::size_t je = Emit(Op::Jump);
                    PatchTo(begin, Here());   // the error is on the stack where the value would be
                    for (const std::string* t : {&e.fromErr, &e.fromEnum, &e.fromCase}) { Emit(Op::PushStr, 0, Str(*t)); Push(); }
                    c.code[Emit(Op::PushNum)].f = (float)e.fromValue;
                    Push();
                    const std::size_t at = Emit(Op::Call, 5, Str("__error_from"));
                    c.code[at].d = e.line;
                    c.code[at].b = NewCall();
                    Drop(5);
                    Push();
                    c.code[Emit(Op::Throw, e.line)].b = 1;   // the case (or the other error) thrown on
                    PatchTo(je, Here());
                    return;
                }
                const std::size_t begin = Emit(Op::TryBegin);
                c.code[begin].b = 0;
                ++tryDepth;
                Expression(*e.e);
                --tryDepth;
                Emit(Op::TryEnd);
                const std::size_t je = Emit(Op::Jump);
                Drop();
                PatchTo(begin, Here());
                Expression(*e.orElse);
                PatchTo(je, Here());
                return;
            }
            case ExprKind::Map: {
                auto& e = static_cast<const MapExpr&>(ex);
                for (auto& v : e.values) Kept(*v);
                Emit(Op::MakeMap, (int)e.values.size(), KeyList(e.keys));
                Drop((int)e.values.size());
                Push();
                return;
            }
            case ExprKind::Lambda: {   // a: 1 for `own (..) => ..` (design note 232)
                const auto& l = static_cast<const LambdaExpr&>(ex);
                Emit(Op::MakeLambda, l.owning ? 1 : 0, Lambda(l));
                Push();
                return;
            }
            case ExprKind::New: {
                auto& e = static_cast<const NewExpr&>(ex);
                for (auto& a : e.args) Kept(*a);
                const std::size_t at = Emit(Op::New, (int)e.args.size(), Str(e.type));
                for (auto& n : e.argNames)  // named arguments (design note 75): c is their name list
                    if (!n.empty()) { c.code[at].c = KeyList(e.argNames); break; }
                Drop((int)e.args.size());
                Push();
                return;
            }
            case ExprKind::EventOrCompound: {
                // `name += f`: f a lambda or a function name subscribes it; anything else is name = name op rhs.
                auto& e = static_cast<const EventOrCompoundExpr&>(ex);
                if (e.rhs->kind == ExprKind::Lambda) {
                    Expression(*e.rhs);
                    c.code[Emit(Op::Subscribe, 0, Str(e.name))].c = e.remove ? 1 : 0;
                    return;
                }
                GuardName(e.name);
                std::size_t taken = 0;
                const bool byName = e.rhs->kind == ExprKind::Var;
                if (byName) {
                    taken = Emit(Op::EventVar, 0, Str(e.name));
                    c.code[taken].b = Str(static_cast<const VarExpr&>(*e.rhs).n);
                    c.code[taken].c = e.remove ? 1 : 0;
                }
                Emit(Op::CompoundCur, 0, Str(e.name));
                Push();
                Expression(*e.rhs);
                Emit(Op::Binary, 0, -1, e.bin);
                Drop();
                Emit(Op::CompoundStore, 0, Str(e.name));
                if (byName) PatchTo(taken, Here());
                return;
            }
            case ExprKind::Number:   // only 123L gets here (other numbers are folded above)
                Emit(Op::PushInt, 0, Int(static_cast<const NumberExpr&>(ex).iv));
                Push();
                return;
            case ExprKind::Bool: break;   // folded above
        }
        // Number and Bool are always folded above.
        c.code[Emit(Op::PushNum)].f = 0.0f;
        Push();
    }

    /// An expression whose value is not used (a statement, a for loop's step).
    void StepExpression(const Expr& e) {
        if (e.kind == ExprKind::Binary && static_cast<const BinaryExpr&>(e).postfixUndo) {   // `x++;`: just the assignment
            StepExpression(*static_cast<const BinaryExpr&>(e).l);
            return;
        }
        if (e.kind == ExprKind::Assign && static_cast<const AssignExpr&>(e).plain) {
            auto& a = static_cast<const AssignExpr&>(e);
            GuardName(a.n);
            // `s.Append(x)` on a local (`s = s + __text_piece("Append", x)`, design note 221): the piece is worked
            // out, then added to the slot in place (design note 241). Nothing in the piece can change s first: a
            // slot is never a lambda's (a captured name is boxed), and an assignment to s in it keeps the long form.
            const int to = SlotOf(a.n);
            if (to >= 0 && a.value->kind == ExprKind::Binary) {
                auto& b = static_cast<const BinaryExpr&>(*a.value);
                if (b.op == Tok::Plus && b.l->kind == ExprKind::Var && static_cast<const VarExpr&>(*b.l).n == a.n &&
                    b.r->kind == ExprKind::Call && static_cast<const CallExpr&>(*b.r).name == "__text_piece" &&
                    !AssignsName(*b.r, a.n)) {
                    Expression(*b.r);
                    c.code[Emit(Op::AppendSlot, to, Str(a.n))].b = NewCache();
                    Drop();
                    return;
                }
            }
            Kept(*a.value);
            const int slot = SlotOf(a.n);
            c.code[Emit(slot >= 0 ? Op::StoreSlotPop : Op::StorePop, slot, Str(a.n))].b = NewCache();
            Drop();
            return;
        }
        Expression(e);
        Emit(Op::Pop);
        Drop();
    }

    // ---- Statements: leave the stack as they found it ----
    void List(const StmtList& list) { for (auto& s : list) Statement(*s); }

    void Statement(const Stmt& st) {
        if (const std::string* l = LabelOf(st)) { nextLabel = *l; labelLine = st.line; labelCol = st.column; }
        switch (st.kind) {
            case StmtKind::Expr:
                EmitLine(st);
                StepExpression(*static_cast<const ExprStmt&>(st).e);
                return;
            case StmtKind::VarDecl: {
                auto& s = static_cast<const VarDeclStmt&>(st);
                EmitLine(st);
                if (s.kind & KStatic) {   // set once, by the first run of the source; later runs skip the initializer
                    const std::size_t skip = Emit(Op::StaticSetJump, 0, Str(s.n));
                    StartValue(s);
                    c.code[Emit(Op::DefineStatic, 0, Str(s.n))].b = KindFor((unsigned char)(s.kind & ~KStatic));
                    Drop();
                    PatchTo(skip, Here());
                    return;
                }
                StartValue(s);
                const int slot = SlotOf(s.n);
                const unsigned char kind = (s.loopInit && !typed) ? (unsigned char)KAny : s.kind;
                if (kind != KAny) c.code[Emit(Op::DefineTyped, slot, Str(s.n))].b = KindFor(kind);
                else if (slot >= 0) Emit(Op::DefineSlot, slot, Str(s.n));
                else Emit(Op::Define, 0, Str(s.n));
                Drop();
                return;
            }
            case StmtKind::Throw: {
                auto& s = static_cast<const ThrowStmt&>(st);
                EmitLine(st);
                if (s.e) { Expression(*s.e); c.code[Emit(Op::Throw, st.line)].b = 1; Drop(); }
                else Emit(Op::Throw, st.line);
                return;
            }
            case StmtKind::Yield: {
                auto& s = static_cast<const YieldStmt&>(st);
                EmitLine(st);
                if (s.e) Expression(*s.e); else { Emit(Op::PushNull); Push(); }
                Emit(s.generator ? Op::GenYield : Op::Yield, st.line);
                if (s.generator) c.generator = true;
                Drop();
                return;
            }
            case StmtKind::Destructure: {
                // The value once; each name takes its item (list pattern) or key (map pattern).
                auto& s = static_cast<const DestructureStmt&>(st);
                EmitLine(st);
                Expression(*s.init);
                for (std::size_t i = 0; i < s.names.size(); ++i) {
                    if (s.names[i].empty()) continue;
                    Emit(Op::Unpack, (int)i, s.isMap ? Str(s.keys[i]) : -1);
                    Push();
                    DeclareFromTop(s.names[i], s.declare);
                }
                Emit(Op::Pop);
                Drop();
                return;
            }
            case StmtKind::Import: {
                auto& s = static_cast<const ImportStmt&>(st);
                EmitLine(st);
                c.code[Emit(Op::Import, st.line, Str(s.path))].b = s.library ? 1 : 0;
                Push();
                DeclareFromTop(s.alias, true);
                return;
            }
            case StmtKind::Try: {
                // An error in the body goes to the catch (its variable holds the message or the thrown value, or an
                // error object when typed), or is dropped without one (engine rule) unless there is a finally: then
                // the finally runs and the error goes on. The finally code runs on every way out (it is emitted at
                // each: the end, the error path, and before a return, break or continue that leaves the body).
                auto& s = static_cast<const TryStmt&>(st);
                EmitLine(st);
                const int outer = tryDepth;
                if (s.hasFinally) finallies.push_back({outer, &s.finallyB});
                const std::size_t begin = Emit(Op::TryBegin);
                const bool binds = s.hasCatch && !s.catchVar.empty();
                c.code[begin].b = binds ? (s.typedCatch ? 2 : 1) : (!s.hasCatch && s.hasFinally ? 3 : 0);
                ++tryDepth;
                List(s.body);
                --tryDepth;
                Emit(Op::TryEnd);
                std::vector<std::size_t> toEnd{Emit(Op::Jump)};
                PatchTo(begin, Here());
                if (s.hasCatch) {
                    if (binds) {
                        Push();   // what the handler pushes
                        DeclareFromTop(s.catchVar, true);
                    }
                    std::size_t inner = 0;
                    if (s.hasFinally) { inner = Emit(Op::TryBegin); c.code[inner].b = 3; ++tryDepth; }
                    List(s.catchB);
                    if (s.hasFinally) {
                        --tryDepth;
                        Emit(Op::TryEnd);
                        toEnd.push_back(Emit(Op::Jump));
                        PatchTo(inner, Here());   // an error in the catch: the finally, then the error goes on
                    }
                }
                if (s.hasFinally) {   // the error path: the finally, then the error goes on
                    finallies.pop_back();
                    List(s.finallyB);
                    Emit(Op::Rethrow);
                }
                const int end = Here();
                for (std::size_t j : toEnd) PatchTo(j, end);
                if (s.hasFinally) List(s.finallyB);   // the normal way out
                return;
            }
            case StmtKind::Switch: {
                // The subject once; each case's value in order until one matches (text compares as text, anything
                // else as numbers); else the default. A case with statements leaves the switch at its end, as natively
                // (design note 128; the engine's rules too since design note 136), and a case with none shares the
                // next one's (`case 1: case 2: ..`, as `case 1, 2:` natively).
                auto& s = static_cast<const SwitchStmt&>(st);
                EmitLine(st);
                Expression(*s.subject);
                std::vector<std::size_t> toBody(s.cases.size(), (std::size_t)-1);
                for (std::size_t i = 0; i < s.cases.size(); ++i) {
                    if (s.cases[i].isDefault) continue;
                    Expression(*s.cases[i].match);
                    toBody[i] = Emit(Op::SwitchCase);
                    Drop();
                }
                Emit(Op::Pop);
                Drop();
                const std::size_t toDefault = Emit(Op::Jump);
                int defaultAt = -1;
                loops.emplace_back();
                loops.back().isSwitch = true;
                loops.back().tryDepth = tryDepth;
                for (std::size_t i = 0; i < s.cases.size(); ++i) {
                    const int at = Here();
                    if (s.cases[i].isDefault && defaultAt < 0) defaultAt = at;
                    if (toBody[i] != (std::size_t)-1) PatchTo(toBody[i], at);
                    List(s.cases[i].body);
                    if (!s.cases[i].body.empty() && i + 1 < s.cases.size())
                        loops.back().breaks.push_back(Emit(Op::Jump));   // no fall-through
                }
                const int end = Here();
                PatchTo(toDefault, defaultAt >= 0 ? defaultAt : end);
                LoopTargets t = std::move(loops.back());
                loops.pop_back();
                for (std::size_t j : t.breaks) PatchTo(j, end);
                return;
            }
            case StmtKind::Return: {
                auto& s = static_cast<const ReturnStmt&>(st);
                EmitLine(st);
                if (s.e) { Kept(*s.e); LeaveFinallies(0); Emit(Op::Return); Drop(); }
                else { LeaveFinallies(0); Emit(Op::ReturnNone); }
                return;
            }
            case StmtKind::Break:
            case StmtKind::Continue: {
                // break: the nearest loop or switch; continue: the nearest loop (a switch passes it on).
                EmitLine(st);
                const bool brk = st.kind == StmtKind::Break;
                const std::string& label = brk ? static_cast<const BreakStmt&>(st).label
                                               : static_cast<const ContinueStmt&>(st).label;
                LoopTargets* target = nullptr;
                for (auto it = loops.rbegin(); it != loops.rend(); ++it)
                    if (label.empty() ? (brk || !it->isSwitch) : (!it->isSwitch && it->label == label)) { target = &*it; break; }
                if (!label.empty() && !target)   // design note 137, as natively
                    throw ScriptError("error OS2260: no loop around this `" + std::string(brk ? "break" : "continue") +
                                      "` is named `" + label + "` (a loop is named with `" + label + ": for ..` before it)",
                                      st.line, st.column);
                if (!target) { Emit(Op::EndFlow, (int)(brk ? Flow::Break : Flow::Continue)); return; }
                const int left = LeaveFinallies(target->tryDepth);
                if (left > target->tryDepth) Emit(Op::TryPop, left - target->tryDepth);
                const std::size_t j = Emit(Op::Jump);
                (brk ? target->breaks : target->continues).push_back(j);
                return;
            }
            case StmtKind::Block: EmitLine(st); List(static_cast<const BlockStmt&>(st).body); return;
            case StmtKind::Multi: EmitLine(st); List(static_cast<const MultiStmt&>(st).list); return;
            case StmtKind::If: {
                auto& s = static_cast<const IfStmt&>(st);
                EmitLine(st);
                Expression(*s.cond);
                const std::size_t jf = JumpIfFalse();
                List(s.thenB);
                if (s.elseB.empty()) { PatchTo(jf, Here()); return; }
                const std::size_t je = Emit(Op::Jump);
                PatchTo(jf, Here());
                List(s.elseB);
                PatchTo(je, Here());
                return;
            }
            case StmtKind::While: {
                auto& s = static_cast<const WhileStmt&>(st);
                EmitLine(st);
                const int counter = c.loops++;
                Emit(Op::LoopInit, counter);
                const int top = Here();
                Expression(*s.cond);
                const std::size_t jf = JumpIfFalse();
                OpenLoop();
                List(s.body);
                const int count = Here();
                Emit(Op::LoopCount, counter, Str("while loop"));
                Emit(Op::Jump, top);
                EndLoop(Here(), count);
                PatchTo(jf, Here());
                return;
            }
            case StmtKind::DoWhile: {
                auto& s = static_cast<const DoWhileStmt&>(st);
                EmitLine(st);
                const int counter = c.loops++;
                Emit(Op::LoopInit, counter);
                const int top = Here();
                OpenLoop();
                List(s.body);
                const int count = Here();
                Emit(Op::LoopCount, counter, Str("do-while loop"));
                Expression(*s.cond);
                Emit(Op::JumpIfTrue, top);
                Drop();
                EndLoop(Here(), count);
                return;
            }
            case StmtKind::ForEach: {
                // The collection once, the variable declared here, a list's length taken at the start
                // (items added while looping are not visited), a map's keys copied first. No iteration limit.
                auto& s = static_cast<const ForEachStmt&>(st);
                EmitLine(st);
                if (s.rangeEnd) { RangeLoop(s); return; }
                Expression(*s.iterable);
                const int it = c.iterators++;
                const int slot = SlotOf(s.var);
                c.code[Emit(Op::ForEachStart, it, Str(s.var))].c = slot;
                Drop();
                const int top = Here();
                const std::size_t next = Emit(Op::ForEachNext, it, Str(s.var));
                c.code[next].c = slot;
                c.code[next].d = s.pairs ? 1 : 0;
                OpenLoop();
                // design note 134: the loop's name can be read, not changed, while the loop runs (as natively)
                const auto had = readOnly.find(s.var);
                const int before = had == readOnly.end() ? -1 : had->second;
                if (typed) readOnly[s.var] = 1;
                List(s.body);
                if (typed) { if (before < 0) readOnly.erase(s.var); else readOnly[s.var] = (unsigned char)before; }
                Emit(Op::Jump, top);
                EndLoop(Here(), top);
                c.code[next].b = Here();
                return;
            }
            case StmtKind::For: {
                auto& s = static_cast<const ForStmt&>(st);
                EmitLine(st);
                if (s.init) Statement(*s.init);
                const int counter = c.loops++;
                Emit(Op::LoopInit, counter);
                const int top = Here();
                std::size_t jf = 0;
                if (s.cond) { Expression(*s.cond); jf = JumpIfFalse(); }
                OpenLoop();
                List(s.body);
                const int step = Here();
                if (s.step) StepExpression(*s.step);
                Emit(Op::LoopCount, counter, Str("for loop"));
                Emit(Op::Jump, top);
                EndLoop(Here(), step);
                if (s.cond) PatchTo(jf, Here());
                return;
            }
        }
    }

    /// `for i in lo..hi body` and `repeat hi body` (lo 0), as the native compiler makes them (design note 125):
    ///   $end = hi; $next = lo   (hi first, once; RangeStart checks both and gives them one type)
    ///   while ($next < $end) { const i = $next; body; $next = $next + 1 }   (continue goes to the step)
    /// i is declared const for each turn, so the body can read it and not change it (natively a compile error).
    void RangeLoop(const ForEachStmt& s) {
        Expression(*s.rangeEnd);
        Expression(*s.iterable);
        Emit(Op::RangeStart, s.repeatCount ? 1 : 0);
        DeclareFromTop(s.counterVar, true);
        DeclareFromTop(s.endVar, true);
        const VarExpr next(s.counterVar), end(s.endVar);
        const int counter = c.loops++;
        Emit(Op::LoopInit, counter);
        const int top = Here();
        Expression(next);
        Expression(end);
        Emit(Op::Binary, 0, -1, Tok::Lt);
        Drop();
        const std::size_t jf = JumpIfFalse();
        if (!s.var.empty()) {
            Expression(next);
            c.code[Emit(Op::DefineTyped, SlotOf(s.var), Str(s.var))].b = KindFor(KConst);
            Drop();
        }
        OpenLoop();
        List(s.body);
        const int step = Here();
        Expression(next);
        const NumberExpr one(1.0);
        if (typed) TypedLiteral(one, false);
        else { c.code[Emit(Op::PushNum)].f = 1.0f; Push(); }
        Emit(Op::Binary, 0, -1, Tok::Plus);
        Drop();
        const int slot = SlotOf(s.counterVar);
        c.code[Emit(slot >= 0 ? Op::StoreSlotPop : Op::StorePop, slot, Str(s.counterVar))].b = NewCache();
        Drop();
        Emit(Op::LoopCount, counter, Str(s.repeatCount ? "repeat loop" : "range loop"));
        Emit(Op::Jump, top);
        EndLoop(Here(), step);
        PatchTo(jf, Here());
    }

    /// The value a declaration starts with: its initializer, or its kind's starting value.
    void StartValue(const VarDeclStmt& s) {
        if (s.init) Kept(*s.init);
        else { Emit(Op::PushDefault, KindFor((s.loopInit && !typed) ? (unsigned char)KAny : s.kind)); Push(); }
    }
    void OpenLoop() {
        std::string label = std::move(nextLabel);
        nextLabel.clear();
        if (!label.empty())
            for (const LoopTargets& t : loops)
                if (t.label == label)
                    throw ScriptError("error OS2260: a loop around this one is already named `" + label +
                                      "`: give this loop another name", labelLine, labelCol);
        loops.emplace_back();
        loops.back().tryDepth = tryDepth;
        loops.back().label = std::move(label);
    }
    std::string nextLabel;          ///< the name of the loop being compiled, for OpenLoop (design note 137)
    int labelLine = 0, labelCol = 0;
    static const std::string* LabelOf(const Stmt& st) {
        switch (st.kind) {
            case StmtKind::While: return &static_cast<const WhileStmt&>(st).label;
            case StmtKind::DoWhile: return &static_cast<const DoWhileStmt&>(st).label;
            case StmtKind::For: return &static_cast<const ForStmt&>(st).label;
            case StmtKind::ForEach: return &static_cast<const ForEachStmt&>(st).label;
            default: return nullptr;
        }
    }
    void EndLoop(int end, int cont) {
        LoopTargets t = std::move(loops.back());
        loops.pop_back();
        for (std::size_t j : t.breaks) PatchTo(j, end);
        for (std::size_t j : t.continues) PatchTo(j, cont);
    }
};

} // namespace

const char* OpName(Op op) {
    switch (op) {
        case Op::Line: return "line"; case Op::PushNum: return "push_num"; case Op::PushInt: return "push_int"; case Op::PushBool: return "push_bool";
        case Op::PushReal: return "push_real";
        case Op::PushStr: return "push_str"; case Op::PushNull: return "push_null"; case Op::PushDefault: return "push_default";
        case Op::Pop: return "pop"; case Op::Load: return "load"; case Op::Store: return "store";
        case Op::StorePop: return "store_pop"; case Op::LoadSlot: return "load_slot"; case Op::StoreSlot: return "store_slot";
        case Op::StoreSlotPop: return "store_slot_pop"; case Op::Define: return "define";
        case Op::DefineSlot: return "define_slot"; case Op::DefineTyped: return "define_typed";
        case Op::StaticSetJump: return "static_set_jump"; case Op::DefineStatic: return "define_static";
        case Op::LoadQualified: return "load_qualified"; case Op::AssignQualified: return "assign_qualified";
        case Op::GetName: return "get_name"; case Op::AssignName: return "assign_name";
        case Op::Binary: return "binary"; case Op::Unary: return "unary";
        case Op::ForEachStart: return "foreach_start"; case Op::ForEachNext: return "foreach_next";
        case Op::Index: return "index"; case Op::IndexStore: return "index_store";
        case Op::IndexCompound: return "index_compound"; case Op::Member: return "member";
        case Op::MemberSet: return "member_set"; case Op::Cast: return "cast";
        case Op::MethodCall: return "method_call"; case Op::CallNamed: return "call_named";
        case Op::MakeList: return "make_list"; case Op::MakeMap: return "make_map"; case Op::MakeLambda: return "make_lambda"; case Op::New: return "new";
        case Op::AppendLit: return "append_lit"; case Op::AppendText: return "append_text";
        case Op::EventVar: return "event_var"; case Op::Subscribe: return "subscribe";
        case Op::CompoundCur: return "compound_cur"; case Op::CompoundStore: return "compound_store";
        case Op::SwitchCase: return "switch_case"; case Op::Throw: return "throw"; case Op::TryBegin: return "try_begin";
        case Op::TryEnd: return "try_end"; case Op::TryPop: return "try_pop"; case Op::Yield: return "yield";
        case Op::Rethrow: return "rethrow"; case Op::GenYield: return "gen_yield"; case Op::Unpack: return "unpack";
        case Op::Import: return "import";
        case Op::JumpIfNullishNull: return "jump_if_nullish_null";
        case Op::JumpUnlessNullishKeep: return "jump_unless_nullish_keep";
        case Op::SkipUnlessIndexable: return "skip_unless_indexable";
        case Op::BinaryK: return "binary_k"; case Op::CompareJump: return "compare_jump";
        case Op::CompareJumpK: return "compare_jump_k";
        case Op::ToBool: return "to_bool"; case Op::Jump: return "jump"; case Op::JumpIfFalse: return "jump_if_false";
        case Op::JumpIfTrue: return "jump_if_true"; case Op::JumpIfFalseKeep: return "jump_if_false_keep";
        case Op::JumpIfTrueKeep: return "jump_if_true_keep"; case Op::Call: return "call";
        case Op::Return: return "return"; case Op::ReturnNone: return "return_none";
        case Op::EndFlow: return "end_flow"; case Op::LoopInit: return "loop_init"; case Op::LoopCount: return "loop_count";
        case Op::End: return "end";
        case Op::Await: return "await"; case Op::Emit: return "emit";
        case Op::RangeStart: return "range_start";
        case Op::CopyValue: return "copy_value"; case Op::PlaceGuard: return "place_guard";
        case Op::AppendSlot: return "append_slot";
        case Op::Count: break;
    }
    return "?";
}

ChunkPtr CompileBody(const StmtList& body) {
    Compiler comp;
    comp.Body(body);
    return std::make_shared<const Chunk>(std::move(comp.c));
}
ChunkPtr CompileFunction(const std::vector<std::string>& params, const StmtList& body, bool isAsync,
                         const FunctionDecl* decl) {
    Compiler comp;
    comp.c.async = isAsync;
    comp.Function(params, body, decl);
    return std::make_shared<const Chunk>(std::move(comp.c));
}
ChunkPtr CompileExpr(const Expr& e) {
    Compiler comp;
    comp.OneExpression(e);
    return std::make_shared<const Chunk>(std::move(comp.c));
}

namespace {
void CompileDecl(const FunctionDecl& fn) {
    if (!fn.code) fn.code = CompileFunction(fn.params, fn.body, fn.isAsync, &fn);
    if (fn.defaultCode.size() < fn.defaults.size()) fn.defaultCode.resize(fn.defaults.size());
    for (std::size_t i = 0; i < fn.defaults.size(); ++i)
        if (fn.defaults[i] && !fn.defaultCode[i]) fn.defaultCode[i] = CompileExpr(*fn.defaults[i]);
}
void CompileFields(const std::vector<FieldDef>& fields) {
    for (const FieldDef& f : fields) if (f.init && !f.initCode) f.initCode = CompileExpr(*f.init);
}
} // namespace

void CompileProgram(const Program& prog) {
    if (!prog.topCode) prog.topCode = CompileBody(prog.top);
    for (const auto& kv : prog.functions) CompileDecl(kv.second);
    for (const auto& kv : prog.classes) {
        const UserClass& k = kv.second;
        CompileFields(k.fields);
        CompileFields(k.staticFields);
        for (const auto& m : k.methods) CompileDecl(m.second.decl);
        for (const auto& m : k.ctors) CompileDecl(m.second.decl);
        for (const auto& m : k.staticMethods) CompileDecl(m.second.decl);
    }
}

std::string Disassemble(const Chunk& c) {
    std::ostringstream o;
    auto str = [&c](int k) -> const std::string& {
        static const std::string bad = "<bad string>";
        return k >= 0 && k < (int)c.strings.size() ? c.strings[(std::size_t)k] : bad;
    };
    for (std::size_t i = 0; i < c.code.size(); ++i) {
        const Instr& in = c.code[i];
        o << i << ' ' << OpName(in.op);
        switch (in.op) {
            case Op::PushNum: o << ' ' << in.f; break;
            case Op::PushInt:
                if (in.k >= 0 && in.k < (int)c.ints.size()) o << ' ' << c.ints[(std::size_t)in.k];
                if (in.a != 0) o << " type " << in.a;
                break;
            case Op::PushReal:
                if (in.k >= 0 && in.k < (int)c.ints.size()) {
                    double d = 0.0;
                    std::memcpy(&d, &c.ints[(std::size_t)in.k], sizeof d);
                    o << ' ' << d << " type " << in.a;
                }
                break;
            case Op::PushBool: o << ' ' << (in.a ? "true" : "false"); break;
            case Op::PushStr: case Op::Load: case Op::Store: case Op::StorePop: case Op::Define: case Op::GetName:
            case Op::AssignName: case Op::AppendLit: case Op::LoadQualified: case Op::AssignQualified: case Op::Member:
            case Op::MemberSet: case Op::Cast: case Op::DefineStatic: case Op::Subscribe: case Op::CompoundCur:
            case Op::CompoundStore:
                o << ' ' << str(in.k); break;
            case Op::LoadSlot: case Op::StoreSlot: case Op::StoreSlotPop: case Op::DefineSlot: case Op::DefineTyped:
            case Op::AppendSlot:
                o << ' ' << in.a << ' ' << str(in.k); break;
            case Op::StaticSetJump: o << ' ' << str(in.k) << ' ' << in.a; break;
            case Op::New: o << ' ' << str(in.k) << '/' << in.a; break;
            case Op::EventVar: o << ' ' << str(in.k) << ' ' << in.a; break;
            case Op::Binary: case Op::Unary: case Op::IndexCompound: o << ' ' << TokName(in.tok); break;
            case Op::BinaryK: o << ' ' << TokName(in.tok) << ' ' << in.f; break;
            case Op::CompareJump: o << ' ' << TokName(in.tok) << ' ' << in.a; break;
            case Op::CompareJumpK: o << ' ' << TokName(in.tok) << ' ' << in.f << ' ' << in.a; break;
            case Op::Call: case Op::CallNamed: case Op::MethodCall: o << ' ' << str(in.k) << '/' << in.a; break;
            case Op::Line: case Op::Jump: case Op::JumpIfFalse: case Op::JumpIfTrue: case Op::JumpIfFalseKeep:
            case Op::JumpIfTrueKeep: case Op::EndFlow: case Op::LoopInit: case Op::PushDefault:
            case Op::JumpIfNullishNull: case Op::JumpUnlessNullishKeep: case Op::SwitchCase: case Op::TryPop:
            case Op::MakeList: case Op::MakeMap: case Op::Throw: case Op::Yield: case Op::GenYield:
            case Op::Await: case Op::Emit: case Op::RangeStart:
                o << ' ' << in.a; break;
            case Op::LoopCount: o << ' ' << in.a << ' ' << str(in.k); break;
            case Op::MakeLambda: o << ' ' << in.k; break;
            case Op::Unpack:
                o << ' ' << in.a;
                if (in.k >= 0) o << ' ' << str(in.k);
                break;
            case Op::Import: o << ' ' << str(in.k); break;
            case Op::TryBegin: case Op::SkipUnlessIndexable: o << ' ' << in.a << ' ' << in.b; break;
            case Op::ForEachStart: case Op::ForEachNext: o << ' ' << in.a << ' ' << in.b << ' ' << in.c; break;
            default: break;
        }
        o << '\n';
    }
    return o.str();
}

} // namespace okayscript
