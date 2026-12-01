// C# game scripts on our own interpreter (language "csharp", CSharpScriptVM): the C# language (ECMA-334) parses,
// checks and runs against a real scene; scripts reach the engine only through the OkayEngine script API
// (Okay.<Area>.<Function>, docs/scripting/okay_api.md) and its hooks (OnStart, OnUpdate(float dt) ...); the other
// engine's names are refused with a line and a column; what isn't supported yet says so; Inspector settings; the
// debugger and hot reload; the shipped example (examples/csharp); the language's place in the engine.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Scripting/CSharpScriptVM.hpp"
#include "okay/Components/AnimStateMachine.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/Inventory.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/StarterScripts.hpp"
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/Scripting/ScriptHotReload.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "ScriptIde.hpp"
#include "typed_script_test_kit.hpp"   // the Script Editor's model: New Script templates and file languages
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;

static std::vector<std::string> g_errs, g_logs;
static const float kDt = 1.0f / 60.0f;

static std::vector<ScriptDiagnostic> Diags(const std::string& src) { CSharpScriptVM vm; return vm.ValidateAll(src); }
using typedtest::Has;
using typedtest::Count;
using typedtest::Dump;
static bool Clean(const std::string& src) {
    auto d = Diags(src);
    if (Count(d, 0) != 0) { Dump(d); return false; }
    return true;
}
// One error that contains `text`, at line:col.
static bool ErrorAt(const std::string& src, const std::string& text, int line, int col = -1) {
    auto d = Diags(src);
    if (Has(d, 0, text, line, col)) return true;
    std::printf("    wanted error '%s' at %d:%d, got:\n", text.c_str(), line, col);
    Dump(d);
    return false;
}
// A script class around `body`: the body starts on line 6.
static std::string Cs(const std::string& body) {
    return "using Okay;\nusing System.Collections.Generic;\n\npublic class Hero : Script\n{\n" + body + "\n}\n";
}
static bool ErrHas(const std::string& s) { return typedtest::AnyHas(g_errs, s); }
static bool LogHas(const std::string& s) { return typedtest::AnyHas(g_logs, s); }
static std::string ReadFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

struct World : typedtest::World {
    GameObject* go;
    explicit World(const std::string& src, const char* language = CSharpScriptVM::kLanguage) : typedtest::World(src, language), go(player) {}
    NextScriptVM* Vm() { return static_cast<NextScriptVM*>(sc->VM()); }
};

// ---- the language's place in the engine ----
static void Registry() {
    auto langs = AvailableScriptLanguages();
    CHECK(std::find(langs.begin(), langs.end(), "csharp") != langs.end());
    CHECK(std::string(ScriptLanguageForExtension(".cs")) == "csharp");
    CHECK(std::string(ScriptLanguageForExtension("CS")) == "csharp");
    auto vm = CreateScriptVM("csharp");
    CHECK(vm && std::string(vm->Language()) == "csharp");
    auto old = CreateScriptVM("cs");   // old scenes named the removed Mono backend "cs": they run here now
    CHECK(old && std::string(old->Language()) == "csharp");
    CHECK(RemovedScriptLanguageMessage("csharp").empty());
    CHECK(RemovedScriptLanguageMessage("cs").empty());
    // the starter script a New C# Script begins with compiles clean and runs
    CHECK(Clean(StarterScriptSource("csharp")));
    World w(StarterScriptSource("csharp"));
    CHECK(w.loaded);
    w.Frames(2);
    CHECK_NEAR(w.F("speed"), 1.0f, 1e-6f);
}

// ---- the basics: namespaces, fields, properties, collections, lambdas, enums, switch, text ----
static void Basics() {
    const std::string src =
        "using Okay;\n"
        "using System.Collections.Generic;\n"
        "namespace Game.Scripts\n"
        "{\n"
        "    public class Mover : Script\n"
        "    {\n"
        "        public float speed = 2.5f;\n"
        "        private int lives = 3;\n"
        "        protected double scale = 2.0d;\n"
        "        internal string title = @\"say \"\"hi\"\"\";\n"
        "        private readonly int max = 10;\n"
        "        public int Count { get; set; } = 4;\n"
        "        public int Kills { get; private set; }\n"
        "        public float Doubled => speed * 2;\n"
        "        private int hp = 5;\n"
        "        public int Hp { get { return hp; } set { hp = Math.Clamp(value, 0, max) > 0 ? value : 0; } }\n"
        "        public string result;\n"
        "        public enum Mode { Idle, Run }\n"
        "        public Mode mode = Mode.Run;\n"
        "        #region helpers\n"
        "        static int Twice(int x) => x * 2;\n"
        "        void Bump() => Kills++;\n"
        "        #endregion\n"
        "        void OnStart()\n"
        "        {\n"
        "            var list = new List<int> { 1, 2, 3 };\n"
        "            var d = new Dictionary<string, int>();\n"
        "            int sum = 0;\n"
        "            foreach (var x in list) sum += x;\n"
        "            for (int i = 0; i < 3; i++) { if (i == 1) continue; sum += i; }\n"
        "            d[\"a\"] = sum;\n"
        "            switch (lives) { case 3: sum += 100; break; default: break; }\n"
        "            Bump(); Bump();\n"
        "            Hp = 7;\n"
        "            Hp += 1;\n"
        "            Count += Twice(1);\n"
        "            int whole = (int)(speed * scale);\n"
        "            int big = list.Where(v => v > 1).Sum();\n"
        "            result = $\"{sum} {d[\"a\"]} {Kills} {Hp} {Count} {whole} {Doubled:F1} {title} {max} {mode} {big}\";\n"
        "        }\n"
        "    }\n"
        "}\n";
    CHECK(Clean(src));
    World w(src);
    CHECK(w.loaded);
    w.Frames(1);
    CHECK(w.S("result") == "108 8 2 8 6 5 5.0 say \"hi\" 10 Run 5");
    if (w.S("result") != "108 8 2 8 6 5 5.0 say \"hi\" 10 Run 5") std::printf("    got '%s'\n", w.S("result").c_str());
    {   // a runtime error names the line and the method; the script keeps running next frame
        g_errs.clear();
        World e(Cs("    public int n;\n    void OnUpdate(float dt) { n++; int[] a = new int[2]; if (n == 2) a[5] = 1; }"));
        CHECK(e.loaded);
        e.Frames(4);
        CHECK_NEAR(e.F("n"), 4.0f, 1e-6f);
        CHECK(ErrHas("OnUpdate() line 7"));
        CHECK(ErrHas("Index 5 is outside the array"));
        CHECK(e.Vm()->ErrorCount() == 1);
    }
}

