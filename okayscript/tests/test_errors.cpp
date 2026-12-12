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
        auto err = oktest::Run(nested("{ ", " }", 4000));   // a bare { } is a block (design note 192): the block cap
        CHECK(err.find(msg) != std::string::npos);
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

    TEST("with Limits::unknownNamesAreErrors (the okayscript command line), a name nothing declared is an error");
    {
        Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().unknownNamesAreErrors = true;
        CHECK_EQ(Run("print(1)\nprint(nope)", &in),
                 std::string("1\nERROR runtime 2: unknown name `nope`: nothing called that is declared here (declare it first, such as `var nope = 0`)"));
        CHECK_EQ(Run("var a = 2\nvar b\nprint(a, b, null)", &in), std::string("2 0 0\n"));   // declared (even unset), and null
        CHECK_EQ(Run("count = 3\nprint(count)", &in), std::string("3\n"));   // assigning makes a global, as before
        CHECK_EQ(Run("class P {\n  public int x = 1\n  public function Get(this) -> int {\n    return x + y\n  }\n}\nprint(new P().Get())", &in),
                 std::string("ERROR runtime 4: unknown name `y`: nothing called that is declared here (declare it first, such as `var y = 0`)"));
        CHECK_EQ(Run("class P {\n  public int x = 4\n  public function Get(this) -> int {\n    return x\n  }\n}\nprint(new P().Get())", &in),
                 std::string("4\n"));   // a field read in a method is declared
        CHECK_EQ(Run("function Add(a, b) {\n  return a + b\n}\nvar f = Add", &in),
                 std::string("ERROR runtime 4: `Add` is a function: a script can't use a function as a value yet; call it (`Add(..)`) or wrap the call in a lambda, such as `(x) => Add(x)`"));
        // `return try Div(a, 0)` once returned 0 and never called Div (S-100); since design note 182 it calls Div and
        // passes its error on (the engine's rules: 4 / 0 is 0, no error)
        CHECK_EQ(Run("function Div(a, b) {\n  print(\"called\")\n  return a / b\n}\nfunction F(a) {\n  return try Div(a, 0)\n}\nprint(F(4))", &in),
                 std::string("called\n0\n"));
        CHECK_EQ(Run("int[3] a = [1, 2, 3]\na[0] = 9\nprint(a[0], a[2])", &in), std::string("9 3\n"));   // a fixed-size array type
        CHECK_EQ(Run("import okay.async\nasync function W(x) {\n  return x * 2\n}\nprint(W(4).Wait())", &in),
                 std::string("8\n"));   // the native async library: the VM has it built in
        CHECK_EQ(Run("class Box {\n  public int v = 1\n}\nvar b = Box", &in),
                 std::string("ERROR runtime 4: `Box` is a type, not a value: a script makes one with `new Box(..)`"));
        CHECK_EQ(Run("try {\n  print(missing)\n} catch (e) {\n  print(\"caught\")\n}", &in), std::string("caught\n"));
        int line = 0, column = 0;
        try { in.Run("var a = 1\nprint(a +  zz)"); } catch (const okayscript::ScriptError& e) { line = e.line; column = e.column; }
        CHECK_EQ(line, 2);
        CHECK_EQ(column, 12);   // the name itself, not the statement
    }
    TEST("without it (the engine, the library's default) a name nothing set still reads as 0");
    CHECK_EQ(Run("print(nope)"), std::string("0\n"));

    TEST("an escape the language does not have is an error, as natively (OS1001)");
    CHECK_EQ(Run("print(\"a\\qb\")"), std::string("ERROR syntax 1: unknown escape `\\q` in a string"));
    CHECK_EQ(Run("print($\"a\\q{1}\")"), std::string("ERROR syntax 1: unknown escape `\\q` in a string"));
    CHECK_EQ(Run("print($\"a\\{1}\")"), std::string("ERROR syntax 1: write `{{` or `}}` for a brace in an interpolated string, not a backslash"));
    CHECK_EQ(Run("print(\"\\u{110000}\")"), std::string("ERROR syntax 1: `\\u{110000}` is not a valid character"));
    CHECK_EQ(Run("print(\"\\u263A\")"), std::string("ERROR syntax 1: `\\u` needs {hex digits}, as in \\u{1F600}"));
    CHECK_EQ(Run("print(\"t\\tq\\\"b\\\\s\\'e\\u{263A}\\u{41}\")"), std::string("t\tq\"b\\s'e\xE2\x98\xBA" "A\n"));
    CHECK_EQ(Run("print(len(\"a\\rb\\0c\"))"), std::string("5\n"));
    CHECK_EQ(Run("print($\"{1}\\u{7B}x\\u{7D}\")"), std::string("1{x}\n"));   // a brace from \u{..} is text, not a hole
    {
        Interpreter in;
        int column = 0;
        try { in.Run("var s = \"ab\\q\""); } catch (const okayscript::ScriptError& e) { column = e.column; }
        CHECK_EQ(column, 12);   // the backslash
    }

    TEST("`ref` parameters: the caller's place gets the parameter's last value (design note 139)");
    CHECK_EQ(Run("function Bump(ref int n) {\n  n += 1\n}\nvar a = 1\nBump(ref a)\nprint(a)"), std::string("2\n"));
    CHECK_EQ(Run("function Bump(ref int n) {\n  n += 1\n}\nvar a = 1\nBump(a)"),
             std::string("ERROR runtime 5: error OS2048: `Bump` changes this argument: write `ref` before it"));
    CHECK_EQ(Run("function F(int n) {\n}\nvar a = 1\nF(ref a)"),
             std::string("ERROR runtime 4: error OS2048: this parameter of `F` is not `ref`: leave `ref` out"));
    CHECK_EQ(Run("var f = function (int a, ref string s) {\n}"),
             std::string("ERROR syntax 1: `ref` parameters are for named functions and methods (`function F(ref long n)`): a local function, a function value, a constructor or an operator gets a copy; return the new value instead (`n = F(n)`)"));
    CHECK_EQ(Run("function F(ref) {\n  return ref + 1\n}\nprint(F(1))"), std::string("2\n"));   // `ref` alone is a name
    CHECK_EQ(Run("class C {\n  public int n = 1\n  public function Up(ref this) {\n    n += 1\n  }\n}\nvar c = new C()\nc.Up()\nprint(c.n)"),
             std::string("2\n"));   // `ref this`: a script's objects are shared already

    TEST("a program's variable named like a library builtin is the one called (design note 140)");
    CHECK_EQ(Run("var sum = (a) => a + 1\nprint(sum(1))"), std::string("2\n"));
    CHECK_EQ(Run("function F() {\n  var min = (a, b) => a * b\n  return min(3, 4)\n}\nprint(F())"), std::string("12\n"));
    CHECK_EQ(Run("var abs = 7\nprint(abs(3))"),
             std::string("ERROR runtime 2: 'abs' is a number, not a function, so it can't be called"));

    TEST("`import name` (a module file's import) is refused, not read as a variable");
    CHECK_EQ(Run("import util\nprint(util)"),
             std::string("ERROR syntax 1: `import util` names a module, which `okayscript run` compiles; a script file imports another script by its path: `import \"file.okay\" as name`"));
    // `import okay.<name>`: the library modules the VM has (U-16) are bound; one it lacks is an error naming them
    CHECK_EQ(Run("import okay.math\nprint(1)"), std::string("1\n"));
    CHECK_EQ(Run("import okay.fs\nprint(1)"),
             std::string("ERROR runtime 1: `import okay.fs`: the script VM does not have this library module (it has okay.async, okay.base64, okay.collections, okay.csv, okay.ini, okay.json, okay.log, okay.math, okay.random, okay.sync, okay.text, okay.time, okay.toml); `okayscript run` compiles it"));
    CHECK_EQ(Run("import okay.math as m\nprint(m.Max(2, 7))\nprint(m.Sqroot(2.0))"),
             std::string("7\nERROR runtime 3: `m.Sqroot` is not in okay.math (in the script VM)"));

    // The typed number model (Limits::nativeNumbers, on in `okayscript script`; LANGUAGE_COMPLETENESS U-1). Each
    // expected text is what `okayscript run` prints for the same program (checked by native/tests/both/).
    auto Typed = [](const std::string& src) {
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        return Run(src, &in);
    };
    TEST("blocks are scopes in the typed model: no name hides another, a block's names end with it (design note 144)");
    CHECK_EQ(Typed("long x = 1\nif (x == 1) {\n  long x = 2\n}"),
             std::string("ERROR syntax 3: error OS2004: `x` is already defined (line 1)"));
    CHECK_EQ(Typed("if (true) {\n  long y = 2\n}\nprint(y)"), std::string("ERROR syntax 4: error OS2001: unknown name `y`"));
    CHECK_EQ(Typed("function F(long a) -> long {\n  long a = 2\n  return a\n}"),
             std::string("ERROR syntax 2: error OS2004: `a` is already defined (line 1)"));
    CHECK_EQ(Typed("struct P {\n  public long x = 0\n  public function Get(long x) -> long { return x }\n}"),
             std::string("ERROR syntax 3: error OS2004: `x` is already a field of P"));
    CHECK_EQ(Typed("if (true) {\n  long y = 2\n  print(y)\n}\nif (true) {\n  long y = 3\n  print(y)\n}\nlong g = 1\n"
                   "function F() -> long {\n  long g = 5\n  return g\n}\nprint(F())"), std::string("2\n3\n5\n"));
    // the engine's rules: as before (a second declaration sets the name again; a block's names stay)
    CHECK_EQ(Run("var x = 1\nvar x = 2\nif (true) { var y = 3 }\nprint(x + y)"), std::string("5\n"));

    TEST("set before it is read, `defer` rules, a `T?` is not its item, one List item lent twice (design notes 145, 146)");
    CHECK_EQ(Typed("long y\nif (true) {\n  y = 1\n}\nprint(y)"),
             std::string("ERROR syntax 5: error OS2007: `y` is used before it is set"));
    CHECK_EQ(Typed("long y\nif (true) {\n  y = 1\n} else {\n  y = 2\n}\nprint(y)"), std::string("1\n"));
    CHECK_EQ(Typed("long? x\nprint(x ?? 3)"), std::string("ERROR syntax 2: error OS2007: `x` is used before it is set"));
    CHECK_EQ(Typed("if (true) defer print(1)"),
             std::string("ERROR syntax 1: error OS2183: `defer` goes directly in a block (`{ .. }`): here it would run at once"));
    CHECK_EQ(Typed("long? a = 3\nprint(a + 1)"), std::string("ERROR syntax 2: error OS2012: `+` needs integers, found Optional<long>"));
    CHECK_EQ(Typed("long? a = 3\nprint(a == 3)"), std::string("true\n"));
    CHECK_EQ(Typed("double d = 1\nprint(d +% 1)"),
             std::string("ERROR syntax 2: error OS2012: `+%` wraps whole numbers, found double (write `+` for float and double)"));
    CHECK_EQ(Typed("function S(ref long a, ref long b) { a = b }\nList<long> xs = [1, 2]\nunsigned long i = 1\n"
                   "S(ref xs[i], ref xs[i])"),
             std::string("ERROR runtime 4: the same List item is given twice to one call that changes it with `ref`"));
    // the engine's rules: as before (an unset name reads as nothing; no reading-time type checks)
    CHECK_EQ(Run("int y\nif (y == 0) { print(1) }"), std::string("1\n"));

    TEST("`as string`, `int(x)`, enum cases and function-type parameters in the typed model (design note 193)");
    CHECK_EQ(Typed("long n = 65\nprint(n as string)"), std::string("ERROR syntax 2: error OS2016: cannot convert long to string with `as`"));
    CHECK_EQ(Typed("print(int(3.9))"),
             std::string("ERROR syntax 1: error OS2005: `int()` makes a value that starts as zeros and takes no arguments"));
    CHECK_EQ(Typed("enum C { A, B }\nvar c = C.B\nprint(c + 1)"), std::string("ERROR syntax 3: error OS2012: `+` needs integers, found C"));
    CHECK_EQ(Typed("function Apply((long) => long f, long v) -> long { return f(v) }\nprint(Apply((long a) => a + 1, 1))"),
             std::string("2\n"));
    // the engine's rules: as before
    CHECK_EQ(Run("print(int(3.9))\nenum C { A, B }\nvar c = C.B\nprint(c + 1)"), std::string("3\n2\n"));

    TEST("blocks, `List<T?>`, `defer` with moves and pattern names, ended blocks in the typed model (design note 192)");
    CHECK_EQ(Typed("{\n  long y = 2\n  print(y)\n}\nList<long?> xs = [3, None]\nprint(xs)"), std::string("2\n[Has(3), None]\n"));
    CHECK_EQ(Typed("function Take(own List<long> xs) -> long { return 1 }\nList<long> a = [1]\n{\n  defer print(a)\n  Take(a)\n}"),
             std::string("ERROR syntax 5: error OS2185: `a` is used by the `defer` on line 4, which runs when its block ends: its "
                         "value cannot move out before then"));
    CHECK_EQ(Typed("if (true) {\n  long y = 2\n}\nfunction F() -> long { return y }"),
             std::string("ERROR syntax 4: error OS2001: unknown name `y`"));
    // the engine's rules: a bare block runs there too (it was a parse error), nothing else is checked
    CHECK_EQ(Run("{\n  var y = 2\n  print(y)\n}\nif (true) {\n  var z = 3\n}\nfunction F() { return z }\nprint(F())"),
             std::string("2\n3\n"));

    TEST("a call's, a field's and a `var`'s type are known while reading in the typed model (design note 190)");
    CHECK_EQ(Typed("function F() -> long { return 3 }\nprint(F() + 1.5)"),
             std::string("ERROR syntax 2: error OS2012: `+` mixes long and double: convert one side with `as`"));
    CHECK_EQ(Typed("struct P { public long x }\nvar p = P { x = 1 }\np.x = 2.5"),
             std::string("ERROR syntax 3: error OS2002: expected long, found double"));
    CHECK_EQ(Typed("var x = 1\nx = 2.5"), std::string("ERROR syntax 2: error OS2002: expected int, found double"));
    CHECK_EQ(Typed("char c = 'a'\nprint(c == 97)"), std::string("ERROR syntax 2: error OS2012: `==` compares char and int"));
    CHECK_EQ(Typed("function F(long a) -> long { return a }\nprint(F(2.5))"),
             std::string("ERROR syntax 2: error OS2002: expected long, found double"));
    CHECK_EQ(Typed("struct P {\n  public float f\n  public function S() -> float { return f * 2.0 }\n}\nvar p = P { f = 1.5 }\n"
                   "double d = p.S() + p.f\nprint(d)"), std::string("4.5\n"));
    // the engine's rules: as before (a `var` changes its type, a double goes into a long parameter)
    CHECK_EQ(Run("var x = 1\nx = 2.5\nprint(x)\nfunction F(long a) { return a }\nprint(F(2.5))"), std::string("2.5\n2\n"));

    TEST("number mixes, conditions and one function name twice are refused while reading in the typed model (design note 147)");
    CHECK_EQ(Typed("long a = 3\ndouble d = 2\nprint(a + d)"),
             std::string("ERROR syntax 3: error OS2012: `+` mixes long and double: convert one side with `as`"));
    CHECK_EQ(Typed("print(1 < 2 < 3)"), std::string("ERROR syntax 1: error OS2012: `<` needs integers, found bool"));
    CHECK_EQ(Typed("long n = 1\nif (n) { print(1) }"), std::string("ERROR syntax 2: error OS2002: expected bool, found long"));
    CHECK_EQ(Typed("function F() -> long { return 1 }\nfunction F() -> long { return 2 }"),
             std::string("ERROR syntax 2: error OS2004: `F` is already defined (line 1)"));
    CHECK_EQ(Typed("long a = 3\nint i = 2\ndouble d = 1.5\nprint(a + i)\nprint(d + 1)"), std::string("5\n2.5\n"));
    // the engine's rules: as before
    CHECK_EQ(Run("var n = 1\nif (n) { print(1 < 2 < 3) }\nfunction F() { return 1 }\nfunction F() { return 2 }\nprint(F())"),
             std::string("true\n2\n"));

    TEST("an enum's case prints its name and `+%` wraps in the typed model; the engine's rules keep numbers (design note 142)");
    CHECK_EQ(Typed("enum C { A, B = 4 }\nvar c = C.B\nprint(c)\nprint(c as int)\nprint(c == C.B)\nint x = 2147483647\nprint(x +% 1)"),
             std::string("B\n4\ntrue\n-2147483648\n"));
    CHECK_EQ(Run("enum C { A, B = 4 }\nvar c = C.B\nprint(c)\nprint(c == C.B)\nprint(3 +% 4)"), std::string("4\ntrue\n7\n"));

    TEST("typed numbers: integer division, declared types, exact whole numbers");
    CHECK_EQ(Typed("print(7 / 2)\nprint(-7 / 2)\nprint(-7 % 2)"), std::string("3\n-3\n-1\n"));
    CHECK_EQ(Typed("long a = 7\nprint(a / 2)"), std::string("3\n"));
    CHECK_EQ(Typed("int x = 16777217\nprint(x + 1)"), std::string("16777218\n"));
    CHECK_EQ(Typed("long x = 2147483647 + 1\nprint(x)"), std::string("2147483648\n"));
    CHECK_EQ(Typed("double d = 7 / 2\nprint(d)"), std::string("3.0\n"));
    CHECK_EQ(Typed("unsigned long u = 18446744073709551615\nprint(u / 2)"), std::string("9223372036854775807\n"));
    CHECK_EQ(Typed("long m = -9223372036854775808\nprint(m)"), std::string("-9223372036854775808\n"));
    CHECK_EQ(Typed("var x = 3000000000"), std::string("ERROR runtime 1: 3000000000 does not fit in int"));
    CHECK_EQ(Typed("unsigned char b = 256"), std::string("ERROR runtime 1: 256 does not fit in unsigned char"));
    CHECK_EQ(Typed("print(1 + 2.5)\nprint(typeof(7))"), std::string("3.5\nint\n"));
    TEST("typed numbers: overflow, division by zero and shifts are panics, as natively; try does not catch them");
    CHECK_EQ(Typed("int big = 2147483647\nprint(big + 1)"), std::string("ERROR runtime 2: integer overflow in int addition"));
    CHECK_EQ(Typed("unsigned int u = 0\nprint(u - 1)"), std::string("ERROR runtime 2: integer overflow in unsigned int subtraction"));
    CHECK_EQ(Typed("signed char c = 127\nc++"), std::string("ERROR runtime 2: integer overflow in signed char addition"));
    CHECK_EQ(Typed("long m = -9223372036854775808\nprint(-m)"), std::string("ERROR runtime 2: integer overflow in long negation"));
    CHECK_EQ(Typed("int m = -2147483648\nint d = -1\nprint(m / d)"), std::string("ERROR runtime 3: integer overflow in int division"));
    CHECK_EQ(Typed("int z = 0\nprint(1 / z)"), std::string("ERROR runtime 2: division by zero"));
    CHECK_EQ(Typed("int z = 0\nprint(1 % z)"), std::string("ERROR runtime 2: remainder by zero"));
    CHECK_EQ(Typed("int s = 32\nprint(1 << s)"), std::string("ERROR runtime 2: shift past the width of int (count 32)"));
    CHECK_EQ(Typed("int z = 0\ntry {\n  print(1 / z)\n} catch (e) {\n  print(\"caught\")\n}"),
             std::string("ERROR runtime 3: division by zero"));
    {
        bool panic = false;
        okayscript::Interpreter in;
        in.GetLimits().nativeNumbers = true;
        try { in.Run("int z = 0\nvar q = 1 / z"); } catch (const okayscript::PanicError&) { panic = true; } catch (...) {}
        CHECK(panic);
    }
    TEST("library functions that throw or take `ref`; `F(x) catch v`, `try F(x)` and `catch (E e)` (design note 182)");
    CHECK_EQ(Typed("import okay.text\nprint(text.ParseLong(\"x\") catch 5)\nprint(\"12\".ParseLong() catch 5)"), std::string("5\n12\n"));
    CHECK_EQ(Typed("import okay.text\nstring o = \"\"\nprint(text.HexDecode(\"41\", ref o))\nprint(o)"), std::string("true\nA\n"));
    CHECK_EQ(Typed("import okay.text\nstring o = \"\"\nprint(text.HexDecode(\"41\", o))"),
             std::string("ERROR runtime 3: okay.text.HexDecode(): error OS2048: argument 2 is a `ref` parameter: write `ref` before it"));
    CHECK_EQ(Typed("enum E { A, B }\nfunction F() -> long throws E {\n  throw E.B\n}\ntry {\n  print(try F())\n} catch (E e) {\n  print(e)\n}"),
             std::string("B\n"));
    CHECK_EQ(Typed("import okay.csv\ntry {\n  var r = try csv.Read(\"a\\\"b\")\n} catch (csv.ReadError e) {\n  print(csv.Describe(e))\n}"),
             std::string("line 1, column 2: a quote inside a field that does not start with one\n"));
    CHECK_EQ(Run("var x = 5\nprint(x catch 0)"),
             std::string("ERROR syntax 2: error OS2089: `catch` goes after a call of a function that can fail: F(x) catch 0"));
    TEST("typed numbers: a number is never null for `??`; nothing (unset, `Find` with no item) still is (design note 130)");
    CHECK_EQ(Typed("List<long> xs = [0, 3]\nprint(xs.Find((x) => x == 0) ?? 9)\nprint(xs.Find((x) => x > 5) ?? 9)"),
             std::string("0\n9\n"));
    CHECK_EQ(Typed("var z\nz ??= 4\nprint(z)\nint k = 0\nk ??= 4\nprint(k)"), std::string("4\n0\n"));
    {   // the engine's rules keep 0 as null
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        CHECK_EQ(Run("var y = 0\nprint(y ?? 7)", &in), std::string("7\n"));
    }
    TEST("typed numbers: IEEE doubles and floats, printed as natively (shortest text that reads back)");
    CHECK_EQ(Typed("print(1.0 / 0.0)\nprint(-1.0 / 0.0)\nprint(0.0 / 0.0)"), std::string("inf\n-inf\nnan\n"));
    CHECK_EQ(Typed("print(0.1 + 0.2)\nprint(1e3)\nprint(1e20)\nprint(1e-7)\nprint(0.00001)\nprint(-0.0)"),
             std::string("0.30000000000000004\n1000.0\n1e20\n1e-7\n0.00001\n-0.0\n"));
    CHECK_EQ(Typed("float f = 0.1\nprint(f)\nprint(f * 3)\ndouble d = f\nprint(d)"),
             std::string("0.1\n0.3\n0.10000000149011612\n"));
    CHECK_EQ(Typed("print(5e-324)\nprint(1.7976931348623157e308)\nprint(123456789012345680000.0)"),
             std::string("5e-324\n1.7976931348623157e308\n1.2345678901234568e20\n"));
    TEST("typed numbers: chars are code points; `as` converts as natively");
    CHECK_EQ(Typed("char c = 'a'\nprint(c)\nprint(c as unsigned int)\nprint(955 as char)\nprint('\u00e9' > 'z')"),
             std::string("a\n97\n\xce\xbb\ntrue\n"));
    CHECK_EQ(Typed("print(1000 as signed char)\nprint(-1 as unsigned long)\nprint(2.9e10 as int)\nprint(-3.7 as int)"),
             std::string("-24\n18446744073709551615\n2147483647\n-3\n"));
    TEST("typed numbers: a parameter, a `foreach` name and a read `this` cannot change a struct (OS2006, design note 134)");
    {
        const std::string src = "struct P {\n    public long x\n}\nfunction Change(P p) {\n    p.x = 5\n}\n"
                                "var a = P { x = 1 }\nChange(a)\nprint(a.x)";
        const std::string got = Typed(src);
        CHECK(got.find("ERROR runtime 5: error OS2006: `p` is a parameter") == 0);
        CHECK_EQ(Run(src), std::string("5\n"));   // the engine's rules: objects are shared, nothing is checked
        CHECK(Typed("function F(long n) {\n    n = 2\n}\nF(1)").find("OS2006: `n` is a parameter") != std::string::npos);
        CHECK_EQ(Run("function F(n) {\n    n = 2\n    print(n)\n}\nF(1)"), std::string("2\n"));
        CHECK(Typed("List<long> xs = [1]\nforeach (x in xs) {\n    x = 3\n}").find("`x` is a `foreach` name") != std::string::npos);
        CHECK(Typed("struct P {\n    public long x\n    public function R() { x = 0 }\n}\nvar a = P { x = 1 }\na.R()")
                  .find("borrows `this` to read") != std::string::npos);
        // a class object's fields can change through a parameter; a struct's through `ref this`
        CHECK_EQ(Typed("class C {\n    public long v\n}\nfunction F(C c) {\n    c.v = 4\n}\nvar c = C()\nF(c)\nprint(c.v)\n"
                       "struct P {\n    public long x\n    public function B(ref this) { x = x + 1 }\n}\n"
                       "var p = P { x = 1 }\np.B()\nprint(p.x)"),
                 std::string("4\n2\n"));
    }
    TEST("typed numbers: `Find` gives a `T?` that prints Has(x) or None; `== null` only for None (design note 135)");
    CHECK_EQ(Typed("List<long> xs = [0, 3]\nprint(xs.Find((x) => x == 0))\nprint(xs.Find((x) => x > 5))\n"
                   "print(xs.Find((x) => x == 0) == null)\nprint(xs.Find((x) => x > 5) == null)\n"
                   "print(xs.Find((x) => x > 5) is None)\nprint(xs.Find((x) => x == 3) is Has)"),
             std::string("Has(0)\nNone\nfalse\ntrue\ntrue\ntrue\n"));
    CHECK_EQ(Run("var xs = [0, 3]\nprint(xs.Find((x) => x == 3))"), std::string("3\n"));   // the engine's rules: the item
    TEST("typed numbers: a static field and a lambda parameter keep their item types; a reassigned list too (design note 135)");
    CHECK(Typed("class R {\n    public static List<long> ids = List<long>()\n}\nList<int> s = [1]\nR.ids = s")
              .find("ERROR runtime 5: expected List<long>, found List<int>") == 0);
    CHECK_EQ(Typed("class R {\n    public static List<long> ids = List<long>()\n}\nR.ids = [2147483647]\nprint(R.ids[0] + 1)"),
             std::string("2147483648\n"));
    CHECK(Typed("var f = (List<long> ys) => ys.Length()\nList<int> s = [1]\nprint(f(s))").find("found List<int>") != std::string::npos);
    CHECK(Typed("List<long> xs = [1]\nxs = [\"a\"]").find("ERROR runtime 2: an item of this list is a long") == 0);
    CHECK_EQ(Typed("function F(List<long> xs) -> long {\n    return xs[0] + xs[1]\n}\nvar ys = [2147483647, 1]\n"
                   "print(F(ys))\nys.Add(2)\nprint(ys[2])"),
             std::string("2147483648\n2\n"));   // the caller's own list keeps no new type (the parameter has a copy)
    TEST("typed numbers: `catch (E e)` takes E's errors only; an error of the VM itself goes on as it was (design note 234)");
    CHECK_EQ(Typed("enum E {\n  A,\n}\nfunction F() -> long throws E {\n  nope(1)\n  return 1\n}\n"
                   "try {\n  print(try F())\n} catch (E e) {\n  print(\"caught\")\n}"),
             std::string("ERROR runtime 5: call to undefined function 'nope'"));
    TEST("typed numbers are off by default: the engine's rules are unchanged");
    CHECK_EQ(Run("print(7 / 2)\nint z = 0\nprint(1 / z)\nprint(1e3)"), std::string("3.5\n0\n1000\n"));
    CHECK_EQ(Run("print('a')\nprint(16777217)"), std::string("a\n16777216\n"));

    TEST_RESULT();
}
