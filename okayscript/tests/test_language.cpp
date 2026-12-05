// OkayScript as a whole language (the 2026-11-30 completion round): every feature runs and its result is checked,
// errors carry their line and column, the debugger stops where it should and sees the right frames and variables,
// and autocomplete offers the names visible at the caret. Each program here was written for this test.
#include "TestKit.hpp"
#include "okayscript/Complete.hpp"
#include "okayscript/Debug.hpp"
#include <algorithm>

using oktest::Run;
using namespace okayscript;

namespace {
/// "line:column: message" of the error a program stops with ("" when it runs to the end).
std::string ErrorAt(const std::string& src) {
    Interpreter in;
    InstallStandardLibrary(in);
    std::ostringstream out;
    in.SetOutput(&out);
    try {
        in.Run(src, "t.okay");
    } catch (const ScriptError& e) {
        return std::to_string(e.line) + ":" + std::to_string(e.column) + ": " + e.what();
    }
    return "";
}
bool HasItem(const std::vector<CompletionItem>& items, const std::string& label) {
    return std::any_of(items.begin(), items.end(), [&](const CompletionItem& i) { return i.label == label; });
}
} // namespace

int main() {
    TEST("variables, constants, typed values and scopes");
    CHECK_EQ(Run("var a = 1\nconst b = 2\nint c = 7 / 2\nstring s = \"x\"\nprint(a + b, c, s)"), std::string("3 3 x\n"));
    CHECK_EQ(Run("var n = 1\nfunction f() { var n = 5; return n }\nprint(f(), n)"), std::string("5 1\n"));

    TEST("functions: defaults, named arguments, recursion, local and anonymous functions");
    CHECK_EQ(Run("function area(w, h = 2) { return w * h }\nprint(area(3), area(h: 4, w: 2))"), std::string("6 8\n"));
    CHECK_EQ(Run("function fact(n) { return n <= 1 ? 1 : n * fact(n - 1) }\nprint(fact(6))"), std::string("720\n"));
    CHECK_EQ(Run("function outer(x) {\n  function twice(v) { return v * 2 }\n  return twice(x) + 1\n}\nprint(outer(4))"),
             std::string("9\n"));
    CHECK_EQ(Run("var add = function (a, b) { return a + b }\nprint(add(2, 5))"), std::string("7\n"));
    CHECK_EQ(Run("function f(a) { return a }\nf(1, 2)"), std::string("ERROR runtime 2: f() takes 1 value, but this call gives it 2"));

    TEST("closures and callbacks");
    CHECK_EQ(Run("function counter() { var n = 0; function next() { n += 1; return n } return next }\n"
                 "var c = counter()\nc()\nc()\nvar d = counter()\nprint(c(), d())"), std::string("3 1\n"));
    CHECK_EQ(Run("function apply(xs, f) { var out = []; for x in xs out.Add(f(x)); return out }\nprint(apply([1, 2, 3], x => x * x))"),
             std::string("[1, 4, 9]\n"));
    CHECK_EQ(Run("print([5, 1, 4].map(x => x + 1).filter(x => x > 2).reduce((a, b) => a + b, 0))"), std::string("11\n"));

    TEST("operators: postfix gives the value from before, prefix the new one, unary plus");
    CHECK_EQ(Run("var i = 5\nvar j = i++\nvar k = ++i\nvar m = i--\nprint(i, j, k, m, +3, -i)"), std::string("6 5 7 7 3 -6\n"));

    TEST("loops and conditions");
    CHECK_EQ(Run("var s = 0\nfor (var i = 0; i < 5; i++) { if (i == 1) continue; if (i == 4) break; s += i }\nprint(s)"),
             std::string("5\n"));
    CHECK_EQ(Run("var i = 0\nwhile (i < 3) i++\ndo { i += 10 } while (i < 5)\nprint(i)"), std::string("13\n"));
    CHECK_EQ(Run("var out = \"\"\nfor [i, x] in enumerate([\"a\", \"b\"]) out += i + x\nprint(out)"), std::string("0a1b\n"));
    CHECK_EQ(Run("foreach (var {name, hp: h} in [{name: \"orc\", hp: 3}]) print(name, h)"), std::string("orc 3\n"));
    CHECK_EQ(Run("var k = \"b\"\nswitch (k) { case \"a\": print(1); break; case \"b\": print(2); break; default: print(3) }"),
             std::string("2\n"));
    CHECK_EQ(Run("var hp = 5\nprint(hp > 3 ? \"ok\" : \"low\", hp is int, hp is string)"), std::string("ok true false\n"));

    TEST("lists and maps");
    CHECK_EQ(Run("var m = {}\nm[\"hp\"] = 3\nm.mp = 2\nprint(m.Count, m[\"hp\"] + m.mp, m is map)"), std::string("2 5 true\n"));
    CHECK_EQ(Run("var xs = []\nxs[\"a\"] = 1"),
             std::string("ERROR runtime 2: a list's places are numbered, so it can't take the key \"a\". For named keys make a map: "
                         "var m = {\"a\": value} or new Dictionary<string, int>()"));
    CHECK_EQ(Run("int[] xs = {}\nxs.Add(4)\nprint(xs, xs is list)"), std::string("[4] true\n"));   // a typed {} stays a list
    CHECK_EQ(Run("var s = \"hello\"\nprint(s[1], s[9] == \"\", len(s), \"apple\" < \"banana\")"), std::string("e true 5 true\n"));

    TEST("objects: classes, fields, methods, constructors, inheritance, statics, properties, is");
    CHECK_EQ(Run("class Animal {\n  public var name = \"?\"\n  public constructor(n) { name = n }\n"
                 "  public function Speak() { return name + \" makes a sound\" }\n}\n"
                 "class Dog : Animal {\n  public constructor(n) { super(n) }\n  public function Speak() { return super.Speak() + \": woof\" }\n}\n"
                 "var d = new Dog(\"Rex\")\nprint(d.Speak(), d is Animal, d is Dog, d is string)"),
             std::string("Rex makes a sound: woof true true false\n"));
    CHECK_EQ(Run("class Counter { static var made = 0; public static function Make() { made += 1; return new Counter() } }\n"
                 "Counter.Make()\nCounter.Make()\nprint(Counter.made)"), std::string("2\n"));
    CHECK_EQ(Run("class V { 5 }"), std::string("ERROR syntax 1: '5' doesn't start a field, method, constructor or property of class V "
                                               "(write `var name = value`, `function name() { }` or `Type name`)"));
    CHECK_EQ(Run("print(3 is Banana)"),
             std::string("ERROR runtime 1: 'is Banana': there is no class or kind of value named Banana (kinds: number, int, string, "
                         "bool, list, map, function, event, vector, null)"));

    TEST("events: declare, subscribe, raise, unsubscribe");
    CHECK_EQ(Run("event Died\nvar log = \"\"\nfunction OnDied(who) { log += \"f:\" + who + \" \" }\n"
                 "Died += OnDied\nDied += (who) => { log += \"l:\" + who + \" \" }\nDied(\"orc\")\nDied -= OnDied\nDied(\"elf\")\n"
                 "print(log, Died is event)"),
             std::string("f:orc l:orc l:elf  true\n"));

    TEST("events on objects: each object has its own listeners");
    CHECK_EQ(Run("class Enemy {\n  public var name = \"?\"\n  public event Died\n  public constructor(n) { name = n }\n"
                 "  public function Hit() { Died(name) }\n}\nvar a = new Enemy(\"orc\")\nvar b = new Enemy(\"elf\")\n"
                 "function Report(who) { print(\"report\", who) }\na.Died += who => print(\"a:\", who)\na.Died += Report\n"
                 "b.Died += who => print(\"b:\", who)\na.Hit()\nb.Hit()\na.Died -= Report\na.Died(\"again\")"),
             std::string("a: orc\nreport orc\nb: elf\na: again\n"));

    // design note 72: emit, removal and adding while an emit runs, and -= taking the most recent equal handler
    TEST("events: emit; one removed during an emit is not called, one added is not called by it");
    CHECK_EQ(Run("event Tick\nvar log = \"\"\nfunction A(n) { log += \"a\" + n + \" \" }\nfunction B(n) { log += \"b\" + n + \" \" }\n"
                 "Tick += n => { log += \"r \"; Tick -= B; Tick += A }\nTick += B\nemit Tick(1)\nemit Tick(2)\nprint(log)"),
             std::string("r r a2 \n"));
    CHECK_EQ(Run("class Door {\n  public event Opened\n}\nvar d = new Door()\nvar log = \"\"\nfunction A(n) { log += \"a\" }\n"
                 "function B(n) { log += \"b\" }\nd.Opened += A\nd.Opened += B\nd.Opened += A\nd.Opened -= A\nemit d.Opened(1)\n"
                 "d.Opened += n => { log += \"x\"; d.Opened -= B }\nemit d.Opened(2)\nemit d.Opened(3)\nprint(log)"),
             std::string("ababxax\n"));   // ab, then abx (x removes b after it ran), then ax
    CHECK_EQ(Run("event Tick\nvar depth = 0\nTick += n => { print(\"in\", n); if (n < 3) emit Tick(n + 1) }\nemit Tick(1)"),
             std::string("in 1\nin 2\nin 3\n"));
    CHECK_EQ(Run("function F(n) { }\nemit F(1)"),
             std::string("ERROR runtime 2: `emit` needs an event (declared with `event Name`), got a number"));

    TEST("async and await: tasks on the script's scheduler, results, errors, delays");
    CHECK_EQ(Run("async function Sq(n) { return n * n }\nasync function Sum(k) {\n  var t = 0\n"
                 "  for (var i = 1; i <= k; i++) t += await Sq(i)\n  return t\n}\nprint(await Sum(5))"),
             std::string("55\n"));
    CHECK_EQ(Run("async function Step(name, n) {\n  for (var i = 0; i < n; i++) {\n    print(name, i)\n    await delay(0)\n  }\n"
                 "  return name\n}\nvar a = Step(\"a\", 2)\nvar b = Step(\"b\", 2)\nprint(await a, await b)"),
             std::string("a 0\nb 0\na 1\nb 1\na b\n"));
    CHECK_EQ(Run("async function Bad() { throw \"no\" }\ntry { await Bad() } catch (e) { print(\"caught\", e) }"),
             std::string("caught no\n"));
    CHECK_EQ(Run("async function Bad() { await delay(0)\n  throw \"lost?\" }\nBad()\nprint(\"end\")"),
             std::string("end\nERROR runtime 2: lost?"));
    CHECK_EQ(Run("async function F() { return 1 }\nfunction G() { return await F() }"),
             std::string("ERROR syntax 2: `await` only works in an `async function` (or at the top level of the script, "
                         "where it runs the tasks until this one ends)"));
    {   // a host that keeps the script alive runs its tasks once a frame
        Interpreter in;
        InstallStandardLibrary(in);
        std::ostringstream out;
        in.SetOutput(&out);
        in.Run("async function Later() {\n  print(\"before\")\n  await delay(20)\n  print(\"after\")\n}\nLater()", "t.okay");
        CHECK_EQ(out.str(), std::string("before\n"));
        in.RunTasks(true);
        CHECK_EQ(out.str(), std::string("before\nafter\n"));
    }

    TEST("error handling: try, catch, finally, throw of any value, error objects");
    CHECK_EQ(Run("try { throw \"bad\" } catch (e) { print(\"caught\", e) } finally { print(\"done\") }"),
             std::string("caught bad\ndone\n"));
    CHECK_EQ(Run("try { throw {code: 7} } catch (e) { print(e.code) }"), std::string("7\n"));
    CHECK_EQ(Run("function f() {\n  var x = 1\n  return x.nothing()\n}\ntry { f() } catch (Error e) { print(e.line, e.message) }"),
             std::string("3 'nothing' isn't a method of x (a number)\n"));

    TEST("bits and text formatting");
    CHECK_EQ(Run("print(1 << 4, 256 >> 2, ~5, 6 & 3, 6 | 3, 6 ^ 3)"), std::string("16 64 -6 2 7 5\n"));
    CHECK_EQ(Run("var hp = 3.14159\nvar ok = true\nprint($\"{hp:.2f}|{hp:>6.1f}|{ok ? \"y\" : \"n\"}|{{x}}\")"),
             std::string("3.14|   3.1|y|{x}\n"));
    CHECK_EQ(Run("print(format(\"{0} has {1:.1f} hp\", \"orc\", 2.25), int(\"42\") + 1, float(\"2.5\"))"),
             std::string("orc has 2.2 hp 43 2.5\n"));

    TEST("errors carry the line and the column where the statement starts");
    CHECK_EQ(ErrorAt("var a = 1\n  nope(a)"), std::string("2:3: call to undefined function 'nope'"));
    CHECK_EQ(ErrorAt("function f() {\n    return 1 +\n}"), std::string("3:1: parse error: unexpected '}'"));
    CHECK_EQ(ErrorAt("var x = 5\nprint(1)\n    x()"), std::string("3:5: 'x' is a number, not a function, so it can't be called"));
    CHECK_EQ(ErrorAt("var s = \"x\" @"), std::string("1:13: unexpected character '@'"));
    CHECK_EQ(FormatError("game.okay", RuntimeError("boom", 7, 3)), std::string("game.okay:7:3: boom"));

    TEST("debugger: breakpoints, call stack, locals, globals, watches, stepping");
    {
        Interpreter in;
        InstallStandardLibrary(in);
        std::ostringstream out;
        in.SetOutput(&out);
        LineDebugger dbg;
        dbg.breakpoints.insert(3);
        std::vector<std::string> seen;
        dbg.onStop = [&](Runtime& rt, const char* why, int line, const std::string& msg) {
            std::string s = std::string(why) + "@" + std::to_string(line);
            const auto st = rt.DebugStack();
            for (const auto& f : st) s += " " + f.function + ":" + std::to_string(f.line);
            for (const auto& kv : rt.DebugLocals(0)) s += " " + kv.first + "=" + rt.Text(kv.second);
            Value v;
            std::string err;
            if (rt.DebugEvaluate("sum * 10", 0, v, err)) s += " watch=" + rt.Text(v);
            if (!msg.empty()) s += " msg=" + msg;
            seen.push_back(s);
            if (seen.size() == 1) dbg.RequestStep(DebugStep::Over);
            else if (seen.size() == 2) { dbg.breakpoints.clear(); dbg.RequestStep(DebugStep::Into); }
        };
        in.Rt().debug = &dbg;
        try {
            in.Run("function add(a, b) {\n  var sum = a + b\n  return sum\n}\nvar total = add(2, 3)\nprint(total)\nvar bad = [1]\nbad.Explode()",
                   "t.okay");
        } catch (const ScriptError&) {}
        CHECK_EQ(seen.size(), (std::size_t)4);
        if (seen.size() == 4) {
            CHECK_EQ(seen[0], std::string("breakpoint@3 add:3 (top level):5 a=2 b=3 sum=5 watch=50"));
            CHECK_EQ(seen[1], std::string("step@6 (top level):6"));   // over: back at the caller, past the call
            CHECK_EQ(seen[2], std::string("step@7 (top level):7"));   // into: the next statement
            CHECK_EQ(seen[3], std::string("error@8 (top level):8 msg='Explode' isn't a method of bad (a list)"));
        }
        // the globals as the debugger lists them
        auto g = in.Rt().DebugGlobals();
        bool total = false;
        for (auto& kv : g) if (kv.first == "total" && kv.second.AsFloat() == 5.0f) total = true;
        CHECK(total);
    }
    {   // an error a try catches does not stop; a watch in an outer frame sees that frame's locals
        Interpreter in;
        InstallStandardLibrary(in);
        std::ostringstream out;
        in.SetOutput(&out);
        LineDebugger dbg;
        dbg.breakpoints.insert(2);
        std::string outer;
        int stops = 0;
        dbg.onStop = [&](Runtime& rt, const char*, int, const std::string&) {
            ++stops;
            Value v;
            std::string err;
            if (rt.DebugEvaluate("k + 1", 1, v, err)) outer = rt.Text(v);
            else outer = err;
        };
        in.Rt().debug = &dbg;
        in.Run("function inner() {\n  return 1\n}\nfunction outerFn() { var k = 41; return inner() }\n"
               "try { outerFn(); throw \"caught\" } catch (e) { print(e) }", "t.okay");
        CHECK_EQ(stops, 1);
        CHECK_EQ(outer, std::string("42"));
        CHECK_EQ(out.str(), std::string("caught\n"));
    }

    TEST("autocomplete: keywords, the file's names, locals in scope, members after a dot");
    {
        const std::string src =
            "class Enemy {\n  public var hp = 3\n  public function Hit(dmg) { hp -= dmg }\n}\n"
            "event Died\nvar score = 0\nfunction spawn(count) {\n  var e = new Enemy()\n  var speed = 2\n  e.\n  sp\n}\n";
        auto members = CompleteAt(src, 10, 5);
        CHECK(HasItem(members, "hp"));
        CHECK(HasItem(members, "Hit"));
        CHECK(!HasItem(members, "score"));
        auto words = CompleteAt(src, 11, 5);
        CHECK(HasItem(words, "speed"));
        CHECK(HasItem(words, "spawn"));
        CHECK(!HasItem(words, "score"));   // filtered by what is typed ("sp")
        auto all = CompleteAt(src, 11, 3, {"spin"});
        CHECK(HasItem(all, "count"));
        CHECK(HasItem(all, "Died"));
        CHECK(HasItem(all, "Enemy"));
        CHECK(HasItem(all, "score"));
        CHECK(HasItem(all, "while"));
        CHECK(HasItem(all, "spin"));
        CHECK(!HasItem(CompleteAt(src, 6, 1), "speed"));   // a local of spawn() is not visible outside it
        if (!all.empty()) CHECK(all[0].kind == CompletionItem::Kind::Parameter || all[0].kind == CompletionItem::Kind::Variable);
        CHECK(HasItem(CompleteAt("var s = \"abc\nvar t = 1\nt", 3, 2), "t"));   // half-typed text still completes
    }

    TEST("the C++-style type names: one or two words, in declarations, parameters, results, casts, generics and `is`");
    CHECK_EQ(Run("unsigned int n = 7\nsigned char s = -3\nunsigned char b = 200\nshort h = 5\nlong l = 9\n"
                 "unsigned short us = 6\nunsigned long ul = 8\nprint(n, s, b, h, l, us, ul)"),
             std::string("7 -3 200 5 9 6 8\n"));
    CHECK_EQ(Run("float f = 1.5\ndouble d = 2.25\nbool ok = true\nchar c = 'x'\nstring s = \"hi\"\nstring_view v = s\n"
                 "print(f, d, ok, c, s, v)"),
             std::string("1.5 2.25 true x hi hi\n"));
    CHECK_EQ(Run("function Twice(unsigned char x, signed char y) -> unsigned int { return x * 2 + y }\nprint(Twice(20, -1))"), std::string("39\n"));
    CHECK_EQ(Run("print((unsigned int)7.9, (signed char)-2.5, (unsigned long)\"42\", (double)3, (string_view)5)"),
             std::string("7 -2 42 3 5\n"));
    CHECK_EQ(Run("List<unsigned char> xs = new List<unsigned char>()\nxs.Add(3)\nprint(xs.Count, 3 is unsigned int, 2.5 is long, \"a\" is string_view)"),
             std::string("1 true false true\n"));
    CHECK_EQ(Run("unsigned int n = \"three\""), std::string("ERROR runtime 1: 'n' is an int, so it can't hold text (use int.Parse(text))"));
    CHECK_EQ(Run("string_view s = 5"), std::string("ERROR runtime 1: 's' is a string, so it can't hold a number (turn it into text with $\"{value}\" or .ToString())"));
    TEST("char is one Unicode character (UTF-8 text); (int) of one gives its code point");
    CHECK_EQ(Run("print((char)65, (char)233, (char)8364, (int)'A', (int)(char)8364)"), std::string("A \xC3\xA9 \xE2\x82\xAC 65 8364\n"));

    std::cout << oktest::g_checks << " checks, " << oktest::g_failures << " failures\n";
    return oktest::g_failures ? 1 : 0;
}
