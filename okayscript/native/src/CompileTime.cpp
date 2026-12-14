// Running OkayScript functions while compiling (design notes 57 and 67). An interpreter over the checked syntax tree:
// values are their bytes as laid out in memory (the same layout the lowering gives them), so the result goes into the
// program's data as it is. It runs numbers, bools, chars, floats, arrays, structs and enums (with values), locals,
// `ref` parameters and results, if / while / do / for / foreach / switch / match, `if` and `match` as values, calls of
// functions and methods, and (round E3) the heap: okay.mem's Alloc, Realloc and Free, pointers in `unsafe` code, so a
// List or a string can be used inside a call (not kept in its result). Anything else (module variables, the OS,
// interface values, lambdas, classes, errors) is refused with a message that says so.
// Memory is a table of blocks: each local variable is one, each Alloc another, each text literal another. A pointer
// is the block's number (from 1) in its upper 32 bits and the offset in the lower 32, so every read and write is
// checked against its block (a pointer outside its block, or into a freed block or a function that has returned, is
// a mistake at its place), and no host address is ever seen by the program.
// Every integer operation is checked as in a debug build (overflow, division by zero, shifts past the width, array
// bounds): a mistake is a compile error at its place. Floats follow IEEE 754 in the width of their type, as the
// targets compute them. Our own code.
#include <functional>
#include "CompileTime.hpp"

#include "Diag.hpp"

#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <string>