// ---- the C# language (ECMA-334): classes and inheritance, interfaces, structs, static classes, generics ----
// Each script keeps its results in public fields; the test plays a frame and reads them.
static std::string Lang(const std::string& classes, const std::string& start, const std::string& fields) {
    return classes + "\n" + Cs(fields + "\n    void OnStart()\n    {\n" + start + "\n    }\n");
}
static bool RunsTo(const std::string& src, const char* field, const std::string& want) {
    if (!Clean(src)) return false;
    World w(src);
    if (!w.loaded) return false;
    w.Frames(1);
    const std::string got = w.S(field);
    if (got != want) { std::printf("    %s = '%s', wanted '%s'\n", field, got.c_str(), want.c_str()); return false; }
    return true;
}

static void Inheritance() {
    const std::string shapes =
        "public interface INamed { string Label { get; } }\n"
        "public abstract class Shape : INamed\n"
        "{\n"
        "    protected int sides;\n"
        "    public Shape(int s) { sides = s; }\n"
        "    public abstract float Area();\n"
        "    public virtual string Describe() => Label + \" with \" + sides + \" sides\";\n"
        "    public string Label { get { return GetType().Name; } }\n"
        "}\n"
        "public class Square : Shape\n"
        "{\n"
        "    public float size;\n"
        "    public Square(float s) : base(4) { size = s; }\n"
        "    public override float Area() => size * size;\n"
        "}\n"
        "public class Triangle : Shape\n"
        "{\n"
        "    float b, h;\n"
        "    public Triangle(float b, float h) : base(3) { this.b = b; this.h = h; }\n"
        "    public override float Area() => b * h / 2;\n"
        "    public override string Describe() => \"pointy \" + base.Describe();\n"
        "}\n";
    // virtual calls through the base type, base calls, protected fields, an interface property, GetType().Name
    CHECK(RunsTo(Lang(shapes,
        "        var all = new List<Shape> { new Square(2), new Triangle(4, 3) };\n"
        "        float total = 0;\n"
        "        foreach (Shape s in all) total += s.Area();\n"
        "        INamed n = all[1];\n"
        "        result = total + \"|\" + all[0].Describe() + \"|\" + all[1].Describe() + \"|\" + n.Label;\n",
        "    public string result;"), "result", "10|Square with 4 sides|pointy Triangle with 3 sides|Triangle"));
    // is / as / casts, is with a new variable, is null
    CHECK(RunsTo(Lang(shapes,
        "        Shape s = new Triangle(1, 1);\n"
        "        Square q = s as Square;\n"
        "        string a = q == null ? \"not square\" : \"square\";\n"
        "        if (s is Triangle t) a += \" tri \" + t.Area();\n"
        "        Shape none = null;\n"
        "        if (none is null) a += \" none\";\n"
        "        if (s is not Square) a += \" notsq\";\n"
        "        Triangle back = (Triangle)s;\n"
        "        a += \" \" + (back == s);\n"
        "        result = a;\n",
        "    public string result;"), "result", "not square tri 0.5 none notsq True"));
    // a wrong cast is an InvalidCastException that a catch gets
    CHECK(RunsTo(Lang(shapes,
        "        Shape s = new Triangle(1, 1);\n"
        "        try { Square q = (Square)s; result = \"no\"; }\n"
        "        catch (InvalidCastException e) { result = \"caught: \" + e.Message; }\n",
        "    public string result;"), "result", "caught: Can't turn this Triangle into Square"));
    // errors: making an abstract class, a missing override, override of nothing, a sealed base
    CHECK(ErrorAt(Lang(shapes, "        var s = new Shape(3);\n", ""), "Shape is abstract", 32, 17));
    CHECK(ErrorAt("public abstract class A { public abstract int F(); }\npublic class B : A { }\n" + Cs("void OnStart() { }"),
                  "B must override the abstract A.F()", 2, 14));
    CHECK(ErrorAt("public class A { }\npublic class B : A { public override int F() => 1; }\n" + Cs("void OnStart() { }"),
                  "F() overrides nothing", 2, 42));
    CHECK(ErrorAt("public sealed class A { }\npublic class B : A { }\n" + Cs("void OnStart() { }"), "A is sealed", 2, 18));
    CHECK(ErrorAt("public class A { int secret; }\npublic class B : A { public int F() => secret; }\n" + Cs("void OnStart() { }"),
                  "'secret' is private to A", 2, 40));
    CHECK(ErrorAt("public interface I { void Go(); }\npublic class C : I { }\n" + Cs("void OnStart() { }"),
                  "C must have a public Go() to implement I", 2, 14));
}

static void Structs() {
    // a struct is copied when it is stored; a class is shared
    CHECK(RunsTo(Lang(
        "public struct Point { public int x, y; public Point(int x, int y) { this.x = x; this.y = y; } public int Sum() => x + y; }\n"
        "public class Box { public int x; }\n",
        "        Point a = new Point(1, 2);\n"
        "        Point b = a;\n"
        "        b.x = 10;\n"
        "        Box c = new Box(); Box d = c; d.x = 10;\n"
        "        Point[] ps = new Point[2];\n"
        "        ps[1].y = 5;\n"
        "        Point z = default;\n"
        "        result = a.x + \" \" + b.x + \" \" + c.x + \" \" + ps[0].y + ps[1].y + \" \" + a.Sum() + \" \" + z.x;\n",
        "    public string result;"), "result", "1 10 10 05 3 0"));
    CHECK(ErrorAt("public struct P { public int x = 3; }\n" + Cs("void OnStart() { }"), "A struct's field can't have a starting value", 1, 34));
}

static void StaticClasses() {
    CHECK(RunsTo(Lang(
        "public static class Score\n"
        "{\n"
        "    public const int Bonus = 5;\n"
        "    static int total;\n"
        "    public static void Add(int n) { total += n * 2; }\n"
        "    public static int Total => total + Bonus;\n"
        "}\n",
        "        Score.Add(3);\n"
        "        Score.Add(1);\n"
        "        result = \"\" + Score.Total + \" \" + Score.Bonus;\n",
        "    public string result;"), "result", "13 5"));
    CHECK(ErrorAt("public static class U { public int x; }\n" + Cs("void OnStart() { }"), "U is a static class, so 'x' must be static too", 1, 36));
    CHECK(ErrorAt("public static class U { }\n" + Cs("void OnStart() { var u = new U(); }"), "U is a static class", 7, 26));
}

