// The C#-style parts of OkayScript, now in the core: plain classes with new, fields, constructors and private
// members; statics shared by every run of a source; events (+= / -=); the C# wrappers that do nothing (using,
// namespace, class Name : Base, attributes, { get; set; }); yield without a coroutine host; diagnostics.
#include "TestKit.hpp"
#include "okayscript/Parser.hpp"

using oktest::Run;
using namespace okayscript;

int main() {
    TEST("plain classes: fields, constructors, methods, this, new");
    CHECK_EQ(Run("class Item {\n  public string name = \"?\";\n  public int count;\n"
                 "  public constructor(string n, int c) { name = n; count = c; }\n  public function Twice() -> int { return count * 2; }\n}\n"
                 "var a = new Item(\"potion\", 3)\nvar b = a\nb.count = 5\nprint(a.name, a.count, a.Twice(), a == b)"),
             std::string("potion 5 10 true\n"));
    CHECK_EQ(Run("class P { public int x; public function Add(int n) { this.x += n; } }\nvar p = new P()\np.Add(2)\np.Add(3)\nprint(p.x)"),
             std::string("5\n"));
    CHECK_EQ(Run("class S { int secret = 1; }\nvar s = new S()\nprint(s.secret)"),
             std::string("ERROR runtime 3: 'secret' is private to S: only S's own code may use it (write `public` before it, "
                         "or `internal` for the whole script)"));
    CHECK_EQ(Run("class S { public int n; }\nvar s = new S()\ns.n = \"x\""),
             std::string("ERROR runtime 3: 'n' is an int, so it can't hold text (use int.Parse(text))"));
    // no constructor: made from its fields, in order or by name, with or without `new` (owner point 4, design note 125)
    CHECK_EQ(Run("class S { public int n; public int m = 4; }\nvar s = new S(1)\nprint(s.n, s.m)"), std::string("1 4\n"));
    CHECK_EQ(Run("class S { public int n; public int m = 4; }\nvar s = S(m: 2, n: 3)\nprint(s.n * s.m)"), std::string("6\n"));
    CHECK_EQ(Run("class S { public int n; }\nvar s = S(1, 2)"),
             std::string("ERROR runtime 2: `S(..)` is made from its fields in order (n): it takes at most 1 argument, got 2"));
    CHECK_EQ(Run("class S { public int n; public int m; }\nvar s = S(m: 1)"),
             std::string("ERROR runtime 2: field `n` of S is not set (and has no starting value)"));
    CHECK_EQ(Run("class S { int n; }\nvar s = S(1)"),
             std::string("ERROR runtime 2: 'n' is private to S: only S's own code may use it (write `public` before it, or "
                         "`internal` for the whole script)"));
    CHECK_EQ(Run("class S { public int n; }\nvar s = S(k: 1)"), std::string("ERROR runtime 2: S has no field `k`"));
    CHECK_EQ(Run("class S { public int n\n  public constructor(int a, int b) { n = a + b } }\nvar s = S(1)"),
             std::string("ERROR runtime 3: S has no constructor that takes 1 value"));
    CHECK_EQ(Run("class S { public int n\n  public constructor(int a) { n = a * 2 } }\nprint(S(4).n)"), std::string("8\n"));
    CHECK_EQ(Run("class A { public int v = 1; }\nprint(new A() == new A())"), std::string("false\n"));   // objects compare by identity

    TEST("visibility (owner point 3, design note 75): private to the class's code, internal, constructors, accessors");
    // the class's own code reads another object's private field; the classes extending it are its code too
    CHECK_EQ(Run("class A { int v = 0\n  public constructor(int x) { v = x }\n  public function More(A o) -> bool { return v > o.v } }\n"
                 "class B : A { public constructor(int x) { super(x) }\n  public function Twice() -> int { return v * 2 } }\n"
                 "print(new A(3).More(new A(2)), new B(4).Twice())"),
             std::string("true 8\n"));
    // internal: any code of the script file (it is one module)
    CHECK_EQ(Run("class C { internal int n = 5\n  internal function Get() -> int { return n } }\nvar c = new C()\nprint(c.n, c.Get())"),
             std::string("5 5\n"));
    // a constructor is private unless written otherwise: only the class's code makes objects with it
    CHECK_EQ(Run("class D { int n\n  constructor(int k) { n = k } }\nvar d = new D(1)"),
             std::string("ERROR runtime 3: D's constructor is private: only D's own code may make objects with it (write "
                         "`public` before `constructor`, or `internal` for the whole script)"));
    CHECK_EQ(Run("class E { int n\n  constructor(int k) { n = k }\n  public static function Make() -> E { return new E(7) }\n"
                 "  public function N() -> int { return n } }\nprint(E.Make().N())"),
             std::string("7\n"));
    // `private set`: read from anywhere, set only by the class's code
    CHECK_EQ(Run("class F { int hp = 3\n  public int Hp { get { return hp } private set { hp = value } }\n"
                 "  public function Heal() { Hp = Hp + 1 } }\nvar f = new F()\nf.Heal()\nprint(f.Hp)\nf.Hp = 9"),
             std::string("4\nERROR runtime 7: 'Hp' is private to F: only F's own code may use it (write `public` before it, or "
                         "`internal` for the whole script)"));
    CHECK_EQ(Run("class G { protected int x }"),
             std::string("ERROR syntax 1: error OS2191: `protected` would mean \"seen by the classes that extend this one\", which "
                         "`private` already gives here (a class's own code includes the classes that extend it): write "
                         "`private` (the default for a member), `internal` (this script file) or `public`"));
    CHECK_EQ(Run("class H { public destructor() { } }"),
             std::string("ERROR syntax 1: error OS2192: a destructor has no visibility: it runs wherever the object ends; "
                         "leave the word out"));
    CHECK_EQ(Run("class K { public int Hp { get { return 1 } public set { } } internal int Q { get { return 2 } public set { } } }"),
             std::string("ERROR syntax 1: error OS2192: an accessor can be less visible than its property, not more: `Q` is internal"));

    TEST("named arguments (owner point 8, design note 75): functions, methods and `new`, in any order after positional ones");
    CHECK_EQ(Run("function Box(int width, int height = 2, int depth = 1) -> int { return width * 100 + height * 10 + depth }\n"
                 "class P { public int a\n  public int b\n  public constructor(int x, int y) { a = x; b = y }\n"
                 "  public function Sum(int k, int m = 1) -> int { return a + b + k * m } }\n"
                 "var p = new P(y: 4, x: 1)\nprint(Box(1, depth: 5), Box(height: 3, width: 2), p.a, p.b, p.Sum(m: 3, k: 2))"),
             std::string("125 231 1 4 11\n"));
    CHECK_EQ(Run("class P { public constructor(int x) { } }\nvar p = new P(y: 1)"),
             std::string("ERROR runtime 2: P.constructor() has no parameter 'y'"));

    TEST("`with` copies a struct (its struct fields too) and refuses a class, also under the engine's rules (design note 132)");
    CHECK_EQ(Run("struct Q {\n  public float v\n}\nstruct P {\n  public Q q\n  public float x\n}\n"
                 "var a = P { q = Q { v = 1 }, x = 2 }\nvar b = a with { x = 3 }\nb.q.v = 9\nprint(a.q.v, b.x)"),
             std::string("1 3\n"));
    CHECK_EQ(Run("class C {\n  public float x\n}\nvar a = C { x = 1 }\nvar b = a with { x = 2 }"),
             std::string("ERROR runtime 5: C is a class (its values refer to one shared object): `with` copies only struct "
                         "values (make a new object with C(..))"));
    TEST("statics are shared by every run of the same source");
    {
        const std::string src = "static int runs = 0;\nruns += 1\nprint(runs)";
        CHECK_EQ(Run(src), std::string("1\n"));
        CHECK_EQ(Run(src), std::string("2\n"));   // a second interpreter running the same text sees the same static
    }

    TEST("events: += a function or a lambda subscribes, -= removes, a number still adds");
    {
        Interpreter in;
        InstallStandardLibrary(in);
        CHECK_EQ(Run("function OnHit(n) { print(\"hit\", n) }\nvar log = x => print(\"log\", x)\nHurt += OnHit\nHurt += log\nscore = 1\nscore += 2\nprint(score)", &in),
                 std::string("3\n"));
        std::vector<Value> args{Value{7.0}};
        std::ostringstream out;
        in.SetOutput(&out);
        in.Rt().FireSubs("Hurt", args);
        CHECK_EQ(out.str(), std::string("hit 7\nlog 7\n"));
        in.SetOutput(nullptr);
        CHECK_EQ(Run("Hurt -= OnHit", &in), std::string(""));
        CHECK(in.Rt().HasSub("Hurt"));
        CHECK_EQ(in.Rt().subs.size(), (std::size_t)1);
    }

    TEST("C# wrappers that do nothing still parse: using, namespace, class with a base, attributes, auto-properties");
    CHECK_EQ(Run("using System;\nnamespace Game {\n  public class Hero : Behaviour {\n    [Header(\"Stats\")] public int hp = 3;\n"
                 "    public int Lives { get; set; } = 2;\n    function Start() { print(hp, Lives); }\n  }\n}\nStart()"),
             std::string("3 2\n"));
    CHECK_EQ(Run("enum State { Idle, Run = 5, Jump }\nState s = State.Jump\nprint(s, (int)State.Run)"), std::string("6 5\n"));

    TEST("top-level statement words are not functions (engine parser bug, fixed here)");
    CHECK_EQ(Run("var k = 2\nswitch (k) { case 2: print(\"two\"); break; }"), std::string("two\n"));
    CHECK_EQ(Run("try { throw \"x\" } catch (e) { print(\"caught\", e) }"), std::string("caught x\n"));

    TEST("yield needs a host that runs coroutines");
    CHECK_EQ(Run("function Co() {\n  yield return null;\n}\nCo()"), std::string("ERROR runtime 2: 'yield return' only works in a coroutine the host runs"));

    TEST("ValidateSource lists every problem with its line");
    {
        auto d = ValidateSource("int a = \"three\";\nfunction F() { return 5; }\nvar = 1\nvar ok = 2;\nprint(ok\n");
        int errors = 0;
        bool typeMistake = false, line2 = false;
        for (auto& x : d) {
            if (x.severity == 0) ++errors;
            if (x.line == 1 && x.message.find("can't hold text") != std::string::npos) typeMistake = true;
            if (x.line == 2) line2 = true;   // a script function with no `->` returns what it is given (2026-12-05)
        }
        CHECK(errors >= 2);
        CHECK(typeMistake);
        CHECK(!line2);
        auto w = ValidateSource("public override function Update() { var x = 5f; }");
        bool noEffect = false;
        for (auto& x : w) if (x.severity == 1) noEffect = true;
        CHECK(noEffect);
        CHECK(ValidateSource("var a = 1\nprint(a)").empty());
    }
    TEST_RESULT();
}