namespace okayscript {
namespace native {
namespace {

using Bytes = std::vector<unsigned char>;
using i128 = __int128;
using u128 = unsigned __int128;
using Addr = unsigned long long;  // a pointer while compiling: block number + 1 (upper 32 bits), offset (lower 32)

constexpr long long kMaxSteps = 20000000;        // statements and loop rounds
constexpr int kMaxDepth = 1000;                   // nested calls
constexpr unsigned long long kMaxHeap = 1 << 28;  // bytes Alloc may hand out in all (256 MiB)

enum class Flow { Next, Break, Continue, Return };

const Type* Eff(const Expr& e) { return e.convTo ? e.convTo : e.ty; }

bool IntLike(const Type* t) {
    return t->IsInt() || t->IsChar() || t->kind == Type::Kind::Bool || t->IsPlainEnum() || t->kind == Type::Kind::Ptr;
}
// Whether t is a whole number read with a sign (a plain enum's tag type decides; a pointer has none).
bool SignedType(const Type* t) { return t->isSigned && t->kind != Type::Kind::Ptr; }

i128 ReadInt(const unsigned char* p, const Type* t) {
    u128 u = 0;
    for (int k = 0; k < t->size; ++k) u |= static_cast<u128>(p[k]) << (8 * k);
    if (SignedType(t) && t->size < 16 && ((u >> (8 * t->size - 1)) & 1)) u |= ~static_cast<u128>(0) << (8 * t->size);
    return static_cast<i128>(u);
}
void WriteInt(unsigned char* p, int size, i128 v) {
    for (int k = 0; k < size; ++k) p[k] = static_cast<unsigned char>((static_cast<u128>(v) >> (8 * k)) & 0xff);
}
u128 ReadU(const unsigned char* p, int size) {
    u128 u = 0;
    for (int k = 0; k < size; ++k) u |= static_cast<u128>(p[k]) << (8 * k);
    return u;
}
bool Fits(i128 v, const Type* t) {
    const int bits = 8 * t->size;
    if (SignedType(t)) {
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
Bytes Word(Addr a) {
    Bytes b(8, 0);
    WriteInt(b.data(), 8, static_cast<i128>(a));
    return b;
}

class Runner {
public:
    Runner(const Program& p, int file, const std::function<void(const Type*, std::vector<InitItem>&)>& defaults,
           const std::function<void(int)>& ready)
        : P(p), file_(file), defaults_(defaults), ready_(ready) {}

    Bytes Run(const Expr& call) {
        Bytes r = Eval(call);
        NoMemoryInside(call, r.data(), call.ty);
        return r;
    }

private:
    struct Slot {
        Bytes own;
        Addr alias = 0;  // a `ref` parameter or a match name: the place it names
        int block = -1;  // own's block, once something takes its address
    };
    struct Frame {
        const FuncInfo* f = nullptr;
        std::vector<Slot> vars;
        Bytes result;
        std::vector<int> blocks;  // the blocks of its locals, gone when it returns
        const Expr* callSite = nullptr;  // the call that started it, in the file callerFile
        int callerFile = -1;
    };
    struct Block {
        Bytes* bytes = nullptr;  // a local's Slot::own or a heap block (heap_); null once freed or gone
        bool heap = false;
        bool readOnly = false;   // a text literal
    };
    const Program& P;
    int file_;
    const std::function<void(const Type*, std::vector<InitItem>&)>& defaults_;
    const std::function<void(int)>& ready_;
    std::vector<Frame*> frames_;
    long long steps_ = 0;
    std::vector<Block> blocks_;
    std::vector<std::unique_ptr<Bytes>> heap_;
    unsigned long long heapBytes_ = 0;
    std::map<const Expr*, Addr> literals_;

    // A mistake inside the library (a List's index check) is shown at the call the program's own code made, with the
    // library's place after the message.
    [[noreturn]] void Stop(int line, int col, const std::string& why) const {
        std::string msg = "while running this at compile time: " + why;
        int file = file_;
        if (InLibrary(file)) {
            for (std::size_t i = frames_.size(); i-- > 0;) {
                if (InLibrary(frames_[i]->callerFile)) continue;
                msg += " (in " + P.files[static_cast<std::size_t>(file)]->path + ":" + std::to_string(line) + ":" +
                       std::to_string(col) + ")";
                line = frames_[i]->callSite->line;
                col = frames_[i]->callSite->col;
                file = frames_[i]->callerFile;
                break;
            }
        }
        CompileError e("OS2020", line, col, msg);
        e.file = file;
        throw e;
    }
    bool InLibrary(int file) const {
        return file >= 0 && static_cast<std::size_t>(file) < P.files.size() && IsLibraryPath(P.files[static_cast<std::size_t>(file)]->path);
    }
    [[noreturn]] void Stop(const Expr& e, const std::string& why) const { Stop(e.line, e.col, why); }
    void Step(int line, int col) {
        if (++steps_ > kMaxSteps) Stop(line, col, "it takes more than 20,000,000 steps");
    }
    Frame& Top() { return *frames_.back(); }

    // ---- memory
    Addr NewBlock(Bytes* b, bool heap, bool readOnly = false) {
        blocks_.push_back(Block{b, heap, readOnly});
        return static_cast<Addr>(blocks_.size()) << 32;
    }
    // n bytes at a, within one live block
    unsigned char* At(Addr a, std::size_t n, const Expr& where, bool write = false) {
        const std::size_t b = static_cast<std::size_t>(a >> 32);
        const std::size_t off = static_cast<std::size_t>(a & 0xffffffffu);
        if (b == 0) Stop(where, "it uses a null pointer");
        if (b > blocks_.size() || !blocks_[b - 1].bytes)
            Stop(where, "it uses memory that was freed, or that belonged to a function that has returned");
        Bytes& bytes = *blocks_[b - 1].bytes;
        if (off > bytes.size() || n > bytes.size() - off)
            Stop(where, "it reads or writes outside the memory it was given (" + std::to_string(n) + " bytes at offset " +
                            std::to_string(off) + " of " + std::to_string(bytes.size()) + ")");
        if (write && blocks_[b - 1].readOnly) Stop(where, "it writes into a text literal");
        return bytes.data() + off;
    }
    // The address of local v of the running function (its own value, or the place a `ref` parameter names).
    Addr LocalAddr(std::size_t v) {
        Slot& s = Top().vars[v];
        if (s.alias) return s.alias;
        if (s.block < 0) {
            s.block = static_cast<int>(blocks_.size());
            NewBlock(&s.own, false);
            Top().blocks.push_back(s.block);
        }
        return static_cast<Addr>(s.block + 1) << 32;
    }
    Addr TextLiteral(const Expr& e) {
        auto it = literals_.find(&e);
        if (it != literals_.end()) return it->second;
        heap_.push_back(std::make_unique<Bytes>(e.text.begin(), e.text.end()));
        Addr a = NewBlock(heap_.back().get(), false, true);
        literals_[&e] = a;
        return a;
    }
    // A result kept in the program's data cannot hold memory made while compiling (it is gone when compiling ends).
    void NoMemoryInside(const Expr& where, const unsigned char* p, const Type* t) {
        switch (t->kind) {
        case Type::Kind::Ptr:
        case Type::Kind::Str:
        case Type::Kind::Slice:
            if (ReadU(p, 8) != 0)
                Stop(where, "its result holds memory made while compiling (a pointer, a text or a List), which the "
                            "program cannot keep: return numbers, bools, arrays or structs of them");
            return;
        case Type::Kind::Array:
            for (long long i = 0; i < t->count; ++i) NoMemoryInside(where, p + i * t->elem->size, t->elem);
            return;
        case Type::Kind::Struct:
            if (t->isClass) Stop(where, "its result is a class object, which is not made while compiling");
            for (const FieldInfo& f : P.structs[static_cast<std::size_t>(t->structId)].fields)
                NoMemoryInside(where, p + f.offset, f.type);
            return;
        case Type::Kind::Enum: {
            if (!t->payload) return;
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            const i128 tag = ReadInt(p, en.tagType);
            for (const VariantInfo& v : en.variants)
                if (v.value == tag)
                    for (const FieldInfo& f : v.fields) NoMemoryInside(where, p + f.offset, f.type);
            return;
        }
        default:
            return;
        }
    }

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

    // ---- places: the address of a local, a field, an element, `*p`, `p[i]`, or what a `ref` result names; 0 when e
    // is not a place (a value made by the expression)
    Addr Place(const Expr& e) {
        switch (e.kind) {
        case ExprKind::Name:
            if (e.global >= 0) Stop(e, "it reads the module variable `" + e.text + "` (only constants are known then)");
            if (e.var >= 0 && !e.isConst) return LocalAddr(static_cast<std::size_t>(e.var));
            return 0;
        case ExprKind::Index: {
            const Type* bt = e.kids[0]->ty;
            if (bt->kind == Type::Kind::Ptr)
                return PtrValue(*e.kids[0]) + static_cast<Addr>(Index(*e.kids[1], e) * bt->elem->size);
            if (bt->kind == Type::Kind::Slice || bt->kind == Type::Kind::Str) {
                Bytes s = Eval(*e.kids[0]);
                const Addr data = static_cast<Addr>(ReadU(s.data(), 8));
                const long long len = static_cast<long long>(ReadU(s.data() + 8, 8));
                const long long i = Index(*e.kids[1], e);
                if (i >= len) Stop(e, "index out of bounds (index " + Dec(i) + ", length " + Dec(len) + ")");
                return data + static_cast<Addr>(i * (bt->kind == Type::Kind::Str ? 1 : bt->elem->size));
            }
            if (bt->kind != Type::Kind::Array || e.kids[0]->convTo) return 0;
            Addr base = Place(*e.kids[0]);
            if (!base) return 0;
            const long long i = Index(*e.kids[1], e);
            if (i >= bt->count) Stop(e, "index out of bounds (index " + Dec(i) + ", length " + Dec(bt->count) + ")");
            return base + static_cast<Addr>(i * bt->elem->size);
        }
        case ExprKind::Field: {
            if (e.variant >= 0 || e.isLength) return 0;
            const Type* bt = e.kids[0]->ty;
            if (bt->isClass) Stop(e, "class objects are not made while compiling");
            if (bt->kind != Type::Kind::Struct && bt->kind != Type::Kind::Enum) return 0;
            Addr base = Place(*e.kids[0]);
            if (!base) return 0;
            return base + static_cast<Addr>(e.fieldOffset);
        }
        case ExprKind::Unary:
            if (e.op == "*") return PtrValue(*e.kids[0]);
            return 0;
        case ExprKind::Call:
            if (e.refPlace) return static_cast<Addr>(ReadU(CallOp(e).data(), 8));
            return 0;
        default:
            return 0;
        }
    }
    Addr PtrValue(const Expr& e) { return static_cast<Addr>(ReadU(Eval(e).data(), 8)); }
    // An index's value (a whole number, not below 0).
    long long Index(const Expr& ix, const Expr& at) {
        Bytes iv = Eval(ix);
        const Type* it = Eff(ix);
        if (!IntLike(it)) Stop(ix, "an index is a whole number");
        i128 i = ReadInt(iv.data(), it);
        if (i < 0) Stop(at, "index out of bounds (index " + Dec(i) + ")");
        return static_cast<long long>(i);
    }
    Bytes Load(Addr a, const Type* t, const Expr& where) {
        const unsigned char* p = At(a, static_cast<std::size_t>(t->size), where);
        return Bytes(p, p + t->size);
    }
    void Store(Addr a, const Bytes& v, const Expr& where) {
        unsigned char* p = At(a, v.size(), where, true);
        std::memcpy(p, v.data(), v.size());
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
        if (e.boxTo || e.retain) Stop(e, "interface values and classes are not run while compiling yet");
        if (e.isConst) {
            const Type* t = Eff(e);
            Bytes b(static_cast<std::size_t>(t->size), 0);
            WriteInt(b.data(), t->size, e.value);
            return b;
        }
        if (e.toSlice) {  // an array seen as a slice: its place and length
            Addr a = Place(e);
            if (!a) Stop(e, "a slice of a value that is not in a variable is not made while compiling");
            Bytes b(16, 0);
            WriteInt(b.data(), 8, static_cast<i128>(a));
            WriteInt(b.data() + 8, 8, e.ty->count);
            return b;
        }
        switch (e.kind) {
        case ExprKind::Name: {
            if (e.global >= 0) Stop(e, "it reads the module variable `" + e.text + "` (only constants are known then)");
            if (e.var < 0) Stop(e, "`" + e.text + "` is not a value known while compiling");
            const Type* t = Top().f->vars[static_cast<std::size_t>(e.var)].type;
            return Load(LocalAddr(static_cast<std::size_t>(e.var)), t, e);
        }
        case ExprKind::Str: {
            Bytes b(16, 0);
            if (!e.text.empty()) WriteInt(b.data(), 8, static_cast<i128>(TextLiteral(e)));
            WriteInt(b.data() + 8, 8, static_cast<i128>(e.text.size()));
            return b;
        }
        case ExprKind::Index: {
            const Type* bt = e.kids[0]->ty;
            if (Addr a = Place(e)) return Load(a, e.ty, e);
            if (bt->kind != Type::Kind::Array) Stop(e, "this is not indexed while compiling");
            Bytes base = Eval(*e.kids[0]);
            long long i = Index(*e.kids[1], e);
            if (i >= bt->count) Stop(e, "index out of bounds (index " + Dec(i) + ", length " + Dec(bt->count) + ")");
            auto at = base.begin() + static_cast<std::ptrdiff_t>(i * bt->elem->size);
            return Bytes(at, at + bt->elem->size);
        }
        case ExprKind::Field: {
            const Type* bt = e.kids[0]->ty;
            if (e.variant >= 0) return MakeCase(e, e.ty, e.variant, 0);  // `E.Case`, `None`
            if (e.isLength && bt->kind == Type::Kind::Array) {
                Bytes b(8, 0);
                WriteInt(b.data(), 8, bt->count);
                return b;
            }
            if (e.isLength) {  // a slice's or a text's length: its second word
                Bytes s = Eval(*e.kids[0]);
                return Bytes(s.begin() + 8, s.begin() + 16);
            }
            if (e.weakField || bt->isClass) Stop(e, "class objects are not made while compiling");
            if (Addr a = Place(e)) return Load(a, e.ty, e);
            Bytes base = Eval(*e.kids[0]);
            auto at = base.begin() + e.fieldOffset;
            return Bytes(at, at + e.ty->size);
        }
        case ExprKind::Unary:
            if (e.op == "*") return Load(PtrValue(*e.kids[0]), e.ty, e);
            if (e.op == "&") {
                Addr a = Place(*e.kids[0]);
                if (!a) Stop(e, "`&` needs a place (a variable, a field or an element)");
                return Word(a);
            }
            return UnaryOp(e);
        case ExprKind::Binary:
            return BinaryOp(e);
        case ExprKind::Cast:
            return CastOp(e);
        case ExprKind::Call:
            if (e.refPlace) return Load(static_cast<Addr>(ReadU(CallOp(e).data(), 8)), e.ty, e);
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
        case ExprKind::IfExpr:  // round E1: the branch the condition picks
            return Eval(*e.kids[Eval(*e.kids[0])[0] ? 1 : 2]);
        case ExprKind::MatchExpr: {
            Bytes out;
            if (!MatchArms(*e.stmt, *e.kids[0], [&](std::size_t arm) { out = Eval(*e.kids[1 + arm]); }))
                Stop(e, "no case of this `match` fits the value");
            return out;
        }
        case ExprKind::IsType: {
            if (!e.pattern) Stop(e, "`is` on an interface value is not run while compiling");
            Bytes temp;
            Addr place = ValueAddr(*e.kids[0], temp);
            return Bool(PatternFits(*e.pattern, place, e.kids[0]->ty, e));
        }
        case ExprKind::Coalesce: {  // a ?? b: the value inside a `T?`, or b
            Bytes temp;
            const Type* t = e.kids[0]->ty;
            Addr a = ValueAddr(*e.kids[0], temp);
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            for (const VariantInfo& v : en.variants)
                if (v.name == "Has" && ReadInt(At(a, static_cast<std::size_t>(en.tagType->size), e), en.tagType) == v.value)
                    return Load(a + static_cast<Addr>(v.fields[0].offset), v.fields[0].type, e);
            return Eval(*e.kids[1]);
        }
        default:
            Stop(e, "this kind of expression is not run while compiling yet");
        }
    }
    // The address of e's value: its place, or a block of its own holding it.
    Addr ValueAddr(const Expr& e, Bytes& temp) {
        if (Addr a = Place(e)) return a;
        temp = Eval(e);
        heap_.push_back(std::make_unique<Bytes>(temp));
        return NewBlock(heap_.back().get(), false);
    }

    Bytes Bool(bool v) { return Bytes{static_cast<unsigned char>(v ? 1 : 0)}; }

    // An enum value: the case's tag, then its values (zeros elsewhere).
    Bytes MakeCase(const Expr& e, const Type* t, int variant, std::size_t firstArg) {
        const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
        const VariantInfo& vi = en.variants[static_cast<std::size_t>(variant)];
        Bytes b(static_cast<std::size_t>(t->size), 0);
        WriteInt(b.data(), en.tagType->size, vi.value);
        for (std::size_t i = 0; i < vi.fields.size(); ++i) {
            Bytes v = Eval(*e.kids[firstArg + i]);
            std::memcpy(b.data() + vi.fields[i].offset, v.data(), static_cast<std::size_t>(vi.fields[i].type->size));
        }
        return b;
    }

    // ---- `match` (statement and value) and `is` patterns
    // Whether pattern p fits the value of type t at address a; a Bind name points there (a `match` name is a place).
    bool PatternFits(const Pattern& p, Addr a, const Type* t, const Expr& where) {
        switch (p.kind) {
        case Pattern::Kind::Wild:
            return true;
        case Pattern::Kind::Bind:
            if (p.var >= 0) Top().vars[static_cast<std::size_t>(p.var)].alias = a;
            return true;
        case Pattern::Kind::Literal:
        case Pattern::Kind::Range: {
            Bytes v = Load(a, t, where);
            if (t->kind == Type::Kind::Str) return SameText(v, Eval(*p.literal), where);
            if (t->IsFloat()) Stop(where, "a `match` on a float is not run while compiling");
            const i128 x = ReadInt(v.data(), t);
            const i128 lo = ReadInt(Eval(*p.literal).data(), Eff(*p.literal));
            if (p.kind == Pattern::Kind::Literal) return x == lo;
            const i128 hi = ReadInt(Eval(*p.high).data(), Eff(*p.high));
            return x >= lo && (p.inclusive ? x <= hi : x < hi);
        }
        case Pattern::Kind::Variant: {
            if (t->kind != Type::Kind::Enum) Stop(where, "this pattern is not run while compiling");
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            const VariantInfo& vi = en.variants[static_cast<std::size_t>(p.variant)];
            const i128 tag = ReadInt(At(a, static_cast<std::size_t>(en.tagType->size), where), en.tagType);
            if (tag != vi.value) return false;
            for (std::size_t i = 0; i < p.subs.size() && i < vi.fields.size(); ++i)
                if (!PatternFits(p.subs[i], a + static_cast<Addr>(vi.fields[i].offset), vi.fields[i].type, where)) return false;
            return true;
        }
        }
        return false;
    }
    // Runs `pick(arm)` for the first arm of `m` whose pattern (and guard) fits the value of `subject`; false if none.
    template <class Pick>
    bool MatchArms(const Stmt& m, const Expr& subject, Pick pick) {
        Bytes temp;
        Addr a = ValueAddr(subject, temp);
        for (std::size_t i = 0; i < m.arms.size(); ++i) {
            const MatchArm& arm = m.arms[i];
            if (!PatternFits(arm.pattern, a, subject.ty, subject)) continue;
            if (arm.guard && !Eval(*arm.guard)[0]) continue;
            pick(i);
            return true;
        }
        return false;
    }
    bool SameText(const Bytes& x, const Bytes& y, const Expr& where) {
        const std::size_t nx = static_cast<std::size_t>(ReadU(x.data() + 8, 8)), ny = static_cast<std::size_t>(ReadU(y.data() + 8, 8));
        if (nx != ny) return false;
        if (nx == 0) return true;
        return std::memcmp(At(static_cast<Addr>(ReadU(x.data(), 8)), nx, where), At(static_cast<Addr>(ReadU(y.data(), 8)), ny, where),
                           nx) == 0;
    }
    int CompareText(const Bytes& x, const Bytes& y, const Expr& where) {
        const std::size_t nx = static_cast<std::size_t>(ReadU(x.data() + 8, 8)), ny = static_cast<std::size_t>(ReadU(y.data() + 8, 8));
        const std::size_t n = nx < ny ? nx : ny;
        if (n > 0) {
            int c = std::memcmp(At(static_cast<Addr>(ReadU(x.data(), 8)), n, where), At(static_cast<Addr>(ReadU(y.data(), 8)), n, where), n);
            if (c != 0) return c < 0 ? -1 : 1;
        }
        return nx < ny ? -1 : nx > ny ? 1 : 0;
    }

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
        if (e.op == "~" && t->IsInt()) {
            WriteInt(v.data(), t->size, ~ReadInt(v.data(), t));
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
        if (e.builtin == kStrEq) {  // `==` / `!=` on texts: by bytes
            bool same = SameText(Eval(*e.kids[0]), Eval(*e.kids[1]), e);
            return Bool(op == "==" ? same : !same);
        }
        if (e.builtin == kStrCompare) {  // `<` ... on texts (round E2): by bytes
            int c = CompareText(Eval(*e.kids[0]), Eval(*e.kids[1]), e);
            return Bool(op == "<" ? c < 0 : op == "<=" ? c <= 0 : op == ">" ? c > 0 : c >= 0);
        }
        if (e.builtin != 0) Stop(e, "this operator is not run while compiling");
        const Type* t = Eff(*e.kids[0]);
        Bytes a = Eval(*e.kids[0]), b = Eval(*e.kids[1]);
        if (t->kind == Type::Kind::Ptr && (op == "+" || op == "-")) {  // a pointer moved by elements
            const i128 n = ReadInt(b.data(), Eff(*e.kids[1])) * t->elem->size;
            const Addr p = static_cast<Addr>(ReadU(a.data(), 8));
            return Word(op == "+" ? p + static_cast<Addr>(n) : p - static_cast<Addr>(n));
        }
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
        if (op == "+%" || op == "-%" || op == "*%") {  // round E1: two's complement wrapping
            r = Wrap(op == "+%" ? x + y : op == "-%" ? x - y : x * y, t);
        } else if (op == "+" || op == "-" || op == "*") {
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
                float f = SignedType(from) ? static_cast<float>(static_cast<long long>(x))
                                           : static_cast<float>(static_cast<unsigned long long>(x));
                std::memcpy(out.data(), &f, 4);
            } else {
                double d = SignedType(from) ? static_cast<double>(static_cast<long long>(x))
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

    // ---- calls
    // okay.mem's memory functions, done here on the block table (the real ones ask the OS for pages).
    bool MemCall(const Expr& e, const FuncInfo& g, Bytes& out) {
        if (g.module != "okay.mem") return false;
        auto arg = [&](std::size_t i) { return static_cast<Addr>(ReadU(Eval(*e.kids[i]).data(), 8)); };
        if (g.name == "Alloc" || g.name == "Realloc") {
            const bool re = g.name == "Realloc";
            const Addr old = re ? arg(1) : 0;
            const unsigned long long oldSize = re ? arg(2) : 0;
            const unsigned long long size = re ? arg(3) : arg(1);
            if (size > kMaxHeap || heapBytes_ + size > kMaxHeap) Stop(e, "it uses more than 256 MiB of memory");
            heapBytes_ += size;
            heap_.push_back(std::make_unique<Bytes>(static_cast<std::size_t>(size), 0));
            Addr a = NewBlock(heap_.back().get(), true);
            if (re && old) {
                const std::size_t n = static_cast<std::size_t>(oldSize < size ? oldSize : size);
                if (n) std::memcpy(At(a, n, e, true), At(old, n, e), n);
                FreeBlock(old, e);
            }
            out = Word(a);
            return true;
        }
        if (g.name == "Free") {
            if (Addr p = arg(1)) FreeBlock(p, e);
            out.clear();
            return true;
        }
        if (g.name == "CopyBytes" || g.name == "MoveBytes") {
            const Addr to = arg(1), from = arg(2);
            const std::size_t n = static_cast<std::size_t>(arg(3));
            if (n) {
                const unsigned char* src = At(from, n, e);
                Bytes tmp(src, src + n);
                std::memcpy(At(to, n, e, true), tmp.data(), n);
            }
            out.clear();
            return true;
        }
        return false;
    }
    void FreeBlock(Addr p, const Expr& e) {
        const std::size_t b = static_cast<std::size_t>(p >> 32);
        if ((p & 0xffffffffu) != 0 || b == 0 || b > blocks_.size() || !blocks_[b - 1].heap || !blocks_[b - 1].bytes)
            Stop(e, "it frees memory that Alloc did not give, or frees it twice");
        heapBytes_ -= blocks_[b - 1].bytes->size();
        blocks_[b - 1].bytes = nullptr;
    }

    Bytes CallOp(const Expr& e) {
        switch (e.builtin) {
        case 0: break;
        case kMake: return MakeOp(e);
        case kEnumMake: return MakeCase(e, e.ty, e.variant, 1);
        case kCheckIndex: {
            const i128 i = ReadInt(Eval(*e.kids[1]).data(), Eff(*e.kids[1]));
            const i128 n = ReadInt(Eval(*e.kids[2]).data(), Eff(*e.kids[2]));
            if (i < 0 || i >= n) Stop(e, "index out of bounds (index " + Dec(i) + ", length " + Dec(n) + ")");
            return Bytes();
        }
        case kAddOverflows: case kSubOverflows: case kMulOverflows: case kDivOverflows: {  // design note 116.5
            const Type* t = Eff(*e.kids[1]);
            const i128 a = ReadInt(Eval(*e.kids[1]).data(), t), b = ReadInt(Eval(*e.kids[2]).data(), t);
            return Bool(IntIntrinsicValue(e.builtin, t->size, t->isSigned, a, b) != 0);
        }
        case kCountOnes: case kLeadingZeros: case kTrailingZeros: case kSwapBytes: case kRotateLeft:
        case kRotateRight: {  // design note 116.7
            const Type* t = Eff(*e.kids[1]);
            const i128 x = ReadInt(Eval(*e.kids[1]).data(), t);
            const bool rotate = e.builtin == kRotateLeft || e.builtin == kRotateRight;
            const i128 n = rotate ? ReadInt(Eval(*e.kids[2]).data(), Eff(*e.kids[2])) : 0;
            const Type* rt = e.ty;
            Bytes out(static_cast<std::size_t>(rt->size), 0);
            WriteInt(out.data(), rt->size, IntIntrinsicValue(e.builtin, t->size, t->isSigned, x, n));
            return out;
        }
        case kMathSqrt: case kMathFloor: {  // design note 152: math.Sqrt and math.Floor of float and double, as compiled
            // (both are exact in IEEE 754: the square root correctly rounded, the floor a whole number), at the
            // operand's own precision
            const Type* t = Eff(*e.kids[1]);
            const double x = ReadFloat(Eval(*e.kids[1]).data(), t->size);
            const bool sqrtOp = e.builtin == kMathSqrt;
            double r;
            if (t->size == 4) {
                const float f = static_cast<float>(x);
                r = sqrtOp ? std::sqrt(f) : std::floor(f);
            } else {
                r = sqrtOp ? std::sqrt(x) : std::floor(x);
            }
            Bytes out(static_cast<std::size_t>(t->size), 0);
            WriteFloat(out.data(), t->size, r);
            return out;
        }
        case kPanic: Stop(e, "it panics: " + (e.kids.size() > 1 ? e.kids[1]->text : std::string()));
        case kCleanupAt: Eval(*e.kids[1]); return Bytes();  // nothing to give back while compiling
        case kStrLength:
        case kStrData: {
            Bytes s = Eval(*e.kids[0]->kids[0]);
            const std::ptrdiff_t at = e.builtin == kStrLength ? 8 : 0;
            return Bytes(s.begin() + at, s.begin() + at + 8);
        }
        case kValueCompare: {  // x.Compare(y) on a number, char or text (round E2)
            const Expr& l = *e.kids[0]->kids[0];
            const Type* t = Eff(l);
            Bytes a = Eval(l), b = Eval(*e.kids[1]);
            int c = 0;
            if (t->kind == Type::Kind::Str) {
                c = CompareText(a, b, e);
            } else if (t->IsFloat()) {
                double x = ReadFloat(a.data(), t->size), y = ReadFloat(b.data(), t->size);
                c = (x > y) - (x < y);
            } else {
                i128 x = ReadInt(a.data(), t), y = ReadInt(b.data(), t);
                c = (x > y) - (x < y);
            }
            Bytes out(4, 0);
            WriteInt(out.data(), 4, c);
            return out;
        }
        case kHash: {  // Hash(x) / x.Hash(): okay.hash's HashU64 or HashStr, run like any call
            const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
            Bytes v = Eval(*e.kids[1]);
            if (g.params[0]->kind != Type::Kind::Str) {  // a whole number widened to the unsigned long it takes
                Bytes w(8, 0);
                WriteInt(w.data(), 8, ReadInt(v.data(), Eff(*e.kids[1])));
                v = w;
            }
            std::vector<Bytes> args{v};
            return Invoke(e, e.callee, args, {});
        }
        default:
            Stop(e, "this built-in call is not run while compiling");
        }
        if (e.callee < 0) Stop(e, "only calls of the program's own functions are run while compiling");
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        Bytes out;
        if (MemCall(e, g, out)) return out;
        if (g.isExtern || g.cAbi) Stop(e, "`" + g.name + "` is a C function");
        if (g.error) Stop(e, "`" + g.name + "` throws (errors are not run while compiling yet)");
        if (g.isLambda || g.classDropOf >= 0) Stop(e, "lambdas are not run while compiling yet");
        // the arguments: `this` first for a method, then the others; a `ref` one is its place
        std::vector<Bytes> vals;
        std::vector<Addr> refs;
        const bool method = g.methodOf >= 0 && e.thisMode >= 0;
        if (g.methodOf >= 0 && !method) Stop(e, "this call of a method is not run while compiling");
        auto arg = [&](const Expr& a, ParamMode m) {
            if (m == ParamMode::Ref) {
                Bytes temp;
                Addr p = ValueAddr(a, temp);  // a new value lent to change ends with the call
                refs.push_back(p);
                vals.emplace_back();
            } else {
                refs.push_back(0);
                vals.push_back(Eval(a));
            }
        };
        if (method) {
            if (P.structs[static_cast<std::size_t>(g.methodOf)].isClass) Stop(e, "class objects are not made while compiling");
            arg(*e.kids[0]->kids[0], static_cast<ParamMode>(e.thisMode));
        }
        for (std::size_t i = 1; i < e.kids.size(); ++i) arg(*e.kids[i], g.modes[vals.size()]);
        // design note 98: two places that may be one List item (an argument read is a copy here: only `ref` ones count)
        for (const SameItemCheck& c : e.sameItem) {
            const std::size_t a = static_cast<std::size_t>(c.a) - (method ? 0 : 1);
            const std::size_t b = static_cast<std::size_t>(c.b) - (method ? 0 : 1);
            if (a < refs.size() && b < refs.size() && refs[a] && refs[b] &&
                static_cast<long long>(refs[a] - refs[b]) == c.delta)
                Stop(e, std::string("it panics: ") + kSameItemMessage);
        }
        return Invoke(e, e.callee, vals, refs);
    }
    // `T()` or `T(args)`: zeros and the field starting values, then the constructor (`ref this`).
    Bytes MakeOp(const Expr& e) {
        if (e.made->isClass || e.made->kind != Type::Kind::Struct) Stop(e, "only struct values are made while compiling");
        if (e.callee < 0) return Fresh(e.made);
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        heap_.push_back(std::make_unique<Bytes>(Fresh(e.made)));
        Bytes* made = heap_.back().get();
        Addr self = NewBlock(made, false);
        std::vector<Bytes> vals{Bytes()};
        std::vector<Addr> refs{self};
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            if (g.modes[vals.size()] == ParamMode::Ref) {
                Bytes temp;
                refs.push_back(ValueAddr(*e.kids[i], temp));
                vals.emplace_back();
            } else {
                refs.push_back(0);
                vals.push_back(Eval(*e.kids[i]));
            }
        }
        Invoke(e, e.callee, vals, refs);
        return *made;
    }
    Bytes Invoke(const Expr& e, int gi, std::vector<Bytes>& vals, const std::vector<Addr>& refs) {
        ready_(gi);  // its body checked (a constant may be worked out before the loop over bodies gets to it)
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(gi)];
        if (!g.decl || !g.decl->body) Stop(e, "`" + g.name + "` has no body to run");
        if (static_cast<int>(frames_.size()) >= kMaxDepth) Stop(e, "calls nested more than 1,000 deep");
        Frame fr;
        fr.f = &g;
        fr.callSite = &e;
        fr.callerFile = file_;
        fr.vars.resize(g.vars.size());
        for (std::size_t i = 0; i < vals.size() && i < fr.vars.size(); ++i) {
            if (i < refs.size() && refs[i]) fr.vars[i].alias = refs[i];
            else fr.vars[i].own = std::move(vals[i]);
        }
        const int savedFile = file_;
        file_ = g.file;
        frames_.push_back(&fr);
        try {
            Exec(*g.decl->body);
        } catch (...) {
            Leave(fr);
            frames_.pop_back();
            throw;
        }
        Leave(fr);
        frames_.pop_back();
        file_ = savedFile;
        return fr.result;
    }
    void Leave(Frame& fr) {
        for (int b : fr.blocks) blocks_[static_cast<std::size_t>(b)].bytes = nullptr;
    }

    // ---- statements
    // The loop a `break name` or `continue name` on its way out is for (design note 116.2); empty for the plain ones.
    std::string leave_;
    // Whether the flow f of loop s's body goes on to a loop further out (a named `break` or `continue` of another
    // loop). One that names this loop becomes a plain one here.
    bool Passes(const Stmt& s, Flow f) {
        if ((f != Flow::Break && f != Flow::Continue) || leave_.empty()) return false;
        if (leave_ != s.label) return true;
        leave_.clear();
        return false;
    }
    Flow Exec(const Stmt& s) {
        Step(s.line, s.col);
        switch (s.kind) {
        case StmtKind::Block:
        case StmtKind::Unsafe: {
            // round E8: a `defer`'s statement runs when the block is left, the latest first (it cannot leave itself)
            std::vector<const Stmt*> deferred;
            Flow out = Flow::Next;
            for (const auto& k : s.body) {
                if (k->kind == StmtKind::Defer) {
                    deferred.push_back(k->body[0].get());
                    continue;
                }
                out = Exec(*k);
                if (out != Flow::Next) break;
            }
            for (auto it = deferred.rbegin(); it != deferred.rend(); ++it) Exec(**it);
            return out;
        }
        case StmtKind::Const:
            return Flow::Next;  // a local constant: its uses were folded
        case StmtKind::VarDecl: {
            const Type* t = Top().f->vars[static_cast<std::size_t>(s.var)].type;
            Bytes v = s.expr ? Eval(*s.expr) : Fresh(t);
            Slot& slot = Top().vars[static_cast<std::size_t>(s.var)];
            slot.alias = 0;
            slot.own = std::move(v);
            return Flow::Next;
        }
        case StmtKind::Assign: {
            Addr p = Place(*s.target);
            if (!p)
                Stop(*s.target, "only locals, their fields, their elements and memory reached through pointers are "
                                "changed while compiling");
            const Type* t = s.target->ty;
            Bytes v = Eval(*s.expr);
            if (s.op != "=") {
                Bytes cur = Load(p, t, *s.target);
                const std::string op = s.op.substr(0, s.op.size() - 1);
                if (t->kind == Type::Kind::Ptr) {
                    const i128 n = ReadInt(v.data(), Eff(*s.expr)) * t->elem->size;
                    const Addr a = static_cast<Addr>(ReadU(cur.data(), 8));
                    v = Word(op == "+" ? a + static_cast<Addr>(n) : a - static_cast<Addr>(n));
                } else {
                    v = Arith(op, cur, v, t, s.opLine, s.opCol, Eff(*s.expr));
                }
            }
            v.resize(static_cast<std::size_t>(t->size));
            Store(p, v, *s.target);
            return Flow::Next;
        }
        case StmtKind::IncDec: {
            Addr p = Place(*s.target);
            if (!p) Stop(*s.target, "only locals, their fields and their elements are changed while compiling");
            const Type* t = s.target->ty;
            Bytes cur = Load(p, t, *s.target), one(static_cast<std::size_t>(t->size), 0);
            if (t->IsFloat()) WriteFloat(one.data(), t->size, 1.0);
            else one[0] = 1;
            Bytes v = Arith(s.op == "++" ? "+" : "-", cur, one, t, s.opLine, s.opCol);
            Store(p, v, *s.target);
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
                if (Passes(s, f)) return f;  // a `break` or `continue` of a loop further out
                if (f == Flow::Break) break;
                if (f == Flow::Return) return f;
            }
            return Flow::Next;
        case StmtKind::DoWhile:
            do {
                Step(s.line, s.col);
                Flow f = Exec(*s.loop);
                if (Passes(s, f)) return f;  // a `break` or `continue` of a loop further out
                if (f == Flow::Break) break;
                if (f == Flow::Return) return f;
            } while (Eval(*s.expr)[0]);
            return Flow::Next;
        case StmtKind::For: {
            if (s.init) Exec(*s.init);
            while (!s.expr || Eval(*s.expr)[0]) {
                Step(s.line, s.col);
                Flow f = Exec(*s.loop);
                if (Passes(s, f)) return f;  // a `break` or `continue` of a loop further out
                if (f == Flow::Break) break;
                if (f == Flow::Return) return f;
                if (s.step) Exec(*s.step);
            }
            return Flow::Next;
        }
        case StmtKind::ForEach: {
            const Type* at = s.expr->ty;
            // the items one by one (each `es` bytes at item(i)), with the index when the loop names one
            auto walk = [&](long long count, std::size_t es, const std::function<const unsigned char*(long long)>& item) {
                for (long long i = 0; i < count; ++i) {
                    Step(s.line, s.col);
                    const unsigned char* p = item(i);
                    Slot& it = Top().vars[static_cast<std::size_t>(s.var)];
                    it.alias = 0;
                    it.own.assign(p, p + es);
                    if (s.idxVar >= 0) {
                        Slot& ix = Top().vars[static_cast<std::size_t>(s.idxVar)];
                        ix.alias = 0;
                        ix.own.assign(8, 0);
                        WriteInt(ix.own.data(), 8, i);
                    }
                    Flow f = Exec(*s.loop);
                    if (Passes(s, f)) return f;  // a `break` or `continue` of a loop further out
                    if (f == Flow::Break) break;
                    if (f == Flow::Return) return f;
                }
                return Flow::Next;
            };
            if ((s.collKind == 1 || at->kind == Type::Kind::Slice) && !s.byRef) {
                // round E6: a List's items (its pointer and count) or a slice's, read from the memory they are in
                Bytes lb = Eval(*s.expr);
                Addr items = 0;
                long long count = 0;
                const Type* et = nullptr;
                if (s.collKind == 1) {
                    const StructInfo& si = P.structs[static_cast<std::size_t>(at->structId)];
                    et = si.targs[0];
                    for (const FieldInfo& f : si.fields) {
                        if (f.name == "items") items = static_cast<Addr>(ReadU(lb.data() + f.offset, 8));
                        if (f.name == "count") count = static_cast<long long>(ReadU(lb.data() + f.offset, 8));
                    }
                } else {
                    et = at->elem;
                    items = static_cast<Addr>(ReadU(lb.data(), 8));
                    count = static_cast<long long>(ReadU(lb.data() + 8, 8));
                }
                const std::size_t es = static_cast<std::size_t>(et->size);
                return walk(count, es, [&](long long i) { return At(items + static_cast<Addr>(i) * es, es, *s.expr); });
            }
            if (at->kind != Type::Kind::Array || s.byRef)
                Stop(*s.expr, "only arrays, slices and Lists are walked with foreach while compiling");
            Bytes arr = Eval(*s.expr);
            const std::size_t es = static_cast<std::size_t>(at->elem->size);
            return walk(at->count, es, [&](long long i) { return arr.data() + static_cast<std::ptrdiff_t>(i) * static_cast<std::ptrdiff_t>(es); });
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
            return f == Flow::Break && leave_.empty() ? Flow::Next : f;  // `break name` goes on to its loop
        }
        case StmtKind::Match: {  // round E3: the first arm that fits
            Flow f = Flow::Next;
            MatchArms(s, *s.expr, [&](std::size_t arm) { f = Exec(*s.arms[arm].body); });
            return f;
        }
        case StmtKind::Return:
            if (s.expr) {
                if (Top().f->refResult) {  // a `ref` result: the place it names
                    Addr p = Place(*s.expr);
                    if (!p) Stop(*s.expr, "a `ref` result is a place");
                    Top().result = Word(p);
                } else {
                    Top().result = Eval(*s.expr);
                }
            }
            return Flow::Return;
        case StmtKind::Break:
            leave_ = s.label;
            return Flow::Break;
        case StmtKind::Continue:
            leave_ = s.label;
            return Flow::Continue;
        case StmtKind::Throw:
            Stop(s.line, s.col, "it throws (errors are not run while compiling yet)");
        default:
            Stop(s.line, s.col, "this kind of statement is not run while compiling yet");
        }
    }
};

}  // namespace

std::vector<unsigned char> RunAtCompileTime(const Program& p, const Expr& call, int file,
                                            const std::function<void(const Type*, std::vector<InitItem>&)>& defaults,
                                            const std::function<void(int)>& ready) {
    Runner r(p, file, defaults, ready);
    return r.Run(call);
}

}  // namespace native
}  // namespace okayscript