static void Generics() {
    const std::string box =
        "public class Box<T>\n"
        "{\n"
        "    public T value;\n"
        "    List<T> history = new List<T>();\n"
        "    public Box(T v) { value = v; history.Add(v); }\n"
        "    public void Set(T v) { value = v; history.Add(v); }\n"
        "    public int Changes => history.Count;\n"
        "    public T Empty() => default(T);\n"
        "}\n"
        "public class Pair<A, B> { public A first; public B second; public Pair(A a, B b) { first = a; second = b; } }\n";
    CHECK(RunsTo(Lang(box,
        "        var b = new Box<int>(3);\n"
        "        b.Set(b.value + 4);\n"
        "        Box<string> s = new Box<string>(\"hi\");\n"
        "        var p = new Pair<string, float>(\"pi\", 3.5f);\n"
        "        int doubled = b.value * 2;\n"
        "        result = doubled + \" \" + b.Changes + \" \" + s.value.ToUpper() + \" \" + p.first + p.second + \" [\" + b.Empty() + s.Empty() + \"]\" + Pick(1, 2) + Pick(\"x\", \"y\");\n",
        "    public string result;\n"
        "    static T Pick<T>(T a, T b) => b;"), "result", "14 2 HI pi3.5 [0]2y"));
    // a generic method with a lambda: the result type comes from the lambda
    CHECK(RunsTo(Lang("",
        "        var names = Map(new List<int> { 1, 2, 3 }, n => \"#\" + n);\n"
        "        result = string.Join(\",\", names.ToArray());\n",
        "    public string result;\n"
        "    static List<R> Map<T, R>(List<T> xs, Func<T, R> f) { var o = new List<R>(); foreach (var x in xs) o.Add(f(x)); return o; }"),
        "result", "#1,#2,#3"));
    // constraints: members of the constraint's interface
    CHECK(RunsTo(Lang(
        "public interface IScore { int Points(); }\n"
        "public class Coin : IScore { public int Points() => 5; }\n"
        "public class Gem : IScore { public int Points() => 50; }\n"
        "public class Bag<T> where T : IScore { List<T> items = new List<T>(); public void Put(T x) { items.Add(x); } public int Sum() { int s = 0; foreach (var x in items) s += x.Points(); return s; } }\n",
        "        var bag = new Bag<IScore>();\n"
        "        bag.Put(new Coin()); bag.Put(new Gem()); bag.Put(new Coin());\n"
        "        result = \"\" + bag.Sum();\n",
        "    public string result;"), "result", "60"));
    CHECK(ErrorAt(box + Cs("void OnStart() { var b = new Box<int, int>(1); }"), "Box takes 1 type argument", 16, 30));
    CHECK(ErrorAt(Cs("static T Pick<T>(T a) => a;\nvoid OnStart() { var x = Pick(null); }"), "Can't tell what T is", 7, 26));
}

static void DelegatesAndEvents() {
    CHECK(RunsTo(Lang(
        "public delegate int Op(int a, int b);\n"
        "public class Door\n"
        "{\n"
        "    public event Action<string> Opened;\n"
        "    public void Open(string who) { Opened?.Invoke(who); }\n"
        "}\n",
        "        Op add = Add;\n"
        "        Op mul = (a, b) => a * b;\n"
        "        var door = new Door();\n"
        "        door.Opened += Note;\n"
        "        door.Opened += w => log += \"!\";\n"
        "        door.Open(\"Ann\");\n"
        "        door.Opened -= Note;\n"
        "        door.Open(\"Bob\");\n"
        "        result = add(2, 3) + \" \" + mul(2, 3) + \" \" + log;\n",
        "    public string result;\n"
        "    string log = \"\";\n"
        "    int Add(int a, int b) => a + b;\n"
        "    void Note(string who) { log += who; }"), "result", "5 6 Ann!!"));
    CHECK(ErrorAt("public class D { public event Action Went; }\n" + Cs("void OnStart() { var d = new D(); d.Went(); }"),
                  "only D can raise it", 7, 37));
    CHECK(ErrorAt(Cs("void OnStart() { Action<int> a = Jump; }\nvoid Jump() { }"), "Jump() doesn't fit Action<int>", 6, 34));
}

static void Parameters() {
    CHECK(RunsTo(Lang("",
        "        int q, r;\n"
        "        Divide(17, 5, out q, out r);\n"
        "        int n = 1;\n"
        "        Twice(ref n); Twice(ref n);\n"
        "        bool ok = int.TryParse(\"42\", out int parsed);\n"
        "        bool bad = int.TryParse(\"4x\", out var nope);\n"
        "        result = q + \" \" + r + \" \" + n + \" \" + Sum(1, 2, 3) + \" \" + Sum() + \" \" + Greet(\"Ann\") + \" \" + Greet(\"Bo\", punct: \"?\") + \" \" +\n"
        "                 Greet(punct: \".\", who: \"Cy\") + \" \" + ok + parsed + bad + nope;\n",
        "    public string result;\n"
        "    static void Divide(int a, int b, out int q, out int r) { q = a / b; r = a % b; }\n"
        "    static void Twice(ref int x) { x *= 2; }\n"
        "    static int Sum(params int[] xs) { int s = 0; foreach (int x in xs) s += x; return s; }\n"
        "    static string Greet(string who, string greeting = \"hi\", string punct = \"!\") => greeting + \" \" + who + punct;"),
        "result", "3 2 4 6 0 hi Ann! hi Bo? hi Cy. True42False0"));
    CHECK(ErrorAt(Cs("static void F(out int x) { x = 1; }\nvoid OnStart() { int y = 0; F(y); }"), "'x' is an out parameter", 7, 31));
    CHECK(ErrorAt(Cs("static void F(int a, int b = 2) { }\nvoid OnStart() { F(b: 1); }"), "F() needs a value for 'a'", 7, 18));
    CHECK(ErrorAt(Cs("static void F(int a) { }\nvoid OnStart() { F(c: 1); }"), "F() has no parameter called 'c'", 7, 20));
}

static void Exceptions() {
    const std::string err = "public class OutOfAmmo : Exception { public int needed; public OutOfAmmo(int n) : base(\"need \" + n) { needed = n; } }\n";
    CHECK(RunsTo(Lang(err,
        "        string s = \"\";\n"
        "        try { Fire(0); s += \"fired\"; }\n"
        "        catch (OutOfAmmo e) { s += \"ammo:\" + e.Message + \":\" + e.needed; }\n"
        "        catch (Exception e) { s += \"other\"; }\n"
        "        finally { s += \" done\"; }\n"
        "        try { int z = 0; int x = 5 / z; } catch (DivideByZeroException) { s += \" div\"; }\n"
        "        try { List<int> l = null; l.Add(1); } catch (NullReferenceException e) { s += \" null\"; }\n"
        "        try { var l = new List<int>(); int y = l[3]; } catch (Exception e) { s += \" \" + e.GetType().Name; }\n"
        "        try { int.Parse(\"zz\"); } catch (FormatException e) { s += \" format\"; }\n"
        "        try { try { throw new InvalidOperationException(\"inner\"); } catch (Exception e) { s += \" again\"; throw; } }\n"
        "        catch (InvalidOperationException e) { s += \" \" + e.Message; }\n"
        "        s += \" \" + Early();\n"
        "        result = s + \" \" + log;\n",
        "    public string result;\n"
        "    string log = \"\";\n"
        "    void Fire(int ammo) { if (ammo == 0) throw new OutOfAmmo(3); }\n"
        "    int Early() { try { return 1; } finally { log += \"fin\"; } }"),
        "result", "ammo:need 3:3 done div null ArgumentOutOfRangeException format again inner 1 fin"));
    // an exception nobody catches stops that call with an error naming the line and the calls it went through
    {
        g_errs.clear();
        const std::string src = err + Cs("void OnStart() { Outer(); }\nvoid Outer() { Inner(); }\nvoid Inner() { throw new OutOfAmmo(2); }");
        World w(src);
        CHECK(w.loaded);
        w.Frames(1);
        CHECK(ErrHas("OutOfAmmo: need 2"));
        CHECK(ErrHas("at Hero.Inner() line 9"));
        CHECK(ErrHas("at Hero.Outer() line 8"));
    }
    CHECK(ErrorAt(Cs("void OnStart() { throw; }"), "only works inside a catch", 6, 18));
    CHECK(ErrorAt(Cs("void OnStart() { throw 5; }"), "throw needs an exception", 6, 24));
    CHECK(ErrorAt(Cs("void OnStart() { try { } catch (Exception) { } catch (FormatException) { } }"), "This catch can never run", 6, 48));
    CHECK(ErrorAt(Cs("int F() { try { return 1; } finally { return 2; } }\nvoid OnStart() { F(); }"), "A finally block can't return", 6, 39));
}

