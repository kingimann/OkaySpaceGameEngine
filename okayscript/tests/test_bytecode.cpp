// OkayScript bytecode files and limits (VM1 and VM2, docs/scripting/okayscript_bytecode.md): the .okbc format (header,
// versions, checksum, refusals with a plain message), the verifier on hand-made bad chunks, and the run limits
// (instructions, memory, call depth, loop turns, step budget), each a LimitError with a line. Every recorded program
// running from bytecode is test_vm's job; damaged and random files are test_fuzz's.
#include "TestKit.hpp"
#include "okayscript/Bytecode.hpp"
#include "okayscript/BytecodeFile.hpp"
#include "okayscript/Parser.hpp"
#include "okayscript/Verify.hpp"
#include <cstring>
#include <sstream>

namespace {

std::string Compile(const std::string& src, const std::string& name = "prog.okay") {
    okayscript::Program prog;
    okayscript::ParseSource(src, prog);
    return okayscript::WriteBytecode(prog, name);
}

/// Run source or bytecode with the standard library and these limits: what it printed, then "ERROR <kind> <line>: ...".
std::string RunText(const std::string& text, okayscript::Limits* limits = nullptr) {
    okayscript::Interpreter in;
    okayscript::InstallStandardLibrary(in);
    if (limits) in.GetLimits() = *limits;
    return oktest::Run(text, &in);
}

std::string RefusalOf(const std::string& bytes) {
    okayscript::Program p;
    try {
        okayscript::ReadBytecode(bytes, p);
    } catch (const okayscript::BytecodeError& e) {
        return e.what();
    }
    return "accepted";
}

/// The length and checksum put right after changing bytes (so the deeper checks are what refuse the file).
void FixChecksum(std::string& b) { oktest::FixBytecodeHeader(b); }
void PutU16(std::string& b, std::size_t at, unsigned v) { b[at] = (char)(v & 0xFF); b[at + 1] = (char)((v >> 8) & 0xFF); }

bool Has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

okayscript::Instr I(okayscript::Op op, int a = 0, int k = -1) {
    okayscript::Instr in;
    in.op = op;
    in.a = a;
    in.k = k;
    return in;
}
std::string VerifyCode(std::vector<okayscript::Instr> code, int maxStack = 4,
                       okayscript::ChunkRole role = okayscript::ChunkRole::TopLevel) {
    okayscript::Chunk c;
    c.code = std::move(code);
    c.maxStack = maxStack;
    c.strings = {"x", "y"};
    c.caches.resize(2);
    return okayscript::VerifyChunk(c, role);
}

const char* kProgram =
    "class Counter {\n  public int n = 2;\n  static int made = 0;\n  public constructor(int start) { n = start; made++; }\n"
    "  public function Next() -> int { n += 1; return n; }\n  public static function Kind() -> string { return \"counter\"; }\n}\n"
    "function add(a, b = 10) { return a + b; }\n"
    "function gen(k) { for (var i = 0; i < k; i++) { yield i * i; } }\n"
    "var c = new Counter(5)\nprint(c.Next(), c.Next(), Counter.made, Counter.Kind())\n"
    "var mk = (base) => (x) => base + x\nprint(mk(100)(1), add(1), add(1, 2), gen(4).to_list())\n"
    "var big = 9007199254740993L\nprint(big + 1, typeof(big))\n"
    "try { throw {\"code\": 7}; } catch (Error e) { print(\"caught\", e.value.code); } finally { print(\"fin\"); }\n"
    "var m = {a: 1, b: [1, 2]}\nm.b[1] += 5\nprint(m, $\"m.a={m.a}\")\n"
    "function counter() { static int runs = 0; runs++; return runs; }\nprint(counter(), counter())\n"
    "switch (3) { case 1: print(\"one\"); break; case 3: print(\"three\"); break; }\n";

} // namespace

