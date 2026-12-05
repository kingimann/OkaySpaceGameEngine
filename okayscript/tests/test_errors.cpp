// Syntax and runtime errors: the right kind and the right line, including errors deep inside function calls, loops,
// lambdas and interpolated strings, and that an error leaves the interpreter usable.
#include "TestKit.hpp"

using oktest::Run;
using okayscript::Interpreter;

int main() {
    TEST("syntax errors stop the program before anything runs");
    CHECK_EQ(Run("print(\"never printed\")\nvar x = ;"), std::string("ERROR syntax 2: parse error: unexpected ';'"));
    CHECK_EQ(Run("print(1)\nwhile (true {\n}"), std::string("ERROR syntax 2: parse error: expected ')', got '{'"));
    CHECK_EQ(Run("print(1)\nprint(2 3)"), std::string("ERROR syntax 2: parse error: expected ')', got number"));
    CHECK_EQ(Run("\n\n\nvar s = \"unterminated"), std::string("ERROR syntax 4: unterminated string"));
    CHECK_EQ(Run("function f() {\n  return 1\n}\nfunction g( {\n}"), std::string("ERROR syntax 4: parse error: expected parameter, got '{'"));

    TEST("runtime errors carry the line of the statement that failed");
    CHECK_EQ(Run("print(1)\nprint(2)\nmissing(3)\nprint(4)"), std::string("1\n2\nERROR runtime 3: call to undefined function 'missing'"));
    CHECK_EQ(Run("function a() {\n  b()\n}\nfunction b() {\n  var x = 1\n  nope(x)\n}\na()"),
             std::string("ERROR runtime 6: call to undefined function 'nope'"));   // the innermost line, not the caller's
    CHECK_EQ(Run("var i = 0\nwhile (i < 5) {\n  i++\n  if (i == 3)\n    throw \"three\"\n}"), std::string("ERROR runtime 5: three"));
    CHECK_EQ(Run("var f = x => {\n  return x.Nope()\n}\nf(1)"), std::string("ERROR runtime 2: 'Nope' isn't a method of x (a number)"));
    CHECK_EQ(Run("var xs = [1]\n\nprint(xs[0].Bogus)"), std::string("ERROR runtime 3: no property 'Bogus' on this value"));
    CHECK_EQ(Run("var xs = [1]\n\nprint((xs).Bogus)"), std::string("ERROR runtime 3: no property 'Bogus' on this value"));
    CHECK_EQ(Run("var xs = [1]\nprint(xs.Bogus)"), std::string("0\n"));   // a dotted name nobody knows reads as 0 (engine rule)
    CHECK_EQ(Run("var xs = [1]\nxs.Explode()"), std::string("ERROR runtime 2: 'Explode' isn't a method of xs (a list)"));
    CHECK_EQ(Run("function f(a) { }\nf(b: 1)"), std::string("ERROR runtime 2: f() has no parameter 'b'"));
    CHECK_EQ(Run("function down(n) {\n  return down(n + 1)\n}\ndown(0)"),
             std::string("ERROR runtime 2: down() calls itself too deeply (endless recursion?)"));
    CHECK_EQ(Run("var s = 1\nprint($\"value {s.Nope()}\")"), std::string("ERROR runtime 2: 'Nope' isn't a method of s (a number)"));
    CHECK_EQ(Run("int n = 1\nfunction f() {\n  n = \"x\"\n}\nf()"), std::string("ERROR runtime 3: 'n' is an int, so it can't hold text (use int.Parse(text))"));

    TEST("the loop limit is a runtime error (when set)");
    {
        Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().maxLoopIterations = 100;
        CHECK_EQ(Run("var n = 0\nwhile (true) n++", &in), std::string("ERROR runtime 2: while loop exceeded iteration limit"));
        in.GetLimits().maxLoopIterations = 0;   // 0 = no limit
        CHECK_EQ(Run("var n = 0\nwhile (n < 2000000) n++\nprint(n)", &in), std::string("2000000\n"));
    }
    TEST("after an error the interpreter still works, with globals kept");
    {
        Interpreter in;
        okayscript::InstallStandardLibrary(in);
        CHECK_EQ(Run("var kept = 5\nfunction f() { var local = 1; boom() }\nf()", &in), std::string("ERROR runtime 2: call to undefined function 'boom'"));
        CHECK_EQ(in.Rt().scopes.size(), (std::size_t)1);   // the failed call's scope was removed
        CHECK_EQ(Run("print(kept, local)", &in), std::string("5 0\n"));
        CHECK_EQ(Run("print(", &in), std::string("ERROR syntax 1: parse error: unexpected end of file"));
        CHECK_EQ(Run("print(kept + 1)", &in), std::string("6\n"));
    }
    TEST("a runtime error from C++ Call has the line inside the function");
    {
        Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.Run("function f(x) {\n  if (x > 1)\n    throw \"too big\"\n  return x\n}");
        CHECK_EQ(in.Call("f", {okayscript::Value{1.0}}).AsNumber(), 1.0);
        int line = 0;
        std::string msg;
        try { in.Call("f", {okayscript::Value{5.0}}); } catch (const okayscript::RuntimeError& e) { line = e.line; msg = e.what(); }
        CHECK_EQ(line, 3);
        CHECK_EQ(msg, std::string("too big"));
    }
    TEST("deep nesting is a parse error, not a stack overflow (the editor parses on every key press)");
    {
        auto nested = [](const std::string& open, const std::string& close, int n) {
            std::string src;
            for (int i = 0; i < n; ++i) src += open;
            src += "x = 1";
            for (int i = 0; i < n; ++i) src += close;
            return src;
        };
        const std::string msg = "parse error: blocks nested too deeply (more than 200 levels)";
        auto err = oktest::Run(nested("{ ", " }", 4000));   // a bare { } reads as a list initializer: the expression cap
        CHECK(err.find("parse error: expression nested too deeply") != std::string::npos);
        err = oktest::Run(nested("if (true) { ", " }", 4000));
        CHECK(err.find(msg) != std::string::npos);
        err = oktest::Run("var f = " + nested("() => { return ", "; }", 4000));
        CHECK(err.find(msg) != std::string::npos);
        err = oktest::Run("var f = " + nested("a => ", "", 4000));
        CHECK(err.find(msg) != std::string::npos);
        err = oktest::Run(nested("namespace N { ", " }", 4000));
        CHECK(err.find(msg) != std::string::npos);
        CHECK_EQ(oktest::Run(nested("if (true) { ", " }", 150) + "\nprint(x)"), std::string("1\n"));   // 150 levels still run
    }

    TEST("FormatError: file:line: message");
    CHECK_EQ(okayscript::FormatError("game.okay", okayscript::RuntimeError("boom", 7)), std::string("game.okay:7: boom"));
    CHECK_EQ(okayscript::FormatError("game.okay", okayscript::RuntimeError("boom", 0)), std::string("game.okay: boom"));
    TEST("the old type names are errors that name the new one, at their line and column (rule 19g)");
    CHECK_EQ(Run("print(1)\ni32 n = 5"), std::string("ERROR syntax 2: `i32` is not a type in OkayScript any more: write `int`"));
    CHECK_EQ(Run("u8 b = 1"), std::string("ERROR syntax 1: `u8` is not a type in OkayScript any more: write `unsigned char`"));
    CHECK_EQ(Run("f64 x = 1"), std::string("ERROR syntax 1: `f64` is not a type in OkayScript any more: write `double`"));
    CHECK_EQ(Run("str s = \"a\""), std::string("ERROR syntax 1: `str` is not a type in OkayScript any more: write `string_view`"));
    CHECK_EQ(Run("String s = \"a\""), std::string("ERROR syntax 1: `String` is not a type in OkayScript any more: write `string`"));
    CHECK_EQ(Run("uint n = 1"), std::string("ERROR syntax 1: `uint` is not a type in OkayScript any more: write `unsigned int`"));
    CHECK_EQ(Run("usize n = 1"), std::string("ERROR syntax 1: `usize` is not a type in OkayScript any more: write `unsigned long`"));
    CHECK_EQ(Run("decimal d = 1"), std::string("ERROR syntax 1: `decimal` is not a type in OkayScript any more: write `double`"));
    CHECK_EQ(Run("function f(byte b) { }"), std::string("ERROR syntax 1: `byte` is not a type in OkayScript any more: write `unsigned char`"));
    CHECK_EQ(Run("function F() -> ulong { return 1 }"), std::string("ERROR syntax 1: `ulong` is not a type in OkayScript any more: write `unsigned long`"));
    CHECK_EQ(Run("var x = 300\nprint((ushort)x)"), std::string("ERROR syntax 2: `ushort` is not a type in OkayScript any more: write `unsigned short`"));
    CHECK_EQ(Run("var xs = new List<i64>()"), std::string("ERROR syntax 1: `i64` is not a type in OkayScript any more: write `long`"));
    CHECK_EQ(Run("List<sbyte> xs = new List<int>()"), std::string("ERROR syntax 1: `sbyte` is not a type in OkayScript any more: write `signed char`"));
    CHECK_EQ(Run("var b = 1 is u32"), std::string("ERROR syntax 1: `u32` is not a type in OkayScript any more: write `unsigned int`"));
    CHECK_EQ(Run("class P {\n  public f32 x = 0\n}"), std::string("ERROR syntax 2: `f32` is not a type in OkayScript any more: write `float`"));
    {
        Interpreter in;
        int line = 0, column = 0;
        try { in.Run("var a = 1\nconst  isize n = 2"); } catch (const okayscript::ScriptError& e) { line = e.line; column = e.column; }
        CHECK_EQ(line, 2);
        CHECK_EQ(column, 8);   // the old word itself
    }
    TEST("C++ spellings OkayScript does not have are errors that say what to write");
    CHECK_EQ(Run("unsigned n = 1"), std::string("ERROR syntax 1: `unsigned` needs `char`, `short`, `int` or `long` after it (`unsigned int`)"));
    CHECK_EQ(Run("signed int n = 1"), std::string("ERROR syntax 1: `signed` goes only before `char` in OkayScript (`signed char`): `short`, `int` and `long` are signed already"));
    CHECK_EQ(Run("long long n = 1"), std::string("ERROR syntax 1: `long long` is not a type in OkayScript: write `long` (it is 64 bits already)"));
    CHECK_EQ(Run("long double d = 1"), std::string("ERROR syntax 1: `long double` is not a type in OkayScript: write `double`"));
    CHECK_EQ(Run("short int s = 1"), std::string("ERROR syntax 1: `short int` is not a type in OkayScript: write `short`"));
    CHECK_EQ(Run("print((unsigned)5)"), std::string("ERROR syntax 1: `unsigned` needs `char`, `short`, `int` or `long` after it (`unsigned int`)"));
    TEST("the old words are still fine as names and in text");
    CHECK_EQ(Run("var str = \"i32 u8\"\nvar byte = 2\nprint(str, byte, to_str(3))"), std::string("i32 u8 2 3\n"));

    TEST_RESULT();
}