static void TextAndChars() {
    CHECK(RunsTo(Lang("",
        "        string s = \"  Hello, World  \".Trim();\n"
        "        string[] parts = s.Split(',');\n"
        "        char c = s[0];\n"
        "        int letters = 0;\n"
        "        foreach (char ch in s) if (char.IsLetter(ch)) letters++;\n"
        "        char next = (char)(c + 1);\n"
        "        result = s.Length + \" \" + s.ToUpper() + \" \" + parts[1].Trim() + \" \" + s.Substring(7, 5) + \" \" + s.IndexOf(\"World\") + \" \" +\n"
        "                 s.Contains(\"lo\") + \" \" + s.Replace(\"l\", \"L\") + \" \" + c + next + \" \" + (int)'A' + \" \" + letters + \" \" +\n"
        "                 string.Join(\"-\", parts) + \" \" + string.Format(\"{0}={1:F1}\", \"x\", 2.26f) + \" \" + string.IsNullOrEmpty(\"\");\n",
        "    public string result;"),
        "result", "12 HELLO, WORLD World World 7 True HeLLo, WorLd HI 65 10 Hello- World x=2.3 True"));
    CHECK(RunsTo(Lang("",
        "        float f = 1234.5678f;\n"
        "        int n = 7;\n"
        "        result = $\"{f:F2} {f:N1} {n:D3} {0.25f:P0} {255:X} {f:0.0} {n.ToString(\"D2\")} {f.ToString(\"F0\")} {int.Parse(\" 12 \") + 1} {float.Parse(\"2.5\") * 2}\";\n",
        "    public string result;"),
        "result", "1234.57 1,234.6 007 25% FF 1234.6 07 1235 13 5"));
    CHECK(ErrorAt(Cs("void OnStart() { char c = 'ab'; }"), "A char holds one letter", 6, 27));
    CHECK(ErrorAt(Cs("void OnStart() { float f = 1; string s = $\"{f:Q4}\"; }"), "isn't a number format", 6, 47));
    CHECK(ErrorAt(Cs("void OnStart() { string s = \"x\"; int n = s.Lenght; }"), "Did you mean 'Length'", 6, 44));
}

static void MoreLanguageErrors() {
    // what still isn't supported is an error at its line and column, never silently skipped
    CHECK(ErrorAt(Cs("async void OnStart() { }"), "C# feature 'async' isn't supported yet", 6, 1));
    CHECK(ErrorAt(Cs("public static int operator +(int a, int b) => a;"), "operator", 6, 19));
    CHECK(ErrorAt(Cs("void OnStart() { int x = 5; x = x << 1; }"), "C# feature '<<'", 6, 35));
    CHECK(ErrorAt("public class B<T> { public T Make() => new T(); }\n" + Cs("void OnStart() { }"), "C# feature 'new T()'", 1, 40));
    CHECK(ErrorAt(Cs("void OnStart() { object o = 1; }"), "C# type 'object' isn't supported yet", 6, 18));
}

// ---- hostile input: never crashes, always ends ----
static void Fuzz() {
    const std::string base = ReadFile(std::string(OKAY_SOURCE_DIR) + "/examples/csharp/Pulser.cs");
    Random rng(12345);
    int n = 0;
    for (int i = 0; i < 200 && !base.empty(); ++i) {
        std::string s = base;
        for (int k = 0; k < 4; ++k) {
            const std::size_t at = (std::size_t)rng.Range(0, (int)s.size());
            const char* junk[] = {"{", "}", "yield", ";", "(", "\"", "'", "#if", "=>", "get;", "@\"", "<", "IEnumerator", "[", "]"};
            s.insert(at, junk[rng.Range(0, 15)]);
        }
        auto d = Diags(s);
        if (Count(d, 0) == 0) {
            World w(s);
            w.Frames(3);
        }
        ++n;
    }
    CHECK(n == 200);
}



