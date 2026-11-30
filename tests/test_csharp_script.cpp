// C# game scripts on our own interpreter (language "csharp", CSharpScriptVM): the C# a game script is
// written with parses, checks and runs against a real scene; what isn't supported yet is an error with a
// line and a column that says so; Inspector settings; coroutines; trigger events; the shipped example
// (examples/csharp); and the language's place in the engine (file extension, factory, starter script).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Scripting/CSharpScriptVM.hpp"
#include "okay/Scripting/StarterScripts.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Components/SpriteRenderer.hpp"
#include "okay/Components/MeshRenderer.hpp"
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
static std::string Mono(const std::string& body) {
    return "using UnityEngine;\nusing System.Collections;\nusing System.Collections.Generic;\n\npublic class T : MonoBehaviour\n{\n" + body + "\n}\n";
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

// ---- C# that game scripts are written with ----
static void Language() {
    {   // using lines, a namespace, MonoBehaviour, private / protected / [SerializeField] fields, double, var, casts
        const std::string src =
            "using UnityEngine;\n"
            "using System.Collections.Generic;\n"
            "namespace Game.Scripts\n"
            "{\n"
            "    public class Mover : MonoBehaviour\n"
            "    {\n"
            "        public float speed = 2.5f;\n"
            "        [SerializeField] private int lives = 3;\n"
            "        protected double scale = 2.0d;\n"
            "        internal string title = @\"say \"\"hi\"\"\";\n"
            "        private readonly int max = 10;\n"
            "        public int Count { get; set; } = 4;\n"
            "        public int Kills { get; private set; }\n"
            "        public float Doubled => speed * 2;\n"
            "        private int hp = 5;\n"
            "        public int Hp { get { return hp; } set { hp = Mathf.Clamp(value, 0, max) > 0 ? value : 0; } }\n"
            "        public string result;\n"
            "        #region helpers\n"
            "        static int Twice(int x) => x * 2;\n"
            "        void Bump() => Kills++;\n"
            "        #endregion\n"
            "        void Start()\n"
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
            "            result = $\"{sum} {d[\"a\"]} {Kills} {Hp} {Count} {whole} {Doubled:F1} {title} {max}\";\n"
            "            print(result);\n"
            "        }\n"
            "    }\n"
            "}\n";
        CHECK(Clean(src));
        World w(src);
        CHECK(w.loaded);
        w.Frames(1);
        // sum: 6 + (0 + 2) = 8 when d["a"] is set, then + 100 = 108
        CHECK(w.S("result") == "108 8 2 8 6 5 5.0 say \"hi\" 10");
        CHECK(LogHas("108 8 2 8 6 5 5.0"));
    }
    {   // classes inside the script class, constructors, lambdas and LINQ-style calls, null checks, enums
        const std::string src = Mono(
            "    public enum Mode { Idle, Run }\n"
            "    [System.Serializable]\n"
            "    public class Item\n"
            "    {\n"
            "        public string name;\n"
            "        public int count;\n"
            "        public Item(string n, int c) { name = n; count = c; }\n"
            "        public int Twice => count * 2;\n"
            "    }\n"
            "    public Mode mode = Mode.Run;\n"
            "    public string text;\n"
            "    public bool found;\n"
            "    void Start()\n"
            "    {\n"
            "        var items = new List<Item>();\n"
            "        items.Add(new Item(\"gem\", 2));\n"
            "        items.Add(new Item(\"key\", 5));\n"
            "        Item big = items.Find(i => i.count > 3);\n"
            "        Item none = items.Find(i => i.count > 99);\n"
            "        found = none == null;\n"
            "        text = big.name + \" \" + big.Twice + \" \" + mode;\n"
            "    }\n");
        World w(src);
        CHECK(w.loaded);
        w.Frames(1);
        CHECK(w.S("text") == "key 10 Run");
        CHECK(w.B("found"));
    }
    {   // the C# engine names: Random, KeyCode, GameObject.SetActive / CompareTag, Mathf.Deg2Rad, GetComponent<T>
        const std::string src = Mono(
            "    public int roll;\n"
            "    public float angle;\n"
            "    public bool tagged, pressed, active;\n"
            "    void Start()\n"
            "    {\n"
            "        roll = Random.Range(1, 7);\n"
            "        float r = Random.Range(0f, 1f) + Random.value;\n"
            "        angle = 180 * Mathf.Deg2Rad;\n"
            "        gameObject.tag = \"Player\";\n"
            "        tagged = gameObject.CompareTag(\"Player\");\n"
            "        pressed = Input.GetKey(KeyCode.Space) || Input.GetKeyDown(KeyCode.W) || Input.GetKeyUp(KeyCode.LeftShift) || r > 9;\n"
            "        Rigidbody body = GetComponent<Rigidbody>();\n"
            "        active = gameObject.activeSelf && body == null;\n"
            "    }\n");
        World w(src);
        CHECK(w.loaded);
        w.Frames(1);
        CHECK(w.F("roll") >= 1.0f && w.F("roll") <= 6.0f);
        CHECK_NEAR(w.F("angle"), 3.14159265f, 1e-4f);
        CHECK(w.B("tagged"));
        CHECK(!w.B("pressed"));
        CHECK(w.B("active"));
    }
    {   // KeyCode names map to the engine's key names
        CHECK(CSharpScriptVM::KeyName("Space") == "space");
        CHECK(CSharpScriptVM::KeyName("W") == "w");
        CHECK(CSharpScriptVM::KeyName("Alpha1") == "1");
        CHECK(CSharpScriptVM::KeyName("LeftShift") == "lshift");
        CHECK(CSharpScriptVM::KeyName("UpArrow") == "up");
        CHECK(CSharpScriptVM::KeyName("F5") == "f5");
        CHECK(CSharpScriptVM::KeyName("Keypad7") == "kp7");
        CHECK(CSharpScriptVM::KeyName("Return") == "enter");
        CHECK(CSharpScriptVM::KeyName("Nope").empty());
        for (const std::string& k : CSharpScriptVM::KeyCodes()) CHECK(Input::IsKnownKeyName(CSharpScriptVM::KeyName(k)));
    }
    {   // the script moves its object with transform.position and Time.deltaTime; SetActive switches it off
        World w(Mono(
            "    public float speed = 3f;\n"
            "    public int frames;\n"
            "    void Update()\n"
            "    {\n"
            "        transform.position += Vector3.right * speed * Time.deltaTime;\n"
            "        frames++;\n"
            "        if (frames == 30) gameObject.SetActive(false);\n"
            "    }\n"));
        CHECK(w.loaded);
        w.Frames(60);
        CHECK_NEAR(w.go->transform->Position().x, 3.0f * 30 * kDt, 1e-3f);
        CHECK(!w.go->active);
    }
}

// ---- what isn't supported yet says so, with line and column ----
static void Errors() {
    CHECK(ErrorAt(Mono("    Vector4 q;"), "C# type 'Vector4' isn't supported yet", 7, 5));
    CHECK(ErrorAt(Mono("    long big;"), "C# type 'long' isn't supported yet: use int", 7, 5));
    CHECK(ErrorAt(Mono("    string c = 'ab';"), "A char holds one letter", 7, 16));
    CHECK(ErrorAt("#if UNITY_EDITOR\n" + Mono(""), "C# feature '#if' isn't supported yet", 1, 1));
    CHECK(ErrorAt(Mono("    public override void Start() { }"), "C# feature 'override' isn't supported yet", 7, 12));
    CHECK(ErrorAt(Mono("    void Start() { object o = null; bool b = o is string; }"), "C# type 'object' isn't supported yet", 7, 20));
    CHECK(ErrorAt(Mono("    void Start() { int x = 1; bool b = x is int; }"), "C# feature 'is'", 7, 42));
    CHECK(ErrorAt(Mono("    void Start() { Input.GetMouseButton(0); bool b = Input.GetKey(KeyCode.Mouse0); }"), "KeyCode.Mouse0 is a mouse button", 7, 75));
    CHECK(ErrorAt(Mono("    void Start() { bool b = Input.GetKey(KeyCode.Spase); }"), "Did you mean 'Space'?", 7));
    CHECK(ErrorAt(Mono("    void Start() { DontDestroyOnLoad(gameObject); }"), "'DontDestroyOnLoad' isn't available to C# scripts yet", 7, 20));
    CHECK(ErrorAt(Mono("    void Start() { yield return null; }"), "yield only works in a coroutine", 7, 20));
    CHECK(ErrorAt(Mono("    IEnumerator Go() { yield return null; return; }\n    void Start() { StartCoroutine(Go()); }"), "A coroutine can't use return", 7, 43));
    CHECK(ErrorAt(Mono("    IEnumerator Go() { yield return null; }\n    void Start() { Go(); }"), "doesn't run the coroutine: write StartCoroutine(Go())", 8, 20));
    CHECK(ErrorAt(Mono("    IEnumerator Go() { int x = 1; }"), "has no yield, so it isn't a coroutine", 7, 17));
    CHECK(ErrorAt(Mono("    void Start() { StartCoroutine(\"Nope\"); }"), "There's no coroutine called \"Nope\"", 7, 35));
    CHECK(ErrorAt(Mono("    void Foo<TT>() { }"), "C# feature 'generic methods'", 7, 13));
    CHECK(ErrorAt(Mono("    [Foo] public int x;"), "C# attribute [Foo] isn't supported yet", 7, 6));
    CHECK(ErrorAt(Mono("    void OnTriggerEnter(int other) { }"), "OnTriggerEnter() gets the other object", 7, 29));
    CHECK(ErrorAt(Mono("    readonly int r = 1;\n    void Start() { r = 2; }"), "'r' is readonly", 8, 20));
    CHECK(ErrorAt(Mono("    public int P { get; }\n    void Start() { P = 2; }"), "'P' is a property without set", 8, 20));
    CHECK(ErrorAt(Mono("    public int P => 1;\n    void Start() { P = 2; }"), "'P' has no set, so it can only be read", 8, 20));
    CHECK(ErrorAt(Mono("    int h; public int P { get { return h; } set { h = value; } }\n    void Start() { P++; }"),
                  "C# feature '++ on a property with code' isn't supported yet: write P += 1", 8, 21));
    CHECK(ErrorAt("using UnityEngine;\npublic class A : MonoBehaviour, IPointerClickHandler { }\n", "C# feature 'interfaces'", 2, 31));
    CHECK(ErrorAt("using UnityEngine;\npublic class A : ScriptableObject { }\n", "C# feature 'inheriting from ScriptableObject'", 2, 18));
    CHECK(ErrorAt("using UnityEngine;\npublic class A : MonoBehaviour { async void Start() { } }\n", "C# feature 'async'", 2, 34));
    {   // `using` of a namespace the engine doesn't have is a warning, not an error; a private set from outside is an error
        auto d = Diags("using UnityEngine.AI;\n" + Mono(""));
        CHECK(Has(d, 1, "Namespace 'UnityEngine.AI' isn't known here", 1, 7));
        CHECK(Count(d, 0) == 0);
        CHECK(ErrorAt(Mono("    class Box { public int N { get; private set; } }\n    void Start() { var b = new Box(); b.N = 3; }"),
                      "'N' has a private set: only Box can change it", 8, 41));
    }
    {   // several errors at once, each with its own line
        auto d = Diags(Mono("    Vector4 a;\n    Color32 b;\n    void Start() { lock (this) { } }"));
        CHECK(Has(d, 0, "Vector4", 7));
        CHECK(Has(d, 0, "Color32", 8));
        CHECK(Has(d, 0, "C# feature 'lock'", 9));
    }
    {   // a runtime error names the line, and the script keeps running next frame
        g_errs.clear();
        World w(Mono("    public int n;\n    void Update() { n++; int[] a = new int[2]; if (n == 2) a[5] = 1; }"));
        CHECK(w.loaded);
        w.Frames(4);
        CHECK_NEAR(w.F("n"), 4.0f, 1e-6f);
        CHECK(ErrHas("line 8"));
        CHECK(w.Vm()->ErrorCount() == 1);
    }
}

// ---- round 2: engine types, engine calls, text, out / ref / params / defaults, try / catch ----
static void EngineTypes() {
    World w(Mono(
        "    public float yaw, fx, half, dist2, ax, ay, cr, cg, z3, back;\n"
        "    public string v2text, ctext, qtext;\n"
        "    public bool same, notSame;\n"
        "    void Start()\n"
        "    {\n"
        "        transform.rotation = Quaternion.Euler(0f, 90f, 0f);\n"
        "        yaw = transform.eulerAngles.y;\n"
        "        Vector3 f = transform.rotation * Vector3.forward;\n"
        "        fx = f.x;\n"
        "        Quaternion q = Quaternion.AngleAxis(90f, Vector3.up) * Quaternion.identity;\n"
        "        half = Quaternion.Slerp(Quaternion.identity, q, 0.5f).eulerAngles.y;\n"
        "        Quaternion look = Quaternion.LookRotation(Vector3.right);\n"
        "        same = Quaternion.Angle(look, q) < 0.01f;\n"
        "        back = (Quaternion.Inverse(q) * q * Vector3.forward).z;\n"
        "        Vector2 a = new Vector2(3, 4);\n"
        "        dist2 = Vector2.Distance(a, Vector2.zero);\n"
        "        a.x += 1;\n"
        "        a = a * 2 - Vector2.one;\n"
        "        a /= 2;\n"
        "        ax = a.x; ay = -a.y;\n"
        "        v2text = new Vector2(1.5f, 2).ToString();\n"
        "        Color c = Color.Lerp(Color.black, Color.white, 0.5f);\n"
        "        c.g = 0.25f;\n"
        "        c *= 2;\n"
        "        cr = c.r; cg = c.g;\n"
        "        ctext = Color.red.ToString();\n"
        "        notSame = Color.red != Color.blue && new Vector2(1, 1) == Vector2.one;\n"
        "        Vector3 v3 = new Vector2(7, 8);\n"
        "        Vector2 flat = new Vector3(1, 2, 3);\n"
        "        z3 = v3.z + flat.y;\n"
        "        qtext = Quaternion.identity.ToString();\n"
        "    }\n"));
    CHECK(w.loaded);
    w.Frames(1);
    CHECK_NEAR(w.F("yaw"), 90.0f, 1e-3f);
    CHECK_NEAR(w.F("fx"), 1.0f, 1e-5f);
    CHECK_NEAR(w.F("half"), 45.0f, 1e-3f);
    CHECK(w.B("same"));
    CHECK_NEAR(w.F("back"), 1.0f, 1e-5f);
    CHECK_NEAR(w.F("dist2"), 5.0f, 1e-6f);
    CHECK_NEAR(w.F("ax"), 3.5f, 1e-6f);
    CHECK_NEAR(w.F("ay"), -3.5f, 1e-6f);
    CHECK(w.S("v2text") == "(1.5, 2)");
    CHECK_NEAR(w.F("cr"), 1.0f, 1e-6f);
    CHECK_NEAR(w.F("cg"), 0.5f, 1e-6f);
    CHECK(w.S("ctext") == "RGBA(1, 0, 0, 1)");
    CHECK(w.B("notSame"));
    CHECK_NEAR(w.F("z3"), 2.0f, 1e-6f);
    CHECK(w.S("qtext") == "(0, 0, 0, 1)");
    CHECK_NEAR(w.go->transform->Rotation().ToEuler().y, 90.0f, 1e-3f);
    {   // the Mathf and Vector3 members game scripts use, and the int forms of Min / Max
        World m(Mono(
            "    public int big, floor, rnd;\n"
            "    public float inv, delta, lerpA, angle, proj, vel, pos;\n"
            "    public bool near;\n"
            "    void Start()\n"
            "    {\n"
            "        big = Mathf.Max(3, 7) + Mathf.Min(2, 9) + Mathf.Abs(-4) + Mathf.Clamp(12, 0, 10);\n"
            "        floor = Mathf.FloorToInt(2.7f) * 10 + Mathf.CeilToInt(2.1f);\n"
            "        rnd = Mathf.RoundToInt(3.6f);\n"
            "        inv = Mathf.InverseLerp(10f, 20f, 15f);\n"
            "        delta = Mathf.DeltaAngle(350f, 10f);\n"
            "        lerpA = Mathf.LerpAngle(350f, 10f, 0.5f);\n"
            "        near = Mathf.Approximately(0.1f + 0.2f, 0.3f);\n"
            "        angle = Vector3.Angle(Vector3.forward, Vector3.right);\n"
            "        proj = Vector3.Project(new Vector3(3, 4, 0), Vector3.right).x + Vector3.ClampMagnitude(new Vector3(0, 10, 0), 2f).y;\n"
            "    }\n"
            "    void Update() { pos = Mathf.SmoothDamp(pos, 10f, ref vel, 0.3f); }\n"));
        CHECK(m.loaded);
        m.Frames(30);
        CHECK_NEAR(m.F("big"), 23.0f, 1e-6f);
        CHECK_NEAR(m.F("floor"), 23.0f, 1e-6f);
        CHECK_NEAR(m.F("rnd"), 4.0f, 1e-6f);
        CHECK_NEAR(m.F("inv"), 0.5f, 1e-6f);
        CHECK_NEAR(m.F("delta"), 20.0f, 1e-4f);
        CHECK(std::fabs(m.F("lerpA")) < 1e-3f || std::fabs(m.F("lerpA") - 360.0f) < 1e-3f);
        CHECK(m.B("near"));
        CHECK_NEAR(m.F("angle"), 90.0f, 1e-3f);
        CHECK_NEAR(m.F("proj"), 5.0f, 1e-5f);
        CHECK(m.F("pos") > 5.0f && m.F("pos") < 10.0f && m.F("vel") > 0.0f);   // SmoothDamp kept its speed in vel (ref)
    }
}

static void Text() {
    World w(Mono(
        "    public string r1, r2, r3, r4, r5, r6;\n"
        "    public int n1, parsed, bad;\n"
        "    public bool b1, ok1, ok2;\n"
        "    void Start()\n"
        "    {\n"
        "        string s = \"  Hello, World  \";\n"
        "        string t = s.Trim();\n"
        "        r1 = t.ToUpper() + \"|\" + t.Substring(7) + \"|\" + t.Substring(0, 5) + \"|\" + t.Replace(\"World\", \"There\") + \"|\" + t.ToLower();\n"
        "        n1 = t.Length + t.IndexOf(\"World\") * 100;\n"
        "        b1 = t.StartsWith(\"Hell\") && t.EndsWith(\"ld\") && t.Contains(\", \") && !string.IsNullOrEmpty(t) && string.IsNullOrWhiteSpace(\"  \");\n"
        "        string[] parts = \"a,b,,c\".Split(',');\n"
        "        r2 = parts.Length + \":\" + string.Join(\"-\", parts) + \":\" + string.Join(\", \", new List<int> { 1, 2, 3 });\n"
        "        r3 = string.Format(\"{0} has {1:F2} hp, {2,4}|{3:D3}|{4:P0}|{5:N0}|{{ok}}\", \"Bob\", 12.5f, 7, 5, 0.25f, 1234567);\n"
        "        float pi = 3.14159f;\n"
        "        int answer = 42;\n"
        "        r4 = pi.ToString(\"F2\") + \" \" + answer.ToString(\"D5\") + \" \" + pi.ToString(\"0.0\") + \" \" + answer.ToString() + \" \" + $\"{pi:0.000}|{answer:X}|{1234.5f:N1}\";\n"
        "        char first = t[0];\n"
        "        r5 = first + \"\" + t[t.Length - 1] + (char.IsDigit('7') ? \"d\" : \"x\") + (char.IsLetter(first) ? \"L\" : \"x\") + char.ToUpper('q');\n"
        "        parsed = int.Parse(\" 12 \") + (int)float.Parse(\"2.5\") * 100;\n"
        "        ok1 = int.TryParse(\"oops\", out bad);\n"
        "        ok2 = float.TryParse(\"1e2\", out var f) && f == 100f && bool.Parse(\"True\");\n"
        "        r6 = \"x\".PadLeft(3) + \"|\" + \"ab\".Insert(1, \"-\") + \"|\" + \"hello\".Remove(1, 3) + \"|\" + string.Concat(\"a\", 1, true) + \"|\" + Mode.Run.ToString();\n"
        "    }\n"
        "    enum Mode { Idle, Run }\n"));
    CHECK(w.loaded);
    w.Frames(1);
    CHECK(w.S("r1") == "HELLO, WORLD|World|Hello|Hello, There|hello, world");
    CHECK_NEAR(w.F("n1"), 712.0f, 1e-6f);
    CHECK(w.B("b1"));
    CHECK(w.S("r2") == "4:a-b--c:1, 2, 3");
    CHECK(w.S("r3") == "Bob has 12.50 hp,    7|005|25 %|1,234,567|{ok}");
    CHECK(w.S("r4") == "3.14 00042 3.1 42 3.142|2A|1,234.5");
    CHECK(w.S("r5") == "HddLQ");
    CHECK_NEAR(w.F("parsed"), 212.0f, 1e-6f);
    CHECK(!w.B("ok1"));
    CHECK_NEAR(w.F("bad"), 0.0f, 1e-6f);
    CHECK(w.B("ok2"));
    CHECK(w.S("r6") == "  x|a-b|ho|a1True|Run");
    {   // the number formats on their own
        World f(Mono("    public string t;\n    void Start() { float a = 1234.5678f; float b = 1500f; float h = 0.5f; int n = -7; int big = 1234567;\n"
                     "        t = a.ToString(\"N2\") + \"|\" + n.ToString(\"D3\") + \"|\" + b.ToString(\"E2\") + \"|\" + h.ToString(\"#.##\") + \"|\" + big.ToString(\"#,##0\") + \"|\" + n.ToString(\"x\"); }\n"));
        CHECK(f.loaded);
        f.Frames(1);
        CHECK(f.S("t") == "1,234.57|-007|1.50E+003|.5|1,234,567|fffffff9");
        CHECK(ErrorAt(Mono("    void Start() { float a = 1.5f; string s = a.ToString(\"D2\"); }"), "only works on whole numbers", 7, 58));
        CHECK(ErrorAt(Mono("    void Start() { float a = 1.5f; string s = a.ToString(\"C\"); }"), "isn't one C# scripts know yet", 7, 58));
    }
}

static void Parameters() {
    World w(Mono(
        "    public int total, got, bumped, stored;\n"
        "    public string greet;\n"
        "    int[] slots = new int[3];\n"
        "    int Sum(params int[] xs) { int s = 0; foreach (var x in xs) s += x; return s; }\n"
        "    void SplitDigits(int v, out int tens, out int ones) { tens = v / 10; ones = v % 10; }\n"
        "    void Bump(ref int x, int by = 1) { x += by; }\n"
        "    string Greet(string name = \"you\", string end = \"!\") => \"hi \" + name + end;\n"
        "    float Scale(float x, float by = 2) => x * by;\n"
        "    void Start()\n"
        "    {\n"
        "        total = Sum(1, 2, 3) + Sum() + Sum(new int[] { 10 });\n"
        "        SplitDigits(47, out int t, out var o);\n"
        "        got = t * 100 + o;\n"
        "        int k = 5;\n"
        "        Bump(ref k);\n"
        "        Bump(ref k, 10);\n"
        "        Bump(ref slots[1], 4);\n"
        "        bumped = k + (int)Scale(1.5f);\n"
        "        stored = slots[1];\n"
        "        SplitDigits(9, out _, out int last);\n"
        "        stored += last * 10;\n"
        "        greet = Greet() + \" \" + Greet(\"Ann\") + \" \" + Greet(\"Bo\", \"?\");\n"
        "    }\n"));
    CHECK(w.loaded);
    w.Frames(1);
    CHECK_NEAR(w.F("total"), 16.0f, 1e-6f);
    CHECK_NEAR(w.F("got"), 407.0f, 1e-6f);
    CHECK_NEAR(w.F("bumped"), 19.0f, 1e-6f);
    CHECK_NEAR(w.F("stored"), 94.0f, 1e-6f);
    CHECK(w.S("greet") == "hi you! hi Ann! hi Bo?");
}

static void Exceptions() {
    g_errs.clear();
    World w(Mono(
        "    public string log = \"\";\n"
        "    int Check(int x) { if (x < 0) throw new ArgumentException(\"negative: \" + x); return x; }\n"
        "    int Twice(int x) { try { return x * 2; } finally { log += \"f2\"; } }\n"
        "    void Start()\n"
        "    {\n"
        "        try { log += \"a\"; Check(-1); log += \"X\"; }\n"
        "        catch (ArgumentException e) { log += \"b:\" + e.Message; }\n"
        "        finally { log += \":f\"; }\n"
        "        try { int[] arr = new int[2]; arr[5] = 1; }\n"
        "        catch (IndexOutOfRangeException) { log += \"|idx\"; }\n"
        "        try { GameObject g = null; g.name = \"x\"; }\n"
        "        catch (NullReferenceException) { log += \"|null\"; }\n"
        "        try { int z = 0; log += 5 / z; }\n"
        "        catch (DivideByZeroException) { log += \"|div\"; }\n"
        "        try { int.Parse(\"nope\"); }\n"
        "        catch (FormatException e) { log += \"|fmt\"; }\n"
        "        try { throw new InvalidOperationException(\"boom\"); }\n"
        "        catch (Exception e) { log += \"|\" + e.Message + \"|\" + e.ToString(); }\n"
        "        try\n"
        "        {\n"
        "            try { throw new KeyNotFoundException(\"inner\"); }\n"
        "            catch (KeyNotFoundException) { log += \"|in\"; throw; }\n"
        "        }\n"
        "        catch (Exception e) { log += \"|out:\" + e.Message; }\n"
        "        int tw = Twice(3);\n"
        "        log += \"|\" + tw;\n"
        "        try { } catch { }\n"
        "    }\n"));
    CHECK(w.loaded);
    w.Frames(1);
    CHECK(w.S("log") == "ab:negative: -1:f|idx|null|div|fmt|boom|InvalidOperationException: boom|in|out:innerf2|6");
    CHECK(g_errs.empty());
    // an exception nobody catches stops the method and is reported with its line, like any runtime error
    World u(Mono("    public int n;\n    void Start() { n = 1; throw new InvalidOperationException(\"bad move\"); }\n    void Update() { n++; }\n"));
    CHECK(u.loaded);
    u.Frames(2);
    CHECK(ErrHas("line 8") && ErrHas("InvalidOperationException: bad move"));
    CHECK_NEAR(u.F("n"), 3.0f, 1e-6f);
    // an endless loop can't be caught: the script still stops it
    g_errs.clear();
    World l(Mono("    void Start() { try { while (true) { } } catch (Exception) { } }\n"));
    CHECK(l.loaded);
    CHECK(ErrHas("ran too long"));
}

static void EngineCalls() {
    World w(Mono(
        "    public GameObject prefab;\n"
        "    public int spawned, ticks, found, frame;\n"
        "    public bool invoking, added, colored, stopped;\n"
        "    void Update()\n"
        "    {\n"
        "        frame++;\n"
        "        if (frame == 1)\n"
        "        {\n"
        "            GameObject a = Instantiate(prefab, new Vector3(1, 2, 3), Quaternion.Euler(0, 90, 0));\n"
        "            a.name = \"CoinCopy\";\n"
        "            a.tag = \"Loot\";\n"
        "            a.SetActive(true);\n"
        "            GameObject b = Instantiate(prefab);\n"
        "            b.tag = \"Loot\";\n"
        "            b.SetActive(true);\n"
        "            spawned = GameObject.FindGameObjectsWithTag(\"Loot\").Length;\n"
        "            Destroy(b, 0.5f);\n"
        "            Invoke(\"Once\", 0.1f);\n"
        "            InvokeRepeating(nameof(Tick), 0f, 0.1f);\n"
        "            invoking = IsInvoking(\"Tick\") && IsInvoking();\n"
        "            Rigidbody rb = gameObject.AddComponent<Rigidbody>();\n"
        "            added = rb != null && GetComponent<Rigidbody>() != null;\n"
        "            SpriteRenderer sr = AddComponent<SpriteRenderer>();\n"
        "            sr.color = Color.red;\n"
        "            colored = GetComponent<Renderer>().material.color == Color.red;\n"
        "            GetComponent<Renderer>().material.color = Color.green;\n"
        "        }\n"
        "        if (frame == 40) { CancelInvoke(\"Tick\"); stopped = !IsInvoking(\"Tick\"); }\n"
        "    }\n"
        "    void Once() { found = GameObject.FindWithTag(\"Loot\") != null ? 1 : 0; }\n"
        "    void Tick() { ticks++; }\n"));
    CHECK(w.loaded);
    GameObject* coin = w.scene.CreateGameObject("Coin");
    coin->active = false;   // a template: copies of it are made, it never plays itself
    w.sc->fields["prefab"] = "\"Coin\"";   // what the Inspector stores for a GameObject setting
    w.sc->ApplyFieldOverrides();
    g_errs.clear();
    w.Frames(20);
    CHECK_NEAR(w.F("spawned"), 2.0f, 1e-6f);
    CHECK_NEAR(w.F("found"), 1.0f, 1e-6f);
    CHECK(w.B("invoking"));
    CHECK(w.B("added"));
    CHECK(w.B("colored"));
    GameObject* copy = w.scene.Find("CoinCopy");
    CHECK(copy != nullptr && copy != coin);
    if (copy) {
        CHECK_NEAR(copy->transform->Position().z, 3.0f, 1e-5f);
        CHECK_NEAR(copy->transform->Rotation().ToEuler().y, 90.0f, 1e-3f);
    }
    auto* sr = w.go->GetComponent<SpriteRenderer>();
    CHECK(sr && sr->color.g == 1.0f && sr->color.r == 0.0f);
    w.Frames(40);
    CHECK(w.scene.FindGameObjectsWithTag("Loot").size() == 1);   // b was destroyed half a second in
    CHECK(w.B("stopped"));
    const float ticks = w.F("ticks");
    CHECK(ticks >= 5.0f && ticks <= 9.0f);
    w.Frames(30);
    CHECK_NEAR(w.F("ticks"), ticks, 1e-6f);   // CancelInvoke stopped it
    CHECK(g_errs.empty());
    for (auto& e : g_errs) std::printf("    %s\n", e.c_str());
}

static void Round2Errors() {
    CHECK(ErrorAt(Mono("    void Start() { Invoke(\"Nope\", 1f); }"), "There's no method called \"Nope\"", 7, 27));
    CHECK(ErrorAt(Mono("    void Start() { Invoke(\"Go\", 1f); }\n    IEnumerator Go() { yield return null; }"), "Invoke doesn't start coroutines", 7, 27));
    CHECK(ErrorAt(Mono("    void Start() { Invoke(\"Spawn\"); }\n    void Spawn() { }"), "Invoke takes the method's name and the delay", 7, 20));
    CHECK(ErrorAt(Mono("    void Start() { int n; int.TryParse(\"5\", n); }"), "'result' is an out parameter: write out before", 7, 45));
    CHECK(ErrorAt(Mono("    void Start() { Debug.Log(out int x); }"), "'message' isn't an out parameter: delete 'out'", 7, 38));
    CHECK(ErrorAt(Mono("    void Start() { Quaternion q = Quaternion.identity * new Vector2(1, 2); }"), "A Quaternion can be multiplied by a Quaternion", 7, 55));
    CHECK(ErrorAt(Mono("    void Start() { throw 5; }"), "throw needs an exception", 7, 26));
    CHECK(ErrorAt(Mono("    void Start() { throw; }"), "throw; on its own throws the caught exception again", 7, 20));
    CHECK(ErrorAt(Mono("    int F() { try { return 1; } finally { return 2; } }"), "return can't leave a finally block", 7, 43));
    CHECK(ErrorAt(Mono("    void Start() { try { } catch (Exception) { } catch (ArgumentException) { } }"), "This catch never runs", 7, 50));
    CHECK(ErrorAt(Mono("    void Start() { try { } catch (Vector2 v) { } }"), "catch takes an exception type", 7, 35));
    CHECK(ErrorAt(Mono("    IEnumerator Go() { try { yield return null; } finally { } }\n    void Start() { StartCoroutine(Go()); }"),
                  "C# feature 'yield inside try / catch / finally' isn't supported yet", 7, 30));
    CHECK(ErrorAt(Mono("    void F(int a = 1, int b) { }"), "'b' needs a default value too", 7, 27));
    CHECK(ErrorAt(Mono("    int n = 3;\n    void F(int a = n) { }"), "A default value must be fixed", 8, 20));
    CHECK(ErrorAt(Mono("    void F(int a, int b = 2) { }\n    void Start() { F(); }"), "F() takes 1 to 2 values, not 0", 8, 20));
    CHECK(ErrorAt(Mono("    void F(params int x) { }"), "params needs an array type", 7, 23));
    CHECK(ErrorAt(Mono("    void F(out int x) { x = 1; }\n    void Start() { int y = 0; F(y); }"), "'x' is an out parameter", 8, 33));
    CHECK(ErrorAt(Mono("    void F(ref int x) { }\n    void Start() { int y = 0; F(ref 5); }"), "This can't be assigned to", 8, 37));
    CHECK(ErrorAt(Mono("    void F(out int x) { x = 1; }\n    void Start() { F(out float z); }"), "out float z doesn't fit: 'x' is int", 8, 32));
    CHECK(ErrorAt(Mono("    void Start() { AddComponent<Camera>(); }"), "AddComponent<Camera>() can't add", 7, 33));
    CHECK(ErrorAt(Mono("    void Start() { Instantiate(5); }"), "Instantiate copies a GameObject", 7, 32));
    CHECK(ErrorAt(Mono("    void Start() { Vector2 v = new Vector2(1); }"), "new Vector2 takes (x, y)", 7, 32));
    CHECK(ErrorAt(Mono("    void Start() { string s = \"abc\"; s[0] = 'x'; }"), "Text can't be changed one letter at a time", 7, 39));
    CHECK(ErrorAt(Mono("    void Start() { string s = string.Format(\"{0\", 1); }"), "never closed", 7, 45));
    CHECK(ErrorAt(Mono("    void Start() { float f = 1.5f; string s = f.ToString(\"Q\"); }"), "isn't one C# scripts know", 7, 58));
    CHECK(ErrorAt(Mono("    void Start() { float f = 1.5f; string s = $\"{f:D2}\"; }"), "This format doesn't work", 7));
    CHECK(ErrorAt(Mono("    void Start() { foreach (var c in \"abc\") { } }"), "C# feature 'foreach over text' isn't supported yet", 7, 38));
    CHECK(ErrorAt(Mono("    void Start() { string s = \"a\"; int n = s.Count; }"), "Did you mean 'Length'?", 7));
    CHECK(ErrorAt(Mono("    void Start() { Destroy(transform, 1f); }"), "Destroy needs a GameObject, not Transform (use .gameObject)", 7, 28));
    CHECK(ErrorAt(Mono("    void Start() { string s = nameof(Nope); }"), "Unknown name 'Nope'", 7, 38));
    CHECK(ErrorAt(Mono("    void Start() { var e = new Exception(1); }"), "The message is int, not text", 7, 42));
    CHECK(ErrorAt(Mono("    void Start() { int x = 1; int y = x ?? throw new Exception(); }"), "C# feature 'throw' inside an expression", 7, 44));
    CHECK(ErrorAt(Mono("    void Start() { F(x: 1); }\n    void F(int x) { }"), "C# feature 'named arguments' isn't supported yet", 7, 22));
}

// ---- Inspector settings ----
static void Settings() {
    const std::string src = Mono(
        "    [Header(\"Movement\")]\n"
        "    [Range(0, 10)] public float speed = 2.5f;\n"
        "    [Tooltip(\"How many\")] [SerializeField] private int lives = 3;\n"
        "    public string title = \"Hero\";\n"
        "    public bool flying;\n"
        "    public Vector3 offset = new Vector3(1, 2, 3);\n"
        "    [HideInInspector] public int hidden = 1;\n"
        "    private float secret = 9;\n"
        "    public int Score { get; set; }\n"
        "    public const int Max = 3;\n"
        "    public GameObject target;\n"
        "    void Update() { secret += lives + hidden; }\n");
    auto s = CSharpScriptVM::Settings(src);
    std::vector<std::string> names;
    for (auto& x : s) names.push_back(x.name);
    CHECK((names == std::vector<std::string>{"speed", "lives", "title", "flying", "offset", "target"}));
    if (s.size() == 6) {
        CHECK(s[0].type == "float" && s[0].defaultText == "2.5" && s[0].header == "Movement" && s[0].hasRange && s[0].rangeMax == 10.0f);
        CHECK(s[1].type == "int" && s[1].defaultText == "3" && s[1].tooltip == "How many");
        CHECK(s[2].defaultText == "\"Hero\"");
        CHECK(s[3].defaultText == "false");
        CHECK(s[4].type == "Vector3" && s[4].defaultText == "new Vector3(1, 2, 3)");
        CHECK(s[5].type == "GameObject");
    }
    // the Inspector's values (the component's field overrides) replace the starting values, private serialized ones too
    World w(src);
    CHECK(w.loaded);
    w.sc->fields["speed"] = "7";
    w.sc->fields["lives"] = "5";
    w.sc->fields["offset"] = "new Vector3(4, 5, 6)";
    w.sc->ApplyFieldOverrides();
    CHECK_NEAR(w.F("speed"), 7.0f, 1e-6f);
    CHECK_NEAR(w.F("lives"), 5.0f, 1e-6f);
    CHECK_NEAR(w.sc->VM()->GetGlobal("offset").AsVec3().y, 5.0f, 1e-6f);
    // a script that doesn't compile has no settings (the Inspector shows its error instead)
    CHECK(CSharpScriptVM::Settings("public class A : MonoBehaviour { Vector4 q; }").empty());
    {   // Vector2, Quaternion and Color fields are settings too, written the way the Inspector reads them back
        auto v = CSharpScriptVM::Settings(Mono("    public Vector2 aim = new Vector2(1, 2);\n    public Color tint = Color.red;\n    public Quaternion turn = Quaternion.identity;\n"));
        CHECK(v.size() == 3);
        if (v.size() == 3) {
            CHECK(v[0].type == "Vector2" && v[0].defaultText == "new Vector2(1, 2)");
            CHECK(v[1].type == "Color" && v[1].defaultText == "new Color(1, 0, 0, 1)");
            CHECK(v[2].type == "Quaternion" && v[2].defaultText == "new Quaternion(0, 0, 0, 1)");
        }
        World w2(Mono("    public Vector2 aim = new Vector2(1, 2);\n    public Color tint = Color.red;\n    public float g, ay;\n    void Update() { g = tint.g; ay = aim.y; }\n"));
        CHECK(w2.loaded);
        w2.sc->fields["tint"] = "\"new Color(0.5, 0.25, 0, 1)\"";
        w2.sc->fields["aim"] = "new Vector3(4, 5, 0)";
        w2.sc->ApplyFieldOverrides();
        w2.Frames(1);
        CHECK_NEAR(w2.F("g"), 0.25f, 1e-6f);
        CHECK_NEAR(w2.F("ay"), 5.0f, 1e-6f);
    }
}

// ---- coroutines ----
static void Coroutines() {
    {   // yield return null waits a frame; WaitForSeconds waits game time; yield break ends; StartCoroutine("Name")
        World w(Mono(
            "    public int ticks, after, phase;\n"
            "    IEnumerator Count()\n"
            "    {\n"
            "        for (int i = 0; i < 3; i++) { ticks++; yield return null; }\n"
            "        phase = 1;\n"
            "        yield return new WaitForSeconds(0.5f);\n"
            "        phase = 2;\n"
            "        yield break;\n"
            "        phase = 99;\n"
            "    }\n"
            "    IEnumerator Later() { yield return new WaitForSeconds(1f); after = 1; }\n"
            "    void Start() { StartCoroutine(Count()); StartCoroutine(\"Later\"); }\n"));
        CHECK(w.loaded);
        CHECK_NEAR(w.F("ticks"), 1.0f, 1e-6f);   // runs at once up to its first yield
        w.Frames(1);
        CHECK_NEAR(w.F("ticks"), 1.0f, 1e-6f);   // a yield waits for the next frame
        w.Frames(2);
        CHECK_NEAR(w.F("ticks"), 3.0f, 1e-6f);
        w.Frames(1);
        CHECK_NEAR(w.F("phase"), 1.0f, 1e-6f);
        w.Frames(20);
        CHECK_NEAR(w.F("phase"), 1.0f, 1e-6f);   // 20 frames are a third of a second
        w.Frames(15);
        CHECK_NEAR(w.F("phase"), 2.0f, 1e-6f);
        CHECK_NEAR(w.F("after"), 0.0f, 1e-6f);
        w.Frames(30);
        CHECK_NEAR(w.F("after"), 1.0f, 1e-6f);
        CHECK(w.Vm()->RunningCoroutines() == 0);
    }
    {   // IEnumerator Start(), WaitUntil with a lambda, waiting for another coroutine, foreach and while with break / continue
        World w(Mono(
            "    public bool go;\n"
            "    public string log = \"\";\n"
            "    IEnumerator Inner() { log += \"i\"; yield return null; log += \"j\"; }\n"
            "    IEnumerator Start()\n"
            "    {\n"
            "        log += \"s\";\n"
            "        yield return new WaitUntil(() => go);\n"
            "        log += \"u\";\n"
            "        yield return StartCoroutine(Inner());\n"
            "        log += \"k\";\n"
            "        foreach (var n in new List<int> { 1, 2, 3, 4 })\n"
            "        {\n"
            "            if (n == 2) continue;\n"
            "            if (n == 4) break;\n"
            "            log += n;\n"
            "            yield return null;\n"
            "        }\n"
            "        int w = 0;\n"
            "        while (true) { w++; if (w > 2) break; yield return null; }\n"
            "        log += \"e\" + w;\n"
            "    }\n"));
        CHECK(w.loaded);
        w.Frames(5);
        CHECK(w.S("log") == "s");
        w.sc->VM()->SetGlobal("go", vs::VsValue(true));
        w.Frames(1);
        CHECK(w.S("log") == "sui");
        w.Frames(20);
        CHECK(w.S("log") == "suijk13e3");
        CHECK(w.Vm()->RunningCoroutines() == 0);
    }
    {   // StopCoroutine, StopAllCoroutines, a Coroutine variable; switching the object off stops them
        World w(Mono(
            "    public int a, b;\n"
            "    Coroutine first;\n"
            "    IEnumerator CountA() { while (true) { a++; yield return null; } }\n"
            "    IEnumerator CountB() { while (true) { b++; yield return new WaitForFixedUpdate(); } }\n"
            "    void Start() { first = StartCoroutine(CountA()); StartCoroutine(CountB()); }\n"
            "    public void StopA() { StopCoroutine(first); }\n"
            "    public void StopAll() { StopAllCoroutines(); }\n"));
        CHECK(w.loaded);
        w.Frames(10);
        CHECK(w.F("a") >= 9.0f && w.F("b") >= 5.0f);
        CHECK(w.Vm()->RunningCoroutines() == 2);
        w.sc->VM()->CallEvent("StopA");
        const float a = w.F("a");
        w.Frames(5);
        CHECK_NEAR(w.F("a"), a, 1e-6f);
        CHECK(w.Vm()->RunningCoroutines() == 1);
        w.sc->VM()->CallEvent("StopAll");
        CHECK(w.Vm()->RunningCoroutines() == 0);
    }
    {   // an error inside a coroutine stops it and names the line; the rest of the script goes on
        g_errs.clear();
        World w(Mono(
            "    public int n;\n"
            "    IEnumerator Bad() { yield return null; GameObject g = null; g.name = \"x\"; }\n"
            "    void Start() { StartCoroutine(Bad()); }\n"
            "    void Update() { n++; }\n"));
        CHECK(w.loaded);
        w.Frames(3);
        CHECK(ErrHas("coroutine Bad() line 8"));
        CHECK_NEAR(w.F("n"), 3.0f, 1e-6f);
        CHECK(w.Vm()->RunningCoroutines() == 0);
    }
}

// ---- engine events: OnTriggerEnter(Collider other) and the others ----
static void Events() {
    World w(Mono(
        "    public string seen = \"\";\n"
        "    public int hits;\n"
        "    void OnTriggerEnter(Collider other) { seen = other.gameObject.name + \":\" + other.CompareTag(\"Coin\"); }\n"
        "    void OnTriggerExit(Collider other) { seen += \" left \" + other.name; }\n"
        "    void OnCollisionEnter2D(Collision2D c) { hits++; }\n"
        "    void OnTriggerStay() { hits += 10; }\n"));
    CHECK(w.loaded);
    GameObject* coin = w.scene.CreateGameObject("Coin1");
    coin->tag = "Coin";
    const vs::VsValue other = vs::VsValue::Object(coin->InstanceId());
    w.sc->VM()->CallEventWith("on_trigger_enter", other);
    CHECK(w.S("seen") == "Coin1:True");
    w.sc->VM()->CallEventWith("on_trigger_exit", other);
    CHECK(w.S("seen") == "Coin1:True left Coin1");
    w.sc->VM()->CallEventWith("on_collision_enter", other);   // only a 2D handler: it gets the 3D event's name too
    w.sc->VM()->CallEventWith("on_trigger_stay", other);
    CHECK_NEAR(w.F("hits"), 11.0f, 1e-6f);
}

// ---- the shipped example (examples/csharp), as the release carries it ----
static void Example() {
    const std::string dir = std::string(OKAY_SOURCE_DIR) + "/examples/csharp/";
    for (const char* f : {"Spinner.cs", "PlayerMover.cs", "Pulser.cs", "Spawner.cs"}) {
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
    // the scene: open it, play two seconds; the spinner turns and bobs, the pulser grows and logs
    Scene s("example");
    std::string err;
    CHECK(SceneSerializer::LoadFromFile(s, dir + "csharp_scripts.okayscene", &err));
    GameObject* spinner = s.Find("Spinner");
    GameObject* pulser = s.Find("Pulser");
    GameObject* player = s.Find("Player");
    GameObject* spawner = s.Find("Spawner");
    CHECK(spinner && pulser && player && spawner);
    if (!spinner || !pulser || !player || !spawner) return;
    for (auto* go : {spinner, pulser, player, spawner}) {
        auto* sc = go->GetComponent<ScriptComponent>();
        CHECK(sc && sc->Language() == "csharp" && sc->VM());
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
    // the spawner (Spawner.cs): Instantiate copies the Coin template set in the Inspector, turned by a Quaternion,
    // coloured through GetComponent<Renderer>().material.color, destroyed 3 seconds later (Destroy(coin, 3f))
    CHECK(LogHas("Spawner made Coin 1 at 0 degrees"));
    CHECK(LogHas("Spawner made Coin 2 at 72 degrees"));
    GameObject* coin1 = s.Find("Coin 1");
    GameObject* coin2 = s.Find("Coin 2");
    CHECK(coin1 && coin2 && coin1->active);
    if (coin2) {
        CHECK_NEAR(coin2->transform->Rotation().ToEuler().y, 72.0f, 0.01f);
        auto* mr = coin2->GetComponent<MeshRenderer>();
        CHECK(mr && mr->color.r == 1.0f && mr->color.g < 0.92f);   // between yellow and red
    }
    for (int i = 0; i < 120; ++i) s.Update(kDt);   // 4.7 seconds in: coin 1 (made at 0.5) is gone
    CHECK(s.Find("Coin 1") == nullptr);
    CHECK(s.Find("Coin 3") != nullptr);
    CHECK(g_errs.empty());
    for (auto& e : g_errs) std::printf("    %s\n", e.c_str());
    // a scene with a C# script saves and loads again
    const std::string text = SceneSerializer::Serialize(s);
    CHECK(text.find("script \"csharp\"") != std::string::npos);
    Scene back("back");
    CHECK(SceneSerializer::Deserialize(back, text));
    GameObject* again = back.Find("Pulser");
    CHECK(again && again->GetComponent<ScriptComponent>() && again->GetComponent<ScriptComponent>()->VM());
}

// ---- the Script Editor's language data ----
static void EditorData() {
    auto names = CSharpScriptVM::CompletionNames();
    for (const char* n : {"StartCoroutine", "WaitForSeconds", "MonoBehaviour", "Debug", "Random", "foreach", "yield", "OnTriggerEnter"})
        CHECK(std::find(names.begin(), names.end(), n) != names.end());
    CHECK(CSharpScriptVM::CompletionDoc("Random.Range").find("int Random.Range(int min, int max)") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("WaitForSeconds").find("yield return new WaitForSeconds") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("KeyCode.Space").find("\"space\"") != std::string::npos);
    auto members = CSharpScriptVM::CompletionMembers("transform");
    CHECK(std::find(members.begin(), members.end(), "position") != members.end());
    members = CSharpScriptVM::CompletionMembers("KeyCode");
    CHECK(std::find(members.begin(), members.end(), "Space") != members.end());
    members = CSharpScriptVM::CompletionMembers("other");
    CHECK(std::find(members.begin(), members.end(), "CompareTag") != members.end());
    const auto& kw = CSharpScriptVM::Keywords();
    CHECK(std::find(kw.begin(), kw.end(), "foreach") != kw.end());
    // round 2: the new names complete, hover and show their signature
    for (const char* n : {"Instantiate", "InvokeRepeating", "CancelInvoke", "AddComponent", "nameof", "Quaternion", "Vector2", "Color",
                          "InvalidOperationException", "Exception", "Substring", "TryParse", "SmoothDamp", "FindGameObjectsWithTag"})
        CHECK(std::find(names.begin(), names.end(), n) != names.end());
    CHECK(CSharpScriptVM::CompletionDoc("Quaternion.Euler").find("Quaternion Quaternion.Euler(float x, float y, float z)") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("string.Format").find("string string.Format(string format, object arg0)") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("int.TryParse").find("bool int.TryParse(string text, int result)") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("Instantiate").find("Instantiate(prefab, position, rotation") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("ArgumentException").find("throw new ArgumentException") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("Vector2.Distance").find("float Vector2.Distance(Vector2 a, Vector2 b)") != std::string::npos);
    members = CSharpScriptVM::CompletionMembers("Quaternion");
    CHECK(std::find(members.begin(), members.end(), "Euler") != members.end() && std::find(members.begin(), members.end(), "eulerAngles") != members.end());
    members = CSharpScriptVM::CompletionMembers("string");
    CHECK(std::find(members.begin(), members.end(), "Substring") != members.end() && std::find(members.begin(), members.end(), "Format") != members.end());
    members = CSharpScriptVM::CompletionMembers("Color");
    CHECK(std::find(members.begin(), members.end(), "red") != members.end());
}

// ---- the Script Editor's New Script templates for C# compile and run in the engine ----
static void NewScriptTemplates() {
    const auto ts = scriptide::TemplatesFor("csharp");
    CHECK(ts.size() == 5);
    for (const auto& t : ts) {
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
    // the C# snippets of Insert > Snippets compile inside a MonoBehaviour (the ones that are members) or a method (the rest)
    for (const auto& sn : scriptide::BuiltinSnippets()) {
        if (sn.language != "csharp") continue;
        const bool member = sn.body.find("void ") != std::string::npos || sn.body.find("public ") != std::string::npos ||
                            sn.body.find("IEnumerator") != std::string::npos;
        const std::string src = member ? Mono("    List<int> items = new List<int>();\n" + sn.body)
                                       : Mono("    List<int> items = new List<int>();\n    void Use()\n    {\n" + sn.body + "\n    }\n    void Start() { Use(); }");
        auto d = Diags(src);
        if (Count(d, 0)) { std::printf("    snippet %s:\n", sn.title.c_str()); Dump(d); }
        CHECK(Count(d, 0) == 0);
    }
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

int main() {
    RUN_SUITE("csharp_script");
    Log::sink = [](Log::Level l, const std::string& m) {
        if (l >= Log::Level::Error) g_errs.push_back(m); else g_logs.push_back(m);
    };
    Registry();
    Language();
    Errors();
    EngineTypes();
    Text();
    Parameters();
    Exceptions();
    EngineCalls();
    Round2Errors();
    Settings();
    Coroutines();
    Events();
    Example();
    EditorData();
    NewScriptTemplates();
    Fuzz();
    Log::sink = nullptr;
    TEST_MAIN_RESULT();
}
