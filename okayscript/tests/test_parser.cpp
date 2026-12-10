// The OkayScript parser: operator precedence and grouping, the shape of statements, and parse errors with lines.
#include "TestKit.hpp"
#include "okayscript/Lexer.hpp"
#include "okayscript/Parser.hpp"

using namespace okayscript;

static std::string E(const std::string& src) {
    Lexer lx(src);
    Parser p(lx.Scan());
    ExprPtr e = p.ParseExpression();
    return e->Dump();
}
static std::string P(const std::string& src) {
    Program prog;
    ParseSource(src, prog);
    return DumpList(prog.top);
}
static std::string Err(const std::string& src) {
    Program prog;
    try { ParseSource(src, prog); } catch (const SyntaxError& e) { return std::to_string(e.line) + ": " + e.what(); }
    return "no error";
}

int main() {
    TEST("arithmetic precedence and left grouping");
    CHECK_EQ(E("1 + 2 * 3"), std::string("(+ 1 (* 2 3))"));
    CHECK_EQ(E("(1 + 2) * 3"), std::string("(* (+ 1 2) 3)"));
    CHECK_EQ(E("10 - 4 - 3"), std::string("(- (- 10 4) 3)"));
    CHECK_EQ(E("8 / 2 % 3 * 4"), std::string("(* (% (/ 8 2) 3) 4)"));
    CHECK_EQ(E("-2 * -x"), std::string("(* (neg 2) (neg x))"));
    TEST("comparison, equality, logic and bit precedence");
    CHECK_EQ(E("a + 1 < b * 2"), std::string("(< (+ a 1) (* b 2))"));
    CHECK_EQ(E("a < b == c > d"), std::string("(== (< a b) (> c d))"));
    CHECK_EQ(E("a || b && c"), std::string("(|| a (&& b c))"));
    CHECK_EQ(E("!a && b == c"), std::string("(&& (! a) (== b c))"));
    CHECK_EQ(E("a | b ^ c & d"), std::string("(| a (^ b (& c d)))"));
    CHECK_EQ(E("a == b & c"), std::string("(& (== a b) c)"));
    TEST("ternary, ?? and assignment");
    CHECK_EQ(E("a ? b : c ? d : e"), std::string("(? a b (? c d e))"));
    CHECK_EQ(E("a ?? b ?? c"), std::string("(?? a (?? b c))"));
    CHECK_EQ(E("a || b ? 1 : 2"), std::string("(? (|| a b) 1 2)"));
    CHECK_EQ(E("x = y = 3"), std::string("(= x (= y 3))"));
    CHECK_EQ(E("x += 2 * 3"), std::string("(+= x (* 2 3))"));   // += is also how events subscribe
    CHECK_EQ(E("x++"), std::string("(= x (+ x 1))"));
    CHECK_EQ(E("--x"), std::string("(= x (- x 1))"));
    CHECK_EQ(E("x ?\?= 5"), std::string("(?\?= x 5)"));
    TEST("postfix: calls, methods, index, members, casts");
    CHECK_EQ(E("f(1, g(2), b: 3)"), std::string("(call f 1 (call g 2) b:3)"));
    CHECK_EQ(E("xs[i + 1][0]"), std::string("([] ([] xs (+ i 1)) 0)"));
    CHECK_EQ(E("xs[0] = 4"), std::string("([]= xs 0 4)"));
    CHECK_EQ(E("xs[0] *= 4"), std::string("([]*= xs 0 4)"));
    CHECK_EQ(E("(a + b).ToString()"), std::string("(method (+ a b) ToString)"));
    CHECK_EQ(E("s.Trim().Length"), std::string("(. (call s.Trim) Length)"));   // `s.Trim` is one dotted name
    CHECK_EQ(E("(int)x / 2"), std::string("(/ (cast int x) 2)"));
    CHECK_EQ(E("[1, \"a\", true]"), std::string("(list 1 \"a\" true)"));
    CHECK_EQ(E("$\"n={n + 1}!\""), std::string("(interp \"n=\" (+ n 1) \"!\")"));
    CHECK_EQ(E("x => x * 2"), std::string("(lambda (x) (block (return (* x 2))))"));
    CHECK_EQ(E("(a, b) => a + b"), std::string("(lambda (a b) (block (return (+ a b))))"));
    CHECK_EQ(E("new List<int>()"), std::string("(call __new_list)"));
    CHECK_EQ(E("new int[3]"), std::string("(call __new_array 3)"));

    TEST("statement shapes");
    CHECK_EQ(P("var a = 1; int b; const string s = \"x\""),
             std::string("(block (var a 1) (var an int b nil) (var a string const s \"x\"))"));
    CHECK_EQ(P("if (a) b() else if (c) d() else { e() }"),
             std::string("(block (if a (block (call b)) (block (if c (block (call d)) (block (call e))))))"));
    CHECK_EQ(P("while (i < 3) i++"), std::string("(block (while (< i 3) (block (= i (+ i 1)))))"));
    CHECK_EQ(P("for (var i = 0; i < 3; i++) { continue }"),
             std::string("(block (for (var i 0) (< i 3) (= i (+ i 1)) (block (continue))))"));
    CHECK_EQ(P("for x in xs print(x)"), std::string("(block (foreach x xs (block (call print x))))"));
    CHECK_EQ(P("foreach (var x in xs) { break }"), std::string("(block (foreach x xs (block (break))))"));
    CHECK_EQ(P("do { i++ } while (i < 2)"), std::string("(block (do (block (= i (+ i 1))) (< i 2)))"));
    CHECK_EQ(P("switch (k) { case 1: a(); break; default: b() }"),
             std::string("(block (switch k (case 1 (block (call a) (break))) (default (block (call b)))))"));
    CHECK_EQ(P("try { throw \"x\" } catch (e) { print(e) }"),
             std::string("(block (try (block (throw \"x\")) (catch e (block (call print e)))))"));
    CHECK_EQ(P("int a = 1, b = 2"), std::string("(block (multi (var an int a 1) (var an int b 2)))"));
    // design note 137: `break name` / `continue name`; `<<= >>= &= |= ^=` are `x = x op n`
    CHECK_EQ(P("rows: while (a) { break rows }"), std::string("(block (while a (block (break rows))))"));
    // `if` as a value is the `?:` node; `defer` makes the rest of its block a try with that finally (design note 143)
    CHECK_EQ(P("var m = if (a) 1 else 2"), std::string("(block (var m (? a 1 2)))"));
    CHECK(Err("var m = if (a) 1\nprint(m)").find("OS2103") != std::string::npos);
    CHECK(Err("function F() {\n  defer {\n    return\n  }\n}").find("OS2184") != std::string::npos);
    // an unknown loop name is found while reading, not when the function first runs (design note 141)
    CHECK(Err("function F() {\n  while (a) { break rows }\n}").find("OS2260: no loop around this `break` is named `rows`") != std::string::npos);
    CHECK(Err("rows: while (a) {\n  var f = () => { while (b) { continue rows } }\n}").find("OS2260") != std::string::npos);
    CHECK_EQ(P("x <<= 2"), std::string("(block (= x (<< x 2)))"));
    CHECK_EQ(P("x |= 1"), std::string("(block (= x (| x 1)))"));
    TEST("functions are hoisted out of the top level, in all three spellings");
    {
        Program prog;
        ParseSource("function add(a, b) { return a + b }\nfunction sq(x) { return x * x }\nfunction Half(int n, int d = 2) -> int { return n / d }\nprint(add(1, 2))", prog);
        CHECK_EQ(prog.functions.size(), (std::size_t)3);
        CHECK_EQ(prog.top.size(), (std::size_t)1);
        CHECK_EQ(prog.functions.at("add").params.size(), (std::size_t)2);
        CHECK_EQ(DumpList(prog.functions.at("add").body), std::string("(block (return (+ a b)))"));
        CHECK_EQ(prog.functions.at("sq").line, 2);
        CHECK_EQ((int)prog.functions.at("Half").returnKind, (int)KI32);   // int: its exact kind (2026-12-08)
        CHECK_EQ((int)CoarseKind(prog.functions.at("Half").returnKind), (int)KInt);   // the engine's rule: an int
        CHECK((bool)prog.functions.at("Half").defaults[1]);
        CHECK_EQ(prog.functions.at("Half").line, 3);
    }
    TEST("an enum's case is its number, with its names (design note 142: printed by name in the typed number model)");
    CHECK_EQ(P("enum State { Idle, Run = 5, Jump }\nprint(State.Jump)"), std::string("(block (call print (call __enum \"State\" \"Jump\" 6)))"));
    TEST("statements and expressions remember their line");
    {
        Program prog;
        ParseSource("var a = 1\n\nprint(a)\nif (a)\n  b()", prog);
        CHECK_EQ(prog.top[0]->line, 1);
        CHECK_EQ(prog.top[1]->line, 3);
        CHECK_EQ(prog.top[2]->line, 4);
        auto* iff = dynamic_cast<IfStmt*>(prog.top[2].get());
        CHECK(iff != nullptr);
        if (iff) CHECK_EQ(iff->thenB[0]->line, 5);
    }

    TEST("parse errors carry the line");
    CHECK_EQ(Err("var a = 1\nvar b = (2 + 3\nprint(b)"), std::string("3: parse error: expected ')', got 'print'"));
    CHECK_EQ(Err("print(1)\nvar = 4"), std::string("2: parse error: expected variable name, got '='"));
    CHECK_EQ(Err("x = 1\n\nif x > 1 { }"), std::string("3: parse error: expected '(', got 'x'"));
    CHECK_EQ(Err("function f() {\n  return 1\n"), std::string("3: parse error: expected '}', got end of file"));
    CHECK_EQ(Err("a = 1 +\n"), std::string("2: parse error: unexpected end of file"));
    CHECK_EQ(Err("1 = 2"), std::string("1: invalid assignment target"));
    CHECK_EQ(Err("function f(a, a) { }"), std::string("1: parameter 'a' is already in this function"));
    CHECK_EQ(Err("print(1)\nprint($\"{1 + }\")"), std::string("2: parse error: unexpected end of file"));
    {
        std::string deep(300, '(');
        CHECK_EQ(Err("x = " + deep + "1"), std::string("1: parse error: expression nested too deeply"));
    }

    // What the parser used to accept and run wrongly, without a word (the syntax inspection of 2026-12-04): each is
    // refused now at its line and column.
    TEST("a module file is refused, not run with script rules");
    CHECK_EQ(Err("// a comment first\nmodule foo\nfunction Big() -> long { return 5000000000 }"),
             std::string("2: this is a module file (`module foo`): the script runner can't run it; compile it with "
                         "`okayscript run <file>` or `okayscript build <file>`"));
    CHECK_EQ(Err("var module = 1\nmodule = 2\nprint(module)"), std::string("no error"));   // still a plain name
    {
        const auto d = ValidateSource("module foo\nfunction main() { }");
        CHECK_EQ(d.size(), (std::size_t)1);
        if (!d.empty()) { CHECK_EQ(d[0].line, 1); CHECK_EQ(d[0].column, 1); }
    }
    TEST("repeat and ranges, as natively (design note 125); a range only after `in` in a loop");
    CHECK_EQ(Err("repeat 3 {\n  print(1)\n}"), std::string("no error"));
    CHECK_EQ(Err("var i = 0\nrepeat { i++ } until (i == 3)"), std::string("no error"));
    CHECK_EQ(Err("var i = 0\nrepeat { i++ }"),
             std::string("2: parse error: expected `until (condition)` after the body of `repeat { }` (or a count before "
                         "the body: `repeat 3 { }`), got end of file"));
    CHECK_EQ(Err("var repeat = 1\nrepeat = repeat + 1\nprint(repeat)"), std::string("no error"));
    CHECK_EQ(Err("var n = 3\nrepeat (n) { print(1) }"), std::string("no error"));   // not a function `repeat`
    CHECK_EQ(Err("function repeat(n) { return n }\nprint(repeat(2))"), std::string("no error"));
    CHECK_EQ(Err("for i in 0..3 { print(i) }"), std::string("no error"));
    CHECK_EQ(Err("var n = 2\nforeach (var i in n..n + 2) { print(i) }"), std::string("no error"));
    CHECK_EQ(Err("for i in 0..=3 { print(i) }").substr(0, 15), std::string("1: `..=` is for"));
    CHECK_EQ(Err("print(0..3)"), std::string("1: a range (`a..b`) is written only after `in` in a loop: `for i in a..b { }` "
                                             "(or use range(from, to))"));
    CHECK_EQ(Err("var a = 1\nprint(a..3)").substr(0, 12), std::string("2: a range ("));
    CHECK_EQ(Err("print(1.2.3)"), std::string("1: '1.2.3' is not a number (more than one '.')"));
    CHECK_EQ(Err("var x = 1e5\nvar y = 0x10\nvar z = 0b11"), std::string("no error"));   // read by the shared lexer (U-2)
    CHECK_EQ(Err("var x = 1_000").substr(0, 11), std::string("1: '1_000' "));
    CHECK_EQ(Err("var x = 5f\nvar y = 2L\nvar z = 3 * x"), std::string("no error"));   // suffixes stay as they were
    TEST("function Name(params) -> type, constructor and destructor (2026-12-05); the old forms are OS2101");
    CHECK_EQ(oktest::Run("class P {\n  public int hp\n  public constructor(int h) { hp = h }\n}\nvar p = new P(3)\nprint(p.hp)"),
             std::string("3\n"));
    CHECK_EQ(oktest::Run("function Half(int n) -> int { return n / 2 }\nprint(Half(7))"), std::string("3\n"));
    CHECK_EQ(oktest::Run("function Same(x) { return x }\nprint(Same(2.5))"), std::string("2.5\n"));   // no `->`: as it comes
    CHECK_EQ(oktest::Run("class R {\n  public var n = 0\n  public constructor(int k) { n = k }\n  destructor() { print(\"end\", n) }\n}\n"
                 "function Use() { var r = new R(4)\n print(r.n) }\nUse()\nprint(\"after\")"),
             std::string("4\nend 4\nafter\n"));   // the last reference ends with the call
    CHECK_EQ(Err("class P {\n  function destructor() { }\n}"),
             std::string("2: a destructor is written without `function`: `destructor(...) { ... }`"));
    CHECK_EQ(Err("class P {\n  destructor(int why) { }\n}"),
             std::string("2: a destructor takes no parameters: `destructor() { ... }`"));
    CHECK_EQ(Err("int Add(int a) { return a }"),   // okayscript-migrate: keep
             std::string("1: error OS2101: a function is written `function Name(parameters) -> result`: write "
                         "`function Add(...) -> int`"));
    CHECK_EQ(Err("public static void Run() { }"),   // okayscript-migrate: keep
             std::string("1: error OS2101: a function is written `function Name(parameters) -> result`: write "
                         "`function Run(...)` (no result: nothing after the parameters)"));
    CHECK_EQ(Err("update(dt) { }"),   // okayscript-migrate: keep
             std::string("1: error OS2101: a function is written `function Name(parameters) -> result`: write "
                         "`function update(...)` (no result: nothing after the parameters)"));
    CHECK_EQ(Err("class P {\n  public P(int h) { }\n}"),   // okayscript-migrate: keep
             std::string("2: error OS2101: a constructor is written `constructor(parameters) { ... }`: a method named like "
                         "its class (`P`) is not a constructor any more"));
    CHECK_EQ(Err("class P {\n  public List<int> Items() { return [] }\n}"),   // okayscript-migrate: keep
             std::string("2: error OS2101: a method is written `function Name(parameters) -> result`: write "
                         "`function Items(...) -> List<int>`"));
    CHECK_EQ(Err("function F() -> void { }"), std::string("1: error OS2101: leave out `-> void`: write nothing after the parameters"));
    CHECK_EQ(Err("var f = function (a) -> int { return a }").substr(0, 43),
             std::string("1: a local function or a function value has"));
    TEST("a number, a string or a block straight after a statement on its line is refused");
    CHECK_EQ(Err("print(1) 2"), std::string("1: parse error: expected the end of the statement (a new line or ';'), got '2'"));
    CHECK_EQ(Err("var a = 1 \"x\""), std::string("1: parse error: expected the end of the statement (a new line or ';'), got string"));
    CHECK_EQ(Err("function f() { }\nfunction f() { print(1) }"), std::string("no error"));   // a function, defined twice
    CHECK_EQ(Err("function f() {\n  g() {\n  }\n}"), std::string("2: parse error: expected the end of the statement (a new line or ';'), got '{'"));
    CHECK_EQ(Err("a() b()\nvar x = 1; var y = 2"), std::string("no error"));   // side by side, as scripts write them
    TEST_RESULT();
}