// ---- the debugger (okay/Scripting/ScriptDebug.hpp): breakpoints, steps, the call stack, locals, watches, errors ----
static void Debugger() {
    using namespace scriptdbg;
    ScriptDebugger& dbg = ScriptDebugger::Get();
    const std::string src = Cs(
        "    public int total;\n"                                            // 6
        "    List<int> seen = new List<int>();\n"                           // 7
        "    int Add(int a, int b)\n"                                       // 8
        "    {\n"                                                           // 9
        "        int sum = a + b;\n"                                        // 10
        "        return sum;\n"                                             // 11
        "    }\n"                                                           // 12
        "    void OnStart()\n"                                              // 13
        "    {\n"                                                           // 14
        "        int x = 2;\n"                                              // 15
        "        seen.Add(x);\n"                                            // 16
        "        total = Add(x, 3);\n"                                      // 17
        "        total += 1;\n"                                             // 18
        "    }\n");                                                         // 19
    Scene scene("dbg");
    GameObject* go = scene.CreateGameObject("Player");
    auto* sc = go->AddComponent<ScriptComponent>("csharp");
    CHECK(sc->LoadSource(src));
    const std::string file = sc->DebugFile();
    std::vector<StopEvent> stops;
    std::vector<std::string> watched;
    dbg.ClearBreakpoints();
    dbg.ClearWatches();
    dbg.AddWatch("x");
    dbg.AddWatch("seen.Count");
    dbg.onStop = [&](const StopEvent& ev) {
        stops.push_back(ev);
        if (stops.size() == 1) {   // at line 17: step into Add
            Variable v;
            std::string err;
            if (ev.target && ev.target->Evaluate("total", 0, v, err)) watched.push_back(v.value);
            dbg.RequestStep(Step::Into);
        } else if (stops.size() == 2) {
            dbg.RequestStep(Step::Over);   // line 10 -> 11
        } else if (stops.size() == 3) {
            dbg.RequestStep(Step::Out);    // back in OnStart, line 18
        } else {
            dbg.Continue();
        }
    };
    dbg.SetBreakpoint(file, 17, true);
    scene.Start();
    scene.Update(kDt);
    dbg.onStop = nullptr;
    dbg.ClearBreakpoints();
    dbg.ClearWatches();
    CHECK(stops.size() == 4);
    if (stops.size() == 4) {
        CHECK(stops[0].language == "csharp" && stops[0].line == 17 && stops[0].reason == StopReason::Breakpoint);
        CHECK(!stops[0].frames.empty() && stops[0].frames[0].function == "Hero.OnStart()");
        bool hasX = false;
        for (const Variable& v : stops[0].locals) if (v.name == "x" && v.value == "2") hasX = true;
        CHECK(hasX);
        CHECK(stops[0].watches.size() == 2 && stops[0].watches[0].ok && stops[0].watches[0].value.value == "2" &&
              stops[0].watches[1].ok && stops[0].watches[1].value.value == "1");
        CHECK(watched.size() == 1 && watched[0] == "0");
        CHECK(stops[1].line == 10 && stops[1].frames.size() == 2 && stops[1].frames[0].function == "Hero.Add()" && stops[1].frames[1].line == 17);
        bool hasA = false;
        for (const Variable& v : stops[1].locals) if (v.name == "a" && v.value == "2") hasA = true;
        CHECK(hasA);
        CHECK(stops[2].line == 11);
        bool hasSum = false;
        for (const Variable& v : stops[2].locals) if (v.name == "sum" && v.value == "5") hasSum = true;
        CHECK(hasSum);
        CHECK(stops[3].line == 18 && stops[3].frames.size() == 1);
    }
    CHECK_NEAR(sc->VM()->GetGlobal("total").AsFloat(), 6.0f, 1e-6f);
    // a runtime error stops at its line with its message before the script gives up on the call
    {
        Scene es("err");
        auto* esc = es.CreateGameObject("E")->AddComponent<ScriptComponent>("csharp");
        CHECK(esc->LoadSource(Cs("    public int n;\n    void OnStart() { int[] a = new int[1]; n = a[3]; }")));
        std::vector<StopEvent> errStops;
        dbg.onStop = [&](const StopEvent& ev) { errStops.push_back(ev); };
        dbg.stopOnErrors = true;
        es.Start();
        dbg.onStop = nullptr;
        CHECK(errStops.size() == 1 && errStops[0].reason == StopReason::Error && errStops[0].line == 7 &&
              errStops[0].message.find("Index 3 is outside the array") != std::string::npos);
    }
    // an exception the script catches is not an error stop
    {
        Scene cs("caught");
        auto* csc = cs.CreateGameObject("C")->AddComponent<ScriptComponent>("csharp");
        CHECK(csc->LoadSource(Cs("    public string r;\n    void OnStart() { try { int z = 0; int q = 1 / z; } catch (DivideByZeroException) { r = \"ok\"; } }")));
        int n = 0;
        dbg.onStop = [&](const StopEvent&) { ++n; };
        cs.Start();
        dbg.onStop = nullptr;
        CHECK(n == 0 && csc->VM()->GetGlobal("r").AsString() == "ok");
    }
}

// ---- hot reload: a script edited while the game runs keeps its values ----
static void HotReload() {
    World w(Cs("    public int count;\n    public List<string> names = new List<string>();\n    public float speed = 1;\n"
               "    void OnUpdate(float dt) { count++; if (names.Count < 3) names.Add(\"n\" + count); }"));
    CHECK(w.loaded);
    w.Frames(5);
    CHECK_NEAR(w.F("count"), 5.0f, 1e-6f);
    HotReloadResult r;
    // the new version counts by ten and has a new field; count, names and speed keep their values
    CHECK(w.sc->HotSwap(Cs("    public int count;\n    public List<string> names = new List<string>();\n    public float speed = 1;\n"
                           "    public string note = \"new\";\n"
                           "    void OnUpdate(float dt) { count += 10; note = names.Count + \" names\"; }"), &r));
    CHECK(r.ok);
    CHECK(std::find(r.kept.begin(), r.kept.end(), "count") != r.kept.end());
    CHECK(std::find(r.kept.begin(), r.kept.end(), "names") != r.kept.end());
    CHECK(std::find(r.added.begin(), r.added.end(), "note") != r.added.end());
    w.Frames(1);
    CHECK_NEAR(w.F("count"), 15.0f, 1e-6f);
    CHECK(w.S("note") == "3 names");
    // a version that doesn't compile keeps the running one
    HotReloadResult bad;
    CHECK(!w.sc->HotSwap(Cs("    void OnUpdate(float dt) { nope(); }"), &bad));
    CHECK(!bad.ok && bad.error.find("nope") != std::string::npos);
    w.Frames(1);
    CHECK_NEAR(w.F("count"), 25.0f, 1e-6f);
    // a field whose type changed starts again
    HotReloadResult changed;
    CHECK(w.sc->HotSwap(Cs("    public string count = \"text\";\n    void OnUpdate(float dt) { }"), &changed));
    CHECK(std::find(changed.dropped.begin(), changed.dropped.end(), "count") != changed.dropped.end());
    CHECK(w.S("count") == "text");
}