int main() {
    using okayscript::Op;
    const std::string bytes = Compile(kProgram);

    // ---- VM1: save, load, run: the same as the source ----
    TEST("a program runs the same from its bytecode file");
    CHECK(okayscript::IsBytecode(bytes));
    CHECK(!okayscript::IsBytecode(kProgram));
    const std::string fromSource = RunText(std::string(kProgram) + "\n");   // another text: its own statics
    CHECK_EQ(RunText(bytes), fromSource);
    CHECK(!Has(fromSource, "ERROR"));

    TEST("the header says what the file is");
    {
        okayscript::Program p;
        okayscript::BytecodeInfo info;
        okayscript::ReadBytecode(bytes, p, &info);
        CHECK_EQ((int)info.formatMajor, (int)okayscript::kBytecodeFormatMajor);
        CHECK_EQ((int)info.languageVersion, (int)okayscript::kBytecodeLanguageVersion);
        CHECK_EQ((int)info.valueKind, 1);   // it has a 123L number
        CHECK_EQ(info.sourceName, std::string("prog.okay"));
        CHECK_EQ(info.functions, (std::size_t)3);   // add, gen, counter
        CHECK_EQ(info.classes, (std::size_t)1);
        CHECK_EQ(info.lambdas, (std::size_t)2);
        CHECK_EQ(info.bytes, bytes.size());
        CHECK(p.fromBytecode);
        CHECK(p.top.empty());                 // no syntax tree: only bytecode
        CHECK(okayscript::HasTopLevel(p));
        CHECK(p.functions.at("add").body.empty());
        CHECK(p.functions.at("add").HasDefault(1));
        CHECK(!p.functions.at("add").HasDefault(0));
        CHECK_EQ(okayscript::BytecodeSourceName(bytes), std::string("prog.okay"));
        okayscript::Program q;
        okayscript::ReadBytecode(Compile("print(1)"), q, &info);
        CHECK_EQ((int)info.valueKind, 0);
    }
    TEST("a file compiled for the typed number model (okayscript --compile) keeps its literals' types; value kind 2");
    {
        const char* src = "long a = 5000000000\nprint(a * 3)\nprint(7 / 2)\nprint(0.1 + 0.2)\nprint('x')\n";
        std::string typedBytes;
        {
            okayscript::detail::TypedNumbersScope on(true);
            okayscript::Program p;
            okayscript::ParseSource(src, p);
            typedBytes = okayscript::WriteBytecode(p, "typed.okay");
        }
        okayscript::Program p;
        okayscript::BytecodeInfo info;
        okayscript::ReadBytecode(typedBytes, p, &info);
        CHECK_EQ((int)info.valueKind, 2);
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        CHECK_EQ(oktest::Run(typedBytes, &in), std::string("15000000000\n3\n0.30000000000000004\nx\n"));
        // with the model off, a file keeps the engine's kinds (an `int` declaration is KInt, as before 2026-12-08)
        // and no types on its literals
        CHECK(Compile(src) != typedBytes);
        okayscript::Program q;
        okayscript::ReadBytecode(Compile("int n = 3\nprint(n)"), q, &info);
        CHECK_EQ((int)info.valueKind, 0);
        int kinds = 0;
        for (const okayscript::Instr& i : q.topCode->code) {
            if (i.op == okayscript::Op::DefineTyped) { CHECK_EQ(i.b, (int)okayscript::KInt); ++kinds; }
            if (i.op == okayscript::Op::PushInt || i.op == okayscript::Op::PushReal) CHECK(false);
        }
        CHECK_EQ(kinds, 1);
    }
    TEST("a struct stays a value from a bytecode file (format 1.3: the class's struct byte and copy_value)");
    {
        const char* src = "struct P {\n    public long x\n}\nclass C {\n    public long x\n}\n"
                          "var a = P { x = 1 }\nvar b = a\nb.x = 2\nprint(a.x)\n"
                          "var c = C { x = 1 }\nvar d = c\nd.x = 2\nprint(c.x)\n";
        std::string typedBytes;
        {
            okayscript::detail::TypedNumbersScope on(true);
            okayscript::Program p;
            okayscript::ParseSource(src, p);
            CHECK(p.classes.at("P").isStruct);
            CHECK(!p.classes.at("C").isStruct);
            typedBytes = okayscript::WriteBytecode(p, "structs.okay");
        }
        okayscript::Program p;
        okayscript::BytecodeInfo info;
        okayscript::ReadBytecode(typedBytes, p, &info);
        CHECK_EQ((int)info.formatMinor, (int)okayscript::kBytecodeFormatMinor);
        CHECK(p.classes.at("P").isStruct);
        CHECK(!p.classes.at("C").isStruct);
        int copies = 0;
        for (const okayscript::Instr& i : p.topCode->code) if (i.op == okayscript::Op::CopyValue) ++copies;
        // `var b = a`, `var d = c` and the two arguments `a.x`, `c.x` (only a struct object is copied when it runs)
        CHECK_EQ(copies, 4);
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        CHECK_EQ(oktest::Run(typedBytes, &in), std::string("1\n2\n"));
        // the engine's rules compile no copies
        okayscript::Program q;
        okayscript::ReadBytecode(Compile(src), q, &info);
        for (const okayscript::Instr& i : q.topCode->code) CHECK(i.op != okayscript::Op::CopyValue);
    }
    TEST("a generic struct's method marks its `T x` and `-> T` with its struct's type parameter (design note 213)");
    {
        const char* src = "struct Box<T> {\n    public T v\n    public function Set(ref this, T x) {\n        v = x\n    }\n"
                          "    public function Plus(this, T d) -> T {\n        return v + d\n    }\n}\n"
                          "var c = Box<double> { v = 1.5 }\nc.Set(2)\nprint(c.v)\nprint(c.Plus(1) / 2)\n";
        std::string typedBytes;
        {
            okayscript::detail::TypedNumbersScope on(true);
            okayscript::Program p;
            okayscript::ParseSource(src, p);
            typedBytes = okayscript::WriteBytecode(p, "boxes.okay");
        }
        okayscript::Program p;
        okayscript::BytecodeInfo info;
        okayscript::ReadBytecode(typedBytes, p, &info);   // a mark of the struct's type parameter is read (it was refused)
        CHECK_EQ(p.classes.at("Box").methods.at("Plus").decl.resultTypeParam, (signed char)0);
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        CHECK_EQ(oktest::Run(typedBytes, &in), std::string("2.0\n1.5\n"));
    }
    TEST("a parameter's and a field's list item type survive a bytecode file (format 1.3, design note 131)");
    {
        const char* src = "class Bag {\n    public List<long> items\n}\n"
                          "function Sum(List<long> xs) -> long {\n    return xs[0] + xs[1]\n}\n"
                          "print(Sum([2147483647, 1]))\nvar b = Bag { items = [2147483647, 2] }\nprint(b.items[0] + b.items[1])\n";
        std::string typedBytes;
        {
            okayscript::detail::TypedNumbersScope on(true);
            okayscript::Program p;
            okayscript::ParseSource(src, p);
            typedBytes = okayscript::WriteBytecode(p, "items.okay");
        }
        okayscript::Program p;
        okayscript::ReadBytecode(typedBytes, p);
        CHECK_EQ((int)p.functions.at("Sum").paramItems.size(), 1);
        CHECK_EQ((int)p.functions.at("Sum").paramItems[0], (int)okayscript::CollectionItems(okayscript::KI64, false));
        CHECK_EQ((int)p.classes.at("Bag").fields.at(0).items, (int)okayscript::CollectionItems(okayscript::KI64, false));
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        CHECK_EQ(oktest::Run(typedBytes, &in), std::string("2147483648\n2147483649\n"));
    }
    TEST("`ref this`, a lambda's parameter types and place_guard survive a bytecode file (format 1.4, design notes 134-135)");
    {
        const char* src = "struct P {\n    public long x\n    public function Bump(ref this) { x = x + 1 }\n}\n"
                          "var f = (long n, List<long> ys) => n + ys[0]\nList<long> big = [2147483647]\n"
                          "print(f(1, big))\nfunction Change(P p) {\n    p.Bump()\n}\nChange(P { x = 1 })\n";
        std::string typedBytes;
        {
            okayscript::detail::TypedNumbersScope on(true);
            okayscript::Program p;
            okayscript::ParseSource(src, p);
            typedBytes = okayscript::WriteBytecode(p, "guard.okay");
        }
        okayscript::Program p;
        okayscript::ReadBytecode(typedBytes, p);
        CHECK(p.classes.at("P").methods.at("Bump").decl.refThis);
        bool guard = false;
        for (const okayscript::Instr& i : p.functions.at("Change").code->code) guard = guard || i.op == okayscript::Op::PlaceGuard;
        CHECK(guard);
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        const std::string got = oktest::Run(typedBytes, &in);
        CHECK(got.find("2147483648\nERROR runtime 9: error OS2006: `p` is a parameter") == 0);
    }
    TEST("a `T?` parameter's and field's byte survive a bytecode file (format 1.5, design note 138)");
    {
        const char* src = "struct S {\n    public long? best\n}\nfunction Show(long? v) {\n    print(v)\n}\n"
                          "Show(4)\nShow(None)\nS s = S { best = 3 }\nprint(s.best)\nShow(\"a\")\n";
        std::string typedBytes;
        {
            okayscript::detail::TypedNumbersScope on(true);
            okayscript::Program p;
            okayscript::ParseSource(src, p);
            typedBytes = okayscript::WriteBytecode(p, "opt.okay");
        }
        okayscript::Program p;
        okayscript::ReadBytecode(typedBytes, p);
        CHECK_EQ((int)p.functions.at("Show").paramItems.at(0), (int)(okayscript::kOptionalItems | okayscript::KI64));
        CHECK_EQ((int)p.classes.at("S").fields.at(0).items, (int)(okayscript::kOptionalItems | okayscript::KI64));
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        const std::string got = oktest::Run(typedBytes, &in);
        CHECK(got.find("Has(4)\nNone\nHas(3)\nERROR runtime 11: expected long?, found text") == 0);
    }
    TEST("a `List<T?>` parameter's item byte survives a bytecode file (format 1.6, design note 192)");
    {
        const char* src = "function Show(List<long?> xs) {\n    print(xs)\n}\nShow([4, None])\n";
        std::string typedBytes;
        {
            okayscript::detail::TypedNumbersScope on(true);
            okayscript::Program p;
            okayscript::ParseSource(src, p);
            typedBytes = okayscript::WriteBytecode(p, "optlist.okay");
        }
        okayscript::Program p;
        okayscript::ReadBytecode(typedBytes, p);
        CHECK_EQ((int)p.functions.at("Show").paramItems.at(0), (int)(0x40 | okayscript::kOptionalListItems | okayscript::KI64));
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        CHECK_EQ(oktest::Run(typedBytes, &in), std::string("[Has(4), None]\n"));
    }
    TEST("`ref` parameters survive a bytecode file (format 1.5, design note 139)");
    {
        const std::string b = Compile("function Bump(int a, ref int n) {\n  n += a\n}\nvar x = 1\nBump(2, ref x)\nprint(x)\n");
        okayscript::Program p;
        okayscript::ReadBytecode(b, p);
        CHECK_EQ(p.functions.at("Bump").paramRef.size(), (std::size_t)2);
        CHECK(!p.functions.at("Bump").IsRefParam(0) && p.functions.at("Bump").IsRefParam(1));
        CHECK_EQ(RunText(b), std::string("3\n"));
    }
    TEST("a Get method's `ref` result survives a bytecode file (format 1.8, design note 197)");
    {
        const std::string b = Compile("struct C {\n    public List<long> v\n    public function Get(this, unsigned long i) -> ref long { return v[i] }\n}\n"
                                      "var xs = List<long>()\nxs.Add(4)\nvar c = C(xs)\nprint(c.Get(0))\n");
        okayscript::Program p;
        okayscript::ReadBytecode(b, p);
        CHECK(p.classes.at("C").methods.at("Get").decl.refResult);
        CHECK(!p.classes.at("C").methods.at("Get").decl.refThis);
        CHECK_EQ(RunText(b), std::string("4\n"));
    }
    TEST("type parameters survive a bytecode file (format 1.7, design note 153)");
    {
        const char* src = "function Max<T: Ordered>(T a, T b) -> T {\n    if (a > b) return a\n    return b\n}\n"
                          "struct Box<T> {\n    public T v\n}\nprint(Max(2, 5))\nvar b = Box<double> { v = 3 }\nprint(b.v)\nprint(Max(1, \"x\"))\n";
        std::string typedBytes;
        {
            okayscript::detail::TypedNumbersScope on(true);
            okayscript::Program p;
            okayscript::ParseSource(src, p);
            typedBytes = okayscript::WriteBytecode(p, "gen.okay");
        }
        okayscript::Program p;
        okayscript::ReadBytecode(typedBytes, p);
        const okayscript::FunctionDecl& mx = p.functions.at("Max");
        CHECK_EQ(mx.typeParams.size(), (std::size_t)1);
        CHECK_EQ(mx.typeParams.at(0).constraint, std::string("Ordered"));
        CHECK_EQ((int)mx.paramTypeParam.at(1), 0);
        CHECK_EQ((int)mx.resultTypeParam, 0);
        CHECK_EQ((int)p.classes.at("Box").fields.at(0).typeParam, 0);
        CHECK_EQ(p.classes.at("Box").typeParams.size(), (std::size_t)1);
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        const std::string got = oktest::Run(typedBytes, &in);
        CHECK(got.find("5\n3.0\nERROR runtime 11: error OS2002: expected string_view, found int") == 0);
    }
    TEST("loaded chunks hold the same instructions as compiled ones");
    {
        okayscript::Program src;
        okayscript::ParseSource(kProgram, src);
        okayscript::CompileProgram(src);
        okayscript::Program loaded;
        okayscript::ReadBytecode(bytes, loaded);
        CHECK_EQ(okayscript::Disassemble(*loaded.topCode), okayscript::Disassemble(*src.topCode));
        CHECK_EQ(okayscript::Disassemble(*loaded.functions.at("gen").code), okayscript::Disassemble(*src.functions.at("gen").code));
        CHECK(loaded.functions.at("gen").code->generator);
    }
    TEST("the same program always gives the same bytes (no lambdas: their numbers are per process)");
    CHECK_EQ(Compile("function f(a) { return a * 2 }\nclass P { public int x = 1; }\nprint(f(2))"),
             Compile("function f(a) { return a * 2 }\nclass P { public int x = 1; }\nprint(f(2))"));
    TEST("an empty program");
    CHECK_EQ(RunText(Compile("")), std::string());
    TEST("a syntax error stops the compile");
    {
        std::string err;
        try { Compile("print(("); } catch (const okayscript::SyntaxError& e) { err = e.what(); }
        CHECK(!err.empty());
    }

    // ---- Refusals: a plain message, never a crash ----
    TEST("not bytecode");
    CHECK(Has(RefusalOf("print(1)"), "not an OkayScript bytecode file"));
    CHECK(Has(RefusalOf(bytes.substr(0, 20)), "not an OkayScript bytecode file"));
    TEST("an older or newer file format is refused with what to do");
    {
        std::string b = bytes;
        PutU16(b, 8, 0);
        FixChecksum(b);
        const std::string why = RefusalOf(b);
        const std::string minor = std::to_string(okayscript::kBytecodeFormatMinor);
        CHECK(Has(why, "file format 0." + minor));
        CHECK(Has(why, "compile the script again from its source"));
        PutU16(b, 8, okayscript::kBytecodeFormatMajor + 1);
        FixChecksum(b);
        CHECK(Has(RefusalOf(b), "file format 2." + minor));
    }
    TEST("another language version is refused");
    {
        std::string b = bytes;
        PutU16(b, 12, okayscript::kBytecodeLanguageVersion + 1);
        FixChecksum(b);
        CHECK(Has(RefusalOf(b), "compiled for OkayScript language version 4"));
    }
    TEST("a newer minor version still loads");
    {
        std::string b = bytes;
        PutU16(b, 10, okayscript::kBytecodeFormatMinor + 3);
        FixChecksum(b);
        CHECK_EQ(RefusalOf(b), std::string("accepted"));
    }
    TEST("unknown flags are refused");
    {
        std::string b = bytes;
        b[16] = 1;
        FixChecksum(b);
        CHECK(Has(RefusalOf(b), "unknown flags"));
    }
    TEST("a damaged byte fails the checksum");
    {
        std::string b = bytes;
        b[b.size() / 2] = (char)(b[b.size() / 2] ^ 0x10);
        CHECK(Has(RefusalOf(b), "checksum"));
    }
    TEST("a cut file and extra bytes are refused");
    CHECK(Has(RefusalOf(bytes.substr(0, bytes.size() - 7)), "cut short or extra bytes"));
    CHECK(Has(RefusalOf(bytes + "xx"), "cut short or extra bytes"));
    TEST("an unknown required section is refused; an unknown optional one is skipped");
    {
        auto withSection = [&](const char tag[4]) {
            std::string b = bytes;
            std::string extra(tag, 4);
            extra += std::string("\x03\x00\x00\x00", 4) + "abc";
            b += extra;
            const std::uint32_t len = (std::uint32_t)(b.size() - okayscript::kBytecodeHeaderSize);
            for (int i = 0; i < 4; ++i) b[24 + (std::size_t)i] = (char)((len >> (8 * i)) & 0xFF);
            const std::uint32_t n = 8;   // sections
            for (int i = 0; i < 4; ++i) b[20 + (std::size_t)i] = (char)((n >> (8 * i)) & 0xFF);
            FixChecksum(b);
            return b;
        };
        CHECK(Has(RefusalOf(withSection("XTRA")), "a section this program does not know (XTRA)"));
        const std::string skip = withSection("note");
        CHECK_EQ(RefusalOf(skip), std::string("accepted"));
        CHECK_EQ(RunText(skip), fromSource);
    }
    TEST("a refused file reaches the host as a syntax error (nothing runs)");
    {
        std::string b = bytes;
        b[40] = (char)(b[40] ^ 1);
        CHECK(Has(RunText(b), "ERROR syntax 0: bytecode: the checksum does not match"));
    }

    // ---- The verifier on hand-made chunks ----
    TEST("verifier: good code passes");
    CHECK_EQ(VerifyCode({I(Op::PushNum), I(Op::Pop), I(Op::End)}), std::string());
    TEST("verifier: stack underflow");
    CHECK(Has(VerifyCode({I(Op::Pop), I(Op::End)}), "too few values"));
    TEST("verifier: stack overflow past maxStack");
    CHECK(Has(VerifyCode({I(Op::PushNum), I(Op::PushNum), I(Op::End)}, 1), "past the chunk's stack size"));
    TEST("verifier: jump out of the code");
    CHECK(Has(VerifyCode({I(Op::Jump, 9), I(Op::End)}), "jump target 9 is out of range"));
    TEST("verifier: running off the end");
    CHECK(Has(VerifyCode({I(Op::PushNum), I(Op::Pop)}), "runs off its end"));
    TEST("verifier: paths that disagree on the stack height");
    CHECK(Has(VerifyCode({I(Op::PushBool), I(Op::JumpIfFalse, 3), I(Op::PushNum), I(Op::End)}), "disagree on the stack height"));
    TEST("verifier: a string index out of range");
    CHECK(Has(VerifyCode({I(Op::PushStr, 0, 7), I(Op::Pop), I(Op::End)}), "string 7 is out of range"));
    TEST("verifier: appending to a value not known to be text");
    CHECK(Has(VerifyCode({I(Op::PushNum), I(Op::AppendLit, 0, 0), I(Op::Pop), I(Op::End)}), "not known to be text"));
    CHECK_EQ(VerifyCode({I(Op::PushStr, 0, 0), I(Op::AppendLit, 0, 1), I(Op::Pop), I(Op::End)}), std::string());
    TEST("verifier: text knowledge is dropped where paths with and without text meet");
    CHECK(Has(VerifyCode({I(Op::PushBool), I(Op::JumpIfFalse, 4), I(Op::PushStr, 0, 0), I(Op::Jump, 5), I(Op::PushNum),
                          I(Op::AppendLit, 0, 0), I(Op::Pop), I(Op::End)}), "not known to be text"));
    TEST("verifier: no slots in top-level code");
    CHECK(Has(VerifyCode({I(Op::PushNum), I(Op::DefineSlot, 0, 0), I(Op::End)}), "slot 0 is out of range"));
    TEST("verifier: a try end with no try open");
    CHECK(Has(VerifyCode({I(Op::TryEnd), I(Op::End)}), "no try handler is open"));
    CHECK(Has(VerifyCode({I(Op::TryPop, 2), I(Op::End)}), "more try handlers than are open"));
    TEST("verifier: an unknown op");
    {
        okayscript::Instr bad = I(Op::End);
        bad.op = (Op)200;
        CHECK(Has(VerifyCode({bad}), "unknown op"));
    }
    TEST("verifier: a map with fewer keys than values");
    {
        okayscript::Chunk c;
        c.code = {I(Op::PushNum), I(Op::PushNum), I(Op::MakeMap, 2, 0), I(Op::Pop), I(Op::End)};
        c.maxStack = 2;
        c.lists = {{"only"}};
        CHECK(Has(okayscript::VerifyChunk(c, okayscript::ChunkRole::TopLevel), "key list is shorter"));
    }
    TEST("verifier: a parameter with neither a slot nor a box");
    {
        okayscript::Chunk c;
        c.code = {I(Op::End)};
        c.paramSlot = {-1};
        CHECK(Has(okayscript::VerifyChunk(c, okayscript::ChunkRole::Function, {"p"}), "neither a slot nor a place"));
        c.boxNames = {"p"};
        CHECK_EQ(okayscript::VerifyChunk(c, okayscript::ChunkRole::Function, {"p"}), std::string());
        CHECK(Has(okayscript::VerifyChunk(c, okayscript::ChunkRole::Function, {}), "don't match its parameters"));
    }
    TEST("verifier: a catch handler's stack height");
    CHECK_EQ(VerifyCode({I(Op::TryBegin, 3), I(Op::TryEnd), I(Op::End), I(Op::End)}), std::string());
    {
        okayscript::Instr tb = I(Op::TryBegin, 4);
        tb.b = 1;   // the catch pushes the error: the handler starts one value higher
        CHECK_EQ(VerifyCode({tb, I(Op::TryEnd), I(Op::PushNull), I(Op::Jump, 4), I(Op::Pop), I(Op::End)}), std::string());
        tb.a = 3;
        CHECK(Has(VerifyCode({tb, I(Op::TryEnd), I(Op::Jump, 3), I(Op::Pop), I(Op::End)}), "disagree on the stack height"));
    }
    TEST("verifier: every chunk the compiler makes passes (the recorded programs: test_vm)");
    {
        okayscript::Program src;
        okayscript::ParseSource(kProgram, src);
        okayscript::CompileProgram(src);
        CHECK_EQ(okayscript::VerifyChunk(*src.topCode, okayscript::ChunkRole::TopLevel), std::string());
        const auto& add = src.functions.at("add");
        CHECK_EQ(okayscript::VerifyChunk(*add.code, okayscript::ChunkRole::Function, add.params), std::string());
    }
    TEST("a chunk changed after compiling is refused by the loader with the verifier's reason");
    {
        okayscript::Program p;
        okayscript::ParseSource("var a = 1\nprint(a)", p);
        okayscript::CompileProgram(p);
        auto bad = std::make_shared<okayscript::Chunk>(*p.topCode);
        bad->code.insert(bad->code.begin(), I(Op::Pop));   // pops an empty stack (and shifts every jump)
        p.topCode = bad;
        const std::string why = RefusalOf(okayscript::WriteBytecode(p, "bad.okay"));
        CHECK(Has(why, "chunk 0: instruction 0 (pop): the stack has too few values"));
    }

    // ---- VM2: limits, each a LimitError with a line ----
    TEST("instruction budget");
    {
        okayscript::Limits l;
        l.maxInstructions = 1000;
        l.maxLoopIterations = 0;
        const std::string r = RunText("var n = 0\nwhile (true) {\n  n++\n}", &l);
        CHECK(Has(r, "ERROR runtime "));
        CHECK(Has(r, "ran out of its instruction budget"));
        CHECK(!Has(r, "ERROR runtime 0:"));   // it has a line
        // a catch can't keep it going: the handler's first instruction is over the budget too
        const std::string caught = RunText("try { while (true) { } } catch (e) { print(\"caught\"); }", &l);
        CHECK(Has(caught, "instruction budget"));
        CHECK(!Has(caught, "caught\n"));
        // enough budget: runs to the end, and the same from bytecode
        l.maxInstructions = 100000;
        CHECK_EQ(RunText("var s = 0\nfor (var i = 0; i < 100; i++) { s += i }\nprint(s)", &l), std::string("4950\n"));
        l.maxInstructions = 500;
        CHECK(Has(RunText(Compile("var n = 0\nwhile (true) {\n  n++\n}"), &l), "instruction budget"));
    }
    TEST("the instruction budget is per run, and counts called functions");
    {
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().maxInstructions = 2000;
        std::ostringstream out;
        in.SetOutput(&out);
        in.Run("function spin(n) { var t = 0; for (var i = 0; i < n; i++) { t += i } return t }");
        CHECK_EQ(in.Call("spin", {okayscript::Value{10.0f}}).AsFloat(), 45.0f);
        CHECK_EQ(in.Call("spin", {okayscript::Value{10.0f}}).AsFloat(), 45.0f);   // a new budget for each call
        bool stopped = false;
        try { in.Call("spin", {okayscript::Value{100000.0f}}); } catch (const okayscript::LimitError& e) {
            stopped = e.kind == okayscript::LimitError::Kind::Instructions;
        }
        CHECK(stopped);
        CHECK_EQ(okayscript::Budgets().instructions, -1LL);   // put back after the run
        CHECK_EQ(in.Call("spin", {okayscript::Value{3.0f}}).AsFloat(), 3.0f);
    }
    TEST("memory limit (the host's meter)");
    {
        static std::size_t fakeHeap = 0;
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.Define("grow", [](okayscript::Args&) { fakeHeap += 1000; return okayscript::Value{}; });
        in.GetLimits().maxMemoryBytes = 10000;
        in.GetLimits().memoryMeter = [] { return fakeHeap; };
        fakeHeap = 50000;   // the limit counts from where the run starts
        std::string msg;
        okayscript::LimitError::Kind kind = okayscript::LimitError::Kind::Steps;
        try { in.Run("var i = 0\nwhile (true) { grow(); i++ }"); } catch (const okayscript::LimitError& e) { msg = e.what(); kind = e.kind; }
        CHECK(kind == okayscript::LimitError::Kind::Memory);
        CHECK_EQ(msg, std::string("the script used more than 10000 bytes of memory and was stopped"));
        CHECK(fakeHeap > 60000 && fakeHeap <= 62000);
        CHECK(okayscript::Budgets().meter == nullptr);
    }
    TEST("call depth and loop limits are LimitErrors with their old messages");
    {
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().maxCallDepth = 30;
        in.GetLimits().maxLoopIterations = 100;
        std::string m1, m2;
        okayscript::LimitError::Kind k1 = okayscript::LimitError::Kind::Steps, k2 = k1;
        try { in.Run("function f(n) { return f(n + 1) }\nf(0)"); } catch (const okayscript::LimitError& e) { m1 = e.what(); k1 = e.kind; }
        try { in.Run("while (true) { }"); } catch (const okayscript::LimitError& e) { m2 = e.what(); k2 = e.kind; }
        CHECK(k1 == okayscript::LimitError::Kind::CallDepth);
        CHECK_EQ(m1, std::string("f() calls itself too deeply (endless recursion?)"));
        CHECK(k2 == okayscript::LimitError::Kind::LoopIterations);
        CHECK_EQ(m2, std::string("while loop exceeded iteration limit"));
    }
    TEST("step budget");
    {
        okayscript::StepBudget() = 50;
        okayscript::Limits l;
        l.maxLoopIterations = 0;
        const std::string r = RunText("while (true) { }", &l);
        okayscript::StepBudget() = -1;
        CHECK(Has(r, "ERROR runtime"));
        CHECK(Has(r, "step budget"));
    }
    TEST("errors carry the file");
    {
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        std::string file;
        try { in.Run("nope()", "game/player.okay"); } catch (const okayscript::RuntimeError& e) { file = e.file; }
        CHECK_EQ(file, std::string("game/player.okay"));
    }
    TEST("a file compiled before the C++-style type names still runs its casts the same (old words renamed on load)");
    {
        // Made as a file from 2026-12-03 would be: the cast word `short` in the strings table becomes `ulong` (the same
        // length), which the compiler wrote for `(ulong)x` then. It must still take the 64-bit path of `unsigned long`.
        std::string b = Compile("print((short)\"12345678901\")");
        CHECK_EQ(RunText(b), std::string("12345678848\n"));   // `short`: the whole-number path of the float value
        const std::size_t at = b.find("short");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) {
            b.replace(at, 5, "ulong");
            FixChecksum(b);
            CHECK_EQ(RefusalOf(b), std::string("accepted"));
            CHECK_EQ(RunText(b), RunText("print((unsigned long)\"12345678901\")"));
            CHECK_EQ(RunText(b), std::string("12345678901\n"));
        }
    }

    TEST_RESULT();
}