// ---- every area of the OkayEngine API from C#, checked against real engine state; messages to and from Lua,
// JavaScript, OkayScript and a visual script ----
static void EngineAreas() {
    okayapi::ResetServices();
    Scene s("CsAreas");
    // the objects the calls act on: a floor to land on, a camera, a text label, and the player with its parts
    auto make = [&](const char* name, Vec3 at) { GameObject* g = s.CreateGameObject(name); g->transform->SetPosition(at); return g; };
    make("Floor", {0, 0, 0})->AddComponent<BoxCollider3D>()->size = {30, 1, 30};
    auto* camera = make("Cam", {0, 5, -8})->AddComponent<Camera>();
    auto* text = make("Label", {0, 0, 0})->AddComponent<TextRenderer>();
    // scripts in the other languages, each on its own object
    auto scripted = [&](const char* name, const char* language, const std::string& source) {
        auto* c = make(name, {0, 0, 0})->AddComponent<ScriptComponent>(language);
        std::string e;
        CHECK(c->LoadSource(source, &e));
        if (!e.empty()) std::printf("    %s: %s\n", name, e.c_str());
        return c;
    };
    auto* doorSc = scripted("Door", "lua",   // Lua: answers a call, and calls the C# script back
        "local Door = { from_cs = 0 }\n"
        "function Door:double_it(x) return x * 2 end\n"
        "function Door:on_start() self.from_cs = Okay.Scripts.call(\"take_hit\", 5, \"Player\") end\n"
        "return Door\n");
    scripted("Panel", "javascript", "export default class Panel {\n    triple(x) { return x * 3; }\n}\n");
    auto* noteSc = scripted("Note", "okayscript",   // OkayScript: reads the shared store and sends the C# script a message
        "var read = 0;\nfunction on_update(dt) { read = Okay.Store.get(\"cs_score\", 0); Okay.Events.send(\"bump\", 2, \"Player\"); }\n");
    auto* vsc = make("Graph", {0, 0, 0})->AddComponent<VisualScriptComponent>();   // hears "hello", announces "ping" with its value
    std::string vsErr;
    CHECK(vsc->LoadFromText(
        "node 1 OnEvent hello\nentry OnEvent:hello 1\nnode 2 EventValue\nnode 3 SetVar got\nexec 1 0 3\ndata 3 0 2 0\n"
        "node 4 Const \"ping\"\nnode 5 Okay.Events.Announce/2\nexec 3 0 5\ndata 5 0 4 0\ndata 5 1 2 0\n", &vsErr));
    GameObject* player = make("Player", {0, 4, 0});
    player->AddComponent<BoxCollider3D>();
    auto* body = player->AddComponent<Rigidbody3D>();
    auto* machine = player->AddComponent<AnimStateMachine>();
    auto* src = player->AddComponent<AudioSource>();
    src->clip.samples.assign(22050, 0.2f);   // half a second of a quiet tone: something to play
    auto* inv = player->AddComponent<Inventory>();
    inv->capacity = 6;
    auto* sc = player->AddComponent<ScriptComponent>("csharp");
    std::string err;
    CHECK(sc->LoadSource(
        "using Okay;\n"
        "public class Hero : Script\n"
        "{\n"
        "    public int timerFired, everyCount, hit, luaAnswer, jsAnswer, sent, coins, stored, health = 100, bumps, tagged, near;\n"
        "    public string heard = \"\", found = \"\", labelText = \"\";\n"
        "    public float startX, delta;\n"
        "    public bool playing, key, lambdaRan, removedOk;\n"
        "    void OnStart()\n"
        "    {\n"
        "        Okay.Log(\"C# area test starting\");\n"
        "        Okay.Transform.SetPosition(new Vector3(1, 4, 0));\n"
        "        Okay.Transform.MoveBy(new Vector3(1, 0, 0));\n"
        "        startX = Okay.Transform.Position().x;\n"
        "        Okay.Objects.SetTag(\"Hero\");\n"
        "        found = Okay.Objects.Name(Okay.Objects.FindTagged(\"Hero\"));\n"
        "        foreach (GameObject g in Okay.Objects.AllTagged(\"Hero\")) tagged++;\n"
        "        near = Okay.Physics.OverlapSphere(new Vector3(0, 0, 0), 3f).Count;\n"
        "        Okay.Physics.SetVelocity(new Vector3(0, -6, 0));\n"
        "        Okay.Audio.Play();\n"
        "        playing = Okay.Audio.IsPlaying();\n"
        "        Okay.Animation.SetNumber(\"speed\", 3.5f);\n"
        "        Okay.Animation.SetFlag(\"grounded\", true);\n"
        "        Okay.UI.SetText(\"Score 5\", \"Label\");\n"
        "        labelText = Okay.UI.Text(\"Label\");\n"
        "        Okay.Camera.SetMain(\"Cam\");\n"
        "        Okay.Camera.SetFov(48);\n"
        "        Okay.Timer.After(0.05f, \"Tick\");\n"
        "        Okay.Timer.Every(0.02f, Count);\n"
        "        Okay.Timer.After(0.1f, () => lambdaRan = true);\n"
        "        Okay.Events.Listen(\"ping\", \"OnPing\");\n"
        "        Okay.Store.Set(\"cs_score\", 7);\n"
        "        stored = (int)Okay.Store.Get(\"cs_score\", 0);\n"
        "        luaAnswer = (int)Okay.Scripts.Call(\"double_it\", 21, \"Door\");\n"
        "        jsAnswer = (int)Okay.Scripts.Call(\"triple\", 5, \"Panel\");\n"
        "        sent = Okay.Events.Send(\"hello\", \"from csharp\", \"Graph\");\n"
        "        Okay.Inventory.Add(\"apple\", 3);\n"
        "        Okay.Inventory.Take(\"apple\", 1);\n"
        "        coins = Okay.Inventory.Count(\"apple\");\n"
        "        key = Okay.Input.KeyHeld(\"space\");\n"
        "        GameObject temp = Okay.Objects.Create(\"Temp\");\n"
        "        Okay.Objects.Remove(temp);\n"
        "    }\n"
        "    public void Tick() { timerFired++; }\n"
        "    void Count() { everyCount++; }\n"
        "    public void OnPing(string p) { heard = p; }\n"
        "    public int TakeHit(int n) { health -= n; return health; }\n"
        "    public void Bump(int n) { bumps += n; }\n"
        "    void OnUpdate(float dt) { delta = dt; }\n"
        "    void OnHitBegin(GameObject other) { if (Okay.Objects.Name(other) == \"Floor\") hit = 1; }\n"
        "}\n", &err));
    if (!err.empty()) std::printf("    csharp: %s\n", err.c_str());
    s.Start();
    s.Update(kDt);
    auto G = [&](const char* n) { return sc->VM()->GetGlobal(n); };
    CHECK_NEAR(player->transform->Position().x, 2.0f, 1e-3f);   // Transform
    CHECK_NEAR(G("startX").AsFloat(), 2.0f, 1e-3f);
    CHECK(player->tag == "Hero" && G("found").AsString() == "Player");   // Objects
    CHECK(!s.Find("Temp"));
    CHECK_NEAR(G("tagged").AsFloat(), 1.0f, 1e-6f);   // a list of objects is a List<GameObject>
    CHECK(G("near").AsFloat() >= 1.0f);                // the floor's collider touches the sphere
    CHECK(body->velocity.y <= -6.0f + 1e-3f);                         // Physics
    CHECK(G("playing").AsBool() && src->IsPlaying());                   // Audio
    CHECK_NEAR(machine->GetFloat("speed"), 3.5f, 1e-4f);                // Animation
    CHECK(machine->GetBool("grounded"));
    CHECK(text->text == "Score 5" && G("labelText").AsString() == "Score 5");   // UI
    CHECK(s.mainCamera == camera);                                       // Camera
    CHECK_NEAR(camera->fieldOfView, 48.0f, 1e-4f);
    CHECK_NEAR(G("stored").AsFloat(), 7.0f, 1e-6f);                      // Store
    CHECK(inv->Count("apple") == 2 && G("coins").AsFloat() == 2.0f);     // Inventory
    CHECK(!G("key").AsBool());                                           // Input: nothing held
    CHECK_NEAR(G("delta").AsFloat(), kDt, 1e-6f);                        // OnUpdate(float dt)
    // C# -> Lua and JavaScript with answers back; C# -> visual script -> announce -> C# listener
    CHECK_NEAR(G("luaAnswer").AsFloat(), 42.0f, 1e-6f);
    CHECK_NEAR(G("jsAnswer").AsFloat(), 15.0f, 1e-6f);
    CHECK_NEAR(G("sent").AsFloat(), 1.0f, 1e-6f);
    CHECK(vsc->GetVariable("got").AsString() == "from csharp");
    CHECK(G("heard").AsString() == "from csharp");
    // Lua -> C# (take_hit reaches the public TakeHit, its answer goes back); OkayScript -> C# message and the shared store
    CHECK_NEAR(doorSc->VM()->GetGlobal("from_cs").AsFloat(), 95.0f, 1e-6f);
    CHECK_NEAR(G("health").AsFloat(), 95.0f, 1e-6f);
    CHECK_NEAR(noteSc->VM()->GetGlobal("read").AsFloat(), 7.0f, 1e-6f);
    CHECK(G("bumps").AsFloat() >= 2.0f);
    for (int i = 0; i < 90; ++i) s.Update(kDt);                          // Timer and the hit hook need time
    CHECK_NEAR(G("timerFired").AsFloat(), 1.0f, 1e-6f);
    CHECK(G("everyCount").AsFloat() >= 40.0f);
    CHECK(G("lambdaRan").AsBool());
    CHECK_NEAR(G("hit").AsFloat(), 1.0f, 1e-6f);                         // fell onto the floor: OnHitBegin(other = Floor)
    // an object the call needs isn't there: a runtime error at the line (C# stops the call, the game keeps running)
    g_errs.clear();
    World w(Cs("    void OnStart() { Okay.Physics.Kick(new Vector3(0, 1, 0)); }"));
    w.Frames(1);
    CHECK(ErrHas("OnStart() line 6"));
}

// ---- the other engine's names are refused, with line, column and what to use ----
static void RemovedNames() {
    CHECK(ErrorAt("using UnityEngine;\npublic class A : MonoBehaviour { }\n", "is not part of the OkayEngine API", 2, 18));
    CHECK(ErrorAt(Cs("void Update() { }"), "'Update' is not part of the OkayEngine API; use 'OnUpdate'", 6, 6));
    CHECK(ErrorAt(Cs("void OnStart() { Debug.Log(\"x\"); }"), "'Debug.Log' is not part of the OkayEngine API; use 'Okay.Log'", 6, 18));
    CHECK(ErrorAt(Cs("void OnUpdate(float dt) { float t = Time.deltaTime; }"), "use 'Okay.Time.Delta'", 6, 37));
    CHECK(ErrorAt(Cs("void OnStart() { bool b = Input.GetKey(KeyCode.Space); }"), "use 'Okay.Input.KeyHeld'", 6, 27));
    CHECK(ErrorAt(Cs("[SerializeField] int speed;"), "'SerializeField' is not part of the OkayEngine API", 6, 2));
    CHECK(ErrorAt(Cs("void OnTriggerEnter(GameObject other) { }"), "use 'OnOverlapBegin'", 6, 6));
    CHECK(ErrorAt(Cs("void OnStart() { Destroy(Okay.Objects.Self()); }"), "use 'Okay.Objects.Remove'", 6, 18));
    {   // several at once, each with its own line
        auto d = Diags(Cs("void Start() { }\nvoid OnStart() { print(\"x\"); }"));
        CHECK(Has(d, 0, "'Start' is not part of the OkayEngine API", 6));
        CHECK(Has(d, 0, "'print' is not part of the OkayEngine API", 7));
    }
}

// ---- Inspector settings: public fields, described by a "// setting" line ----
static void Settings() {
    const std::string src = Cs(
        "    // setting group=\"Movement\" range=0..10 unit=\"m/s\" tip=\"How fast\"\n"
        "    public float speed = 2.5f;\n"
        "    // setting tip=\"How many\"\n"
        "    int lives = 3;\n"
        "    public string title = \"Hero\";\n"
        "    public bool flying;\n"
        "    public Vector3 offset = new Vector3(1, 2, 3);\n"
        "    private float secret = 9;\n"
        "    public int Score { get; set; }\n"
        "    public const int Max = 3;\n"
        "    public GameObject target;\n"
        "    void OnUpdate(float dt) { secret += lives; }\n");
    auto st = CSharpScriptVM::Settings(src);
    std::vector<std::string> names;
    for (auto& x : st) names.push_back(x.name);
    CHECK((names == std::vector<std::string>{"speed", "lives", "title", "flying", "offset", "target"}));
    if (st.size() == 6) {
        CHECK(st[0].type == "float" && st[0].defaultText == "2.5" && st[0].header == "Movement" && st[0].hasRange &&
              st[0].rangeMax == 10.0f && st[0].unit == "m/s" && st[0].tooltip == "How fast");
        CHECK(st[1].type == "int" && st[1].defaultText == "3" && st[1].tooltip == "How many");
        CHECK(st[2].defaultText == "\"Hero\"");
        CHECK(st[4].type == "Vector3" && st[4].defaultText == "new Vector3(1, 2, 3)");
        CHECK(st[5].type == "GameObject");
    }
    World w(src);
    CHECK(w.loaded);
    w.sc->fields["speed"] = "7";
    w.sc->fields["lives"] = "5";
    w.sc->ApplyFieldOverrides();
    CHECK_NEAR(w.F("speed"), 7.0f, 1e-6f);
    CHECK_NEAR(w.F("lives"), 5.0f, 1e-6f);
    CHECK(CSharpScriptVM::Settings(Cs("    object q;")).empty());   // doesn't compile: no settings
}

// ---- the hooks: when the engine calls them ----
static void Hooks() {
    World w(Cs(
        "    public string order = \"\";\n"
        "    public int steps, updates, afters;\n"
        "    public float stepDt;\n"
        "    void OnCreate() { order += \"create \"; }\n"
        "    void OnSwitchOn() { order += \"on \"; }\n"
        "    void OnStart() { order += \"start \"; }\n"
        "    void OnUpdate() { updates++; }\n"
        "    void OnStep(float dt) { steps++; stepDt = dt; }\n"
        "    void OnAfterUpdate(float dt) { afters++; }\n"
        "    void OnSwitchOff() { order += \"off \"; }\n"
        "    void OnOverlapBegin(GameObject other) { order += \"overlap:\" + Okay.Objects.Name(other) + \" \"; }\n"));
    CHECK(w.loaded);
    w.Frames(30);
    CHECK(w.S("order") == "create on start ");
    CHECK_NEAR(w.F("updates"), 30.0f, 1e-6f);
    CHECK_NEAR(w.F("afters"), 30.0f, 1e-6f);
    CHECK(w.F("steps") >= 20.0f && w.F("stepDt") > 0.0f);
    GameObject* coin = w.scene.CreateGameObject("Coin");
    w.sc->VM()->CallEventWith("on_trigger_enter", vs::VsValue::Object(coin->InstanceId()));   // what the physics step sends
    w.sc->OnDisable();   // the engine switching the object off
    CHECK(w.S("order") == "create on start overlap:Coin off ");
    CHECK(ErrorAt(Cs("void OnUpdate(int dt) { }"), "OnUpdate() gets the seconds as a float", 6, 19));
    CHECK(ErrorAt(Cs("void OnOverlapBegin(string other) { }"), "write OnOverlapBegin(GameObject other)", 6, 28));
}

// ---- the shipped example (examples/csharp): it compiles clean and visibly does things in Play ----
static void Example() {
    const std::string dir = std::string(OKAY_SOURCE_DIR) + "/examples/csharp/";
    for (const char* f : {"Spinner.cs", "PlayerMover.cs", "Pulser.cs"}) {
        const std::string src = ReadFile(dir + f);
        CHECK(!src.empty());
        auto d = Diags(src);
        if (Count(d, 0) || Count(d, 1)) { std::printf("    %s:\n", f); Dump(d); }
        CHECK(Count(d, 0) == 0 && Count(d, 1) == 0);
    }
    auto settings = CSharpScriptVM::Settings(ReadFile(dir + "Spinner.cs"));
    CHECK(settings.size() == 3);
    if (settings.size() == 3)
        CHECK(settings[0].name == "degreesPerSecond" && settings[0].header == "Turning" && settings[0].hasRange &&
              settings[1].name == "bobHeight" && settings[2].name == "bobSpeed");
    Scene s("example");
    std::string err;
    CHECK(SceneSerializer::LoadFromFile(s, dir + "csharp_scripts.okayscene", &err));
    GameObject* spinner = s.Find("Spinner");
    GameObject* pulser = s.Find("Pulser");
    GameObject* player = s.Find("Player");
    CHECK(spinner && pulser && player);
    if (!spinner || !pulser || !player) return;
    for (auto* go : {spinner, pulser, player}) {
        auto* sc = go->GetComponent<ScriptComponent>();
        CHECK(sc && sc->Language() == "csharp" && sc->VM());
        // the scene's copy of each script is the file beside it
        if (sc) CHECK(sc->Source() == ReadFile(dir + (go == spinner ? "Spinner.cs" : go == pulser ? "Pulser.cs" : "PlayerMover.cs")));
    }
    g_errs.clear();
    g_logs.clear();
    s.Start();
    const Vec3 spin0 = spinner->transform->Rotation().ToEuler();
    const float y0 = spinner->transform->Position().y;
    for (int i = 0; i < 30; ++i) s.Update(kDt);   // half a second: about 45 degrees
    const Vec3 spin1 = spinner->transform->Rotation().ToEuler();
    CHECK(std::fabs(spin1.y - spin0.y) > 30.0f && std::fabs(spin1.y - spin0.y) < 60.0f);
    CHECK(std::fabs(spinner->transform->Position().y - y0) > 0.1f);   // it bobs
    for (int i = 0; i < 130; ++i) s.Update(kDt);   // past two seconds: the pulser's third step
    CHECK(LogHas("Spinner starts spinning at 90 degrees a second"));
    CHECK(LogHas("Pulser step 0: small (1.0), 1 times so far"));
    CHECK(LogHas("Pulser step 1: middle (1.5)"));
    CHECK(LogHas("Pulser step 2: big (2.0)"));
    CHECK_NEAR(pulser->transform->LossyScale().x, 2.0f, 1e-4f);
    for (auto& e : g_errs) std::printf("    %s\n", e.c_str());
    CHECK(g_errs.empty());
    const std::string text = SceneSerializer::Serialize(s);   // a scene with C# scripts saves and loads again
    CHECK(text.find("script \"csharp\"") != std::string::npos);
    Scene back("back");
    CHECK(SceneSerializer::Deserialize(back, text));
    GameObject* again = back.Find("Pulser");
    CHECK(again && again->GetComponent<ScriptComponent>() && again->GetComponent<ScriptComponent>()->VM());
}

// ---- the Script Editor's data: completion, templates, snippets ----
static void EditorData() {
    auto names = CSharpScriptVM::CompletionNames();
    for (const char* n : {"Okay", "Script", "OnUpdate", "OnOverlapBegin", "foreach", "try", "interface"})
        CHECK(std::find(names.begin(), names.end(), n) != names.end());
    for (const char* n : {"MonoBehaviour", "StartCoroutine", "KeyCode", "WaitForSeconds"})
        CHECK(std::find(names.begin(), names.end(), n) == names.end());
    CHECK(CSharpScriptVM::CompletionDoc("OnUpdate").find("void OnUpdate(float dt)") != std::string::npos);
    CHECK(!CSharpScriptVM::CompletionDoc("Okay.Transform.MoveBy").empty());
    auto members = CSharpScriptVM::CompletionMembers("Okay.Transform");
    CHECK(std::find(members.begin(), members.end(), "MoveBy") != members.end());
    const auto& kw = CSharpScriptVM::Keywords();
    CHECK(std::find(kw.begin(), kw.end(), "foreach") != kw.end());
    const auto ts = scriptide::TemplatesFor("csharp");
    CHECK(ts.size() == 5);
    for (const auto& t : ts) {   // every New C# Script template compiles clean and runs
        const std::string src = scriptide::FillTemplate(t.body, "Door");
        auto d = Diags(src);
        if (Count(d, 0) || Count(d, 1)) { std::printf("    template %s:\n", t.id.c_str()); Dump(d); }
        CHECK(Count(d, 0) == 0 && Count(d, 1) == 0);
        World w(src);
        CHECK(w.loaded);
        w.Frames(3);
    }
    CHECK(Clean(scriptide::StarterScriptNamed("csharp", "My Door")));
    CHECK(scriptide::LanguageForPath("Assets/Scripts/Door.cs") == std::string(ScriptLanguageForExtension(".cs")));
    for (const auto& sn : scriptide::BuiltinSnippets()) {   // the C# snippets compile as members or inside a method
        if (sn.language != "csharp") continue;
        const bool member = sn.body.find("void ") != std::string::npos || sn.body.find("public ") != std::string::npos ||
                            sn.body.find("setting") != std::string::npos;
        const std::string src = member ? Cs("    List<int> items = new List<int>();\n" + sn.body)
                                       : Cs("    List<int> items = new List<int>();\n    void Use()\n    {\n" + sn.body + "\n    }\n    void OnStart() { Use(); }");
        auto d = Diags(src);
        if (Count(d, 0)) { std::printf("    snippet %s:\n", sn.title.c_str()); Dump(d); }
        CHECK(Count(d, 0) == 0);
    }
}

int main() {
    RUN_SUITE("csharp_script");
    Log::sink = [](Log::Level l, const std::string& m) {
        if (l >= Log::Level::Error) g_errs.push_back(m); else g_logs.push_back(m);
    };
    Registry();
    Basics();
    Hooks();
    Settings();
    EngineAreas();
    RemovedNames();
    Inheritance();
    Structs();
    StaticClasses();
    Generics();
    DelegatesAndEvents();
    Parameters();
    Exceptions();
    TextAndChars();
    MoreLanguageErrors();
    Debugger();
    HotReload();
    Example();
    EditorData();
    Fuzz();
    Log::sink = nullptr;
    TEST_MAIN_RESULT();
}
